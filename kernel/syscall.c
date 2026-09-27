#include "types.h"
#include "riscv.h"
#include "proc.h"
#include "syscall.h"
#include "defs.h"

static uint64
argraw(int n)
{
  struct trapframe *tf = myproc()->trapframe;
  if(n == 0) return tf->a0;
  if(n == 1) return tf->a1;
  if(n == 2) return tf->a2;
  return 0;
}

static int
argint(int n, int *ip)
{
  *ip = (int)argraw(n);
  return 0;
}

static int
argaddr(int n, uint64 *ip)
{
  *ip = argraw(n);
  return 0;
}

static int
copyin(void *dst, uint64 srcva, uint64 len)
{
  struct proc *p = myproc();
  uchar *d = dst;
  while(len) {
    uint64 pa = walkaddr(p->pagetable, srcva);
    uint64 n;
    if(pa == 0) return -1;
    n = 4096 - (srcva & 4095);
    if(n > len) n = len;
    memmove(d, (void *)pa, n);
    len -= n; d += n; srcva += n;
  }
  return 0;
}

static int
copyout(uint64 dstva, const void *src, uint64 len)
{
  struct proc *p = myproc();
  const uchar *s = src;
  while(len) {
    uint64 pa = walkaddr(p->pagetable, dstva);
    uint64 n;
    if(pa == 0) return -1;
    n = 4096 - (dstva & 4095);
    if(n > len) n = len;
    memmove((void *)pa, s, n);
    len -= n; s += n; dstva += n;
  }
  return 0;
}

static int
argstr(int n, char *buf, int max)
{
  uint64 va;
  int i;
  argaddr(n, &va);
  for(i = 0; i < max; i++) {
    if(copyin(&buf[i], va + i, 1) < 0) return -1;
    if(buf[i] == 0) return 0;
  }
  return -1;
}

static uint64
sys_write(void)
{
  uint64 va;
  int fd, n, i;
  char c;
  argint(0, &fd); argaddr(1, &va); argint(2, &n);
  if(fd != 1 || n < 0) return -1;
  for(i = 0; i < n; i++) {
    if(copyin(&c, va + i, 1) < 0) return -1;
    consputc(c);
  }
  return n;
}

static uint64
sys_read(void)
{
  uint64 va;
  int fd, n, got, i;
  char tmp[64];
  argint(0, &fd); argaddr(1, &va); argint(2, &n);
  if(fd != 0 || n < 0) return -1;
  got = 0;
  while(got < n) {
    int want = n - got;
    if(want > (int)sizeof(tmp)) want = sizeof(tmp);
    i = consoleread(tmp, want);
    if(i < 0 || copyout(va + got, tmp, i) < 0) return -1;
    got += i;
    if(i < want) break;
  }
  return got;
}

static uint64 sys_fork(void) { return proc_fork(); }
static uint64 sys_getpid(void) { return myproc()->pid; }
static uint64 sys_wait(void) { return proc_wait(); }
static uint64 sys_uptime(void) { return ticks(); }

static uint64
sys_exec(void)
{
  char name[64];
  int i;
  if(argstr(0, name, sizeof(name)) < 0) return -1;
  /* The supplied minimal shell passes its line buffer verbatim. */
  for(i = 0; name[i]; i++)
    if(name[i] == '\n' || name[i] == '\r') {
      name[i] = 0;
      break;
    }
  return proc_exec(name);
}

static void
sys_exit(void)
{
  int status;
  argint(0, &status);
  proc_exit(status);
}

void
syscall(void)
{
  uint64 num = myproc()->trapframe->a7;
  uint64 ret = (uint64)-1;
  switch(num) {
  case SYS_fork:   ret = sys_fork(); break;
  case SYS_exit:   sys_exit(); break;
  case SYS_wait:   ret = sys_wait(); break;
  case SYS_read:   ret = sys_read(); break;
  case SYS_exec:   ret = sys_exec(); break;
  case SYS_getpid: ret = sys_getpid(); break;
  case SYS_uptime: ret = sys_uptime(); break;
  case SYS_write:  ret = sys_write(); break;
  }
  myproc()->trapframe->a0 = ret;
}
