# lab3 实现计划：SV39 页表 + 物理页分配 + 地址空间重构

## Context

lab3 说明书与增量包（Windows 侧
`/mnt/c/Users/w/Desktop/计科项目/操作系统实践/lab3/`）要求：

- 按 `LAB3_ALLOC_ORDER=0`（地址升序 first-fit）管理物理页；
- 物理内存上限 = 总页数 − `LAB3_MEMCAP_DELTA=11`，触顶返回错误而不是 panic；
- 每进程独立页表，栈底 `LAB3_GUARD_PAGES=2` 个 guard page；
- 用 `copyin/copyout` 全面替代用户指针直接解引用；
- 按 ABI 输出 `dump_pagetable`；
- 官方测试 `badaccess`、`memcap` 通过，lab2 的 shell/inject_uart 回归通过。

当前代码已完成：kalloc/kfree 空闲链表、walk/mappages、kvmmake、每进程页表、
`uvmcopy`、`load_image`（拷贝镜像）、`proc_fork` 的 `uvmcopy`、exec 改为
“先建新页表、成功后再切换”。仍缺：

- kalloc 是 LIFO、没有分配顺序和 MEMCAP；
- `proc_exit/proc_wait` 没有状态传递、没有回收；
- 没有 `sbrk` 系统调用实现，`wait(int*)` 的状态指针被忽略；
- `dump_pagetable` 是空函数；
- `copyin/copyout` 的 `psz` 参数完全没用，没有 MAXVA/上界检查；
- `badaccess.c` / `memcap.c` 还没并入 `user/` 和 `UPROGS`。

（上一轮已定位的 `kerneltrap: scause=f sepc=80001682 stval=70` 根因是旧版
`proc_exec` 原地加载失败后 `freeproc(current)` 把 trapframe 置空；当前
`proc_exec` 已重写为新建页表方案，本轮补齐其失败路径与后续功能。）

## 0. 用户地址空间布局（关键设计）

```
0x0000000000            不映射（null 保护；badaccess 写 0 必须 fault）
USER_BASE = 0x1000      镜像（逐页 kalloc 拷贝，RWXU）
                        guard × LAB3_GUARD_PAGES（V=1，无 RWXU）
                        栈 1 页（RWU），sp = 栈顶
                        堆起点 = 栈顶；sbrk 向上增长
USER_LIMIT = 0x10000000 堆的虚拟上界（256MB，远大于物理上限）
MAXVA 附近              TRAPFRAME / TRAMPOLINE（页表里已有）
```

**为什么把镜像挪到 `USER_BASE`**：`badaccess` 执行 `*(int *)0 = 1`，要求进程
被杀。`user.ld` 把镜像链接在 0，但镜像代码全部是 PC 相对寻址（已用 objdump
确认 `la`/函数调用都是 `auipc`/`jal`，且用户程序 `.data` 为空、无绝对地址
常量），因此把整段平铺镜像映射到 `USER_BASE=0x1000` 并令 `epc=USER_BASE`
是安全的；VA 0 不映射，写 0 触发 store page fault。`user.ld`、`userimg.S`
和 `memlayout.h` 的预置 ABI 都不改。

`p->sz` = 当前堆顶（初始为栈顶），用于 `uvmfree`/`uvmcopy` 范围和
copyin/copyout 上界；新增 `p->brk` = 堆起点（初始为栈顶）。

## 1. 物理页分配器 —— [kernel/vm.c](kernel/vm.c)

用位图替代 `struct run` 空闲链表：

```c
#define NPAGES   ((PHYSTOP - KERNBASE) / PGSIZE)
static uint8 freemap[NPAGES / 8];   // 1 = free
static uint64 nfree;                // 当前空闲页数
static uint64 total_pages;          // [PGROUNDUP(kernel_end), PHYSTOP) 的页数
static uint64 alloc_hint;
```

- `kinit()`：`memset(freemap, 0)`，把 `PGROUNDUP(kernel_end)..PHYSTOP` 的页
  逐位置 1，统计 `total_pages`；要求 `total_pages > LAB3_MEMCAP_DELTA`。
- `kalloc()`：`usable = total_pages - LAB3_MEMCAP_DELTA`；当
  `total_pages - nfree >= usable` 时返回 0（**不 panic**）。按
  `LAB3_ALLOC_ORDER` 选扫描方向：0 = 从 `alloc_hint` 升序 first-fit；
  1 = 降序；2 = 从中间开始。命中后清位、`nfree--`、填 junk `0x05`、返回。
