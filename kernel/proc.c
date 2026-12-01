#include "types.h"
#include "riscv.h"
#include "memlayout.h"
#include "param.h"
#include "proc.h"
#include "vm.h"
#include "defs.h"
#include "course_sid.h"

struct uprog {
  uint64 start;
  uint64 end;
  char name[1];
};

static void freeproc(struct proc *);

// Per-CPU state. Only cpus[0] is used in the single-core baseline, but the
// array keeps mycpu()/cpuid() faithful to the xv6 scheduling model.
struct cpu cpus[NCPU];

static struct proc procs[NPROC];
static struct spinlock wait_lock;
static struct spinlock ticks_lock;
static uint64 tick_count;       // protected by ticks_lock; ticks() reads it unlocked
static uint64 sched_seq;        // dispatch order, for round-robin tie-breaks
static int nextpid = 1;

#define PRIO_LOW         0
#define PRIO_HIGH        1
#define PRIO_AGING_TICKS 8

extern struct uprog _uprog_table[];
extern char trampoline[];
extern char uservec[];
extern void userret(uint64);
extern uint64 *kernel_pagetable;

uint64
ticks(void)
{
  return tick_count;
}

// Called from the timer interrupt (user or kernel context).
void
clock_tick(void)
{
  acquire(&ticks_lock);
  tick_count++;
  wakeup(&tick_count);
  release(&ticks_lock);
}

