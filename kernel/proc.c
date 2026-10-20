#include "types.h"
#include "riscv.h"
#include "memlayout.h"
#include "param.h"
#include "proc.h"
#include "vm.h"
#include "defs.h"
#include "course_sid.h"

#define LAB2_NPROC 8

struct uprog {
  uint64 start;
  uint64 end;
  char name[1];
};

static void freeproc(struct proc *);

static struct proc procs[LAB2_NPROC];
static struct proc *current;
static int nextpid = 1;

extern struct uprog _uprog_table[];
extern char trampoline[];
extern char uservec[];
extern void userret(uint64);
extern uint64 *kernel_pagetable;

// 目前未实现进程调度

void proc_mapstacks(pagetable_t kpgtbl) {
  struct proc *p;
  for (p = procs; p < &procs[LAB2_NPROC]; p++) {
    char *pa = kalloc();
    if (pa == 0)
      panic("kalloc");
    uint64 va = KSTACK((int)(p - procs));
    kvmmap(kpgtbl, va, (uint64)pa, PGSIZE, PTE_R | PTE_W);
  }
}

// Create a user page table for a given process, with no user memory,
// but with trampoline and trapframe pages.
pagetable_t proc_pagetable(struct proc *p) {
  pagetable_t pagetable;

  // An empty page table
  pagetable = uvmcreate();
  if (pagetable == 0) {
    return 0;
  }

  // map the trampoline section
  // only the supervisor uses it, on the way
  // to/from user space, so not PTE_U
  if (mappages(pagetable, TRAMPOLINE, (uint64)trampoline, PGSIZE, PTE_R | PTE_X) < 0) {
    uvmfree(pagetable, 0);
    return 0;
  }

  // map the trapframe page just below the trampoline page
  if (mappages(pagetable, TRAPFRAME, (uint64)p->trapframe, PGSIZE, PTE_R | PTE_W) < 0) {
    uvmunmap(pagetable, TRAMPOLINE, 1, 0);
    uvmfree(pagetable, 0);
    return 0;
  }

  return pagetable;
}

void proc_freepagetable(pagetable_t pagetable, uint64 sz) {
  uvmunmap(pagetable, TRAMPOLINE, 1, 0);
  uvmunmap(pagetable, TRAPFRAME, 1, 0);
  uvmfree(pagetable, sz);
}

static struct uprog *
next_uprog(struct uprog *u)
{
  /* userimg.S places the flat image immediately after each descriptor. */
  return (struct uprog *)((u->end + 7) & ~(uint64)7);
}

// 从userimg.S加载name的镜像，装配该进程的地址空间：
//
//   USER_BASE        代码/数据/bss（每页清零后拷贝，RWXU）
//   guard pages       LAB3_GUARD_PAGES 页，V=1 但无任何访问权限
//   用户栈            1 页 RWU，初始 sp 指向栈顶
//   brk / heap        从栈顶开始，由 sbrk 向上扩展
//
// 失败时不碰 trapframe（失败的 exec 必须能回到原程序），并让 *sz_out
// 停留在“已成功映射前缀的末尾”，调用方据此精确回收。
static int
load_image(struct proc *p, pagetable_t pagetable, const char *name,
           uint64 *sz_out, uint64 *brk_out)
{
  struct uprog *u;
  uint64 len;

  for(u = _uprog_table; u->start || u->end; u = next_uprog(u)) {
    if(strcmp(u->name, name) != 0)
      continue;

    len = u->end - u->start;

    // 映射代码段和数据段（整页映射，不足一页的部分保持清零）
    uint64 va = USER_BASE;
    uint64 mapped_end = va;
    for (uint64 off = 0; off < len; off += PGSIZE) {
      uint64 pa = (uint64)kalloc();
      if (pa == 0)
        goto fail;

      uint64 m = len - off;
      if (m > PGSIZE)
        m = PGSIZE;

      memset((void *)pa, 0, PGSIZE); // 先手动清零（.bss 不在平铺二进制中）
      memmove((void *)pa, (void *)(u->start + off), m);

      if (mappages(pagetable, va, pa, PGSIZE,
                   PTE_R | PTE_W | PTE_X | PTE_U) < 0) {
        kfree((void *)pa);
        goto fail;
      }

      va += PGSIZE;
      mapped_end = va;
    }

    // 映射 guard page：V=1、无 R/W/X/U。访问时触发 page fault，
    // 由 usertrap 终止进程；页表 dump 中显示为 perm=----。
    for (int i = 0; i < LAB3_GUARD_PAGES; i++) {
      uint64 pa = (uint64)kalloc();
      if (pa == 0)
        goto fail;
      memset((void *)pa, 0, PGSIZE);

      if (mappages(pagetable, va, pa, PGSIZE, 0) < 0) {
        kfree((void *)pa);
        goto fail;
      }

      va += PGSIZE;
      mapped_end = va;
    }

    // 映射用户栈空间
    {
      uint64 pa = (uint64)kalloc();
      if (pa == 0)
        goto fail;
      memset((void *)pa, 0, PGSIZE);

      if (mappages(pagetable, va, pa, PGSIZE, PTE_R | PTE_W | PTE_U) < 0) {
        kfree((void *)pa);
        goto fail;
      }

      va += PGSIZE;
      mapped_end = va;
    }

    // 全部映射成功后才改 trapframe，保证失败的 exec 不影响当前进程。
    memset(p->trapframe, 0, sizeof(*p->trapframe));
    p->trapframe->epc = USER_BASE;
    p->trapframe->sp = va;          // 初始栈顶

    *sz_out = va;                   // 所有已映射页的末尾（页对齐）
    *brk_out = va;                  // 堆从栈顶开始
    return 0;

  fail:
    *sz_out = mapped_end;           // 只回收已建立映射的前缀
    return -1;
  }
  return -1;
}

