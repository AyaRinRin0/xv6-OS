# Lab1：UART串口输出与控制台

## 一.内核如何启动

- `entry.s` ：负责加载启动栈空间（`start.c` 中定义，处于程序的bss段）
- `start.c` ：此时CPU处于M态，需要完成一些准备工作，比如：将mstatus的previous privilege flag设置位S态，将mepc设置位`main` 函数的地址，为最后的`mret` 服务。

要点：

1.中断委托(**interrupt delegation**)是怎么一回事？

委托是 M 态把「trap 的入口特权级」这张表交给 S 态，让内核能在自己的特权级里直接处理缺页、系统调用和中断；而它只管入口特权级，入口地址（`stvec`）和使能（`sie`/`sstatus`）都得你自己接上。



2.PMP的设置：

**环境前置条件（必读，否则必然全黑屏）：**

现代 QEMU 环境要求 **S** **态与** **U** **态的访存（含取指令）必须显式落在** **PMP** **授权物理区域内**。若未授权，mret 降入 S 态执行的第一条指令就会立刻触发 instruction access fault（症状表现为：无任何输出，且 -d int 日志首行即为 cause=1）。

因此，start() 的 M→S 清单必须包含以下 PMP 授权配置（允许直接使用，但设计笔记需解释每个字段涵义）：

```c
w_pmpaddr0(0x3fffffffffffffull); // NAPOT: 覆盖全部物理地址空间  
w_pmpcfg0(0xf);          // A=NAPOT, R=W=X=1, L=0  
```



```assembly
# entry.S
#include "course_sid.h"

.section .text
.global _entry
_entry:
    # set up a stack for C
    la sp, stack0
    # load the size of boot stack to a0
    # the size of stack is defined in course_sid.h (LAB1_STACK_KB 4KB)
    li a0, LAB1_STACK_KB * 1024
    add sp, sp, a0
    # jump to start
    call start
spin:
    j spin
```



```c
// start.c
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
    x |= MSTATUS_MPP_MASK;
    w_mstatus(x);

    // 2.设置mepc寄存器，也是为了最后的mret
    w_mepc((uint64)main);

    // 3.stap：disable页表机制
    w_satp(0);

    // 4.将中断和异常委托给S态
    w_medeleg(0xffff);
    w_mideleg(0xffff);
    w_sie(r_sie() | SIE_SEIE | SIE_STIE);

    // 5.PMP物理内存保护配置
    w_pmpaddr0(0x3fffffffffffffull);
    w_pmpcfg0(0xf);

    // 6.mret：jump to main and go back to S mode
    asm volatile("mret");
}
```







## 二.printf格式输出函数实现

由于用到可变参数，因此关于其实现要使用`stdarg.h` 提供的`va_list` 用来指示可变参数的位置以及解析可变参数。

```c
#include <stdarg.h>

#include "types.h"
#include "defs.h"

static char digits[] = "0123456789abcdef";

static void printint(long long xx, int base, int sign) {
    char buf[20];
    int i;
    unsigned long long x;
    if (sign && (sign = (xx < 0)))
        x = -xx;
    else
        x = xx;

    i = 0;
    do {
        buf[i++] = digits[x % base];
    } while ((x /= base) != 0);
    if (sign)
        buf[i++] = '-';

    while (--i >= 0)
        consputc(buf[i]);
}

static void printptr(uint64 x) {
    int i;
    consputc('0');
    consputc('x');
    for (i = 0; i < (sizeof(uint64) * 2); i ++, x <<= 4)
        consputc(digits[x >> (sizeof(uint64) * 8 - 4)]);
}


// print to the console
int printf(char *fmt, ...) {
    va_list ap; // 保存和遍历可变参数
    int i, cx, c0, c1, c2;
    char *s;

    va_start(ap, fmt);
    for (i = 0; (cx = fmt[i] & 0xff) != 0; i++) {
        if (cx != '%') {
            consputc(cx);
            continue;
        }
        i++;
        c0 = fmt[i + 0] & 0xff;
        c1 = c2 = 0;
        if (c0)
            c1 = fmt[i + 1] & 0xff;
        if (c1)
            c2 = fmt[i + 2] & 0xff;
        if (c0 == 'd') {
            printint(va_arg(ap, int), 10, 1);
        } else if (c0 == 'l' && c1 == 'd') {
            printint(va_arg(ap, uint64), 10, 1);
            i += 1;
        } else if (c0 == 'l' && c1 == 'l' && c2 == 'd') {
            printint(va_arg(ap, uint64), 10, 1);
            i += 2;
        }
        else if (c0 == 'u') {
            printint(va_arg(ap, uint32), 10, 0);
        } else if (c0 == 'l' && c1 == 'u') {
            printint(va_arg(ap, uint64), 10, 0);
            i += 1;
        } else if (c0 == 'l' && c1 == 'l' && c1 == 'u') {
            printint(va_arg(ap, uint64), 10, 0);
            i += 2;
        } else if (c0 == 'x') {
            printint(va_arg(ap, int), 16, 0);
        } else if (c0 == 'l' && c1 == 'x') {
            printint(va_arg(ap, uint64), 16, 0);
            i += 1;
        } else if (c0 == 'l' && c1 == 'l' && c2 == 'x') {
            printint(va_arg(ap, uint64), 16, 0);
            i += 2;
        } else if (c0 == 'p') {
            printptr(va_arg(ap, uint64));
        } else if (c0 == 'c') {
            consputc(c0);
        } else if (c0 == 's') {
            if ((s = va_arg(ap, char *)) == 0)
                s = "(null)";
            for (; *s; s++)
                consputc(*s);
        } else if (c0 == '%') {
            consputc('%');
        } else if (c0 == 0) {
            break;
        } else {
            // Print unknown % sequence to draw attention
            consputc('%');
            consputc(c0);
        }
    }
    va_end(ap);

    return 0;
}
```



