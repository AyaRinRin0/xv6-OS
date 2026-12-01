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

static int argstr(int n, char *dst, uint64 len) {
  struct proc *p = myproc();
  uint64 src = argraw(n);

  return copyinstr(p->pagetable, p->sz, dst, src, len);
}

static uint64
sys_write(void)
{
  struct proc *p = myproc();

  uint64 va;
  int fd, n, i;
  char c;
  argint(0, &fd); argaddr(1, &va); argint(2, &n);
  if(fd != 1 || n < 0) return -1;
  for(i = 0; i < n; i++) {
    if(copyin(p->pagetable, p->sz, &c, va + i, 1) < 0) return -1;
    consputc(c);
  }
  return n;
}

static uint64
sys_read(void)
{
  struct proc *p = myproc();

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
    if(i < 0 || copyout(p->pagetable, p->sz, va + got, tmp, i) < 0) return -1;
    got += i;
    if(i < want) break;
  }
  return got;
}

static uint64 sys_fork(void) { return proc_fork(); }
static uint64 sys_getpid(void) { return myproc()->pid; }
static uint64 sys_wait(void) {
  uint64 va;
  argaddr(0, &va);
  return proc_wait(va);
}
static uint64 sys_uptime(void) { return ticks(); }

static uint64
sys_pause(void)
{
  int n;
  argint(0, &n);
  return proc_pause(n);
}

static uint64
sys_kill(void)
{
  int pid;
  argint(0, &pid);
  return proc_kill(pid);
}

static uint64
sys_time_rdtime(void)
{
  return r_time();
}

static uint64
sys_setickets(void)
{
  int n;
  argint(0, &n);
  return proc_setickets(n);
}

static uint64
sys_schedstat(void)
{
  struct proc *p = myproc();
  int pid, cpu, slice;
  uint64 cp_va, sl_va;

  argint(0, &pid);
  argaddr(1, &cp_va);
  argaddr(2, &sl_va);

  if(proc_schedstat(pid, &cpu, &slice) < 0)
    return -1;
  if(copyout(p->pagetable, p->sz, cp_va, (char *)&cpu, sizeof(cpu)) < 0)
    return -1;
  if(copyout(p->pagetable, p->sz, sl_va, (char *)&slice, sizeof(slice)) < 0)
    return -1;
  return 0;
}

static uint64
sys_sbrk(void)
{
  int n, mode;
  argint(0, &n);
  argint(1, &mode);   // lab3: eager only; mode is accepted for ABI compat
  return proc_sbrk(n);
}

static uint64
sys_exec(void)
{
  char name[64];
  uint64 uargv = 0;
  int i;
  if(argstr(0, name, sizeof(name)) < 0) return -1;
  argaddr(1, &uargv); // 用户态argv数组指针
  /* The supplied minimal shell passes its line buffer verbatim. */
  for(i = 0; name[i]; i++)
    if(name[i] == '\n' || name[i] == '\r') {
      name[i] = 0;
      break;
    }
  return proc_exec(name, uargv);
}

static void
sys_exit(void)
{
  int status;
  argint(0, &status);
  proc_exit(status);
}

static uint64
sys_pmc(void)
{
  int which;
  argint(0, &which);

  if (which == 0) {
    return kcow_copy_count();
  }

  if (which == 1) {
    return kshared_count();
  }

  return -1;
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
  case SYS_sbrk:   ret = sys_sbrk(); break;
  case SYS_uptime: ret = sys_uptime(); break;
  case SYS_write:  ret = sys_write(); break;
  case SYS_kill:   ret = sys_kill(); break;
  case SYS_pause:  ret = sys_pause(); break;
  case SYS_schedstat: ret = sys_schedstat(); break;
  case SYS_time_rdtime: ret = sys_time_rdtime(); break;
  case SYS_setickets: ret = sys_setickets(); break;
  case SYS_pmc: ret = sys_pmc(); break;
  }
  myproc()->trapframe->a0 = ret;
}
