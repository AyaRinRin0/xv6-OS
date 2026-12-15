#include "types.h"
#include "riscv.h"
#include "memlayout.h"
#include "proc.h"
#include "defs.h"

extern char kernelvec[];

void plicinit(void)
{
  *(volatile uint32 *)PLIC_PRIORITY = 1;
  *(volatile uint32 *)(PLIC_PRIORITY + UART0_IRQ * 4) = 1;
  *(volatile uint32 *)(PLIC_PRIORITY + VIRTIO0_IRQ * 4) = 1;
  *(volatile uint32 *)PLIC_SENABLE(0) = (1 << UART0_IRQ) | (1 << VIRTIO0_IRQ);
  *(volatile uint32 *)PLIC_SPRIORITY(0) = 0;
}

void timerinit(void)
{
  w_stimecmp(r_time() + 1000000);
}

// chehck if it's an external interrupt or software interrupt,
// and handle it.
// returns 2 if timer interrupt,
// 1 if other device,
// 0 if not recognized.
int devintr(void)
{
  uint64 scause = r_scause();

  if(scause == (1L << 63 | 9)) {
    // this is a supervisor external interrupt, vai PLIC

    // irq indicates which device interrupted
    int irq = *(volatile uint32 *)PLIC_SCLAIM(0);
    if(irq == UART0_IRQ)
      uartintr();
    else if(irq == VIRTIO0_IRQ)
      virtio_disk_intr();
    if(irq)
      *(volatile uint32 *)PLIC_SCLAIM(0) = irq;
    return 1;
  }
  if(scause == (1L << 63 | 5)) {
    clock_tick();
    w_stimecmp(r_time() + 1000000);
    return 2;
  }
  return 0;
}

void usertrap(void)
{
  int which_dev = 0;

  if(r_sstatus() & SSTATUS_SPP)
    panic("usertrap: not from user\n");

  // send interrupts and exceptions to kerneltrap()
  // since we're now in the kernel
  w_stvec((uint64)kernelvec);

  struct proc *p = myproc();
  p->trapframe->epc = r_sepc();

  uint64 scause;
  scause = r_scause();

  if(scause == 8) {
    // system call

    p->trapframe->epc += 4;

    syscall();
  } else if((which_dev = devintr()) != 0) {
    // ok
  } else if (scause == 15) { // store page fault
    uint64 va = r_stval();
    if (!(cow_page(p->pagetable, va) && cow_alloc(p->pagetable, va) == 0)) {
      proc_exit(-1);
    }
  } else {
    printf("usertrap: pid %d scause=%lx sepc=%lx stval=%lx\n",
           p->pid, scause, p->trapframe->epc, r_stval());
    proc_exit(-1);
  }

  // give up the CPU if this is a timer interrupt
  if (which_dev == 2) {
    p->cpu_ticks++;
    p->last_slice_ticks++;
    yield();
  }

  if(p->killed)
    proc_exit(-1);

  usertrapret();
}

void kerneltrap(void)
{
  if(devintr() == 0) {
    printf("kerneltrap: scause=%lx sepc=%lx stval=%lx\n",
           r_scause(), r_sepc(), r_stval());
    for(;;) ;
  }
}
