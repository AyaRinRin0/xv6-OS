#include "types.h"
#include "riscv.h"
#include "memlayout.h"
#include "proc.h"
#include "vm.h"
#include "defs.h"
#include "course_sid.h"

pagetable_t kernel_pagetable;

extern char etext[];

extern char trampoline[];

extern char kernel_end[];

// ---------------------------------------------------------------------------
// Physical page allocator.
//
// A bitmap (1 = free) replaces the lab2 free list so that the personalised
// allocation order and the memory cap can both be enforced in O(1)/O(n)
// without corrupting a free-list structure on a failed allocation.
//
// Page index 0 is the first page after the kernel image (kernel_end rounded
// up); PHYSTOP is excluded.  LAB3_MEMCAP_DELTA pages are reserved and can
// never be handed out, so the system reports ENOMEM instead of panicking.
// ---------------------------------------------------------------------------
#define NPAGES ((PHYSTOP - KERNBASE) / PGSIZE)
#define PAGE_INDEX(pa) (((uint64)(pa) - managed_start) / PGSIZE)
#define PAGE_ADDR(i)   (managed_start + (uint64)(i) * PGSIZE)

// Global page reference counter
struct ref_stru {
  struct spinlock lock;
  uint cnt[NPAGES];
} ref;

static uint8 freemap[NPAGES / 8];
static uint64 managed_start;   // PGROUNDUP(kernel_end)
static uint64 total_pages;     // managed pages: [managed_start, PHYSTOP)
static uint64 nfree;           // pages currently marked free
static uint64 alloc_hint;      // search start, keeps the chosen order exact

// lab5：kcow_copy_count
static uint64 cow_copy_count;

static int
bit_get(uint64 i)
{
  return (freemap[i / 8] >> (i % 8)) & 1;
}

static void
bit_set(uint64 i)
{
  freemap[i / 8] |= (uint8)(1u << (i % 8));
}

static void
bit_clear(uint64 i)
{
  freemap[i / 8] &= (uint8)~(1u << (i % 8));
}

// initialize available physical pages
// scope: PGROUNDUP(kernel_end) -> PHYSTOP
void
kinit(void)
{
  // init ref spinlock
  initlock(&ref.lock, "ref");

  managed_start = PGROUNDUP((uint64)kernel_end);
  total_pages = (PHYSTOP - managed_start) / PGSIZE;

  if (total_pages <= LAB3_MEMCAP_DELTA)
    panic("kinit: not enough memory");

  memset(freemap, 0, sizeof(freemap));
  for (uint64 i = 0; i < total_pages; i++)
    bit_set(i);

  nfree = total_pages;

  // LAB3_ALLOC_ORDER: 0 = ascending first-fit, 1 = descending,
  // 2 = midpoint-first.  alloc_hint is clamped by the same invariant that
  // kfree maintains below.
  if (LAB3_ALLOC_ORDER == 1)
    alloc_hint = total_pages - 1;
  else
    alloc_hint = 0;
}

static long
find_free_page(void)
{
#if LAB3_ALLOC_ORDER == 0
  // Ascending first-fit: every page below alloc_hint is allocated.
  for (uint64 i = alloc_hint; i < total_pages; i++) {
    if (bit_get(i)) {
      alloc_hint = i + 1;
      return (long)i;
    }
  }
#elif LAB3_ALLOC_ORDER == 1
  // Descending: every page above alloc_hint is allocated.
  for (uint64 i = alloc_hint + 1; i > 0; i--) {
    uint64 idx = i - 1;
    if (bit_get(idx)) {
      alloc_hint = (idx == 0) ? 0 : idx - 1;
      return (long)idx;
    }
  }
#elif LAB3_ALLOC_ORDER == 2
  // Midpoint first, then upward, wrapping to the beginning.
  uint64 mid = total_pages / 2;
  for (uint64 k = 0; k < total_pages; k++) {
    uint64 idx = mid + k;
    if (idx >= total_pages)
      idx -= total_pages;
    if (bit_get(idx))
      return (long)idx;
  }
#endif
  return -1;
}

