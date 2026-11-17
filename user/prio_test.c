// prio_test.c — 策略 9(两级优先级 + 老化)观测程序
//
// 两个纯计算子进程:
//   hi: base_priority = 1(高)
//   lo: base_priority = 0(低)
// 期望:
//   1. 高优先级进程获得明显更多的 CPU;
//   2. 低优先级进程等待 8 tick 后升一级,仍能获得 CPU(不饿死);
//   3. schedstat(-1) 查自身成功,不存在的 pid 返回 -1。

#include "common.h"

#define WINDOWS   6
#define WIN_TICKS 10
#define MARGIN    20

int main(void) {
  int cpu, slice;

  ASSERT(schedstat(-1, &cpu, &slice) == 0, "schedstat(-1) self failed");
  ASSERT(schedstat(9999, &cpu, &slice) == -1, "schedstat invalid pid failed");

  setpriority(1);                    // 父进程高优先级,醒来后尽快采样

  unsigned long dl = deadline_after(WINDOWS * WIN_TICKS + MARGIN);

  int hi = fork();
  if(hi == 0) { setpriority(1); burn_until(dl); exit(0); }
  int lo = fork();
  if(lo == 0) { setpriority(0); burn_until(dl); exit(0); }
  ASSERT(hi > 0 && lo > 0, "fork failed");

  ASSERT(delta_cpu(hi) == 0 && delta_cpu(lo) == 0,
         "schedstat baseline failed");

  int h[WINDOWS], l[WINDOWS];
  for(int w = 0; w < WINDOWS; w++) {
    sleep(WIN_TICKS);
    h[w] = delta_cpu(hi);
    l[w] = delta_cpu(lo);
  }

  kill(hi);
  kill(lo);
  wait(0);
  wait(0);

  int th = 0, tl = 0;
  for(int w = 0; w < WINDOWS; w++) {
    ASSERT(h[w] >= 0 && l[w] >= 0, "child exited during sampling");
    th += h[w];
    tl += l[w];
  }

  printf("RESULT prio_ratio = %d:%d\n", th, tl);
  ASSERT(th + tl > WINDOWS * WIN_TICKS / 2, "too few CPU samples");
  ASSERT(tl > 0, "low priority starved");
  ASSERT(th > tl, "high priority did not dominate");
  ASSERT(l[WINDOWS - 1] > 0, "aging did not give low priority service");

  PASS("priority");
  return 0;
}
