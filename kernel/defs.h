#include "types.h"

// concole.c
void consputc(int c);
void uartinit(void);
void uartintr(void);
int consoleread(char *dst, int n);

void vm_init(void);
uint64 *uvmcreate(void);
int uvmsetup(uint64 *pagetable, uint64 mem, uint64 trapframe);
uint64 walkaddr(uint64 *pagetable, uint64 va);

void procinit(void);
void userinit(void);
struct proc *myproc(void);
int proc_fork(void);
int proc_exec(const char *name);
void proc_exit(int status) __attribute__((noreturn));
int proc_wait(void);

void syscall(void);
void usertrap(void);
void usertrapret(void) __attribute__((noreturn));
void kerneltrap(void);
void plicinit(void);
void timerinit(void);
uint64 ticks(void);

void *memset(void *dst, int c, uint64 n);
void *memmove(void *dst, const void *src, uint64 n);
int strcmp(const char *a, const char *b);

// printf.c
int printf(char *fmt, ...);
