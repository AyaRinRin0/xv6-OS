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

#include "memlayout.h"
#include "course_sid.h"

// the UART control registers are memory-mapped at address UART0.
// this macro returns the address of one of the registers.
#define Reg(reg) ((volatile unsigned char *)(UART0 + (reg)))

#define ReadReg(reg) (*(Reg(reg)))
#define WriteReg(reg, v) (*(Reg(reg)) = v)

// the UART control registers
#define THR 0   // transmit holding registers (for output register)
#define LSR 5   // line status register
#define LSR_TX_IDLE (1 << 5)    // THR can accept another character to send

// 节流参数
static int emitted = 0;
#define THROTTLE_PERIOD (16 + COURSE_SID % 16)
#define NOP_TIMES 10 // 节流时nop循环次数

// write a byte to the uart without using interrupts.
// it spins waiting for the uart's output register to be empty.
void uartputc_sync(int c) {
    // wait for UART to set Transmit Holding Empty in LSR
    while ((ReadReg(LSR) & LSR_TX_IDLE) == 0)
    ;
    WriteReg(THR, c);
}


// send one character to the uart
void consputc(int c) {
    uartputc_sync(c);
    if (++emitted == THROTTLE_PERIOD) {
        for (volatile int i = 0; i < NOP_TIMES; i++)
            asm volatile("nop");
        emitted = 0;
    }
}