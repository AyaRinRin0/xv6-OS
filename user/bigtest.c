// lab6 自编综合测试：跨 12 KB 一级间接块的大文件读写，
// 并通过反复 O_TRUNC/写满/unlink 验证 itrunc 的块回收（位图不泄漏）。
#include "kernel/types.h"
#include "kernel/fcntl.h"
#include "user/user.h"

#define BLKS   13
#define BSZ    1024
#define TOTAL  (BLKS * BSZ)   // 13312 字节：12 个直接块 + 1 个间接块
#define ROUNDS 160            // 160*13 = 2080 块 > 数据区 1948 块；泄漏必然 OOM

static char wbuf[TOTAL];
static char rbuf[TOTAL];

int
main(void)
{
  for(int round = 0; round < ROUNDS; round++){
    int fd = open("bigtest.tmp", O_CREATE | O_RDWR | O_TRUNC);
    if(fd < 0){
      printf("T6 FAIL: open round %d\n", round);
      exit(1);
    }

    for(int i = 0; i < TOTAL; i++)
      wbuf[i] = (char)(round * 7 + i);
    if(write(fd, wbuf, TOTAL) != TOTAL){
      printf("T6 FAIL: write round %d\n", round);
      exit(1);
    }
    close(fd);

    fd = open("bigtest.tmp", O_RDONLY);
    if(fd < 0){
      printf("T6 FAIL: reopen round %d\n", round);
      exit(1);
    }
    int got = 0;
    while(got < TOTAL){
      int n = read(fd, rbuf + got, TOTAL - got);
      if(n <= 0)
        break;
      got += n;
    }
    close(fd);
    if(got != TOTAL){
      printf("T6 FAIL: short read round %d (%d/%d)\n", round, got, TOTAL);
      exit(1);
    }
    for(int i = 0; i < TOTAL; i++){
      if(rbuf[i] != (char)(round * 7 + i)){
        printf("T6 FAIL: data mismatch round %d at %d\n", round, i);
        exit(1);
      }
    }

    if(unlink("bigtest.tmp") < 0){
      printf("T6 FAIL: unlink round %d\n", round);
      exit(1);
    }
  }

  printf("T6 PASS: %d blks (indirect) rw + unlink reclaim (%d rounds)\n",
         BLKS, ROUNDS);
  exit(0);
}
