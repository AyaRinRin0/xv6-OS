#ifndef SPINLOCK_H
#define SPINLOCK_H

struct spinlock {
  unsigned int locked;  // Is the lock held?
  char *name;           // Name of lock.
  struct cpu *cpu;      // The cpu holding the lock.
};

#endif
