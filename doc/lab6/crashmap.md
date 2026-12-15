# lab6 受控断电恢复状态表（crashmap）

> 学号 2024302111419；`LAB6_LOG_BLOCKS = 35`，`LAB6_BUF_SLOTS = 11`，替换策略 LFU。
> 验证方式：`sh> crashtest <0..5>` 触发整机热复位，重启后 `sh> cat crashfile` 核对内容。

## 1. 恢复状态矩阵

| Stage | 注入位置（log.c） | 复位时日志头 | 重启恢复动作 | crashfile 期望/实测 |
|---|---|---|---|---|
| 0 | `begin_op()` 之前（`sys_crash_at(0)` 立即复位） | n = 0（上一笔已提交事务已清零） | `read_head` 得 n=0，无重放；`write_head` 再清零 | `OLD-CONTENT` ✅ |
| 1 | `write_log()` 写完前一半日志数据块时 | n = 0（提交头未写） | 无重放；清零日志头 | `OLD-CONTENT` ✅ |
| 2 | `write_log()` 全部完成、`write_head()` 之前 | n = 0 | 无重放；清零日志头 | `OLD-CONTENT` ✅ |
| 3 | `write_head()` 提交头 n>0 落盘后、`install_trans()` 前 | n > 0 | `install_trans(1)` 重放全部日志块，`write_head` 清零 | `STAGE-3-COMMITTED` ✅ |
| 4 | `install_trans(0)` 写完前一半原位块时 | n > 0 | 重放全部日志块（已安装的块重复写，幂等） | `STAGE-4-COMMITTED` ✅ |
| 5 | `install_trans(0)` 全部完成、清零日志头之前 | n > 0 | 重放全部日志块后清零 | `STAGE-5-COMMITTED` ✅ |

## 2. 幂等性来源

- 提交点位于 `commit()` 中的 `write_head()`：该行把 `log.lh.n > 0` 与块号表写入
  日志头块。头块落盘之前，home block 从未被改动，旧内容完整保留。
- 头块落盘之后，`install_trans` 只是把日志数据区的完整 `BSIZE` 块内容覆盖到
  `log.lh.block[i]` 指定的原位块。同一批内容重复安装结果不变，因此 Stage 4
  的半途断电与 Stage 3/5 的完整状态走同一条重放路径。
- `recover_from_log()` 在重放完成后把日志头清零，后续重启不会再重放同一事务。

## 3. 复现脚本

```sh
# 每个 stage 均在 sh> 下执行；crashtest 自己会先提交 OLD-CONTENT 基线
for s in 0 1 2 3 4 5; do
  printf 'crashtest %s\n' "$s"
  # 等待 QEMU 热复位并重新出现 sh> 提示符
  printf 'cat crashfile\n'
done
```

> 自动化方式：向 `qemu-system-riscv64 ... -nographic` 的 stdin 依次写入上述命令并
> 在每次复位后等待新的 `sh> ` 提示符即可（本仓库验证时使用管道 + 固定延时）。
