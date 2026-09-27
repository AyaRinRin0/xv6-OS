#include "types.h"
#include "riscv.h"
#include "memlayout.h"
#include "param.h"
#include "proc.h"
#include "vm.h"
#include "defs.h"

#define LAB2_NPROC 8

struct uprog {
  uint64 start;
  uint64 end;
  char name[1];
};

static struct proc procs[LAB2_NPROC];
static char trapframe_pages[LAB2_NPROC][PGSIZE] __attribute__((aligned(PGSIZE)));
static char kstacks[LAB2_NPROC][PGSIZE] __attribute__((aligned(PGSIZE)));
static char usermem[LAB2_NPROC][USERMEM_SIZE] __attribute__((aligned(PGSIZE)));
static struct proc *current;
static int nextpid = 1;

extern struct uprog _uprog_table[];
extern char trampoline[];
extern char uservec[];
extern void userret(uint64);
extern uint64 *kernel_pagetable;

// 目前未实现进程调度

static struct uprog *
next_uprog(struct uprog *u)
{
  /* userimg.S places the flat image immediately after each descriptor. */
  return (struct uprog *)((u->end + 7) & ~(uint64)7);
}

// 从userimg.S加载name的镜像，并写入进程结构体p中
static int
load_image(struct proc *p, const char *name)
{
  struct uprog *u;
  uint64 n;

  for(u = _uprog_table; u->start || u->end; u = next_uprog(u)) {
    if(strcmp(u->name, name) == 0) {
      n = u->end - u->start;
      if(n > USERMEM_SIZE - PGSIZE)
        return -1;
      memset(p->usermem, 0, USERMEM_SIZE);
      memmove(p->usermem, (void *)u->start, n);
      memset(p->trapframe, 0, sizeof(*p->trapframe));
      p->trapframe->epc = 0;
      p->trapframe->sp = USERMEM_SIZE - 16;
      return 0;
    }
  }
  return -1;
}

// 从进程表中分配一个空闲的进程结构体，并做初始化工作
static struct proc *
allocproc(void)
{
  int i;
  struct proc *p;
  for(i = 0; i < LAB2_NPROC; i++) {
    p = &procs[i];
    if(p->state == UNUSED) {
      p->pid = nextpid++;
      p->state = RUNNABLE;
      p->parent = 0;
      p->xstatus = 0;
      p->trapframe = (struct trapframe *)trapframe_pages[i];
      p->kstack = kstacks[i];
      p->usermem = usermem[i];
      memset(p->trapframe, 0, PGSIZE);
      p->pagetable = uvmcreate();
      if(uvmsetup(p->pagetable, (uint64)p->usermem, (uint64)p->trapframe) < 0) {
        p->state = UNUSED;
        return 0;
      }
      return p;
    }
  }
  return 0;
}

static void
runproc(struct proc *p) __attribute__((noreturn));

static void
runproc(struct proc *p)
{
  current = p;
  p->state = RUNNING;
  usertrapret();
  for(;;) ;
}

struct proc *
myproc(void)
{
  return current;
}

void
procinit(void)
{
  memset(procs, 0, sizeof(procs));
}

// 加载sh镜像，并运行sh
void
userinit(void)
{
  struct proc *p = allocproc();
  if(p == 0 || load_image(p, "sh") < 0) {
    printf("proc: cannot create sh\n");
    for(;;) ;
  }
  runproc(p);
}

int
proc_exec(const char *name)
{
  if(current == 0 || load_image(current, name) < 0)
    return -1;
  return 0;
}

int
proc_fork(void)
{
  struct proc *p = current;
  struct proc *np = allocproc();
  if(np == 0)
    return -1;
  memmove(np->usermem, p->usermem, USERMEM_SIZE);
  memmove(np->trapframe, p->trapframe, sizeof(*p->trapframe));
  np->parent = p;
  np->trapframe->a0 = 0;
  np->state = RUNNABLE;
  return np->pid;
}

int
proc_wait(void)
{
  int i;
  struct proc *p = current;
  for(i = 0; i < LAB2_NPROC; i++) {
    struct proc *c = &procs[i];
    if(c->parent != p)
      continue;
    if(c->state == ZOMBIE) {
      int pid = c->pid;
      c->state = UNUSED;
      return pid;
    }
    if(c->state == RUNNABLE) {
      p->state = WAITING;
      runproc(c);
    }
  }
  return -1;
}

void
proc_exit(int status)
{
  struct proc *p = current;
  struct proc *parent = p->parent;
  int pid = p->pid;
  p->xstatus = status;
  /* wait is already active in this lab's direct parent/child handoff, so
   * reap the child before returning to its parent. */
  p->state = UNUSED;
  if(parent) {
    parent->trapframe->a0 = pid;
    parent->state = RUNNABLE;
    runproc(parent);
  }
  printf("init exited\n");
  for(;;) ;
}

// userret前的准备工作：包括设置sstatus的标志位，设置epc等
// 将user的pagetable作为参数传入userret
void
usertrapret(void)
{
  struct proc *p = current;
  uint64 x;
  p->trapframe->kernel_satp = MAKE_SATP(kernel_pagetable);
  p->trapframe->kernel_sp = (uint64)p->kstack + PGSIZE;
  p->trapframe->kernel_trap = (uint64)usertrap;
  p->trapframe->kernel_hartid = r_tp();

  w_stvec(TRAMPOLINE + ((uint64)uservec - (uint64)trampoline));
  x = r_sstatus();
  x &= ~SSTATUS_SPP;
  x |= SSTATUS_SPIE;
  w_sstatus(x);
  w_sepc(p->trapframe->epc);
  ((void (*)(uint64))(TRAMPOLINE + ((uint64)userret - (uint64)trampoline)))
      (MAKE_SATP(p->pagetable));
  for(;;) ;
}