- `kfree()`：校验对齐与范围；对应位已经是 1 → `panic("kfree: double free")`；
  否则置 1、`nfree++`、填 junk `0x01`；页号小于 `alloc_hint` 时回退 hint。
- `freerange()` 可以删除或改为 kinit 中的直接置位，避免与位图重复。
- `kvmmake()` 的 `kpgtbl = kalloc()` 加 NULL 检查。
- 所有 `kalloc` 调用点处理 NULL：`walk`/`uvmcreate` 已处理，
  `load_image`/`uvmcopy`/`sbrk` 按阶段 4 处理。

分配失败不变式：kalloc 返回 0 后，调用方回滚本次已建立的映射；已分配但空的
中间页表页留在页表里，由 `freewalk` 在进程销毁时统一回收。

## 2. dump_pagetable —— [kernel/vm.c](kernel/vm.c)

实现（[kernel/defs.h](kernel/defs.h) 补声明）`void dump_pagetable(pagetable_t)`：

- 严格按 ABI 输出：
  ```
  DUMP-PAGETABLE begin
  L2 va=0x.. pa=0x.. perm=----
  L1 va=0x.. pa=0x.. perm=----
  LEAF va=0x.. pa=0x.. perm=rwxu
  DUMP-PAGETABLE end
  ```
- 递归 L2(shift 30) → L1(shift 21) → L0(shift 12)，`va` 用各级 index 重建，
  按 index 升序；`perm` 固定 4 位，依次 R/W/X/U，未置位用 `-`。
- **叶子判定按层级，不按权限位**：L0 的每个有效项都是 LEAF，因此 guard 页
  输出 `LEAF ... perm=----`（否则会被误判成中间页）。
- 在 `userinit` 完成第一个进程装配后、`runproc` 之前调用一次。
- 可选：`sys_dumps(0)` 便于现场重放；本轮不强制。

## 3. copyin / copyout / copyinstr —— [kernel/vm.c](kernel/vm.c)

- 每个循环开头检查 `va0 >= MAXVA` 和 `va0 >= psz` → 返回 -1；
- 检查 `src/dst + len` 溢出；
- `copyout` 保留 `PTE_W` 检查，先确认 `walk(...)` 非 0；
- `copyin/copyout` 的 `psz` 真正参与上界检查（调用方已传 `p->sz`）；
- `walkaddr` 继续要求 `PTE_V && PTE_U`，guard 页因无 U 自动不可访问。

## 4. 进程与系统调用 —— [kernel/proc.c](kernel/proc.c)

### 4.1 load_image

```c
static int load_image(struct proc *p, pagetable_t pt, const char *name,
                      uint64 *sz_out, uint64 *brk_out);
```

- 镜像映射从 `USER_BASE` 开始；每页 `memset(pa0,0,PGSIZE)` 后再 memmove；
  `mappages(pt, va, pa0, PGSIZE, R|W|X|U)`；每成功一页更新 `*sz_out`。
- 任何一步失败：`kfree` 当前页并返回 -1，**不调用 `freeproc`**；
  `*sz_out` 始终是已映射前缀，供调用方 `proc_freepagetable(pt, sz)`。
- 镜像后：`va = PGROUNDUP(USER_BASE + len)`；映射
  `LAB3_GUARD_PAGES` 个 guard（perm 0，`mappages` 仍会置 PTE_V）；再映射
  1 页栈（R|W|U）。
- **trapframe 只在全部成功后写**：清零、`epc = USER_BASE`、`sp = 栈顶`。
  这样失败的 exec 不会破坏当前进程的 trapframe，系统调用能正常返回。
- `*brk_out = *sz_out = 栈顶`。
- `userinit`：成功后 `p->sz = sz; p->brk = brk; dump_pagetable(...);`。
- `freeproc` 清 `p->brk`；`allocproc` 显式 `p->sz = 0; p->brk = 0;`。

### 4.2 proc_exec（已重写，本轮补全）

```c
pagetable_t npt = proc_pagetable(p);
uint64 sz = 0, brk = 0;
if (npt == 0) return -1;
if (load_image(p, npt, name, &sz, &brk) < 0) {
  proc_freepagetable(npt, sz);   // 只回收已映射前缀，旧地址空间不动
  return -1;
}
pagetable_t old = p->pagetable; uint64 oldsz = p->sz;
p->pagetable = npt; p->sz = sz; p->brk = brk;
proc_freepagetable(old, oldsz);
return 0;
```

### 4.3 proc_fork / proc_exit / proc_wait

