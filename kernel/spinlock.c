#include "types.h"
#include "riscv.h"
#include "proc.h"
#include "defs.h"

// Initialize a spinlock.
void
initlock(struct spinlock *lk, char *name)
{
  lk->name = name;
  lk->locked = 0;
  lk->cpu = 0;
}

// Acquire the lock.
// Loops (spins) until the lock is acquired.
// Holding a lock for a long time may cause
// other CPUs to waste time spinning to acquire it.
void
acquire(struct spinlock *lk)
{
  push_off();  // disable interrupts to avoid deadlock

  if(holding(lk))
    panic("acquire");

  // The RISC-V architecture does not expose a swap instruction by default,
  // so we have to use atomic operations (in this case, amoswap).
  // See the implementation in the compiler's builtin functions.
  while(__sync_lock_test_and_set(&lk->locked, 1) != 0)
    ;

  // Tell the C compiler and the processor to not move loads or stores
  // past this point, to ensure that the critical section's memory
  // references happen after the lock is acquired.
  __sync_synchronize();

  // Record info about lock acquisition for holding() and debugging.
  lk->cpu = mycpu();
}

// Release the lock.
void
release(struct spinlock *lk)
{
  if(!holding(lk))
    panic("release");

  lk->cpu = 0;

  // Tell the compiler and the processor to not move loads or stores
  // past this point, to ensure all the stores in the critical section
  // become visible before the store that releases the lock.
  __sync_synchronize();

  // Release the lock, equivalent to lk->locked = 0.
  // This code can't use a C assignment, since C doesn't implement
  // atomicity. The RISC-V assembly instruction is used here.
  __sync_lock_release(&lk->locked);

  pop_off();
}

// Check whether this cpu is holding the lock.
// Interrupts must be off.
int
holding(struct spinlock *lk)
{
  int r;
  push_off();
  r = (lk->locked && lk->cpu == mycpu());
  pop_off();
  return r;
}

// Push onto the stack of intena/noff, and disable interrupts.
// The caller must have interrupts enabled before calling; push_off
// records that state so pop_off can restore it once the nesting
// depth returns to zero.
void
push_off(void)
{
  int old = intr_get();

  intr_off();
  if(mycpu()->noff == 0)
    mycpu()->intena = old;
  mycpu()->noff += 1;
}

// Pop the intena/noff stack, and re-enable interrupts only if
// this was the outermost push_off and interrupts were enabled
// before that push.
void
pop_off(void)
{
  struct cpu *c = mycpu();
  if(intr_get())
    panic("pop_off - interruptible");
  if(c->noff < 1)
    panic("pop_off");
  c->noff -= 1;
  if(c->noff == 0 && c->intena)
    intr_on();
}
