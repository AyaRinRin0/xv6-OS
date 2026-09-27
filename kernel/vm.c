#include "types.h"
#include "riscv.h"
#include "memlayout.h"
#include "proc.h"
#include "vm.h"
#include "defs.h"

/* This is deliberately a small, fixed pool: lab2 has no general allocator. */
#define NPTPAGE 128
static uint64 ptpool[NPTPAGE][512] __attribute__((aligned(PGSIZE)));
static uint ptused;
uint64 *kernel_pagetable;
extern char trampoline[];

void *
memset(void *dst, int c, uint64 n)
{
  uchar *p = dst;
  while(n--)
    *p++ = (uchar)c;
  return dst;
}

// 注意：区间的情况有四种，要根据不同的区间情况采取不同赋值顺序（前向或是后向）
void *
memmove(void *dst, const void *src, uint64 n)
{
  uchar *d = dst;
  const uchar *s = src;
  if(s < d && d < s + n) {
    d += n; s += n;
    while(n--) *--d = *--s;
  } else {
    while(n--) *d++ = *s++;
  }
  return dst;
}

int
strcmp(const char *a, const char *b)
{
  while(*a && *a == *b) a++, b++;
  return (uchar)*a - (uchar)*b;
}

// 分配一页，返回页地址，作用与kalloc一致，不过是从ptpool分配的
static uint64 *
ptalloc(void)
{
  uint64 *p;
  if(ptused == NPTPAGE) {
    printf("vm: page-table pool exhausted\n");
    for(;;) ;
  }
  p = ptpool[ptused++];
  memset(p, 0, PGSIZE);   // 注意，从ptpool分配页的时候要将该页清零
  return p;
}

// 遍历三级页表，返回va对应的pte表项
// alloc为1，则遍历的过程中分配所需中间页表；alloc为0的话不分配
static uint64 *
walk(uint64 *pagetable, uint64 va, int alloc)
{
  int level;
  if(va >= MAXVA)
    return 0;
  for(level = 2; level > 0; level--) {
    uint64 *pte = &pagetable[PX(level, va)];
    if(*pte & PTE_V) {
      if(*pte & (PTE_R | PTE_W | PTE_X))
        return 0;
      pagetable = (uint64 *)PTE2PA(*pte);
    } else {
      if(!alloc)
        return 0;
      pagetable = ptalloc();
      *pte = PA2PTE(pagetable) | PTE_V;
    }
  }
  return &pagetable[PX(0, va)];
}

// 映射一段连续地址，成功返回0；失败返回-1
static int
mappages(uint64 *pagetable, uint64 va, uint64 pa, uint64 size, int perm)
{
  uint64 a = PGROUNDDOWN(va);
  uint64 last = PGROUNDDOWN(va + size - 1);
  for(;;) {
    uint64 *pte = walk(pagetable, a, 1);
    if(pte == 0 || (*pte & PTE_V))
      return -1;
    *pte = PA2PTE(pa) | perm | PTE_V;
    if(a == last)
      break;
    a += PGSIZE;
    pa += PGSIZE;
  }
  return 0;
}

// 遍历三级页表，返回va对应的pa
// 与walk区分开来，一个返回的是pte，一个返回的是pa
uint64
walkaddr(uint64 *pagetable, uint64 va)
{
  uint64 *pte = walk(pagetable, va, 0);
  if(pte == 0 || !(*pte & PTE_V) || !(*pte & PTE_U))
    return 0;
  return PTE2PA(*pte) + (va & (PGSIZE - 1));
}

// 创建用户页表
uint64 *
uvmcreate(void)
{
  return ptalloc();
}

// 初始化user的地址空间
// 作用：将user镜像(mem)，trapframe(tf),trampoline映射到对应的虚拟地址空间
int
uvmsetup(uint64 *pagetable, uint64 mem, uint64 tf)
{
  if(mappages(pagetable, 0, mem, USERMEM_SIZE,
              PTE_R | PTE_W | PTE_X | PTE_U) < 0)
    return -1;
  if(mappages(pagetable, TRAPFRAME, tf, PGSIZE, PTE_R | PTE_W) < 0)
    return -1;
  if(mappages(pagetable, TRAMPOLINE, (uint64)trampoline, PGSIZE,
              PTE_R | PTE_X) < 0)
    return -1;
  return 0;
}

// 初始化kernel的地址空间
// 作用：恒等映射MMIO地址和以kernel_base开头的可用的RAM(限制为1GB)，
// 映射trampoline页，并且将satp设置为kernel_pagetable
void
vm_init(void)
{
  kernel_pagetable = ptalloc();

  /* 1 GiB leaves cover all low MMIO and the RAM range used by this lab. */
  // 这里的kernel_pagetable并未采用mappages级三级映射的方式而是直接在第一级页表对应的pte写入ppn与perm（作为leaf pte）
  // 这在SV39分页机制中依然是合法的，映射了1GB的空间（9 + 9 + 12 = 30位）
  kernel_pagetable[PX(2, 0)] = PA2PTE(0) | PTE_R | PTE_W | PTE_X | PTE_V;
  kernel_pagetable[PX(2, KERNBASE)] = PA2PTE(KERNBASE) |
      PTE_R | PTE_W | PTE_X | PTE_V;
  if(mappages(kernel_pagetable, TRAMPOLINE, (uint64)trampoline, PGSIZE,
              PTE_R | PTE_X) < 0) {
    printf("vm: trampoline map failed\n");
    for(;;) ;
  }
  w_satp(MAKE_SATP(kernel_pagetable));
  sfence_vma();
}
