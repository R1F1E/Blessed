# Blessed · 开发看板 / Roadmap

[实时看板 / Project board](https://github.com/users/R1F1E/projects/1) · [当前里程碑 / Milestones](https://github.com/R1F1E/Blessed/milestones) · [讨论想法 / Ideas](https://github.com/R1F1E/Blessed/discussions/categories/ideas) · [已完成 / Changelog](CHANGELOG.md)

## [v1.5.6](https://github.com/R1F1E/Blessed/milestone/1)

| 已进入主分支 / Landed | 待验证 / Verify | 发布前 / Before release |
| --- | --- | --- |
| [独立版、AU 和 VST3 低延迟监听](https://github.com/R1F1E/Blessed/pull/2) | [移调和低八度](https://github.com/R1F1E/Blessed/pull/3)在持续音上切换时的衔接、64 帧缓冲下的表现 | 用同一版本核对宿主延迟补偿、旧工程恢复、双平台构建和分发许可 |

Low-latency monitoring has landed. Listen for discontinuities when changing pitch or switching the lower octave on a sustained note. Verify small buffers, host compensation and session recall before packaging. See the [release checklist](docs/releasing.md).

### 原生 Intel Mac 验证 / Native Intel Mac validation

[macOS 15 Intel 构建记录](https://github.com/R1F1E/Blessed/actions/runs/53166769002)中，双架构编译和预设测试通过，处理器测试报 `Shared band convolution mismatch`。相同源码在 Apple Silicon 本机和 Rosetta 下通过。发布 Intel 版前需在原生 Intel Mac 上复核 48/192 kHz 下的差异，确认原因并通过处理器测试。

The universal build succeeded, but the processor comparison failed on a native Intel Mac. Reproduce it with the Intel option in **Build and test** before shipping an Intel build. A passing Rosetta test does not establish native Intel compatibility.

## 候选方向 / Ideas

- 将插件格式验证接入自动化测试，先覆盖 VST3，再验证 macOS AU。Automate plug-in validation for VST3 and AU.
- 用同一输入和固定设备对比处理峰值与音频回归。Compare peak processing time and output using repeatable inputs on the same hardware.

以上是讨论方向，尚未确定发布日期。These ideas have no scheduled release date.
