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
int proc_fork(void);
int proc_exec(const char *name);
void proc_exit(int status) __attribute__((noreturn));
int proc_wait(uint64);
int proc_sbrk(int);
void proc_mapstacks(pagetable_t);
int either_copyout(int, uint64,void *, uint64);
int either_copyin(void * dst, int, uint64, uint64);

// syscall.c
void syscall(void);

// printf.c
int printf(char *fmt, ...);
void panic(char *);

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
