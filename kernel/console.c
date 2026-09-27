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
#include "memlayout.h"
#include "course_sid.h"
#include "riscv.h"
#include "defs.h"

// the UART control registers are memory-mapped at address UART0.
// this macro returns the address of one of the registers.
#define Reg(reg) ((volatile unsigned char *)(UART0 + (reg)))

#define ReadReg(reg) (*(Reg(reg)))
#define WriteReg(reg, v) (*(Reg(reg)) = v)

// the UART control registers
#define THR 0   // transmit holding registers (for output register)
#define LSR 5   // line status register
#define IER 1
#define LSR_TX_IDLE (1 << 5)    // THR can accept another character to send
#define LSR_RX_READY (1 << 0)

// 节流参数
static int emitted = 0;
#define THROTTLE_PERIOD (16 + COURSE_SID % 16)
#define NOP_TIMES 10 // 节流时nop循环次数

static char input[LAB2_BUF_SIZE];
static uint rpos, wpos;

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

void
uartinit(void)
{
    /* Enable receive-data-available interrupts; output remains synchronous. */
    WriteReg(IER, 1);
}

void
uartintr(void)
{
    while(ReadReg(LSR) & LSR_RX_READY) {
        int c = ReadReg(THR);
        /* QEMU's interactive console commpronly sends CR for Enter.  Echo it
         * as a complete terminal newline; a bare CR would return to column
         * zero and let the next program output overwrite "sh> command". */
        if(c == '\r') {
            consputc('\r');
            consputc('\n');
            c = '\n';
        } else {
            consputc(c);
        }
        if(wpos - rpos < LAB2_BUF_SIZE) {
            input[wpos % LAB2_BUF_SIZE] = c;
            wpos++;
        }
    }
}

int
consoleread(char *dst, int n)
{
    int got = 0;
    while(got < n) {
        while(rpos == wpos) {
            /* We run only one hart. Recheck after enabling interrupts so an
             * arrival between the first check and wfi cannot be lost. */
            intr_on();
            if(rpos == wpos)
                asm volatile("wfi");
            intr_off();
        }
        dst[got++] = input[rpos % LAB2_BUF_SIZE];
        rpos++;
        /* LAB2_BUF_SEMANTICS 决定读者拿到数据后何时返回, 即"唤醒"的可观测形态。
         * 单 hart 下阻塞靠 wfi 轮询, 缓冲区非空则读者必醒, 因此两种语义的差别
         * 只能体现在返回时机上, 而无法体现在唤醒动作本身。 */
#if LAB2_BUF_SEMANTICS == 0
        /* 行缓冲: 攒满一条终端记录才返回。这样 gets() 与 bufstorm 都不必等
         * 目标缓冲区填满; 字符一律即时插入环形缓冲, 与语义无关。 */
        if(dst[got - 1] == '\n' || dst[got - 1] == '\r')
            break;
#else
        /* 字符流: 不要求 '\n', 但一次交付环形缓冲里当前可得的全部字节,
         * 环空了才返回(等价于 raw tty 的 min=1/time=0)。若改成"取一个字节
         * 就返回", 一次 read(256) 会只给 1 字节, bufstorm 那种循环固定次数
         * 读整行的调用方会把剩下的输入留给下一个读者(sh), 见 9/27 的 log。 */
        if(rpos == wpos)
            break;
#endif
    }
    return got;
}