void proc_mapstacks(pagetable_t kpgtbl) {
  struct proc *p;
  for (p = procs; p < &procs[NPROC]; p++) {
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

// 从进程表中分配一个空闲的进程结构体，并做初始化工作。
// 成功时返回时仍持有 p->lock，调用方完成剩余装配后再释放并把状态
// 改成 RUNNABLE；这样调度器不会看到半初始化的进程。
static struct proc *
allocproc(void)
{
  struct proc *p;

  for(p = procs; p < &procs[NPROC]; p++) {
    acquire(&p->lock);
    if(p->state == UNUSED) {
      p->pid = allocpid();
      p->state = USED;
      p->parent = 0;
      p->chan = 0;
      p->killed = 0;
      p->xstatus = 0;
      p->sz = 0;
      p->brk = 0;
      p->tickets = 7 + COURSE_SID % 13;
      p->priority = PRIO_LOW;
      p->base_priority = PRIO_LOW;
      p->runnable_since = ticks();
      p->last_dispatch_seq = 0;
      p->cpu_ticks = 0;
      p->last_slice_ticks = 0;

      // Allocate a trapframe page
      if ((p->trapframe = (struct trapframe *)kalloc()) == 0) {
        freeproc(p);
        release(&p->lock);
        return 0;
      }

      // An empty user pagetable
      p->pagetable = proc_pagetable(p);
      if (p->pagetable == 0) {
        freeproc(p);
        release(&p->lock);
        return 0;
      }

      // First scheduling episode enters at forkret with this kernel stack.
      memset(&p->context, 0, sizeof(p->context));
      p->context.ra = (uint64)forkret;
      p->context.sp = p->kstack + PGSIZE;

      return p;     // still holding p->lock
    }
    release(&p->lock);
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
  p->chan = 0;
  p->killed = 0;
  p->xstatus = 0;
  p->sz = 0;
  p->brk = 0;
  p->state = UNUSED;
}

int
cpuid(void)
{
  return r_tp();
}

struct cpu *
mycpu(void)
{
  return &cpus[cpuid()];
}

struct proc *
myproc(void)
{
  struct proc *p;

  push_off();
  p = mycpu()->proc;
  pop_off();
  return p;
}

// First code to run in a newly scheduled process. The scheduler switches
// here holding p->lock; drop it before entering user space.
void
forkret(void)
{
  struct proc *p = myproc();

  release(&p->lock);

  if(p->killed)
    proc_exit(-1);

  usertrapret();
}

void
procinit(void)
{
  struct proc *p;

  initlock(&wait_lock, "wait");
  initlock(&ticks_lock, "ticks");

  for (p = procs; p < &procs[NPROC]; p++) {
    initlock(&p->lock, "proc");
    p->state = UNUSED;
    p->kstack = KSTACK((int)(p - procs));
  }
}

// 加载sh镜像，并把它放入运行队列；真正的第一次调度由 scheduler() 完成。
void
userinit(void)
{
  struct proc *p = allocproc();
  uint64 sz = 0, brk = 0;

  if (p == 0) {
    printf("proc: cannot allocate sh\n");
    for(;;) ;
  }

  if (load_image(p, p->pagetable, "sh", &sz, &brk) < 0) {
    p->sz = sz;                 // 已映射前缀，供 freeproc 精确回收
    freeproc(p);
    release(&p->lock);
    printf("proc: cannot create sh\n");
    for(;;) ;
  }

  p->sz = sz;
  p->brk = brk;
  p->state = RUNNABLE;
  p->runnable_since = ticks();
  release(&p->lock);

  // 观测规范：第一个用户进程装配完成后自动 dump 一次。
  dump_pagetable(p->pagetable);
}

int
proc_exec(const char *name, uint64 uargv)
{
  struct proc *p = myproc();
  uint64 sz = 0, brk = 0;
  pagetable_t npt;

  // 参数加载
  uint64 uarg, sp = 0, ustack[MAXARG + 1];
  char kstr[128];
  int argc = 0;
  struct trapframe saved; // 失败时恢复

  if (p == 0 || (npt = proc_pagetable(p)) == 0)
    return -1;

  saved = *p->trapframe;  // load_image成功会改写trapframe

  // 新地址空间完全建好之前不改动当前进程；失败时只回收新页表，
  // 旧地址空间继续使用，exec 返回 -1 给用户态。
  if (load_image(p, npt, name, &sz, &brk) < 0) {
    proc_freepagetable(npt, sz);
    return -1;
  }

  sp = sz;  // 新栈页顶
  if (uargv) {
    for (argc = 0; argc < MAXARG; argc++) {
      // 将用户态char **argv数组读取到内核缓冲区中
      if (copyin(p->pagetable, p->sz, (char *)&uarg, uargv + argc * 8, 8) < 0)
        goto bad;

      if (uarg == 0) // NULL结尾
        break;

      if (copyinstr(p->pagetable, p->sz, kstr, uarg, sizeof(kstr)) < 0)
        goto bad;

      int len = 0;
      while (kstr[len]) len++;
      len++;    // 含 '\0'
      sp -= len;
      sp -= sp % 16;  // 每个字符串起点16对齐
      if (sp < sz - PGSIZE) // 单页栈，别越界
        goto bad;
      if (copyout(npt, sz, sp, kstr, len) < 0)
        goto bad;

      ustack[argc] = sp;
    }

    if (argc == 0)  // argv[0]都没有
      goto bad;

    ustack[argc] = 0; // 哨兵
    sp -= (argc + 1) * sizeof(uint64);
    sp -= sp % 16;  // argv指针数组16字节对齐
    if (sp < sz - PGSIZE)
      goto bad;
    if (copyout(npt, sz, sp, (char *)ustack, (argc + 1) * sizeof(uint64)) < 0)
      goto bad;
  }

  // 只有到这里才动trapframe / 页表
  p->trapframe->a1 = uargv ? sp : 0;
  p->trapframe->sp = uargv ? sp: sz;

  pagetable_t oldpt = p->pagetable;
  uint64 oldsz = p->sz;
  p->pagetable = npt;
  p->sz = sz;
  p->brk = brk;
  proc_freepagetable(oldpt, oldsz);
  return argc;

bad:
  *p->trapframe = saved;  // 失败不能破坏当前程序
  proc_freepagetable(npt, sz);
  return -1;
}

int
proc_fork(void)
{
  struct proc *p = myproc();
  struct proc *np = allocproc();   // np->lock is held
  if(np == 0)
    return -1;

  if (uvmcopy(p->pagetable, np->pagetable, p->sz) < 0) {
    freeproc(np);
    release(&np->lock);
    return -1;
  }
  memmove(np->trapframe, p->trapframe, sizeof(*np->trapframe));

  np->sz = p->sz;
  np->brk = p->brk;
  np->parent = p;
  np->tickets = p->tickets;
  np->base_priority = p->base_priority;
  np->priority = p->base_priority;  // do not inherit an aging boost
  np->runnable_since = ticks();
  np->trapframe->a0 = 0;
  np->state = RUNNABLE;             // visible to the scheduler only now
  release(&np->lock);
  return np->pid;
}

// Atomically release lk and put the current process to sleep on chan.
// The caller must hold lk while checking the sleep condition. On return
// lk is held again and the process is RUNNING.
void
sleep(void *chan, struct spinlock *lk)
{
  struct proc *p = myproc();

  if(lk != &p->lock) {
    acquire(&p->lock);
    release(lk);
  }

  p->priority = p->base_priority;   // a sleeping process keeps no aging boost
  p->chan = chan;
  p->state = SLEEPING;

  sched();

  p->chan = 0;

  if(lk != &p->lock) {
    release(&p->lock);
    acquire(lk);
  }
}

// Wake all processes sleeping on chan.
void
wakeup(void *chan)
{
  struct proc *p;

  for(p = procs; p < &procs[NPROC]; p++) {
    acquire(&p->lock);
    if(p->state == SLEEPING && p->chan == chan) {
      p->state = RUNNABLE;
      p->priority = p->base_priority;
      p->runnable_since = ticks();
    }
    release(&p->lock);
  }
}

// Switch from the current process to the scheduler. The caller must hold
// exactly p->lock and interrupts must be disabled.
void
sched(void)
{
  struct proc *p = myproc();

  if(!holding(&p->lock))
    panic("sched p->lock");
  if(mycpu()->noff != 1)
    panic("sched locks");
  if(p->state == RUNNING)
    panic("sched running");
  if(intr_get())
    panic("sched interruptible");

  int intena = mycpu()->intena;
  swtch(&p->context, &mycpu()->context);
  mycpu()->intena = intena;
}

// Policy 9: two priority levels + aging. Larger numeric value wins.
// A low-priority RUNNABLE process that has waited PRIO_AGING_TICKS is
// promoted one level, so it cannot be starved by high-priority processes.
static struct proc *
pick_next(void)
{
  struct proc *best = 0;
  struct proc *p;
  int bestprio = -1;
  uint64 bestseq = 0;
  uint64 now = ticks();

  for(p = procs; p < &procs[NPROC]; p++) {
    acquire(&p->lock);
    if(p->state == RUNNABLE) {
      if(p->priority < PRIO_HIGH &&
         now - p->runnable_since >= PRIO_AGING_TICKS) {
        p->priority++;
        p->runnable_since = now;
      }
      if(best == 0 || p->priority > bestprio ||
         (p->priority == bestprio && p->last_dispatch_seq < bestseq)) {
        best = p;
        bestprio = p->priority;
        bestseq = p->last_dispatch_seq;
      }
    }
    release(&p->lock);
  }
  return best;
}

// Per-CPU scheduler. Runs forever on the boot stack, switching to the
// most eligible RUNNABLE process. Interrupts are enabled when idle so the
// timer can advance ticks and wake sleepers.
void
scheduler(void)
{
  struct cpu *c = mycpu();
  struct proc *p;

  c->proc = 0;
  for(;;) {
    intr_on();

    p = pick_next();
    if(p == 0)
      continue;

    acquire(&p->lock);
    if(p->state == RUNNABLE) {
      p->state = RUNNING;
      p->last_slice_ticks = 0;       // ABI: reset on dispatch
      p->last_dispatch_seq = ++sched_seq;
      p->runnable_since = ticks();
      c->proc = p;
      swtch(&c->context, &p->context);
      c->proc = 0;
    }
    release(&p->lock);
  }
}

// Give up the CPU for one scheduling round.
void
yield(void)
{
  struct proc *p = myproc();

  acquire(&p->lock);
  p->state = RUNNABLE;

  p->priority = p->base_priority;    // an aging boost lasts one dispatch
  p->runnable_since = ticks();
  sched();
  release(&p->lock);
}

int
proc_wait(uint64 va)
{
  struct proc *p = myproc();

  acquire(&wait_lock);
  for(;;) {
    int havekids = 0;
    struct proc *z = 0;

    for(int i = 0; i < NPROC; i++) {
      struct proc *c = &procs[i];
      acquire(&c->lock);
      if(c->parent == p) {
        havekids = 1;
        if(c->state == ZOMBIE) {
          z = c;               // keep c->lock held for reaping
          break;
        }
      }
      release(&c->lock);
    }

    if(z) {
      int pid = z->pid;
      int st = z->xstatus;

      if(va != 0 &&
         copyout(p->pagetable, p->sz, va, (char *)&st, sizeof(st)) < 0) {
        release(&z->lock);
        release(&wait_lock);
        return -1;             // child remains a zombie; wait is retryable
      }

      freeproc(z);
      release(&z->lock);
      release(&wait_lock);
      return pid;
    }

    if(!havekids || p->killed) {
      release(&wait_lock);
      return -1;
    }

    sleep(p, &wait_lock);      // chan == parent proc pointer
  }
}

// Exit the current process, leaving it as a ZOMBIE for its parent to reap.
void
proc_exit(int status)
{
  struct proc *p = myproc();
  struct proc *parent = p->parent;

  acquire(&wait_lock);

  if(parent)
    wakeup(parent);

  acquire(&p->lock);
  p->xstatus = status;
  p->state = ZOMBIE;
  release(&wait_lock);

  sched();
  panic("zombie exit");
}

// 扩展堆。返回旧的 brk（成功）或 -1（失败）。
// 映射区间为 [PGROUNDUP(oldbrk), PGROUNDUP(newbrk))；若 oldbrk 未按页
// 对齐，它所在的页在之前的 sbrk 中已经映射，因此从下一页开始。
int
proc_sbrk(int n)
{
  struct proc *p = myproc();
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

// Sleep for n timer ticks. The tick counter and channel are private to
// this file; the timer wakes every pause() sleeper each tick.
int
proc_pause(int n)
{
  struct proc *p = myproc();
  uint64 target;

  if(n < 0)
    return -1;
  if(n == 0)
    return 0;

  acquire(&ticks_lock);
  target = tick_count + (uint64)n;
  while(tick_count < target) {
    if(p->killed) {
      release(&ticks_lock);
      return -1;
    }
    sleep(&tick_count, &ticks_lock);
  }
  release(&ticks_lock);
  return 0;
}

int
proc_kill(int pid)
{
  struct proc *p;

  for(p = procs; p < &procs[NPROC]; p++) {
    acquire(&p->lock);
    if(p->pid == pid && p->state != UNUSED && p->state != ZOMBIE) {
      p->killed = 1;
      if(p->state == SLEEPING) {
        p->state = RUNNABLE;
        p->runnable_since = ticks();
      }
      release(&p->lock);
      return 0;
    }
    release(&p->lock);
  }
  return -1;
}

// pid == -1 means the calling process; already-exited processes return -1.
int
proc_schedstat(int pid, int *cpu, int *slice)
{
  struct proc *me = myproc();
  struct proc *p;

  if(pid == -1 || pid == me->pid) {
    *cpu = me->cpu_ticks;
    *slice = me->last_slice_ticks;
    return 0;
  }
  if(pid <= 0)
    return -1;

  for(p = procs; p < &procs[NPROC]; p++) {
    acquire(&p->lock);
    if(p->pid == pid && p->state != UNUSED && p->state != ZOMBIE) {
      *cpu = p->cpu_ticks;
      *slice = p->last_slice_ticks;
      release(&p->lock);
      return 0;
    }
    release(&p->lock);
  }
  return -1;
}

int
proc_setickets(int n)
{
  struct proc *p;

  if(n < 1)
    return -1;
  p = myproc();
  acquire(&p->lock);
  p->tickets = n;
  release(&p->lock);
  return 0;
}

int
proc_setpriority(int n)
{
  struct proc *p;

  if(n < PRIO_LOW || n > PRIO_HIGH)
    return -1;
  p = myproc();
  acquire(&p->lock);
  p->base_priority = n;
  p->priority = n;
  p->runnable_since = ticks();
  release(&p->lock);
  return 0;
}

// userret前的准备工作：包括设置sstatus的标志位，设置epc等
// 将user的pagetable作为参数传入userret
void
usertrapret(void)
{
  struct proc *p = myproc();
  uint64 x;

  // forkret() may arrive here with interrupts enabled (it just released
  // p->lock).  Keep them off until sret: once stvec points at uservec,
  // a kernel-mode timer trap would be mistaken for a user trap.
  intr_off();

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

// Copy from either a user address, or kernel address,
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