## 三.uart串口如何输出

### 3.1、MMIO：用访存指令操作外设

QEMU 的 virt 机器把一颗 16550 UART 的寄存器映射在物理地址 `0x10000000`（[memlayout.h:25](vscode-webview://0v13vko9g395jetb0mqgpmocjele5mb6u7tjqdietc6f7m354qng/kernel/memlayout.h#L25)）。没有什么特殊的 I/O 指令——你对着这个地址做普通的 `load`/`store`，QEMU 会拦截并解释成"往串口发一个字节"。这叫内存映射 I/O（MMIO）。

于是访问一个寄存器就是"基址 + 偏移"：



```c
#define Reg(reg) ((volatile unsigned char *)(UART0 + (reg)))
```

16550 的偏移表是固定的，你只用了其中两个：

| 偏移 | 名字 | 作用                                       |
| ---- | ---- | ------------------------------------------ |
| 0    | THR  | 发送保持寄存器，**写**进去的字节会被发出去 |
| 5    | LSR  | 线路状态寄存器，**读**它看硬件状态         |

### 3.2、为什么是 `volatile`，为什么是 `char`

`volatile` 在这里不是可选项。编译器不知道 `0x10000000` 背后有副作用，会认为"这个循环里反复读同一个地址，值没变，可以提到循环外"，或者干脆认为那次写没人读、直接删掉。加上 `volatile` 就是告诉它：**每次访存都要真的发到总线上，不许优化**。这是 MMIO 最经典的坑，去掉 `volatile` 代码能编过，但输出会莫名其妙消失。

用 `unsigned char` 而不是 `int`，是因为 16550 这几个寄存器就是 8 位宽，按字节访问才是设备的预期宽度。

### 3.3、握手：为什么不能直接写 THR

串口发送是异步的。你写一个字节进 THR，硬件要花时间把它按波特率一位一位移出去。所以必须问一句"你上一个发完了吗"，这就是 LSR 的 bit 5：



```c
#define LSR_TX_IDLE (1 << 5)   // THR can accept another character

while ((ReadReg(LSR) & LSR_TX_IDLE) == 0)   // 忙等，问硬件能不能收下一个
    ;
WriteReg(THR, c);                            // 能，写进去
```

先等、后写，这个顺序不能反——反过来就会覆盖掉上一个还没发完的字符。

这种"CPU 空转等硬件"的方式叫**轮询**（polling / PIO）。它简单、不依赖任何中断机制，代价是 CPU 在这段时间里什么也干不了。

### 3.4、轮询 vs 中断：为什么 lab1 只能用轮询

完整的 xv6 里有两个版本：

- `uartputc_sync()` —— 你现在写的这个，轮询。用在 `printf`、`panic` 这类**不能睡眠**的上下文；
- `uartputc()` —— 中断驱动。字符往 `uart_tx_buf` 环形缓冲区一塞就返回，由 UART 的发送完成中断（`UART0_IRQ = 10`，经 PLIC 变成 S 态外部中断 SEI）触发 `uartintr()` 继续喂下一个。

lab1 阶段只能用前者，因为中断链路根本还没搭起来——回顾上一个问题：`stvec` 至今没人设置。如果 `uartputc_sync` 依赖中断，你就会陷入"要输出就得有中断，要有中断就得先能输出调试信息"的死锁。**启动代码的第一条调试通路必须是轮询的**，这是操作系统引导的通用套路。

### 3.5、完整的调用链



```
printf("hello %d\n", x)          printf.c  展开格式
    └─ consputc('h')             console.c 逐字节，附带节流
        └─ uartputc_sync('h')    console.c 轮询握手
            └─ WriteReg(THR, 'h')  → 物理地址 0x10000000
                                      └─ QEMU 虚拟串口 → 你的终端
```

[printf.c](vscode-webview://0v13vko9g395jetb0mqgpmocjele5mb6u7tjqdietc6f7m354qng/kernel/printf.c) 里 `%d`/`%x`/`%s` 那些分支，本质就是调 `printint`/`printptr` 把一个数拆成字符，再一个个 `consputc` 出去。所谓"最小 printf"就是这一件事。











