#include "types.h"
#include "riscv.h"
#include "memlayout.h"
#include "proc.h"
#include "defs.h"

extern char kernelvec[];
static volatile uint64 nticks;

uint64
ticks(void)
{
  return nticks;
}

void
plicinit(void)
{
  *(volatile uint32 *)PLIC_PRIORITY = 1;
  *(volatile uint32 *)(PLIC_PRIORITY + UART0_IRQ * 4) = 1;
  *(volatile uint32 *)PLIC_SENABLE(0) = 1 << UART0_IRQ;
  *(volatile uint32 *)PLIC_SPRIORITY(0) = 0;
}

void
timerinit(void)
{
  w_stimecmp(r_time() + 1000000);
}

static int
devintr(void)
{
  uint64 scause = r_scause();
  if(scause == (1L << 63 | 9)) {
    int irq = *(volatile uint32 *)PLIC_SCLAIM(0);
    if(irq == UART0_IRQ)
      uartintr();
    if(irq)
      *(volatile uint32 *)PLIC_SCLAIM(0) = irq;
    return 1;
  }
  if(scause == (1L << 63 | 5)) {
    nticks++;
    w_stimecmp(r_time() + 1000000);
    return 2;
  }
  return 0;
}

void
usertrap(void)
{
  struct proc *p = myproc();
  uint64 scause;

  if(r_sstatus() & SSTATUS_SPP) {
    printf("usertrap: not from user\n");
    for(;;) ;
  }
  w_stvec((uint64)kernelvec);
  p->trapframe->epc = r_sepc();
  scause = r_scause();
  if(scause == 8) {
    p->trapframe->epc += 4;
    syscall();
  } else if(devintr() == 0) {
    printf("usertrap: pid %d scause=%lx sepc=%lx stval=%lx\n",
           p->pid, scause, p->trapframe->epc, r_stval());
    proc_exit(-1);
  }

  usertrapret();
}

void
kerneltrap(void)
{
  if(devintr() == 0) {
    printf("kerneltrap: scause=%lx sepc=%lx stval=%lx\n",
           r_scause(), r_sepc(), r_stval());
    for(;;) ;
  }
}
