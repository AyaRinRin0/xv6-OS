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

int
argint(int n)
{
  return (int)argraw(n);
}

uint64
argaddr(int n)
{
  return argraw(n);
}

int
argstr(int n, char *dst, int max)
{
  struct proc *p = myproc();
  int len;

  if(copyinstr(p->pagetable, p->sz, dst, argraw(n), max) < 0)
    return -1;

  // 课程预置 shell 把整行原样交给程序，最后一个参数尾部会带 '\n'/'\r'。
  // 路径类参数统一去掉行尾换行，避免 open("cat\n") 这类误判。
  len = 0;
  while(dst[len])
    len++;
  while(len > 0 && (dst[len - 1] == '\n' || dst[len - 1] == '\r'))
    dst[--len] = 0;
  return 0;
}

static uint64 sys_fork(void) { return proc_fork(); }
static uint64 sys_getpid(void) { return myproc()->pid; }
static uint64 sys_wait(void) {
  return proc_wait(argaddr(0));
}
static uint64 sys_uptime(void) { return ticks(); }

static uint64
sys_pause(void)
{
  return proc_pause(argint(0));
}

static uint64
sys_kill(void)
{
  return proc_kill(argint(0));
}

static uint64
sys_time_rdtime(void)
{
  return r_time();
}

static uint64
sys_setickets(void)
{
  return proc_setickets(argint(0));
}

static uint64
sys_schedstat(void)
{
  struct proc *p = myproc();
  int cpu, slice;
  uint64 cp_va, sl_va;

  if(proc_schedstat(argint(0), &cpu, &slice) < 0)
    return -1;
  cp_va = argaddr(1);
  sl_va = argaddr(2);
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
  n = argint(0);
  mode = argint(1);   // lab3: eager only; mode is accepted for ABI compat
  (void)mode;
  return proc_sbrk(n);
}

static uint64
sys_exec(void)
{
  char name[64];
  uint64 uargv;
  int i;

  if(argstr(0, name, sizeof(name)) < 0)
    return -1;
  uargv = argaddr(1);     // 用户态argv数组指针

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
  proc_exit(argint(0));
}

static uint64
sys_pmc(void)
{
  int which = argint(0);

  if(which == 0)
    return kcow_copy_count();
  if(which == 1)
    return kshared_count();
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

  // lab6 文件系统与受控断电
  case SYS_open:   ret = sys_open(); break;
  case SYS_close:  ret = sys_close(); break;
  case SYS_fstat:  ret = sys_fstat(); break;
  case SYS_link:   ret = sys_link(); break;
  case SYS_unlink: ret = sys_unlink(); break;
  case SYS_mkdir:  ret = sys_mkdir(); break;
  case SYS_mknod:  ret = sys_mknod(); break;
  case SYS_chdir:  ret = sys_chdir(); break;
  case SYS_dup:    ret = sys_dup(); break;
  case SYS_sync:   ret = sys_sync(); break;
  case SYS_pipe:   ret = sys_pipe(); break;
  case SYS_crash_at: ret = sys_crash_at(); break;
  }
  myproc()->trapframe->a0 = ret;
}
