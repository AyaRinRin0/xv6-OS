材料一：全系统控制流图（模块级）
从用户敲下回车键开始，到屏幕显示 hi 为止，按时序完整画出函数调用、系统调用、上下文切换与中断响应链路，至少覆盖以下骨干节点：
Shell: read → 阻塞等待 → (键盘/UART 中断触发) → fork → exec(echo) → wait
内核:   usertrap → syscall 分发 → ... → scheduler → ... → uart 驱动输出
echo:  main → write(1, "hi") → exit

标注要求：每个阶段必须明确标注当前运行在哪个栈（用户栈 / 该进程内核栈 / 调度器专门栈）、CPU 处于何种特权级（U 态 / S 态 / M 态）、以及是否持有自旋锁。

材料二：核心数据结构全景快照
选定一个关键截面时刻（exec 刚刚执行完毕、echo 的首条用户指令尚未运行），画出：
1. 进程表快照：shell、echo、init 等进程的 state、parent、pagetable、sz 以及打开的文件描述符数组。
2. 页表快照：echo 进程虚拟地址空间的完整映射树（trampoline、trapframe、代码段、用户栈、guard page、堆区，分别标明虚拟地址区间与 PTE 权限位）。
3. 文件表快照：进程 ofile 数组、系统 file 结构、inode 节点对标准输出设备（stdout）的引用链路。

材料三：一次时钟中断的微观旅程
任选一个正在运行的用户进程，详细描述从时钟中断到来（scause = 0x8000000000000005）进入 usertrap，到最终执行 sret 指令返回用户态之间发生的全部动作，以及引发的进程让步（yield）与调度决策过程。

一次完整的系统调用：
```
1.执行到sys_call(U态)。
2.保存现场到trap_frame中，进入内核态地址空间，进入S态，控制权交给内核，执行trap_handler。
3.执行对应的系统调用。
4.执行完对应的处理程序后执行trap_return，恢复现场，回到用户态的地址空间，同时回到U态。
```

2. 启发性自查问题（思考题，不上交）
第一层（描述性）：
• fork 返回后，父进程与子进程分别从哪一行继续执行？为什么两者的返回值不同？
```
接着fork()后的代码继续执行，因为fork()返回前会将子进程的trapframe的a0字段修改为0
```
• exec 加载新镜像时，原进程的虚拟地址空间发生了什么变化？
```
exec会用新镜像的地址空间替换原进程的虚拟地址空间。
```
第二层（机制性）：
• fork 复制页表时，为什么最高处的 trampoline 页必须映射为只读，而不需要重新分配物理页？
```
所有的进程使用的trampoline跳板页都是相同的，并且都位于各自虚拟地址空间的最高处，因此需要将其映射为只读，防止进程修改，并且
不需要重新分配物理页，只需将虚拟地址空间最高页指向trampoline的物理页即可，达到节省内存空间的目的。
```
• Shell 的 read 系统调用返回之前，Shell 进程处于什么状态？最终是由谁将其唤醒的？
```
SLEEPING(睡眠/阻塞)状态，进程sleep在控制台的等待队列上等待输入。

不是"read完成后系统才发中断"：恰恰相反——键盘输入到达时UART硬件产生中断，内核执行uartintr→consoleintr，
把字符放入缓冲区并wakeup()该进程，使其变为RUNNABLE；之后由调度器选中它运行，read才得以返回。
即：唤醒它的是"输入到达的UART中断"，中断发生在read完成之前。
```
• echo 发起的第一次 write 系统调用，底层是如何一步步转化为 UART 硬件寄存器写入的？
```
fd1(标准输出)对应的就是"控制台"这个设备文件。完整链路：
write(1, "hi", …)用户态执行ecall → usertrap识别scause=8 → syscall()分发到sys_write
→ 按fd1查struct file(type=FD_DEVICE, major=console) → filewrite判定为设备文件，调devsw[CONSOLE].write=consolewrite
→ consolewrite逐字符调uartputc
→ uartputc把字符交给UART：若发送缓冲忙则先入内存缓冲，等"发送寄存器空"中断再由uartstart写入；
  最终WriteReg(UART0+THR, c)，即写入UART的Transmit Holding Register
→ 写MMIO地址UART0(=0x10000000)处的THR，触发UART硬件把该字节逐位移出到TX线，终端显示字符。
一句话：标准输出=控制台设备 → consolewrite → uartputc → 写UART的THR寄存器。
```
第三层（预测性）：
• 如果内核启动代码中创建第一个用户进程的调用被注释掉，系统会停在何处？现象是什么？
```
内核不会"结束"。main()末尾调用scheduler()，而scheduler是for(;;)死循环：进程表里没有任何RUNNABLE进程
（连init/shell都不存在，也不会再被创建），CPU永远空转在scheduler的循环里，main不会返回、内核也不退出。
现象：系统"静默挂起"——屏幕无任何用户输出（没有init: starting sh、没有提示符），不再响应；
时钟中断仍在触发（ticks继续增长），但每次中断处理后仍回到空转循环。
```
• 如果子进程 exec 完成且已退出，而父进程尚未调用 wait，此时进程表中子进程处于什么状态？
```
变为zombie态，子进程已经结束并从调度队列移出，但其资源并未被完全回收。
```
• echo 执行完毕调用 exit，它打开的标准输出文件结构是如何保证不发生资源泄漏的？
```
不是"exit单独清理stdout"，而是：exit()会遍历进程的ofile[]数组，对每个仍打开的文件描述符调用fileclose()。
fileclose()把该struct file的引用计数ref减1，只有当ref归零时才真正释放底层资源（设备/普通文件则下调iput，管道则关两端）。

为什么不会误关shell还在用的stdout：echo的fd1是fork时与shell共享的同一个struct file（fork用filedup使ref++）；
echo退出时只是把ref减一，shell仍持有引用，故console文件结构不释放、shell照常可用；
等所有持有者都关闭后ref==0才真正释放。

结论：靠"关闭进程每个打开的描述符 + 引用计数到零才释放"双重保证，既不泄漏，也不提前释放仍被共享的资源。
```
