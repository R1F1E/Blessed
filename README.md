# Blessed

[English](README.en.md) · [使用手册](docs/guide.md) · [六个预设](Presets/) · [从源码构建](docs/development.md#编译)

**Blessed** 是为现代重型吉他手开发的一款双效果链吉他效果器。

- **WORM · 专为极端降弦设计的高增益失真**
- **SHEEP · 尼龙弦模拟**

同时满足录音后期需求（VST3 插件或 AU 插件）和练琴需求（Standalone）。
独立版默认开启低延迟监听，下次启动会记住音频设备和通道。

| WORM | SHEEP |
| :---: | :---: |
| [![WORM 高增益箱头与实时频谱](docs/WORM.png)](docs/WORM.png) | [![SHEEP 尼龙弦模型与均衡曲线](docs/SHEEP.png)](docs/SHEEP.png) |

## WORM · 高增益箱头

| 模块 | 怎么调 |
| :--- | :--- |
| **SHAPE** · 低频与噪声门 | **CHUG** 收紧拨弦瞬间的低频，**FREQ** 决定收紧的频率范围。**LOW DIRT** 混入低频失真，**GATE** 设置噪声门的阈值。 |
| **PITCH** · 移调 | **WHAMMY** 整体升降音高。**THICKEN** 在原音下叠加低八度，打开 **PARALLEL** 可让低八度单独经过箱头。这里的 **HI CUT** 只削减低八度的高频。 |
| **AMP / TONE** · 箱头与音调 | **DRIVE** 控制前级失真量。**LOW** 调闷音的重量，**MID** 调琴声的厚度，**HIGH** 调和弦的颗粒感。**PRESENCE** 影响拨片触弦时的锐度和延音的亮度。 |
| **CAB IR** · 箱体 | 选择内置箱体，或拖入自己的箱体脉冲响应（IR）。外部 IR 会随预设或宿主工程保存。使用其他箱体插件时可以关闭这一模块。 |
| **LO-FI / LO CUT / HI CUT** · 输出音色 | **LO-FI** 做出类似收音机的窄频音色。主输出的 **LO CUT** 削减低频轰鸣，**HI CUT** 削减失真高频的毛刺。 |
| **MATCH** · 音色匹配 | **DI PROFILE** 在进入箱头前校正拾音器干声。**REFERENCE** 分析一段单独的吉他湿声，让当前音色的频率分布向它靠近。用 **BEFORE / AFTER** 对比匹配前后的变化。 |

## SHEEP · 尼龙弦模拟

| 模块 | 怎么调 |
| :--- | :--- |
| **MODEL** · 尼龙弦与琴体 | **NYLON** 在拾音器原声和尼龙弦模拟之间混合。**BODY** 调琴体共鸣，**SOFTEN** 柔化拨弦起音。**BLEND** 只影响模拟部分，推高会逐渐突出明亮的琴桥声。 |
| **TONE** · 音调 | **LOW** 调低弦的圆润度，**MID** 调中频厚度，**HIGH** 调拨弦清晰度，**PRESENCE** 调高频泛音。 |
| **COMP** · 压缩 | 用门限和压缩比控制重拨时的音量峰值。放慢起压速度能保留更多拨弦细节，释放时间决定音量恢复的快慢。 |
| **CHORUS** · 合唱 | 给持续音加上轻微的音高起伏。速率和深度控制起伏的快慢与幅度，宽度控制左右声道的展开程度。 |
| **REVERB** · 混响 | 用预延时把拨弦声和混响错开，让分解和弦的起音更清楚。用 **DECAY** 调尾音长度，再调混响的明暗和宽度。 |

## 两种模式共用的功能

- **TUNER / AUTO GAIN**　先调弦，再点 **AUTO GAIN**，用正常演奏中最大的力度弹 3 秒。Blessed 会把输入峰值调到约 −12 dBFS。
- **DOUBLE**　在立体声输出下拓宽单轨吉他，低频主要留在中央。可选 6、12 或 24 ms，从 12 ms 开始试听。
- **SPECTRUM / EQ**　演奏时看输出频谱，停下来也能用 **EQ** 查看音调曲线。WORM 还可以用 **MATCH EQ** 单独查看匹配曲线。
- **A/B 与预设**　把两套音色分别放进 A 和 B，用 **OUT** 调到听起来一样响再切换。保存宿主工程可保留两套设置，**SAVE** 将当前一套导出为 `.blessed` 预设。

[安装与录音](docs/guide.md#安装与录音) · [参数演示动图](docs/media/controls.gif) · [更新记录](CHANGELOG.md) · [反馈问题](https://github.com/R1F1E/Blessed/issues/new/choose) · [参与开发](CONTRIBUTING.md) · [AGPL-3.0-only](LICENSE) · [第三方声明](THIRD_PARTY_NOTICES.md)
