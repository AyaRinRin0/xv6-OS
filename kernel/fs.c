/* lab6 —— 索引节点、块映射、目录与路径解析 */
#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "stat.h"
#include "fs.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "file.h"
#include "buf.h"
#include "proc.h"

struct superblock sb;

static struct {
  struct spinlock lock;
  struct inode inode[NINODE];
} icache;

static struct inode *iget(uint, uint);

static void
readsb(int dev, struct superblock *sb)
{
  struct buf *bp;

  bp = bread(dev, 1);
  memmove(sb, bp->data, sizeof(*sb));
  brelse(bp);
}

static void
iinit(void)
{
  struct inode *ip;

  initlock(&icache.lock, "icache");
  for(ip = icache.inode; ip < icache.inode + NINODE; ip++)
    initsleeplock(&ip->lock, "inode");
}

void
fsinit(int dev)
{
  iinit();
  readsb(dev, &sb);
  if(sb.magic != FSMAGIC)
    panic("invalid file system");
  initlog(dev, &sb);
}

/* 把内存 inode 的元数据写回磁盘 inode 块。调用者必须持有事务与 ip->lock。 */
void
iupdate(struct inode *ip)
{
  struct buf *bp;
  struct dinode *dip;

  bp = bread(ip->dev, IBLOCK(ip->inum, sb));
  dip = (struct dinode *)bp->data + ip->inum % IPB;
  dip->type = ip->type;
  dip->major = ip->major;
  dip->minor = ip->minor;
  dip->nlink = ip->nlink;
  dip->size = ip->size;
  memmove(dip->addrs, ip->addrs, sizeof(ip->addrs));
  log_write(bp);
  brelse(bp);
}

/* 在 inode 缓存中找一个已有引用的副本；否则分配空槽。 */
static struct inode *
iget(uint dev, uint inum)
{
  struct inode *ip, *empty;

  acquire(&icache.lock);

  empty = 0;
  for(ip = icache.inode; ip < icache.inode + NINODE; ip++){
    if(ip->ref > 0 && ip->dev == dev && ip->inum == inum){
      ip->ref++;
      release(&icache.lock);
      return ip;
    }
    if(empty == 0 && ip->ref == 0)
      empty = ip;
  }

  if(empty == 0)
    panic("iget: no inodes");

  ip = empty;
  ip->dev = dev;
  ip->inum = inum;
  ip->ref = 1;
  ip->valid = 0;
  release(&icache.lock);

  return ip;
}

/* 增加内存引用计数（不睡眠）。 */
struct inode *
idup(struct inode *ip)
{
  acquire(&icache.lock);
  ip->ref++;
  release(&icache.lock);
  return ip;
}

/* 加睡眠锁；若尚未从磁盘读入则先装载 dinode。 */
void
ilock(struct inode *ip)
{
  struct buf *bp;
  struct dinode *dip;

  if(ip == 0 || ip->ref < 1)
    panic("ilock");

  acquiresleep(&ip->lock);

  if(ip->valid == 0){
    bp = bread(ip->dev, IBLOCK(ip->inum, sb));
    dip = (struct dinode *)bp->data + ip->inum % IPB;
    ip->type = dip->type;
    ip->major = dip->major;
    ip->minor = dip->minor;
    ip->nlink = dip->nlink;
    ip->size = dip->size;
    memmove(ip->addrs, dip->addrs, sizeof(ip->addrs));
    brelse(bp);
    ip->valid = 1;
    if(ip->type == 0)
      panic("ilock: no type");
  }
}

void
iunlock(struct inode *ip)
{
  if(ip == 0 || !holdingsleep(&ip->lock) || ip->ref < 1)
    panic("iunlock");
  releasesleep(&ip->lock);
}

/* 释放一个引用；若已无链接且是最后一个引用，回收数据块与 inode。
 * 必须在 begin_op()/end_op() 事务中调用（iupdate/itrunc 会写日志）。 */
void
iput(struct inode *ip)
{
  acquire(&icache.lock);
  if(ip->ref == 1 && ip->valid && ip->nlink == 0){
    // 最后一个引用且无链接：先持有 inode 睡眠锁，再放开 icache.lock
    // 做磁盘 I/O；ref==1 说明没有别人持有该 inode，acquiresleep 不会阻塞。
    acquiresleep(&ip->lock);
    release(&icache.lock);

    itrunc(ip);
    ip->type = 0;
    iupdate(ip);

    releasesleep(&ip->lock);

    acquire(&icache.lock);
  }
  ip->ref--;
  release(&icache.lock);
}

void
iunlockput(struct inode *ip)
{
  iunlock(ip);
  iput(ip);
}

