/* 用户程序链接脚本 —— lab3 调整：链接基址由 0 改为 USER_BASE(0x1000)。
 * 原因：lab3 要求地址 0 保持无映射，空指针写必须触发 page fault
 * （官方 badaccess TEST-3a）。用户程序中的 .bss/.data 引用会被编译成
 * 绝对地址（如 sh 的 `li s0,1800`），因此内核不能再做页级平移；
 * 链接基址与内核 USER_BASE 保持一致后，平铺镜像可原样装载。
 */
OUTPUT_ARCH(riscv)
ENTRY(main)

SECTIONS
{
  . = 0x1000;

  .text : { *(.text .text.*) }
  .rodata : { *(.rodata .rodata.*) }
  .data : { *(.data .data.*) }
  .bss : {
    *(.bss .bss.*)
    *(.sbss*)
  }

  end = .;
}
