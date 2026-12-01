// clang-format off
struct context;
struct spinlock;
struct cpu;
struct proc;

// spinlock.c
void initlock(struct spinlock *, char *);
void acquire(struct spinlock *);
void release(struct spinlock *);
int holding(struct spinlock *);
void push_off(void);
void pop_off(void);

// concole.c
void consputc(int c);
void uartinit(void);
void uartintr(void);
int consoleread(char *dst, int n);

// trap.c
void usertrap(void);
void kerneltrap(void);
void plicinit(void);
void timerinit(void);
uint64 ticks(void);

// proc.c
void usertrapret(void) __attribute__((noreturn));
void procinit(void);
void userinit(void);
struct proc *myproc(void);
struct cpu *mycpu(void);
int cpuid(void);
void scheduler(void) __attribute__((noreturn));
void sched(void);
void forkret(void);
void sleep(void *, struct spinlock *);
void wakeup(void *);
int proc_pause(int);
int proc_kill(int);
int proc_schedstat(int, int *, int *);
int proc_setickets(int);
int proc_setpriority(int);
void clock_tick(void);
int proc_fork(void);
int proc_exec(const char *name, uint64 uargv);
void proc_exit(int status) __attribute__((noreturn));
int proc_wait(uint64);
int proc_sbrk(int);
void proc_mapstacks(pagetable_t);
int either_copyout(int, uint64,void *, uint64);
int either_copyin(void * dst, int, uint64, uint64);
void yield(void);


// syscall.c
void syscall(void);

// printf.c
int printf(char *fmt, ...);
void panic(char *) __attribute__((noreturn));

// vm.c
void kvminit(void);
void kinit(void);
void kvminithart(void);
void *kalloc(void);
void kfree(void *);
pagetable_t uvmcreate(void);
int mappages(pagetable_t, uint64, uint64, uint64, int);
void kvmmap(pagetable_t, uint64, uint64, uint64, int);
void uvmunmap(pagetable_t, uint64, uint64, int);
void uvmfree(pagetable_t, uint64);
int uvmcopy(pagetable_t, pagetable_t, uint64);
uint64 walkaddr(uint64 *pagetable, uint64 va);
int copyout(pagetable_t, uint64, uint64, char *, uint64);
int copyin(pagetable_t, uint64, char *, uint64, uint64);
int copyinstr(pagetable_t, uint64, char *, uint64, uint64);
void dump_pagetable(pagetable_t);
void *memset(void *dst, int c, uint64 n);
void *memmove(void *dst, const void *src, uint64 n);
int strcmp(const char *a, const char *b);
int cow_page(pagetable_t, uint64);
int cow_alloc(pagetable_t, uint64);
void kref_inc(uint64);
int kref_get(uint64);
int kcow_copy_count(void);
int kshared_count(void);


// swtch.S
void swtch(struct context *, struct context *);