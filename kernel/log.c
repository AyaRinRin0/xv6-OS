/* lab6 —— 写前日志（Write-Ahead Logging）与崩溃恢复
 *
 * 四步提交协议：
 *   1) write_log()   把事务登记的脏块内容写入日志数据区；
 *   2) write_head()  把日志头 n>0 与块号表落盘 —— 提交点（Commit Point）；
 *   3) install_trans(0) 把日志数据块原位安装回各自 home block；
 *   4) write_head()  清零日志头，事务结束。
 *
 * 崩溃恢复：启动时 read_head() 若发现 n>0，说明提交点已过，重放
 * install_trans(1) 后清零日志头；n==0 则什么都不做（未提交事务回滚）。
 * 安装/重放都是幂等的：同一批块内容重复写回结果相同。
 */
#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "buf.h"

struct logheader {
  int n;
  int block[LOGSIZE];
};

struct log {
  struct spinlock lock;
  int start;               // 日志头块号
  int size;                // 日志数据块数（LAB6_LOG_BLOCKS）
  int outstanding;         // 正在执行的 FS 操作数
  int committing;
  int dev;
  struct logheader lh;
};

static struct log log;

static void recover_from_log(void);

/* 读取日志头块到 log.lh。 */
static void
read_head(void)
{
  struct buf *buf = bread(log.dev, log.start);
  struct logheader *lh = (struct logheader *)(buf->data);
  int i;

  log.lh.n = lh->n;
  if(log.lh.n < 0 || log.lh.n > log.size || log.lh.n > LOGSIZE)
    panic("read_head: bad log header");
  for(i = 0; i < log.lh.n; i++)
    log.lh.block[i] = lh->block[i];
  brelse(buf);
}

/* 把 log.lh 写入日志头块。n>0 的那一次写就是原子提交点。 */
static void
write_head(void)
{
  struct buf *buf = bread(log.dev, log.start);
  struct logheader *hb = (struct logheader *)(buf->data);
  int i;

  hb->n = log.lh.n;
  for(i = 0; i < log.lh.n; i++)
    hb->block[i] = log.lh.block[i];
  bwrite(buf);
  brelse(buf);
}

/* 把日志数据区的内容安装回各自的原位块。
 * recovering=1 时用于崩溃恢复重放，不解除 bpin（重启后本来就没有固定）。 */
static void
install_trans(int recovering)
{
  int tail;

  for(tail = 0; tail < log.lh.n; tail++){
    struct buf *lbuf = bread(log.dev, log.start + tail + 1);
    struct buf *dbuf = bread(log.dev, log.lh.block[tail]);

    memmove(dbuf->data, lbuf->data, BSIZE);
    bwrite(dbuf);
    if(recovering == 0)
      bunpin(dbuf);

    brelse(lbuf);
    brelse(dbuf);

    /* Stage 4：安装途中（写完前一半块）断电。 */
    if(recovering == 0 && tail == (log.lh.n - 1) / 2 &&
       crash_should_fire(4))
      crash_at(4);
  }
}

/* 把事务登记的缓存块内容写入日志数据区。 */
static void
write_log(void)
{
  int tail;

  for(tail = 0; tail < log.lh.n; tail++){
    struct buf *to = bread(log.dev, log.start + tail + 1);
    struct buf *from = bread(log.dev, log.lh.block[tail]);

    memmove(to->data, from->data, BSIZE);
    bwrite(to);

    brelse(to);
    brelse(from);

    /* Stage 1：日志数据区写到前一半时断电。 */
    if(tail == (log.lh.n - 1) / 2 && crash_should_fire(1))
      crash_at(1);
  }

  /* Stage 2：日志数据块全部落盘、提交头块尚未写入时断电。 */
  if(crash_should_fire(2))
    crash_at(2);
}

/* 提交：写日志数据 → 写提交头 → 原位安装 → 清零日志头。 */
static void
commit(void)
{
  write_log();
  write_head();                    // 提交点

  if(crash_should_fire(3))
    crash_at(3);

  install_trans(0);

  if(crash_should_fire(5))
    crash_at(5);

  log.lh.n = 0;
  write_head();
}

/* 启动时从日志恢复：提交头 n>0 则重放并清零。 */
static void
recover_from_log(void)
{
  read_head();
  install_trans(1);
  log.lh.n = 0;
  write_head();
}

void
initlog(int dev, struct superblock *sb)
{
  if(sizeof(struct logheader) > BSIZE)
    panic("initlog: too many log blocks");

  initlock(&log.lock, "log");
  log.start = sb->logstart;
  log.size = sb->nlog - 1;         // 去掉 1 个日志头块
  log.dev = dev;
  log.outstanding = 0;
  log.committing = 0;

  recover_from_log();
}

/* 事务开始：受 LOG_PIN_CAP 与日志空间双重约束。
 * LOG_PIN_CAP 限制同时进行的事务数，避免每个事务 bpin 的脏块把缓存槽
 * 耗尽；日志空间约束保证 log_write 不会超过日志数据区容量。 */
void
begin_op(void)
{
  acquire(&log.lock);
  for(;;){
    if(log.committing){
      sleep(&log, &log.lock);
    } else if(log.outstanding >= LOG_PIN_CAP ||
              log.lh.n + (log.outstanding + 1) * MAXOPBLOCKS > log.size){
      sleep(&log, &log.lock);
    } else {
      log.outstanding++;
      release(&log.lock);
      return;
    }
  }
}

/* 事务结束：最后一个事务负责提交。 */
void
end_op(void)
{
  int do_commit = 0;

  acquire(&log.lock);
  log.outstanding -= 1;
  if(log.committing)
    panic("end_op: log.committing");
  if(log.outstanding == 0){
    do_commit = 1;
    log.committing = 1;
  } else {
    wakeup(&log);
  }
  release(&log.lock);

  if(do_commit){
    commit();
    acquire(&log.lock);
    log.committing = 0;
    wakeup(&log);
    release(&log.lock);
  }
}

/* 在日志中登记一个脏块；同一事务内多次登记同一块只记一次（原地合并）。 */
void
log_write(struct buf *b)
{
  int i;

  if(!holdingsleep(&b->lock))
    panic("log_write: no lock");

  acquire(&log.lock);
  if(log.lh.n >= log.size || log.lh.n >= LOGSIZE)
    panic("log_write: transaction too big");
  if(log.outstanding < 1)
    panic("log_write: outside of transaction");

  for(i = 0; i < log.lh.n; i++){
    if(log.lh.block[i] == b->blockno)
      break;                       // 合并吸收
  }
  if(i == log.lh.n){
    log.lh.block[i] = b->blockno;
    bpin(b);
    log.lh.n++;
  }
  b->dirty = 1;
  release(&log.lock);
}