int allocpid() {
  int pid;

  pid = nextpid;
  nextpid += 1;

  return pid;
}

// 从进程表中分配一个空闲的进程结构体，并做初始化工作
static struct proc *
allocproc(void)
{
  struct proc *p;

  for(p = procs; p < &procs[LAB2_NPROC]; p++) {
    if(p->state == UNUSED) {
      p->pid = allocpid();
      p->state = RUNNABLE;
      p->parent = 0;
      p->xstatus = 0;
      p->sz = 0;
      p->brk = 0;
      p->wait_va = 0;

      // Allocate a trapframe page
      if ((p->trapframe = (struct trapframe *)kalloc()) == 0) {
        freeproc(p);
        return 0;
      }

      // An empty user pagetable
      p->pagetable = proc_pagetable(p);
      if (p->pagetable == 0) {
        freeproc(p);
        return 0;
      }

      return p;
    }
  }

  return 0;
}

static void freeproc(struct proc *p) {
  if (p->trapframe) {
    kfree((void *)p->trapframe);
  }
  p->trapframe = 0;

  if (p->pagetable) {
    proc_freepagetable(p->pagetable, p->sz);
  }
  p->pagetable = 0;

  // 注意，这里不能写p->kstack = 0，因为进程的内核栈在proc_init函数已经正确初始化为KSTACK(i)
  // 后续trapframe->kernel_sp的设置依赖于该字段，因此不能clear
  p->parent = 0;
  p->pid = 0;
  p->state = UNUSED;
  p->trapframe = 0;
  p->xstatus = 0;
  p->sz = 0;
  p->brk = 0;
  p->wait_va = 0;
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
  struct proc *p;

  for (p = procs; p < &procs[LAB2_NPROC]; p++) {
    p->state = UNUSED;
    p->kstack = KSTACK((int)(p - procs));
  }
}

// 加载sh镜像，并运行sh
void
userinit(void)
{
  struct proc *p = allocproc();
  uint64 sz = 0, brk = 0;

  if (p == 0 || load_image(p, p->pagetable, "sh", &sz, &brk) < 0) {
    if (p) {
      p->sz = sz;                 // 已映射前缀，供 freeproc 精确回收
      freeproc(p);
    }
    printf("proc: cannot create sh\n");
    for(;;) ;
  }

  p->sz = sz;
  p->brk = brk;

  // 观测规范：第一个用户进程装配完成后自动 dump 一次。
  dump_pagetable(p->pagetable);

  runproc(p);
}

int
proc_exec(const char *name)
{
  struct proc *p = current;
  uint64 sz = 0, brk = 0;
  pagetable_t npt;

  if (p == 0 || (npt = proc_pagetable(p)) == 0)
    return -1;

  // 新地址空间完全建好之前不改动当前进程；失败时只回收新页表，
  // 旧地址空间继续使用，exec 返回 -1 给用户态。
  if (load_image(p, npt, name, &sz, &brk) < 0) {
    proc_freepagetable(npt, sz);
    return -1;
  }

  pagetable_t oldpt = p->pagetable;
  uint64 oldsz = p->sz;
  p->pagetable = npt;
  p->sz = sz;
  p->brk = brk;
  proc_freepagetable(oldpt, oldsz);
  return 0;
}