/* 直接块/一级间接块映射，必要时分配新块。 */
static uint
bmap(struct inode *ip, uint bn)
{
  uint addr, *a;
  struct buf *bp;

  if(bn < NDIRECT){
    if((addr = ip->addrs[bn]) == 0){
      addr = balloc(ip->dev);
      if(addr == 0)
        return 0;
      ip->addrs[bn] = addr;
    }
    return addr;
  }
  bn -= NDIRECT;

  if(bn < NINDIRECT){
    if((addr = ip->addrs[NDIRECT]) == 0){
      addr = balloc(ip->dev);
      if(addr == 0)
        return 0;
      ip->addrs[NDIRECT] = addr;
    }
    bp = bread(ip->dev, addr);
    a = (uint *)bp->data;
    if((addr = a[bn]) == 0){
      addr = balloc(ip->dev);
      if(addr == 0){
        brelse(bp);
        return 0;
      }
      a[bn] = addr;
      log_write(bp);
    }
    brelse(bp);
    return addr;
  }

  panic("bmap: out of range");
}

/* 截断：回收直接块、间接块及其指向的全部数据块。 */
void
itrunc(struct inode *ip)
{
  int i, j;
  struct buf *bp;
  uint *a;

  for(i = 0; i < NDIRECT; i++){
    if(ip->addrs[i]){
      bfree(ip->dev, ip->addrs[i]);
      ip->addrs[i] = 0;
    }
  }

  if(ip->addrs[NDIRECT]){
    bp = bread(ip->dev, ip->addrs[NDIRECT]);
    a = (uint *)bp->data;
    for(j = 0; j < NINDIRECT; j++){
      if(a[j])
        bfree(ip->dev, a[j]);
    }
    brelse(bp);
    bfree(ip->dev, ip->addrs[NDIRECT]);
    ip->addrs[NDIRECT] = 0;
  }

  ip->size = 0;
  iupdate(ip);
}

/* 从 inode 读取 n 字节到 dst（user_dst 决定用户/内核地址）。 */
int
readi(struct inode *ip, int user_dst, uint64 dst, uint off, uint n)
{
  uint tot, m;
  struct buf *bp;

  if(off > ip->size || off + n < off)
    return 0;
  if(off + n > ip->size)
    n = ip->size - off;

  for(tot = 0; tot < n; tot += m, off += m, dst += m){
    bp = bread(ip->dev, bmap(ip, off / BSIZE));
    m = n - tot;
    if(m > BSIZE - off % BSIZE)
      m = BSIZE - off % BSIZE;
    if(either_copyout(user_dst, dst, bp->data + (off % BSIZE), m) < 0){
      brelse(bp);
      return -1;
    }
    brelse(bp);
  }
  return tot;
}

/* 从 src 写 n 字节到 inode 的 off 处。 */
int
writei(struct inode *ip, int user_src, uint64 src, uint off, uint n)
{
  uint tot, m;
  struct buf *bp;

  if(off > ip->size || off + n < off)
    return -1;
  if(off + n > MAXFILE * BSIZE)
    return -1;

  for(tot = 0; tot < n; tot += m, off += m, src += m){
    bp = bread(ip->dev, bmap(ip, off / BSIZE));
    m = n - tot;
    if(m > BSIZE - off % BSIZE)
      m = BSIZE - off % BSIZE;
    if(either_copyin(bp->data + (off % BSIZE), user_src, src, m) < 0){
      brelse(bp);
      return -1;
    }
    log_write(bp);
    brelse(bp);
  }

  if(off > ip->size)
    ip->size = off;
  iupdate(ip);
  return tot;
}

void
stati(struct inode *ip, struct stat *st)
{
  st->dev = ip->dev;
  st->ino = ip->inum;
  st->type = ip->type;
  st->nlink = ip->nlink;
  st->size = ip->size;
}

/* 目录项名字比较：按 DIRSIZ 定长比较。 */
static int
namecmp(const char *s, const char *t)
{
  int i;

  for(i = 0; i < DIRSIZ; i++){
    if(s[i] != t[i])
      return (uchar)s[i] - (uchar)t[i];
    if(s[i] == 0)
      break;
  }
  return 0;
}

/* 在目录 dp 中查找 name，返回未加锁的 inode（引用已计入）。 */
struct inode *
dirlookup(struct inode *dp, char *name, uint *poff)
{
  uint off;
  struct dirent de;
  struct inode *ip;

  if(dp->type != T_DIR)
    panic("dirlookup: not a directory");

  for(off = 0; off < dp->size; off += sizeof(de)){
    if(readi(dp, 0, (uint64)&de, off, sizeof(de)) != sizeof(de))
      panic("dirlookup: read");
    if(de.inum == 0)
      continue;
    if(namecmp(name, de.name) == 0){
      if(poff)
        *poff = off;
      ip = iget(dp->dev, de.inum);
      return ip;
    }
  }
  return 0;
}