// alloc a physical page, return the address; 0 means out of memory (the
// reserved LAB3_MEMCAP_DELTA pages are never handed out).
void *
kalloc(void)
{
  long idx;

  // The cap counts every managed page: nfree may never drop below the
  // reserved amount.
  if (nfree <= LAB3_MEMCAP_DELTA)
    return 0;

  idx = find_free_page();
  if (idx < 0)
    return 0;

  bit_clear((uint64)idx);
  nfree--;

  // 置页引用计数为1
  acquire(&ref.lock);
  ref.cnt[idx] = 1;
  release(&ref.lock);

  void *pa = (void *)PAGE_ADDR(idx);
  memset(pa, 5, PGSIZE);   // junk; callers that expose the page must zero it
  return pa;
}

// free a physical page
void
kfree(void *pa)
{
  uint64 a = (uint64)pa;

  if (a % PGSIZE != 0 || a < managed_start || a >= PHYSTOP)
    panic("kfree: invalid page");

  uint64 idx = PAGE_INDEX(a);
  acquire(&ref.lock);
  if (ref.cnt[idx] > 1) {   // 还有人共享，只减计数
    ref.cnt[idx]--;
    release(&ref.lock);
    return;
  }

  ref.cnt[idx] = 0;
  release(&ref.lock);

  if (bit_get(idx))
    panic("kfree: double free");

  memset(pa, 1, PGSIZE);   // junk
  bit_set(idx);
  nfree++;

  // Keep the order hints exact: a page below the ascending hint (or above
  // the descending hint) is now the best candidate.
  if (LAB3_ALLOC_ORDER == 0) {
    if (idx < alloc_hint)
      alloc_hint = idx;
  } else if (LAB3_ALLOC_ORDER == 1) {
    if (idx > alloc_hint)
      alloc_hint = idx;
  }
}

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
      pagetable = kalloc();
      // 新增kalloc后的清零逻辑，kalloc后页内填充的是junk数据
      if (pagetable == 0)
        return 0;
      memset(pagetable, 0, PGSIZE);
      *pte = PA2PTE(pagetable) | PTE_V;
    }
  }
  return &pagetable[PX(0, va)];
}

// 映射一段连续地址，成功返回0；失败返回-1
int mappages(pagetable_t pagetable, uint64 va, uint64 pa, uint64 size, int perm)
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