int
proc_fork(void)
{
  struct proc *p = current;
  struct proc *np = allocproc();
  if(np == 0)
    return -1;

  if (uvmcopy(p->pagetable, np->pagetable, p->sz) < 0) {
    freeproc(np);
    return -1;
  }
  memmove(np->trapframe, p->trapframe, sizeof(*p->trapframe));

  np->sz = p->sz;
  np->brk = p->brk;
  np->parent = p;
  np->trapframe->a0 = 0;
  np->state = RUNNABLE;
  return np->pid;
}

int
proc_wait(uint64 va)
{
  int i;
  struct proc *p = current;
  for(i = 0; i < LAB2_NPROC; i++) {
    struct proc *c = &procs[i];
    if(c->parent != p)
      continue;
    if(c->state == RUNNABLE) {
      p->wait_va = va;          // 子进程 exit 时把状态拷贝到这里
      p->state = WAITING;
      runproc(c);               // 直接切换；子进程 exit 后切回父进程
    }
  }
  return -1;
}

// 扩展堆。返回旧的 brk（成功）或 -1（失败）。
// 映射区间为 [PGROUNDUP(oldbrk), PGROUNDUP(newbrk))；若 oldbrk 未按页
// 对齐，它所在的页在之前的 sbrk 中已经映射，因此从下一页开始。
int
proc_sbrk(int n)
{
  struct proc *p = current;
  uint64 oldbrk, newbrk, start, end, va;

  if (p == 0 || n < 0)
    return -1;

  oldbrk = p->brk;
  newbrk = oldbrk + (uint64)n;
  if (newbrk < oldbrk)                 // 溢出
    return -1;

  end = PGROUNDUP(newbrk);
  if (end > USER_LIMIT)
    return -1;

  start = PGROUNDUP(oldbrk);
  va = start;
  while (va < end) {
    uint64 pa = (uint64)kalloc();
    if (pa == 0)
      goto fail;
    memset((void *)pa, 0, PGSIZE);

    if (mappages(p->pagetable, va, pa, PGSIZE, PTE_R | PTE_W | PTE_U) < 0) {
      kfree((void *)pa);
      goto fail;
    }
    va += PGSIZE;
  }

  p->brk = newbrk;
  if (end > p->sz)
    p->sz = end;
  return (int)oldbrk;

fail:
  // 回滚本次调用已经建立映射的页，进程保持在原来的 brk 上。
  if (va > start)
    uvmunmap(p->pagetable, start, (va - start) / PGSIZE, 1);
  return -1;
}

void
proc_exit(int status)
{
  struct proc *p = current;
  struct proc *parent = p->parent;
  int pid = p->pid;

  p->xstatus = status;
  if(parent) {
    parent->trapframe->a0 = pid; // wait的返回值

    // 在回收自身之前把退出状态写回父进程的 wait(int *) 指针。
    // 失败（指针非法）不影响回收，父进程仍得到 pid。
    if (parent->wait_va)
      copyout(parent->pagetable, parent->sz, parent->wait_va,
              (char *)&status, sizeof(status));
    parent->wait_va = 0;
    parent->state = RUNNABLE;
  }

  freeproc(p);  // 用户页、页表、trapframe；kstack保留
  if (parent)
    runproc(parent);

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

// Copy to either a user address, or kernel address,
// depending on usr_dst
// Returns 0 on success, -1 on error
int either_copyout(int user_dst, uint64 dst, void *src, uint64 len) {
  struct proc *p = myproc();
  if (user_dst) {
    return copyout(p->pagetable, p->sz, dst, src, len);
  } else {
    memmove((char *)dst, src, len);
    return 0;
  }
}

// Copy from either a user address, or kernel address
// depending on usr_src
// Returns 0 on success, -1 on error
int either_copyin(void *dst, int user_src, uint64 src, uint64 len) {
  struct proc *p = myproc();
  if (user_src) {
    return copyin(p->pagetable, p->sz, dst, src, len);
  } else {
    memmove(dst, (char *)src, len);
    return 0;
  }
}
