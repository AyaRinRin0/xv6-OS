/*
 * lab1 初始骨架代码(自动生成): 系统启动与串口控制台输出。
 * 启动至此的前期初始化流程，需要由你在本实验中设计并实现。
 * 你需要实现: entry.S(start 前的 M 态准备可另置 start.c)、串口轮询输出、
 * 最小 printf。链接脚本 kernel.ld 带注释保留; 底层宏 riscv.h 完整保留。
 * 代码导读路线与设计引导问题详见《实验说明书(lab1)》。
 *
 * 两个环境注意事项(说明书 §2"环境前置条件"与附录 C, 动手前必读):
 *  1. start() 的 M→S 切换清单必须包含 PMP 配置(最简两行):
 *       w_pmpaddr0(0x3fffffffffffffull); w_pmpcfg0(0xf);
 *     否则在新版 QEMU 上 mret 进 S 态的第一条取指即触发 fault(全程无输出)。
 *  2. entry.S 里的陷阱向量标号前加 .balign 4(mtvec 要求 4 字节对齐,
 *     不满足时写入会被硬件静默丢弃)。
 */

#include "types.h"
#include "course_sid.h"
#include "riscv.h"

void main();
__attribute__((aligned(16))) char stack0[LAB1_STACK_KB * 1024];

// entry.s jumps here in machine code
void start() {
    // 1.mstatus：设置其先前特权级标志为S级，以便后面mret跳转到main函数，同时特权级变为S级
    unsigned long x = r_mstatus();
    x &= ~MSTATUS_MPP_MASK;
    x |= MSTATUS_MPP_S;
    w_mstatus(x);

    // 2.设置mepc寄存器，也是为了最后的mret
    w_mepc((uint64)main);

    // 3.stap：disable页表机制
    w_satp(0);

    // 4.将中断和异常委托给S态
    w_medeleg(0xffff);
    w_mideleg(0xffff);
    w_sie(r_sie() | SIE_SEIE | SIE_STIE);
    w_mcounteren(r_mcounteren() | 2);  // permit S-mode rdtime
    w_menvcfg(r_menvcfg() | MENVCFG_STCE);

    // 5.PMP物理内存保护配置
    w_pmpaddr0(0x3fffffffffffffull);
    w_pmpcfg0(0xf);

    // 6.内核态 tp 保存 hartid，供 cpuid()/mycpu() 使用。
    //   uservec 会在每次陷入内核时从 trapframe 重新装入该值。
    w_tp(r_mhartid());

    // 7.mret：jump to main and go back to S mode
    asm volatile("mret");
}
