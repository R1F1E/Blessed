![Blessed — WORM 高增益箱头与 SHEEP 尼龙弦模拟，Windows 与 macOS，VST3、AU 与独立版](docs/blessed.svg)

[![Build and test](https://github.com/R1F1E/Blessed/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/R1F1E/Blessed/actions/workflows/build.yml)
[![Repository checks](https://github.com/R1F1E/Blessed/actions/workflows/checks.yml/badge.svg?branch=main)](https://github.com/R1F1E/Blessed/actions/workflows/checks.yml)
[![License](https://img.shields.io/badge/license-AGPL--3.0--only-254bfa)](LICENSE)
[![JUCE 8.0.8 and C++17](https://img.shields.io/badge/JUCE_8.0.8-C%2B%2B17-16181d)](CMakeLists.txt)
[![Stars](https://img.shields.io/github/stars/R1F1E/Blessed)](https://github.com/R1F1E/Blessed/stargazers)

<p align="center">
  <a href="docs/development.md#编译"><strong>从源码构建</strong></a> &nbsp;·&nbsp;
  <a href="CHANGELOG.md">更新记录</a> &nbsp;·&nbsp;
  <a href="docs/guide.md">使用手册</a> &nbsp;·&nbsp;
  <a href="https://github.com/users/R1F1E/projects/1">开发看板</a> &nbsp;·&nbsp;
  <a href="README.en.md">English</a>
</p>

**Blessed** 是 Borderline Personality 开发的双模式电吉他效果器。录一条干声（DI），就能在 **WORM** 紧实的高增益失真和 **SHEEP** 柔和的尼龙弦音色之间切换。两种模式各自保留设置，交叉淡化时间约为 22 ms。

<table>
  <tr>
    <th align="left" width="50%">WORM · 高增益箱头</th>
    <th align="left" width="50%">SHEEP · 尼龙弦模拟</th>
  </tr>
  <tr>
    <td><a href="docs/WORM.png"><img src="docs/WORM.png" alt="WORM 面板，DRIVE 设为 65%，右侧显示实时频谱"></a></td>
    <td><a href="docs/SHEEP.png"><img src="docs/SHEEP.png" alt="SHEEP 面板，NYLON 设为 80%，右侧显示 EQ 响应"></a></td>
  </tr>
  <tr>
    <td valign="top"><strong>DRIVE</strong> 控制前级饱和度。LOW、MID、HIGH 互相作用，PRESENCE 随拨弦力度改变高频反馈。用 WARM 选取一个频段，推高 DEPTH 增加暖饱和。</td>
    <td valign="top"><strong>NYLON</strong> 在拾音器原声和尼龙弦模拟之间连续混合。BODY 调节琴体共鸣，SOFTEN 柔化起音，BLEND 加入琴桥声。后级配有压缩、合唱和混响。</td>
  </tr>
</table>

## 试听同一输入下的两种音色

[干声](docs/media/dry.wav) · [WORM · SPLIT - Rhythm](docs/media/worm.wav) · [SHEEP · Sheep - Bare](docs/media/sheep.wav)

每段 WAV 长 4 秒。先听前两次拨弦的起音，再听第三次的尾音。三段使用同一组合成拨弦测试信号，后两段由 Blessed 1.5.6 开发版实际处理，采样率 48 kHz，缓冲 64 帧。已按均方根电平配平，建议从小音量开始。

<details>
<summary>查看 DRIVE 和 NYLON 从 20% 调到 92% 的操作动图</summary>

![WORM 和 SHEEP 参数调节演示](docs/media/controls.gif)

</details>

## 快速开始

**macOS** 支持独立版、Audio Unit 和 VST3，可构建 Apple Silicon 与 Intel 双架构版本。参阅 [Mac 构建与打包](docs/development.md#macos) 和 [安装与录音](docs/guide.md#macos)。

**Windows x64**

先按 [Windows 构建指南](docs/development.md#windows-x64) 编译。默认构建无需 ASIO SDK。

- **独立版**　运行 `Release/Blessed.exe`。在 **Options → Audio/MIDI Settings** 选择音频设备和输入输出通道，再从左下角选择吉他接入的物理端口。下次启动会恢复这套设置。
- **VST3**　把 `build/FjordAmp_artefacts/Release/VST3` 中的整个 `Blessed.vst3` 文件夹复制到 `%LOCALAPPDATA%\Programs\Common\VST3`。在宿主中重新扫描插件，把 **Blessed** 插到吉他轨并开启监听。

将 `Presets` 里的预设拖到面板上，点击 **AUTO GAIN**，用演奏时最大的力度弹 3 秒。插件会以 −12 dBFS 峰值为目标调整输入增益。要用一把吉他做出左右声场，启用立体声输出，再打开 **DOUBLE**，从 12 ms 开始试听。

## 用同一段演奏对比音色

循环播放一段包含闷音和开放和弦的 DI。选 **A** 载入第一份预设，再选 **B** 载入第二份。用 **OUT** 把两边调到听起来一样响，按 **A / B** 切换。保存宿主工程可以同时记住两栏，**SAVE** 将当前栏写成一份 `.blessed` 预设。

| 想听的变化 | A | B |
| :--- | :--- | :--- |
| 右手起音与闷音厚度 | SPLIT - Rhythm | SPLIT - Crush |
| 合唱带来的宽度与长混响的尾音 | Sheep - Bloom | Sheep - Halo |
| 同一组和弦从高增益切到尼龙弦 | Dark Match | Sheep - Bare |

**SPECTRUM** 显示实际输出的频谱。停下演奏，切到 **EQ** 也能看到音调推子的响应。WORM 的 **PROFILES** 可以单独查看参考音色或输入干声的校正曲线。

[六个预设](Presets/) · [箱头与箱体](docs/guide.md#worm) · [尼龙弦混合](docs/guide.md#sheep) · [频段饱和](docs/guide.md#warm) · [匹配参考吉他](docs/guide.md#profiles) · [保存 A/B 音色](docs/guide.md#预设与对比)

## 开发与验证

Blessed 采用 **C++17** 和 **JUCE 8.0.8**，向宿主公开 69 个参数。开发版的 **Low Latency** 在独立版默认开启，在 AU 和 VST3 中可按实例开启。48 kHz 下，普通演奏、降调和单独使用 THICKEN 的基础延迟为 **59 点（1.23 ms）**，升调为 **190 点（3.96 ms）**。关闭低延迟可固定为 **371 点（7.73 ms）**。移调起音随音程和输入变化，实际监听还需计入声卡、驱动和宿主。

v1.5.4 通过了 **pluginval 严格度 10** 验证。与 v1.5.3 的 926 组 VST3 对照测试覆盖 7 种采样率，输出逐采样一致。

[从源码编译](docs/development.md#编译) · [版本验证](docs/development.md#版本验证) · [实时性能](docs/development.md#实时性能) · [源码索引](docs/development.md#源码索引)

## 反馈与参与

[报告故障、建议功能或提问](https://github.com/R1F1E/Blessed/issues/new/choose) · [提交第一个 PR](CONTRIBUTING.md) · [构建状态](https://github.com/R1F1E/Blessed/actions/workflows/build.yml) · [安全报告](SECURITY.md)

反馈爆音、延迟或预设恢复问题时，请附上版本、宿主或独立版、采样率、缓冲大小和最短复现步骤。能用内置预设复现的话，写出预设名就好。

[社区问答](https://github.com/R1F1E/Blessed/discussions/categories/q-a) · [分享预设](https://github.com/R1F1E/Blessed/discussions/categories/show-and-tell) · [路线图](ROADMAP.md) · [参与讨论](https://github.com/R1F1E/Blessed/discussions/categories/ideas) · [行为准则](CODE_OF_CONDUCT.md) · [第三方声明](THIRD_PARTY_NOTICES.md)

## 开源许可

Blessed 的源码、文档、自有界面素材、预设和校准数据按 [GNU Affero 通用公共许可证第 3 版](LICENSE)（仅此版本，`AGPL-3.0-only`）发布。欢迎按许可使用、修改和再分发。

[JUCE 8.0.8](https://github.com/juce-framework/JUCE/blob/8.0.8/LICENSE.md) 和可选的 ASIO SDK 等第三方依赖各自适用其许可。分发二进制文件前，请核对[发布检查单](docs/releasing.md)。