void kvmmap(pagetable_t kgptbl, uint64 va, uint64 pa, uint64 size, int perm) {
  if (mappages(kgptbl, va, pa, size, perm) != 0) {
    panic("kvmmap");
  }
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

// 创建用户页表，注意需要手动memset
pagetable_t uvmcreate(void)
{
  pagetable_t pt = (pagetable_t)kalloc();

  if (pt == 0) {
    return 0;
  }

  memset(pt, 0, PGSIZE);
  return pt;
}

// Recursively free page-table pages
// All leaf mappings must have been removed
void freewalk(pagetable_t pagetable) {
  // there are 2^9 = 512 PTEs in a page table
  for (int i = 0; i < 512; i++) {
    pte_t pte = pagetable[i];

    // 如果是中间pte
    if ((pte & PTE_V) && (pte & (PTE_R | PTE_W | PTE_X)) == 0) {
      pagetable_t child = (pagetable_t)PTE2PA(pte); // 下一级页表的物理地址
      freewalk(child);
      pagetable[i] = 0;
    } else if (pte & PTE_V) {
      panic("freewalk: leaf");
    }
  }

    kfree((void *)pagetable);
}

// 取消一段虚拟地址与物理地址的映射关系，并选择性释放leaf pte对应的物理页(由do_free决定)
void uvmunmap(pagetable_t pagetable, uint64 va, uint64 npages, int do_free) {
  uint64 a;
  pte_t *pte;

  if ((va % PGSIZE) != 0) {
    panic("uvmunmap: not aligned");
  }

  for (a = va; a < va + npages * PGSIZE; a += PGSIZE) {
    if ((pte = walk(pagetable, a, 0)) == 0) // leaf pte allocated?
      continue;
    if ((*pte & PTE_V) == 0) // has physical page been allocated?
      continue;
    if (do_free) {
      kfree((void *)PTE2PA(*pte));
    }

    *pte = 0;
  }
}

// 释放用户内存分配的物理页，同时释放walk过程分配的中间页表
void uvmfree(pagetable_t pagetable, uint64 sz) {
  if (sz > 0) {
    uvmunmap(pagetable, 0, sz / PGSIZE, 1);
  }

  freewalk(pagetable);
}

// return 0 on success, -1 on failure
int uvmcopy(pagetable_t old, pagetable_t new, uint64 sz) {
  pte_t *pte;
  uint64 pa, i;
  uint flags;
  uint cflags;

  for (i = 0; i < sz; i += PGSIZE) {
    if ((pte = walk(old, i, 0)) == 0) // leaf pte has not been alloacted
      continue;
    if ((*pte & PTE_V) == 0)  // physical page has not been allocated
      continue;

    pa = PTE2PA(*pte);
    flags = PTE_FLAGS(*pte);
    cflags = flags;

    if (flags & PTE_W)  // 可写页才转COW
      cflags = (flags & ~PTE_W) | PTE_COW;

    if (mappages(new, i, pa, PGSIZE, cflags) < 0)
      goto err;

    *pte = PA2PTE(pa) | cflags;  // 父进程也降为只读 + COW

    acquire(&ref.lock);
    ref.cnt[PAGE_INDEX(pa)]++;
    release(&ref.lock);
  }

  return 0;

  err:
    uvmunmap(new, 0, i / PGSIZE, 1);
    return -1;
}


// ---------------------------------------------------------------------------
// dump_pagetable: observation interface required by the lab3 ABI.
//
//   DUMP-PAGETABLE begin
//   L2   va=0x.. pa=0x.. perm=----
//   L1   va=0x.. pa=0x.. perm=----
//   LEAF va=0x.. pa=0x.. perm=rwxu
//   DUMP-PAGETABLE end
//
// perm is always four characters in R/W/X/U order; '-' means the bit is
// clear.  A level-0 valid entry is a leaf by position (not by permission
// bits), which is what lets a permission-less guard page show up as LEAF.
// ---------------------------------------------------------------------------
static void
dump_perm(pte_t pte)
{
  consputc((pte & PTE_R) ? 'r' : '-');
  consputc((pte & PTE_W) ? 'w' : '-');
  consputc((pte & PTE_X) ? 'x' : '-');
  consputc((pte & PTE_U) ? 'u' : '-');
}

static void
dump_level(pagetable_t pt, int level, uint64 base)
{
  for (int i = 0; i < 512; i++) {
    pte_t pte = pt[i];
    if ((pte & PTE_V) == 0)
      continue;

    uint64 va = base | ((uint64)i << PXSHIFT(level));

    if (level == 0 || (pte & (PTE_R | PTE_W | PTE_X))) {
      printf("LEAF va=0x%lx pa=0x%lx perm=", va, PTE2PA(pte));
      dump_perm(pte);
      printf("\n");
    } else {
      printf("L%d va=0x%lx pa=0x%lx perm=", level, va, PTE2PA(pte));
      dump_perm(pte);
      printf("\n");
      dump_level((pagetable_t)PTE2PA(pte), level - 1, va);
    }
  }
}

void
dump_pagetable(pagetable_t pagetable)
{
  printf("DUMP-PAGETABLE begin\n");
  dump_level(pagetable, 2, 0);
  printf("DUMP-PAGETABLE end\n");
}

pagetable_t kvmmake(void) {
  pagetable_t kpgtbl;

  kpgtbl = (pagetable_t)kalloc();
  if (kpgtbl == 0)
    panic("kvmmake: kalloc");
  memset(kpgtbl, 0, PGSIZE); // kalloc后注意清零

  // uart registers
  kvmmap(kpgtbl, UART0, UART0, PGSIZE, PTE_R | PTE_W);

  // virtio mmio disk interface
  kvmmap(kpgtbl, VIRTIO0, VIRTIO0, PGSIZE, PTE_R | PTE_W);

  // lab6：QEMU virt 的 SiFive test 设备（0x100000），crash_at() 向其写
  // 复位魔数触发整机热复位。必须在恒等映射中，否则断电注入会 fault。
  kvmmap(kpgtbl, 0x100000L, 0x100000L, PGSIZE, PTE_R | PTE_W);

  // PLIC
  kvmmap(kpgtbl, PLIC, PLIC, 0x4000000, PTE_R | PTE_W);

  // map kernel text executable and read-only
  kvmmap(kpgtbl, KERNBASE, KERNBASE, (uint64)etext - KERNBASE, PTE_R | PTE_X);

  // map kernel data and the physical RAM we'll make use of
  kvmmap(kpgtbl, (uint64)etext, (uint64)etext, PHYSTOP - (uint64)etext, PTE_R | PTE_W);

  // map the trampoline for trap entry/exit to
  // the highest virtual address in the kernel
  kvmmap(kpgtbl, TRAMPOLINE, (uint64)trampoline, PGSIZE, PTE_R | PTE_X);

  // allocte and map a kernel stack for each process
  proc_mapstacks(kpgtbl);

  return kpgtbl;
}

// 初始化kernel的地址空间
// 作s用：恒等映射MMIO地址和以kernel_base开头的可用的RAM(限制为1GB)，
// 映射trampoline页，并且将satp设置为kernel_pagetable
void
kvminit(void)
{
  kernel_pagetable = kvmmake();
}

void kvminithart() {
  sfence_vma();

  w_satp(MAKE_SATP(kernel_pagetable));

  sfence_vma();
}

// Copy from kernel to user.
// Copy len bytes from src to virtual address dstva in a given page table.
// psz is the end of the process's mapped user address range (p->sz).
// Return 0 on success, -1 on error.
int copyout(pagetable_t pagetable, uint64 psz, uint64 dstva, char *src, uint64 len)
{
  uint64 n, va0, pa0;
  pte_t *pte;

  if (len > 0 && dstva + len < dstva)
    return -1;                      // address overflow

  while (len > 0) {
    va0 = PGROUNDDOWN(dstva);
    if (va0 >= MAXVA || va0 >= psz)
      return -1;                    // kernel space or beyond the process

    pa0 = walkaddr(pagetable, va0);
    if (pa0 == 0) {
      // 目前版本暂未实现lazy_alloc
      // if ((pa0 = vmfault(pagetable, psz, va0, 0)) == 0) {
      //   return -1;
      // }
      return -1;
    }

    pte = walk(pagetable, va0, 0);
    if (pte == 0)
      return -1;
    // 只读页：text/guard 这类真只读页拒绝；COW 页先做写时复制再写。
    if ((*pte & PTE_W) == 0) {
      if (!cow_page(pagetable, va0))
        return -1;
      if (cow_alloc(pagetable, va0) < 0)
        return -1;
      pa0 = walkaddr(pagetable, va0);   // 可能换了物理页，重取
      if (pa0 == 0)
        return -1;
    }

    n = PGSIZE - (dstva - va0);
    if (n > len)
      n = len;
    memmove((void *)(pa0 + (dstva - va0)), src, n);

    len -= n;
    src += n;
    dstva = va0 + PGSIZE;
  }
  return 0;
}

// Copy from user to kernel.
// Copy len bytes to dst from virtual address srcva in a given page table.
// Return 0 on success, -1 on error.
int copyin(pagetable_t pagetable, uint64 psz, char *dst, uint64 srcva, uint64 len)
{
  uint64 n, va0, pa0;

  if (len > 0 && srcva + len < srcva)
    return -1;                      // address overflow

  while (len > 0) {
    va0 = PGROUNDDOWN(srcva);
    if (va0 >= MAXVA || va0 >= psz)
      return -1;                    // kernel space or beyond the process

    pa0 = walkaddr(pagetable, va0);
    if (pa0 == 0) {
      // 目前版本暂未实现lazy_alloc
      // if ((pa0 = vmfault(pagetable, psz, va0, 1)) == 0) {
      //   return -1;
      // }
      return -1;
    }

    n = PGSIZE - (srcva - va0);
    if (n > len)
      n = len;
    memmove(dst, (void *)(pa0 + (srcva - va0)), n);

    len -= n;
    dst += n;
    srcva = va0 + PGSIZE;
  }
  return 0;
}

// Copy a null-terminated string from user to kernel
// Copy bytes to dst from virtual address srcva in a given page table,
// until a '\0', or max.
// Return 0 on success, -1 on error
int copyinstr(pagetable_t pagetable, uint64 psz, char *dst, uint64 srcva, uint64 max) {
  uint64 n, va0, pa0;
  int got_null = 0;

  while (got_null == 0 && max > 0) {
    va0 = PGROUNDDOWN(srcva);
    if (va0 >= MAXVA || va0 >= psz)
      return -1;                    // kernel space or beyond the process

    pa0 = walkaddr(pagetable, va0);

    if (pa0 == 0) {
      return -1;
    }

    n = PGSIZE - (srcva - va0);
    if (n > max)
      n = max;

    char *p = (char *)(pa0 + (srcva - va0));
    while (n > 0) {
      if (*p == '\0') {
        *dst = '\0';
        got_null = 1;
        break;
      } else {
        *dst = *p;
      }
        n--;
        max--;
        p++;
        dst++;
      }

    srcva = va0 + PGSIZE;
  }

  if (got_null) {
    return 0;
  } else {
    return -1;
  }
}

// cow_alloc
// Return 0 on success, -1 on error
int cow_alloc(pagetable_t pt, uint64 va) {
  pte_t* pte = walk(pt, va, 0); // 由于cow_alloc在cow_page成功后调用，故此时pte一定不为0
  if (pte == 0 || (*pte & PTE_V) == 0)
    return -1;

  uint64 old_pa = PTE2PA(*pte);
  uint64 flags = PTE_FLAGS(*pte);
  uint64 idx = PAGE_INDEX(old_pa);

  acquire(&ref.lock);
  // 如果共享计数为1，清掉PTE_COW位，不需要分配新页
  if (ref.cnt[idx] == 1) {
    *pte = PA2PTE(old_pa) | ((flags & ~PTE_COW) | PTE_W);

    release(&ref.lock);
    return 0;
  }
  release(&ref.lock);

  uint64 new_pa = (uint64)kalloc();
  if (new_pa == 0) {
    return -1;
  }

  // 将旧页copy到新页
  memmove((void *)new_pa, (void *)old_pa, PGSIZE);
  *pte = PA2PTE(new_pa) | ((flags & ~PTE_COW) | PTE_W);

  acquire(&ref.lock);
  cow_copy_count++;
  ref.cnt[idx]--;   //本进程放弃旧页
  release(&ref.lock);

  return 0;
}

// 判断一个页是否是COW page，是的话返回1，不是的话返回0
int cow_page(pagetable_t pt, uint64 va) {
  pte_t *pte = walk(pt, va, 0);

  if (pte && (*pte & PTE_V) && (*pte & PTE_U) && (*pte & PTE_COW))
    return 1;

  return 0;
}

void kref_inc(uint64 pa) {
  acquire(&ref.lock);

  int idx = PAGE_INDEX(pa);
  ref.cnt[idx]++;

  release(&ref.lock);
}

int kref_get(uint64 pa) {
  int idx = PAGE_INDEX(pa);

  return ref.cnt[idx];
}

// 统计累计 COW 拷贝次数
int kcow_copy_count(void) {
  return cow_copy_count;
}

// 统计 refcnt > 1 的页数
int kshared_count(void) {
  struct proc *p = myproc();

  uint64 sz = p->sz;
  int ans = 0;

  uint64 pa;
  for (int i = 0; i < sz; i += PGSIZE) {
    if ((pa = walkaddr(p->pagetable, i)) == 0)
      continue;

    if (kref_get(pa) > 1)
      ans += 1;
  }

  return ans;
}