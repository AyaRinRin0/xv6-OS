#ifndef PARAM_H
#define PARAM_H

#include "course_sid.h"

#define NPROC       64                // maximum number of processes
#define NCPU        8                 // maximum number of CPUs
#define NOFILE      16                // open files per process
#define NFILE       100               // open files per system
#define NINODE      50                // maximum number of active i-nodes
#define NDEV        10                // maximum major device number
#define ROOTDEV     1                 // device number of file system root disk
#define MAXARG      32                // max exec arguments
#define MAXOPBLOCKS 10                // max # of blocks any FS op writes
#define FSSIZE      2000              // size of file system in blocks
#define MAXPATH     128               // maximum file path name
#define USERSTACK   1                 // user stack pages

// lab6：缓存槽位与日志容量由个性化参数唯一决定。
// LAB6_BUF_SLOTS 个缓存槽位；日志区共有 LAB6_LOG_BLOCKS 个数据块
// （另有 1 个日志头块，superblock.nlog = LAB6_LOG_BLOCKS + 1）。
#define NBUF        LAB6_BUF_SLOTS    // size of disk block cache
#define LOGSIZE     LAB6_LOG_BLOCKS   // max data blocks in on-disk log

// 并发事务对缓存固定块（bpin）的预算：
// min(缓存槽位数 - 3, 日志数据块数)。减 3 是给日志读写、超级块/位图等
// 非事务路径预留的周转槽位，保证被事务固定的脏块不会被淘汰。
#define LOG_PIN_CAP ((LAB6_BUF_SLOTS - 3) < LAB6_LOG_BLOCKS ? \
                     (LAB6_BUF_SLOTS - 3) : LAB6_LOG_BLOCKS)

#endif
