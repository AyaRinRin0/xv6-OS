# lab1 骨架 Makefile(课程提供;新增源文件时把它加进 OBJS)
CC   = riscv64-unknown-elf-gcc
LD   = riscv64-unknown-elf-ld
CFLAGS = -Wall -Werror -O -std=gnu99 -mcmodel=medany -ffreestanding \
         -nostdlib -fno-common -ggdb -march=rv64gc -fno-stack-protector -fno-pie
QEMU = qemu-system-riscv64

OBJS = \
	kernel/entry.o \
	kernel/start.o \
	kernel/console.o \
	kernel/printf.o \
	kernel/main.o \
	kernel/vm.o \
	kernel/proc.o \
	kernel/spinlock.o \
	kernel/swtch.o \
	kernel/trap.o \
	kernel/syscall.o \
	kernel/kernelvec.o \
	kernel/userimg.o \
	kernel/trampoline.o \

kernel/kernel: $(OBJS) kernel/kernel.ld
	$(LD) -T kernel/kernel.ld -o $@ $(OBJS)

.PHONY: kernel
kernel: kernel/kernel

%.o: %.c kernel/riscv.h kernel/course_sid.h kernel/defs.h \
      kernel/types.h kernel/memlayout.h kernel/proc.h kernel/vm.h
	$(CC) $(CFLAGS) -Ikernel -c -o $@ $<

%.o: %.S
	$(CC) $(CFLAGS) -Ikernel -c -o $@ $<

HOSTCC ?= cc

QEMUOPTS_FS = -global virtio-mmio.force-legacy=false \
              -drive file=fs.img,if=none,format=raw,id=x0 \
              -device virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0
QEMU += $(QEMUOPTS_FS)

# 保留中间产物 user-flat/%.bin，防止先执行 make fs.img 时被 GNU Make 自动清理
.PRECIOUS: user-flat/%.bin

# 从 user-flat/%.elf 剥离调试段生成精简 ELF 可执行文件 user/_%（匹配 mkfs 的 "user/_name" 规则）
user/_%: user-flat/%.bin
	$(OBJCOPY) -S user-flat/$*.elf $@

mkfs/mkfs: mkfs/mkfs.c kernel/fs.h kernel/param.h kernel/types.h kernel/stat.h kernel/course_sid.h
	mkdir -p mkfs
	$(HOSTCC) -Wall -Werror -I. -o mkfs/mkfs mkfs/mkfs.c

qemu: fs.img

# 验收环境固定(排雷环节禁止改动本行以下内容)
qemu: kernel/kernel
	$(QEMU) -machine virt -bios none -kernel kernel/kernel -nographic

clean:
	rm -f kernel/*.o kernel/kernel

# 预置构建配置 —— lab2 Makefile 升级集成片段(请勿修改本规则本身;
# 合并方式:把下面全部规则并入你的 Makefile,并把 kernel/userimg.o
# 加进你的 OBJS。三固定项(make kernel / make qemu / course_sid.h
# 依赖)保持不变。
# ⚠ 历史合并常见注意事项(已在本文件内修复,合并时整段引用即可):

#   1) OBJCOPY 变量:基线 Makefile 未定义,本文件已自带定义;
#   2) UFLAGS 需含 -I. :用户程序 #include "kernel/types.h" 从树根解析。)
#
# 设计说明:lab2 阶段尚未实现磁盘与文件系统(将在 lab6 中系统实现)。
# 用户程序由本规则链编译为平铺二进制,经 userimg.S 内嵌进内核镜像;
# 你的 sys_exec 从内嵌程序表按名字查找并加载(表格式见下方注释)。

UPROGS = \
	sh \
	hi \
	spin \
	badecall \
	bufstorm \
	badaccess \
	memcap \
	bench \
	lottery_test \
	stride_test \
	cowpair \
	echo \
	zerocopy \
	fsstress \
	cat \
	crashtest \

# 注意:必须放在 UPROGS 定义之后 —— 依赖列表在读取规则时立即展开,
# 若本规则出现在 UPROGS 之前,fs.img 会丢失全部用户程序依赖。
fs.img: mkfs/mkfs $(patsubst %,user/_%,$(UPROGS))
	./mkfs/mkfs fs.img $(patsubst %,user/_%,$(UPROGS))

OBJCOPY ?= riscv64-unknown-elf-objcopy

UFLAGS = -Wall -Werror -O -std=gnu99 -mcmodel=medany -ffreestanding \
         -nostdlib -fno-common -ggdb -march=rv64gc \
         -fno-stack-protector -fno-pie -I.

# usys 存根由 perl 脚本自动生成(课程预置支撑脚本，请勿修改)
user/usys.S: user/usys.pl
	perl user/usys.pl > user/usys.S

# 用户程序 → 链接(基址 0)→ 平铺二进制
user-flat/%.bin: user/%.c user/user.h user/ulib.c user/printf.c user/usys.S
	mkdir -p user-flat
	$(CC) $(UFLAGS) -Iuser -c user/ulib.c   -o user-flat/ulib.o
	$(CC) $(UFLAGS) -Iuser -c user/printf.c -o user-flat/printf.o
	$(CC) $(UFLAGS) -Iuser -c user/usys.S   -o user-flat/usys.o
	$(CC) $(UFLAGS) -Iuser -c $<            -o user-flat/$*.o
	@if [ -f user/common.c ]; then \
	  $(CC) $(UFLAGS) -Iuser -c user/common.c -o user-flat/common.o; \
	  EXTRA_OBJS=user-flat/common.o; \
	else EXTRA_OBJS=; fi; \
	$(LD) -T user/user.ld -o user-flat/$*.elf \
	    user-flat/$*.o $$EXTRA_OBJS user-flat/ulib.o user-flat/printf.o user-flat/usys.o
	$(OBJCOPY) -O binary user-flat/$*.elf $@

# 内嵌程序表(ABI,勿改):
#   _uprog_table: 每项 = .quad start; .quad end; .asciz "name";
#   以 .quad 0; .quad 0 结尾。内核侧按表遍历。
kernel/userimg.S: Makefile $(addprefix user-flat/,$(UPROGS:=.bin))
	printf '.section .rodata\n .global _uprog_table\n_uprog_table:\n' > $@.tmp
	for p in $(UPROGS); do \
	  printf ' .quad _uprog_%s_start\n .quad _uprog_%s_end\n .asciz "%s"\n .balign 8\n' \
	    $$p $$p $$p >> $@.tmp; \
	  printf ' .global _uprog_%s_start\n_uprog_%s_start:\n .incbin "user-flat/%s.bin"\n .global _uprog_%s_end\n_uprog_%s_end:\n .balign 8\n' \
	    $$p $$p $$p $$p $$p >> $@.tmp; \
	done
	printf ' .quad 0\n .quad 0\n' >> $@.tmp
	mv $@.tmp $@

clean-extra:
	rm -rf user-flat kernel/userimg.S user/usys.S user/_* mkfs/mkfs fs.img
