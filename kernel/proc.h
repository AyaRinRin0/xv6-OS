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

enum procstate { UNUSED, RUNNABLE, RUNNING, WAITING, ZOMBIE };

struct proc {
    int pid;
    enum procstate state;
    struct proc *parent;
    struct trapframe *trapframe;
    uint64 *pagetable;
    uint64 kstack;
    int xstatus;
    uint64 sz;        // end of the mapped user address range (page aligned)
    uint64 brk;       // current program break / heap top
    uint64 wait_va;   // user address passed to wait(), 0 if none
};
