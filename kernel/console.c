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
#include "proc.h"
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

/* 已提交的完整行：环形队列，reader 只能消费 [rpos, wpos)。 */
static char input[LAB2_BUF_SIZE];
static uint rpos;   // 读取位置
static uint wpos;   // 提交位置

/* 当前正在编辑的一行：线性缓冲，支持行内光标。 */
static char line[LAB2_BUF_SIZE];
static int  len;    // 已输入字符数
static int  cur;    // 光标位置 0..len（0 是行首，即提示符之后）

/* ESC 序列解析状态 */
enum { ESC_NONE, ESC_GOT_ESC, ESC_GOT_CSI };
static int escstate;
static int escnum;  // CSI 数字参数（用于识别 Delete = 3~）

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

static void
cursor_left(int n)
{
    while(n-- > 0)
        consputc('\b');
}

/* 从 from 重发到行尾，再把光标退回 want（相对当前视觉位置）。 */
static void
redraw_tail(int from, int want)
{
    for(int i = from; i < len; i++)
        consputc(line[i]);
    cursor_left(len - want);
}

static void
line_insert(int c)
{
    if(len >= LAB2_BUF_SIZE - 1)
        return;                         // 行满
    memmove(&line[cur + 1], &line[cur], len - cur);
    line[cur] = c;
    len++;
    cur++;
    consputc(c);
    redraw_tail(cur, cur);
}

static void
line_backspace(void)
{
    if(cur == 0)
        return;
    memmove(&line[cur - 1], &line[cur], len - cur);
    len--;
    cur--;
    consputc('\b');
    for(int i = cur; i < len; i++)
        consputc(line[i]);
    consputc(' ');                      // 擦掉行尾残留
    cursor_left(len + 1 - cur);
}

static void
line_delete(void)                       // Delete 键：删光标处字符
{
    if(cur >= len)
        return;
    memmove(&line[cur], &line[cur + 1], len - cur - 1);
    len--;
    for(int i = cur; i < len; i++)
        consputc(line[i]);
    consputc(' ');
    cursor_left(len + 1 - cur);
}

static void line_left(void)  { if(cur > 0)   { cur--; consputc('\b'); } }
static void line_right(void) { if(cur < len) { consputc(line[cur]); cur++; } }
static void line_home(void)  { cursor_left(cur); cur = 0; }
static void line_end(void)   { while(cur < len) { consputc(line[cur]); cur++; } }

/* 把当前行 + '\n' 提交给 reader。 */
static void
line_commit(void)
{
    int need = len + 1;

    /* 环满时（提前输入太多）丢弃最旧的未读数据，保证本轮提交完整。 */
    while((int)(wpos - rpos) + need > LAB2_BUF_SIZE)
        rpos++;

    for(int i = 0; i < len; i++) {
        input[wpos % LAB2_BUF_SIZE] = line[i];
        wpos++;
    }
    input[wpos % LAB2_BUF_SIZE] = '\n';
    wpos++;

    len = 0;
    cur = 0;
    consputc('\r');
    consputc('\n');
}

void
uartintr(void)
{
    while(ReadReg(LSR) & LSR_RX_READY) {
        int c = ReadReg(THR);

        /* 正在解析 ESC 序列：字节全部吞掉，不进入输入行。 */
        if(escstate == ESC_GOT_ESC) {
            if(c == '[' || c == 'O') {
                escstate = ESC_GOT_CSI;
                escnum = 0;
            } else if(c == '\r' || c == '\n') {
                escstate = ESC_NONE;
                line_commit();
            } else {
                escstate = ESC_NONE;
            }
            continue;
        }
        if(escstate == ESC_GOT_CSI) {
            if(c >= '0' && c <= '9') {
                escnum = escnum * 10 + (c - '0');
                continue;
            }
            if(c == ';') {              // 参数分隔（Ctrl-方向键等），继续吞
                escnum = 0;
                continue;
            }
            if(c == '~') {
                if(escnum == 3)
                    line_delete();      // Delete
                escstate = ESC_NONE;
                continue;
            }
            if(c == '\r' || c == '\n') {
                escstate = ESC_NONE;
                line_commit();
                continue;
            }
            switch(c) {
            case 'A': break;            // ↑：历史暂未实现
            case 'B': break;            // ↓
            case 'C': line_right(); break;
            case 'D': line_left(); break;
            case 'H': line_home(); break;
            case 'F': line_end(); break;
            }
            escstate = ESC_NONE;
            continue;
        }

        if(c == 0x1b) {                 // ESC 起始
            escstate = ESC_GOT_ESC;
            continue;
        }

        if(c == '\r' || c == '\n') {
            line_commit();
            continue;
        }
        if(c == 0x7f || c == '\b') {
            line_backspace();
            continue;
        }
        if(c == 0x01) { line_home(); continue; }        // Ctrl-A
        if(c == 0x05) { line_end(); continue; }         // Ctrl-E
        if(c == 0x15) {                                 // Ctrl-U：删到行首
            while(cur > 0)
                line_backspace();
            continue;
        }
        if(c == 0x0b) {                                 // Ctrl-K：删到行尾
            while(cur < len)
                line_delete();
            continue;
        }

        if(c == '\t')
            c = ' ';                        // Tab 先按空格处理，保证列宽匹配
        if(c >= 0x20 && c < 0x7f)
            line_insert(c);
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
        /* 行缓冲：reader 只消费已提交到 wpos 的数据；未提交的半行留在
         * [wpos, epos) 中由 uartintr 继续编辑。读到换行或读满目标缓冲区
         * 就返回，与单 hart 下 wfi 轮询配合工作。 */
        if(dst[got - 1] == '\n' || dst[got - 1] == '\r')
            break;
    }
    return got;
}
