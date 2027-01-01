# Blessed 发布检查单

每次从拟发布的同一提交构建并验证。以下步骤由维护者执行，推送分支或标签不会自动发布。

## 确定版本与内容

- [ ] 确认 [CMake 工程版本](../CMakeLists.txt)、拟用标签 `vX.Y.Z`、包名和双语首页一致。已有版本保留原标签和文件。
- [ ] 核对合并的 PR 分类。标题带 `!` 的改动写清影响和迁移步骤，纯内部改动可加 `skip-changelog`。
- [ ] 在 [Build and test](https://github.com/R1F1E/Blessed/actions/workflows/build.yml) 查看或手动运行候选提交的完整检查，确认两平台的 Processor 都通过。

## 验证实际交付包

- [ ] 在发布包中附上 [AGPLv3 许可全文](../LICENSE)及所需的第三方声明。提供与该二进制版本完全对应的源码、构建脚本和说明，在下载处标明获取方式。核对 JUCE、插件格式 SDK 和其他依赖的再分发条件。
- [ ] Windows 版默认不含 ASIO。如需启用，先确认所用 SDK 允许按本项目许可分发，再准备 ASIO SDK。从干净目录运行 `.\build.ps1 -AmpOnly -Test`。用实际声卡检查输入选择、左右声道、重启恢复。CI 未配置 ASIO。
- [ ] 用宿主重新扫描完整的 `Blessed.vst3`，运行 pluginval 严格度 10。比较上个版本的参数 ID、顺序和自动化。打开旧工程，核对两种模式、A/B、厂商预设、自定义 IR 和延迟补偿。
- [ ] 以相同 DI、增益与缓冲做回归对比。记录实际测过的系统、采样率、输出差异和性能。参考[历史验证](development.md#版本验证)，每次发布填写当次结果。
- [ ] 将 Windows 独立版、完整的 `VST3/Blessed.vst3` 目录和 `Presets` 打包。不要拿 `Release/Blessed.vst3` 单文件替代插件包。解压到空目录重新验证。
- [ ] 对最终压缩包计算 SHA-256，例如 `Get-FileHash .\Blessed-X.Y.Z-Win64.zip -Algorithm SHA256`，将文件名、校验值和安装说明写入草稿。

## 发布与回查

- [ ] 在 GitHub Releases 创建草稿，确认标签指向测试过的提交，选择上一正式版，点击 **Generate release notes**。按[发布分类](../.github/release.yml)检查遗漏和重复，补充用户能感知的变化及已知限制。
- [ ] 确认附件只包含计划分发的文件。核对版本、平台、签名和校验值后再发布。重新下载、核对 SHA-256，确认下载及对应源码均可匿名访问，再更新中英文首页的下载与版本说明链接。
- [ ] 发现严重回归时，在说明中标明影响和上一可用版本，单独发修复版，保留原有版本的追溯记录。
