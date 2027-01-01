# 第三方依赖 / Third-party notices

[Blessed 的许可](LICENSE)覆盖本项目自有内容。下表列出构建与验证所用的外部组件。发布二进制时还需按实际构建附上组件要求的许可和声明。

The [Blessed license](LICENSE) covers the project’s own work. Check the exact dependencies in a build and include their required license texts and notices with any binary distribution.

| 组件 / Component | 用途和来源 / Use and source |
| --- | --- |
| [JUCE 8.0.8](https://github.com/juce-framework/JUCE/tree/8.0.8) | CMake 默认获取的音频与界面框架。The open-source build uses the AGPLv3 option. See [JUCE’s license and component list](https://github.com/juce-framework/JUCE/blob/8.0.8/LICENSE.md), including the bundled VST3 and Audio Unit SDKs. |
| [Steinberg ASIO SDK](https://www.steinberg.net/developers/) | 可选 Windows 驱动支持，仓库不含 SDK。Optional, supplied locally. Check the terms for the specific SDK version before redistribution. Windows CI builds without it. |
| [NumPy](https://numpy.org/license.html), [SciPy](https://scipy.org/), [Pedalboard](https://github.com/spotify/pedalboard), [PyTorch](https://pytorch.org/) | 校准、离线测量或拟合工具。These tools run outside the plug-in. See the [engineering notes](开发笔记.md). |
| [pluginval](https://github.com/Tracktion/pluginval) | 用于插件验证的独立工具。External plug-in validation tool. |

参照插件及其授权由使用者自行准备。测试资料中的厂商及产品名用于说明比较条件。首页试听取自合成信号和 Blessed 自带预设。

Reference plug-ins require separate installation and authorization. Product names identify comparison conditions. The README audio uses a synthetic test signal and Blessed factory presets.
