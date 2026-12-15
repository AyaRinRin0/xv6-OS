#include "spinlock.h"
#include "param.h"

struct inode;
struct file;

// Saved registers for kernel context switches
struct context {
    uint64 ra;
    uint64 sp;

    // callee saved
    uint64 s0;
    uint64 s1;
    uint64 s2;
    uint64 s3;
    uint64 s4;
    uint64 s5;
    uint64 s6;
    uint64 s7;
    uint64 s8;
    uint64 s9;
    uint64 s10;
    uint64 s11;
};

struct trapframe {
    uint64 kernel_satp;     // kernel page-table address
    uint64 kernel_sp;       // kernel stack pointer
    uint64 kernel_trap;     // usertrap()
    uint64 epc;             // saved user program counter
    uint64 kernel_hartid;   // saved kernel tp

    uint64 ra;
    uint64 sp;
    uint64 gp;
    uint64 tp;
    uint64 t0;
    uint64 t1;
    uint64 t2;
    uint64 s0;
    uint64 s1;
    uint64 a0;
    uint64 a1;
    uint64 a2;
    uint64 a3;
    uint64 a4;
    uint64 a5;
    uint64 a6;
    uint64 a7;
    uint64 s2;
    uint64 s3;
    uint64 s4;
    uint64 s5;
    uint64 s6;
    uint64 s7;
    uint64 s8;
    uint64 s9;
    uint64 s10;
    uint64 s11;
    uint64 t3;
    uint64 t4;
    uint64 t5;
    uint64 t6;
};

enum procstate { UNUSED, USED, RUNNABLE, RUNNING, SLEEPING, ZOMBIE };

// Per-process state
struct proc {
    struct spinlock lock;

    int pid;
    enum procstate state;
    struct proc *parent;
    struct trapframe *trapframe;
    struct context context;
    uint64 *pagetable;
    uint64 kstack;
    int xstatus;
    uint64 sz;        // end of the mapped user address range (page aligned)
    uint64 brk;       // current program break / heap top

    // lab4 scheduling state
    void *chan;               // sleep channel, 0 if not sleeping
    int killed;               // pending kill request
    int tickets;              // setickets() value (unused by policy 9)
    int priority;             // effective priority, larger value wins
    int base_priority;        // priority set by fork/setpriority
    uint64 runnable_since;    // tick when state last became RUNNABLE
    uint64 last_dispatch_seq; // round-robin tie-break among equal priorities
    int cpu_ticks;            // timer ticks taken while in user mode
    int last_slice_ticks;     // ticks in the current scheduling slice

    // lab6 file system state
    struct file *ofile[NOFILE];  // open files
    struct inode *cwd;           // current directory
};

// Per-CPU state
struct cpu {
    struct proc *proc;        // process running on this cpu, or 0
    struct context context;   // swtch() here to enter scheduler()
    int noff;                 // depth of push_off() nesting
    int intena;               // were interrupts enabled before push_off()?
};
