/* lab6 —— 块缓存层（Buffer Cache）
 *
 * 职责：
 *   - 一个磁盘块在内存中最多一份缓存（dev/blockno 唯一）；
 *   - 替换策略由 LAB6_REPLACE_POLICY 选择：0=LRU 1=FIFO 2=CLOCK 3=LFU；
 *   - 睡眠锁保护 data 与磁盘传输；bcache.lock 只保护缓存目录与元数据，
 *     严禁在持有它的期间睡眠或等待磁盘中断；
 *   - bpin/bunpin 固定被写前日志登记的脏块，提交前不允许淘汰或原位回写；
 *   - 脏块被选为牺牲槽位时先同步写回磁盘，再复用缓存槽。
 */
#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "buf.h"

struct {
  struct spinlock lock;
  struct buf buf[NBUF];
  uint clock;      // 逻辑时钟：为 LRU/LFU 记录访问先后
  int hand;        // CLOCK 策略的游标
} bcache;

void
binit(void)
{
  struct buf *b;

  initlock(&bcache.lock, "bcache");
  bcache.clock = 0;
  bcache.hand = 0;

  for(b = bcache.buf; b < bcache.buf + NBUF; b++){
    initsleeplock(&b->lock, "buffer");
    b->dev = 0;
    b->blockno = 0;
    b->refcnt = 0;
    b->valid = 0;
    b->disk = 0;
    b->dirty = 0;
    b->pinned = 0;
    b->evicting = 0;
    b->last_used = 0;
    b->insert_tick = 0;
    b->freq = 0;
    b->refbit = 0;
  }
}

/* 访问命中/新装入时更新策略元数据（调用者持有 bcache.lock）。 */
static void
touch(struct buf *b)
{
  b->last_used = ++bcache.clock;
  b->refbit = 1;
  b->freq++;
}

/* 从可淘汰槽位（refcnt==0、未固定、未在淘汰中）中按策略挑选牺牲槽。
 * 调用者持有 bcache.lock；返回 0 表示当前没有可淘汰槽位。 */
static struct buf *
pick_victim(void)
{
  struct buf *b = 0;
  int i;

#if LAB6_REPLACE_POLICY == 2
  /* CLOCK：从 hand 起扫描；引用位为 1 的清零后放过，为 0 的选中。 */
  for(i = 0; i < 2 * NBUF; i++){
    struct buf *c = &bcache.buf[bcache.hand];
    bcache.hand = (bcache.hand + 1) % NBUF;
    if(c->refcnt != 0 || c->pinned != 0 || c->evicting)
      continue;
    if(c->refbit == 0){
      b = c;
      break;
    }
    c->refbit = 0;
  }
#elif LAB6_REPLACE_POLICY == 1
  /* FIFO：淘汰最早装入缓存的槽位。 */
  {
    uint oldest = 0;
    for(i = 0; i < NBUF; i++){
      struct buf *c = &bcache.buf[i];
      if(c->refcnt != 0 || c->pinned != 0 || c->evicting)
        continue;
      if(b == 0 || c->insert_tick < oldest){
        b = c;
        oldest = c->insert_tick;
      }
    }
  }
#elif LAB6_REPLACE_POLICY == 0
  /* LRU：淘汰最久未被访问的槽位。 */
  {
    uint oldest = 0;
    for(i = 0; i < NBUF; i++){
      struct buf *c = &bcache.buf[i];
      if(c->refcnt != 0 || c->pinned != 0 || c->evicting)
        continue;
      if(b == 0 || c->last_used < oldest){
        b = c;
        oldest = c->last_used;
      }
    }
  }
#else
  /* LFU：淘汰访问频度最低者；同频度时淘汰最久未访问者。 */
  for(i = 0; i < NBUF; i++){
    struct buf *c = &bcache.buf[i];
    if(c->refcnt != 0 || c->pinned != 0 || c->evicting)
      continue;
    if(b == 0 || c->freq < b->freq ||
       (c->freq == b->freq && c->last_used < b->last_used))
      b = c;
  }
#endif

  return b;
}

/* 查找/装入一个磁盘块并返回持有睡眠锁的缓冲区。 */
static struct buf *
bget(uint dev, uint blockno)
{
  struct buf *b;

  acquire(&bcache.lock);

  for(;;){
    /* 命中：同一磁盘块在内存中唯一。 */
    for(b = bcache.buf; b < bcache.buf + NBUF; b++){
      if(b->evicting)
        continue;
      if(b->dev == dev && b->blockno == blockno){
        b->refcnt++;
        touch(b);
        release(&bcache.lock);
        acquiresleep(&b->lock);
        return b;
      }
    }

    b = pick_victim();
    if(b == 0){
      /* 所有槽位都被引用或固定：等待 bunpin/brelse 释放一个槽位。 */
      sleep(&bcache, &bcache.lock);
      continue;
    }

    if(b->dirty){
      /* 脏块淘汰前必须先同步写回旧块，不能把未提交的日志数据丢掉。 */
      b->evicting = 1;
      b->refcnt = 1;
      release(&bcache.lock);
      acquiresleep(&b->lock);
      bwrite(b);
      releasesleep(&b->lock);
      acquire(&bcache.lock);
      b->evicting = 0;
      b->refcnt = 0;
      wakeup(&bcache);
      continue;                      // 回写完成，重新挑选牺牲槽
    }

    /* 复用该槽位缓存新块。 */
    b->dev = dev;
    b->blockno = blockno;
    b->valid = 0;
    b->dirty = 0;
    b->refcnt = 1;
    b->freq = 1;
    b->refbit = 1;
    b->last_used = ++bcache.clock;
    b->insert_tick = b->last_used;
    release(&bcache.lock);
    acquiresleep(&b->lock);
    return b;
  }
}

struct buf *
bread(uint dev, uint blockno)
{
  struct buf *b;

  b = bget(dev, blockno);
  if(!b->valid){
    virtio_disk_rw(b, 0);
    b->valid = 1;
  }
  return b;
}

/* 将缓冲区写回磁盘。调用者必须持有 b->lock。 */
void
bwrite(struct buf *b)
{
  if(!holdingsleep(&b->lock))
    panic("bwrite: no lock");
  virtio_disk_rw(b, 1);
  b->valid = 1;
  b->dirty = 0;
}

/* 释放缓冲区（释放睡眠锁并递减引用计数）。 */
void
brelse(struct buf *b)
{
  if(!holdingsleep(&b->lock))
    panic("brelse: no lock");
  releasesleep(&b->lock);

  acquire(&bcache.lock);
  b->refcnt--;
  if(b->refcnt == 0)
    wakeup(&bcache);
  release(&bcache.lock);
}

/* 固定块：事务提交前禁止淘汰、禁止原位回写。 */
void
bpin(struct buf *b)
{
  acquire(&bcache.lock);
  b->pinned++;
  release(&bcache.lock);
}

void
bunpin(struct buf *b)
{
  acquire(&bcache.lock);
  if(b->pinned < 1)
    panic("bunpin");
  b->pinned--;
  wakeup(&bcache);
  release(&bcache.lock);
}