/* 在目录 dp 中新增目录项 name -> inum。 */
int
dirlink(struct inode *dp, char *name, uint inum)
{
  int i;
  uint off;
  struct dirent de;

  if(dirlookup(dp, name, 0) != 0)
    return -1;

  for(off = 0; off < dp->size; off += sizeof(de)){
    if(readi(dp, 0, (uint64)&de, off, sizeof(de)) != sizeof(de))
      return -1;
    if(de.inum == 0)
      break;
  }

  memset(&de, 0, sizeof(de));
  de.inum = inum;
  for(i = 0; i < DIRSIZ && name[i]; i++)
    de.name[i] = name[i];

  if(writei(dp, 0, (uint64)&de, off, sizeof(de)) != sizeof(de))
    return -1;
  return 0;
}

/* 取路径最前面一个分量；返回剩余路径（或 0）。 */
static char *
skipelem(char *path, char *name)
{
  char *s;
  int len;

  while(*path == '/')
    path++;
  if(*path == 0)
    return 0;

  s = path;
  while(*path != '/' && *path != 0)
    path++;
  len = path - s;
  if(len >= DIRSIZ)
    len = DIRSIZ - 1;
  memmove(name, s, len);
  name[len] = 0;

  while(*path == '/')
    path++;
  return path;
}

/* 路径解析核心。nameiparent 为真时返回父目录并写出最后一段名字。 */
static struct inode *
namex(char *path, int nameiparent, char *name)
{
  struct inode *ip, *next;
  struct proc *p = myproc();

  if(*path == '/')
    ip = iget(ROOTDEV, ROOTINO);
  else{
    if(p->cwd == 0)
      return 0;
    ip = idup(p->cwd);
  }

  while((path = skipelem(path, name)) != 0){
    ilock(ip);
    if(ip->type != T_DIR){
      iunlockput(ip);
      return 0;
    }
    if(nameiparent && *path == '\0'){
      iunlock(ip);
      return ip;
    }
    if((next = dirlookup(ip, name, 0)) == 0){
      iunlockput(ip);
      return 0;
    }
    iunlockput(ip);
    ip = next;
  }

  if(nameiparent){
    iput(ip);
    return 0;
  }
  return ip;
}

struct inode *
namei(char *path)
{
  char name[DIRSIZ + 1];
  return namex(path, 0, name);
}

struct inode *
nameiparent(char *path, char *name)
{
  return namex(path, 1, name);
}

/* 分配一个 inode 并初始化类型。 */
struct inode *
ialloc(uint dev, short type)
{
  int inum;
  struct buf *bp;
  struct dinode *dip;

  for(inum = 1; inum < sb.ninodes; inum++){
    bp = bread(dev, IBLOCK(inum, sb));
    dip = (struct dinode *)bp->data + inum % IPB;
    if(dip->type == 0){
      memset(dip, 0, sizeof(*dip));
      dip->type = type;
      log_write(bp);
      brelse(bp);
      return iget(dev, inum);
    }
    brelse(bp);
  }
  panic("ialloc: no inodes");
}

/* 分配一个数据块，返回块号；失败返回 0。 */
uint
balloc(uint dev)
{
  int b, bi, m;
  struct buf *bp;

  for(b = 0; b < sb.size; b += BPB){
    bp = bread(dev, BBLOCK(b, sb));
    for(bi = 0; bi < BPB && b + bi < sb.size; bi++){
      m = 1 << (bi % 8);
      if((bp->data[bi / 8] & m) == 0){
        bp->data[bi / 8] |= m;
        log_write(bp);
        brelse(bp);

        // 新块清零：块被回收后可能残留上一任使用者的数据，
        // 尤其是间接块残留的旧块号会被 bmap 误当成有效映射。
        bp = bread(dev, b + bi);
        memset(bp->data, 0, BSIZE);
        log_write(bp);
        brelse(bp);
        return b + bi;
      }
    }
    brelse(bp);
  }
  panic("balloc: out of blocks");
}

/* 释放数据块。 */
void
bfree(int dev, uint b)
{
  struct buf *bp;
  int bi, m;

  bp = bread(dev, BBLOCK(b, sb));
  bi = b % BPB;
  m = 1 << (bi % 8);
  if((bp->data[bi / 8] & m) == 0)
    panic("bfree: freeing free block");
  bp->data[bi / 8] &= ~m;
  log_write(bp);
  brelse(bp);
}
