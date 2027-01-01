# 参与 Blessed

[English](#english) · [反馈问题](https://github.com/R1F1E/Blessed/issues/new/choose) · [开发指南](docs/development.md) · [发布检查](docs/releasing.md)

遇到问题可以直接提 Issue。写清用哪个预设、做了哪一步、实际听到什么，就能帮我们缩小范围。涉及安全风险时请走[私下报告流程](SECURITY.md)。

## 第一次提交改动

1. 从最新的 `main` 新建分支。小修复可以直接提 PR，涉及音色、宿主参数或旧工程兼容性的设计建议先在 Issue 里讨论。
2. 每个 PR 聚焦一个问题。提交前查看 `git diff --cached`，不要带入本机 SDK、第三方插件、个人录音、证书或构建目录。
3. 在 GitHub 打开 **Compare & pull request**，目标选 `main`。填写改动原因、验证结果及风险。可以用 `Closes #123` 关联要关闭的 Issue。
4. 看 PR 页的 **Checks**。红色时点开失败步骤，修复后推到原分支。标题写错直接编辑，检查会重新运行。确认相关检查通过后使用 **Squash and merge**。

例如，只改使用手册时可以这样做。

```sh
git switch main
git pull --ff-only
git switch -c docs/input-routing
# 编辑 docs/guide.md 后
git add docs/guide.md
git diff --cached
git commit -m "docs: 补充独立版单声道输入设置"
git push -u origin docs/input-routing
```

## PR 标题和提交信息

使用 `类型(范围): 一句话说明效果`。范围可省略，类型和范围用小写英文，冒号后留一个空格。说明可写中文或英文。**自动检查 PR 标题**，分支内的提交建议沿用同一格式。合并时 PR 标题成为主分支的提交标题。

| 标题示例 | 何时使用 |
| --- | --- |
| `fix(worm): 修复切换箱体时的爆音` | 修复错误 |
| `feat(sheep): 增加混响预延迟控制` | 新功能 |
| `perf(dsp): 降低双声道卷积耗时` | 性能优化 |
| `docs: 补充宿主扫描步骤` | 文档 |
| `test(presets): 覆盖旧版预设恢复` | 测试 |
| `feat(state)!: 更新工程状态格式` | 不兼容变更，正文写迁移方法 |

其他类型包括 `build`、`ci`、`refactor`、`style`、`chore`、`revert`。本仓库分支的 PR 会按标题同步类别标签，`(deps)` 用于依赖更新，`!` 表示不兼容。可另外手动加 `worm`、`sheep`、`presets`、`standalone` 等标签。

## 按改动选择验证

| 改动 | 在 PR 中说明 |
| --- | --- |
| 文档、界面 | 预览链接或截图，界面注明系统、窗口尺寸和缩放比例 |
| DSP、实时性能 | 用同一输入、模式、增益、采样率和缓冲比较。报告延迟或听感差异。性能改动附 [benchmark](docs/development.md#在本机运行基准测试) 的 p99、最大值和超时块数 |
| 参数、预设、状态 | 核对宿主参数 ID 与顺序、自动化、A/B 和旧工程重开。覆盖 `.worm` 与 `.blessed`，必要时补 [Processor 测试](Tests/ProcessorTest.cpp) |
| 校准数据 | 运行 `python Calibration/export.py`，检查并一起提交生成的 `Source/Profiles.bin` |

Windows 运行 `.\build.ps1 -AmpOnly -Test`。在 macOS 上可复现 CI 的 Release 构建。

```sh
cmake -S . -B build-ci -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DFJORD_BUILD_LINK=OFF -DFJORD_TESTS=ON
cmake --build build-ci --parallel 3
lipo -archs build-ci/FjordTests
ctest --test-dir build-ci --no-tests=error --output-on-failure
```

[自动检查](https://github.com/R1F1E/Blessed/actions)会验证工作流、Markdown 本地文件链接、Python 语法和校准数据。只有改动全部位于 `docs/` 或根目录 Markdown 文件时，PR 才能跳过双平台构建。其他改动需要 Windows、macOS 编译并运行 Processor。**CI Summary** 检查两个平台的结果。标题和仓库检查单独执行。Windows CI 不含 ASIO SDK。macOS CI 构建 arm64 和 x86_64 双架构版本，默认在 Apple Silicon 上运行测试。手动触发时可勾选 Intel Mac 原生测试以[复查卷积差异](ROADMAP.md)。需要重跑完整构建时，在 **Actions → Build and test → Run workflow** 选择分支。未测平台或设备请在 PR 里写明。

## English

Start a focused branch from current `main`. Use a PR title such as `fix(worm): Smooth cabinet changes` or `docs: Explain mono input routing`. Scope is optional. Add `!` before the colon for a breaking change and describe migration. Use `feat`, `fix`, `perf`, `docs`, `test`, `build`, `ci`, `refactor`, `style`, `chore` or `revert`. The title becomes the squash commit subject.

Include reproduction steps, results and untested cases. Run `.\build.ps1 -AmpOnly -Test` on Windows or the CMake commands above on macOS. For audio changes, report host, preset, rate, buffer and latency. Check automation, A/B and old sessions after state changes. Keep private recordings, credentials and third-party SDKs out of Git. Wait for the title, repository checks and **CI Summary**. Only PRs limited to `docs/` or top-level Markdown files can skip the Windows and macOS builds. macOS CI builds both architectures and runs on Apple Silicon by default. Select Intel in the manual workflow to reproduce the [native Intel convolution mismatch](ROADMAP.md). Merged branches in this repository are deleted automatically.
