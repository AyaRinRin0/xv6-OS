# xv6-OS 操作系统实践内核（lab1–lab6）

本人课程设计实现的 RISC-V 64 位教学内核，目标平台为 QEMU `virt` 机器（Sv39 分页、单核 `-smp 1`）。
代码基线提交：`de73432`（标签 `lab1-6-final`），学号：`2024302111419`。

## 已实现功能

| 阶段 | 内容 |
|---|---|
| lab1 启动与控制台 | `entry.S` → `start()` M→S 切换（PMP、异常/中断委托、`stimecmp` 使能、`tp=hartid`）、UART 轮询输出、`printf`、启动横幅与输出节流 |
| lab2 陷入与中断 | `trampoline.S` `uservec/userret`、每进程 `trapframe`、`usertrap/kerneltrap`、`ecall` 系统调用分发、时钟中断、PLIC UART0 中断、带行编辑的输入缓冲、最小进程管理 |
| lab3 虚拟内存 | Sv39 三级页表、位图物理页分配器（升序 first-fit、`LAB3_MEMCAP_DELTA` 内存上限）、用户地址空间布局（VA0 不映射、镜像 `USER_BASE=0x1000`、2 个 guard 页、栈与 `sbrk` 堆）、`copyin/copyout/copyinstr`、`dump_pagetable` |
| lab4 进程调度 | `swtch` 上下文切换、每进程 `p->lock` 与自旋锁 `push_off/pop_off`、`sleep/wakeup`、RUNNABLE/RUNNING/SLEEPING/ZOMBIE 状态机、调度策略 9（两级优先级 + 8 tick 老化 + 同级轮转）、`pause/kill/schedstat/time_rdtime/setickets` |
| lab5 写时复制 | `fork` 页表共享（`PTE_COW` + 引用计数数组）、写故障按需复制、`refcnt==1` 原地恢复可写、`pmc(0/1)` 统计接口 |
| lab6 文件系统 | 睡眠锁、VirtIO 块设备驱动接线、11 槽块缓存（LFU 替换、脏块淘汰回写、`bpin/bunpin`）、写前日志 WAL（35 个日志数据块、四步提交、启动重放、Stage 0–5 受控断电注入）、inode/直接块与一级间接块/目录/路径解析、文件描述符系统调用、从 `fs.img` 加载 ELF 执行 |

## 构建与运行

依赖：`riscv64-unknown-elf-gcc`、`riscv64-unknown-elf-ld`、`riscv64-unknown-elf-objcopy`、`qemu-system-riscv64`。

```sh
make clean && make          # 构建 kernel/kernel
make fs.img                 # 生成含用户程序与文件系统的磁盘镜像
make qemu                   # 启动 QEMU（单核 -smp 1，挂载 fs.img）
```

进入 `sh>` 后可运行的用户程序：`sh`、`hi`、`echo`、`badecall`、`badaccess`、`memcap`、`bench`、`cowpair`、`zerocopy`、`fsstress`、`crashtest`、`bigtest`、`cat` 等（见 `Makefile` 的 `UPROGS`）。

常用验证示例：

```sh
sh> hi
sh> echo alpha beta
sh> badecall          # 未知系统调用返回 -1
sh> badaccess         # 空指针/越界访问终止进程
sh> memcap            # 内存上限 OOM 语义
sh> bench             # fork/exit/wait 并发负载
sh> cowpair           # COW 精确复制次数对账
sh> zerocopy          # fork 后立即 exec 的近似零复制
sh> fsstress          # 并发读写与 link/unlink 一致性
sh> crashtest 3 && cat crashfile   # 受控断电恢复（Stage 0..5，会热复位）
sh> bigtest           # 13 块跨间接块读写与 160 轮回收
```

受控断电状态矩阵见 [doc/lab6/crashmap.md](doc/lab6/crashmap.md)。

## 个性化参数

所有学号参数唯一来源为 [kernel/course_sid.h](kernel/course_sid.h)（`param.h` 包含它，`Makefile` 将其列入依赖，`mkfs/mkfs.c` 读取 `LAB6_LOG_BLOCKS`）：

- `LAB1_STACK_KB=4`：启动栈大小（KB）
- `LAB2_TICK=1`、`LAB2_BUF_SEMANTICS=1`、`LAB2_BUF_SIZE=128`：时间片/控制台输入参数
- `LAB3_ALLOC_ORDER=0`、`LAB3_GUARD_PAGES=2`、`LAB3_MEMCAP_DELTA=11`：物理页分配顺序、guard 页数、内存上限余量
- `LAB4_POLICY_ID=9`：两级优先级 + 老化调度
- `LAB5_REFCNT_SCHEME=0`、`LAB5_COW_BUDGET=187`、`LAB5_KILL_SEMANTICS=1`：COW 标记与统计口径、kill 生效时机
- `LAB6_REPLACE_POLICY=3`（LFU）、`LAB6_BUF_SLOTS=11`、`LAB6_LOG_BLOCKS=35`：块缓存替换、槽位数、日志数据块数（`LOG_PIN_CAP = min(11-3, 35) = 8`）

## 目录结构

```
kernel/    内核源码（启动、陷入、内存、进程、系统调用、锁、块缓存、日志、文件系统）
user/      用户态库与测试程序
user-flat/ 用户程序构建中间产物（不随归档包提交）
mkfs/      fs.img 制作工具
doc/       lab6 受控断电状态表
support/   课程测试说明（不随归档包提交）
Notes/     开发笔记（不随归档包提交）
```

## 已知边界

- 当前按单核 `-smp 1` 实现与验证：`struct cpu cpus[NCPU]` 与自旋锁形态已预留，但未实现跨核 IPI 与 TLB shootdown。
- `pipe()` 保留调用号并稳定返回 -1；`sbrk` 为 eager 分配（未实现 lazy page fault）；`exec` 加载的段统一映射为 `rwxu`。
- 内核不做抢占，仅在 `usertrap` 返回用户态前与 `scheduler` 空闲时让出 CPU。

## 归档说明

提交用纯源码归档包为 `lab1-6-2024302111419.zip`，由标签 `lab1-6-final` 导出并剔除构建产物、`Notes/`、`support/` 等非源码文件，保留 `doc/lab6/crashmap.md` 供报告核对。
