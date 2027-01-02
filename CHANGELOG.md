# Blessed · 更新记录 / Changelog

[源码构建 / Build](docs/development.md#编译) · [版本计划 / Roadmap](ROADMAP.md)

## 开发中 / Unreleased

- WORM 新增 [WARM 频段饱和](docs/guide.md#warm)，原 MATCH 移至 PROFILES。旧预设默认关闭 WARM。
- 独立版默认启用低延迟监听。AU 和 VST3 可逐实例切换，旧工程保留原延迟补偿。[实现与验证](https://github.com/R1F1E/Blessed/pull/2)
- Windows 与 macOS 的构建和处理器测试接入 GitHub Actions。[检查记录](https://github.com/R1F1E/Blessed/actions/workflows/build.yml)
- [开源许可](LICENSE)采用 AGPL-3.0-only。当前提供源码构建。

WORM adds band-selective saturation with WARM. The former MATCH controls are under PROFILES. Low Latency defaults to on in the standalone app. AU and VST3 store the choice per instance and preserve timing in older sessions. Windows and macOS builds run processor tests in CI. Build the current AGPL-3.0-only version from source.

## [v1.5.4](https://github.com/R1F1E/Blessed/tree/v1.5.4) · 历史源码 / Historical source

WORM 共享相同左右输入的箱头计算，SHEEP 并行处理混响反馈。该版通过 pluginval 严格度 10，与 1.5.3 的 926 组 VST3 输出逐采样一致。[历史验证范围](docs/development.md#版本验证)

WORM shares work for identical inputs and SHEEP processes reverb feedback in parallel. The [validation results](docs/development.md#版本验证) apply to this historical version. No installer is offered here.
