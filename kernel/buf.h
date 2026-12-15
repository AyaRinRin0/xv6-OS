/* lab6 —— 块缓存缓冲区结构（供 bio.c 与预置 virtio_disk.c 共享） */
#ifndef BUF_H
#define BUF_H

#include "types.h"
#include "sleeplock.h"
#include "fs.h"

struct buf {
  int valid;                 // data 中是否为磁盘块的当前内容
  int disk;                  // 1 表示 VirtIO 请求仍在进行（virtio_disk.c 使用）
  int dirty;                 // 1 表示内存内容比磁盘新（log_write 登记）
  uint dev;
  uint blockno;
  uint refcnt;               // 引用计数（>0 时禁止淘汰）
  int pinned;                // bpin 计数（>0 时禁止淘汰，提交前不得原位回写）
  int evicting;              // 脏块淘汰回写期间的占位标记

  // 替换策略元数据（LAB6_REPLACE_POLICY）
  uint last_used;            // LRU/LFU 最近访问时刻
  uint insert_tick;          // FIFO 进入缓存的时刻
  uint freq;                 // LFU 访问频度
  int refbit;                // CLOCK 引用位

  struct sleeplock lock;     // 睡眠锁：保护 data 与块 I/O
  uchar data[BSIZE];
};

#endif