- `proc_fork`：`np->brk = p->brk`；失败仍 `freeproc(np)`。
- `struct proc` 新增 `uint64 brk; uint64 wait_va;`。
- `proc_wait(uint64 va)`：找到 RUNNABLE 子进程后记录 `p->wait_va = va`，
  `runproc(c)`；没有可运行子进程返回 -1。
- `proc_exit(status)`：
  ```c
  p->xstatus = status;
  if (parent) {
    parent->trapframe->a0 = p->pid;
    if (parent->wait_va)
      copyout(parent->pagetable, parent->sz, parent->wait_va,
              (char *)&status, sizeof(status));
    parent->wait_va = 0;
    parent->state = RUNNABLE;
  }
  freeproc(p);              // 用户页/页表/trapframe；kstack 保留
  if (parent) runproc(parent);
  printf("init exited\n"); for (;;) ;
  ```
- `sys_wait` 用 `argaddr(0, &va)` 读状态指针传给 `proc_wait`。
- `usertrap` 的 page fault 分支继续 `proc_exit(-1)`，`badaccess` 据此得到非 0。

### 4.4 sbrk

- [kernel/syscall.c](kernel/syscall.c) 增加 `case SYS_sbrk`，读 `n`（a0）与
  mode（a1）；本轮 eager，mode 忽略。
- `proc_sbrk(int n)`：
  - `n < 0` 或 `PGROUNDUP(p->brk + n) > USER_LIMIT` → -1；
  - 从 `p->brk` 到新 brk 逐页 `kalloc` + 清零 + `mappages(R|W|U)`；
  - 任一步失败：`uvmunmap(p->pagetable, old, (va-old)/PGSIZE, 1)` 回滚本次
    已映射页并 `kfree` 当前失败页，返回 -1；
  - 成功：`p->brk = new; p->sz = new;`，返回旧 brk（用户指针）。
- `USER_LIMIT` 定义在 [kernel/vm.h](kernel/vm.h)（如 `0x10000000`）。

## 5. 用户态测试与构建

- 把增量包的 `lab3/support/tests/badaccess.c`、`memcap.c` 复制到 `user/`。
- [Makefile](Makefile) 的 `UPROGS` 追加 `badaccess memcap`。
- 确认 `wait(int *)`、`sbrk(int)`、`sys_sbrk` 的 usys 存根已存在（已确认）。
- `sh.c` 的 `wait(0)` 与既有命令保持兼容。

## 6. 验证

1. `make kernel`：`-Wall -Werror` 零警告。
2. QEMU 启动：先输出 `DUMP-PAGETABLE begin ... end`，随后 `sh>`。
   dump 中应有 `LEAF va=0x1000`（镜像）、guard `perm=----`、栈 `perm=rw-u`、
   TRAMPOLINE `perm=r-x-`、TRAPFRAME `perm=rw--`，且无 VA 0 的 leaf。
3. `sh>` 下 `hi`、`spin`、`badecall`、`bufstorm` 正常；连续多条命令/多次
   fork-exec 不泄漏（可临时打印 `nfree` 对比）。
4. `badaccess`：`TEST-3a PASS`、`TEST-3b PASS`，sh 存活。
5. `memcap`：`TEST-4 PASS`，OOM 返回 -1、内核不 panic、已分配内存可读写。
6. 回归：`python3 inject_uart.py --tree . --script support/tests/storm.txt`。
7. 设计笔记：补全 [Notes/lab3/总结.md](Notes/lab3/总结.md) 的
   「成功路径 / 失败回滚 / 返回时不变式」三行表、PTE 权限矩阵、
   guard 地址范围（参数：order=0、guard=2、delta=11）。
8. 版本：提交后 `git tag lab3-submit` 并 `git archive` 打包
   （tag 自己打，不照抄 README 命令）。

## 实现注意（易踩的坑）

- freewalk 把 “V=1 且无 RWX” 当成中间页，guard 页同形；但 `uvmfree` 先
  `uvmunmap(0, sz)` 清掉所有有效叶子，所以不会递归进 guard 页，也不会 panic。
- `mappages` 失败时该页的 `kalloc` 结果必须 `kfree`，否则泄漏（load_image、
  guard、栈、sbrk 四处）。
- `p->sz` 必须覆盖 guard 页，否则 `uvmfree` 漏掉它们，freewalk 会 panic。

## 本轮不做

- lazy sbrk（`SBRK_LAZY` 按 eager 处理）、W^X 分段、调度器、文件系统。
- 不改 `user.ld` / `userimg.S` / `memlayout.h` 的预置 ABI。
