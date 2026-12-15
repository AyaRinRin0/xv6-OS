/* lab6 —— 打开文件层：全局文件表、设备开关表与读写分发 */
#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "file.h"
#include "stat.h"

struct devsw devsw[NDEV];

static struct {
  struct spinlock lock;
  struct file file[NFILE];
} ftable;

/* 控制台设备读：把字符流送入用户/内核缓冲区。 */
static int
consoleread_user(int user_dst, uint64 dst, int n)
{
  char buf[64];
  int got = 0;

  while(got < n){
    int want = n - got;
    int i;

    if(want > (int)sizeof(buf))
      want = sizeof(buf);

    i = consoleread(buf, want);
    if(i <= 0)
      return got > 0 ? got : -1;
    if(either_copyout(user_dst, dst + got, buf, i) < 0)
      return -1;
    got += i;
    if(i < want)
      break;                       // 遇到换行
  }
  return got;
}

/* 控制台设备写：逐字节送到 UART。 */
static int
consolewrite(int user_src, uint64 src, int n)
{
  int i;
  char c;

  for(i = 0; i < n; i++){
    if(either_copyin(&c, user_src, src + i, 1) < 0)
      return -1;
    consputc(c);
  }
  return n;
}

void
fileinit(void)
{
  initlock(&ftable.lock, "ftable");
  devsw[CONSOLE].read = consoleread_user;
  devsw[CONSOLE].write = consolewrite;
}

/* 分配一个空闲的全局文件结构（ref=1，type 由调用者设置）。 */
struct file *
filealloc(void)
{
  struct file *f;

  acquire(&ftable.lock);
  for(f = ftable.file; f < ftable.file + NFILE; f++){
    if(f->ref == 0){
      f->ref = 1;
      f->type = FD_NONE;
      release(&ftable.lock);
      return f;
    }
  }
  release(&ftable.lock);
  return 0;
}

struct file *
filedup(struct file *f)
{
  acquire(&ftable.lock);
  if(f->ref < 1)
    panic("filedup");
  f->ref++;
  release(&ftable.lock);
  return f;
}

void
fileclose(struct file *f)
{
  struct file ff;

  acquire(&ftable.lock);
  if(f->ref < 1)
    panic("fileclose");
  if(--f->ref > 0){
    release(&ftable.lock);
    return;
  }
  ff = *f;
  f->ref = 0;
  f->type = FD_NONE;
  release(&ftable.lock);

  if(ff.type == FD_INODE){
    begin_op();
    iput(ff.ip);
    end_op();
  }
}

int
filestat(struct file *f, struct stat *st)
{
  if(f->type == FD_DEVICE && f->ip == 0){
    st->dev = CONSOLE;
    st->ino = 0;
    st->type = T_DEVICE;
    st->nlink = 1;
    st->size = 0;
    return 0;
  }
  if(f->type == FD_INODE || f->type == FD_DEVICE){
    ilock(f->ip);
    stati(f->ip, st);
    iunlock(f->ip);
    return 0;
  }
  return -1;
}

int
fileread(struct file *f, uint64 addr, int n)
{
  int r = 0;

  if(f->readable == 0)
    return -1;

  if(f->type == FD_INODE){
    ilock(f->ip);
    if((r = readi(f->ip, 1, addr, f->off, n)) > 0)
      f->off += r;
    iunlock(f->ip);
  } else if(f->type == FD_DEVICE){
    if(f->major < 0 || f->major >= NDEV || devsw[f->major].read == 0)
      return -1;
    r = devsw[f->major].read(1, addr, n);
  } else {
    return -1;
  }
  return r;
}

int
filewrite(struct file *f, uint64 addr, int n)
{
  int r, ret = 0;

  if(f->writable == 0)
    return -1;

  if(f->type == FD_INODE){
    /* 单次事务最多写 (MAXOPBLOCKS-4)/2 * BSIZE 字节，给 inode/位图/目录块留余量。 */
    int max = ((MAXOPBLOCKS - 1 - 1 - 2) / 2) * BSIZE;
    int i = 0;

    while(i < n){
      int n1 = n - i;
      if(n1 > max)
        n1 = max;

      begin_op();
      ilock(f->ip);
      if((r = writei(f->ip, 1, addr + i, f->off, n1)) > 0)
        f->off += r;
      iunlock(f->ip);
      end_op();

      if(r != n1)
        break;
      i += r;
    }
    ret = (i == n ? n : -1);
  } else if(f->type == FD_DEVICE){
    if(f->major < 0 || f->major >= NDEV || devsw[f->major].write == 0)
      return -1;
    ret = devsw[f->major].write(1, addr, n);
  } else {
    return -1;
  }
  return ret;
}
