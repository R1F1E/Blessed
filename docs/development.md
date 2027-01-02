# Blessed 开发指南

[项目首页](../README.md) · [使用手册](guide.md) · [编译](#编译) · [版本验证](#版本验证) · [实时性能](#实时性能) · [源码索引](#源码索引) · [离线对比](#离线对比)

VST3、AU 与独立版共用一个 JUCE 处理器。WORM 和 SHEEP 在同一实例中切换，两种模式向宿主报告相同的延迟。工程沿用 `FjordAmp` 作为 CMake 目标名和状态树标识，宿主中显示的产品名为 **Blessed**。

## 编译

### macOS

安装 Xcode、CMake 3.25 或更新版本和 Python 3.9 或更新版本。首次配置会获取 JUCE 8.0.8，已有源码可放在 `ThirdParty/JUCE`。在项目根目录执行以下任一命令。

| 用途 | 命令 |
| --- | --- |
| 本机架构增量编译和测试 | `cmake --workflow --preset mac` |
| 编译 arm64 和 x86_64 双架构并测试 | `cmake --workflow --preset mac-universal` |
| 双架构构建、测试并生成 PKG 和 DMG | `python3 packaging/macos/package.py` |

两个预设分别使用 `build-mac` 和 `build-universal`，部署目标为 macOS 12.0。产物位于各自的 `FjordAmp_artefacts/Release` 目录，包含 Standalone、AU 和 VST3。Mac 独立版使用 CoreAudio。声卡配置与监听状态存放在 `~/Library/Application Support/Blessed.settings`。

安装包放在 `Release`。文件名带 `-local` 的版本使用本机临时签名，PKG 未签名，仅供开发测试。公开发布前需用 Developer ID Application 和 Developer ID Installer 证书签名。打包脚本分别读取环境变量 `BLESSED_SIGN_APP` 和 `BLESSED_SIGN_INSTALLER` 中的证书名称。公证和装订公证票据需要另行完成，脚本不会上传文件。

安装 AU 后，运行 `auval -v aufx Blsd Bpln` 验证插件。在装有 Rosetta 的 Apple Silicon Mac 上，可用 `arch -x86_64 build-universal/FjordTests` 和 `arch -x86_64 /usr/bin/auval -v aufx Blsd Bpln` 检查 Intel 路径。

### Windows x64

Windows x64 需要 Git、Visual Studio 2022 的“使用 C++ 的桌面开发”工作负载、Windows SDK 和 CMake 3.22 或更新版本。项目使用 C++17 和静态 C++ 运行库。

### 获取源码

```powershell
git clone https://github.com/R1F1E/Blessed.git
cd Blessed
```

- **JUCE 8.0.8**　首次配置时由 CMake 通过 Git 获取。离线构建可预先将源码放入 `ThirdParty/JUCE`，确保其中包含 `CMakeLists.txt`。
- **ASIO SDK 2.3.4**　自行编译带 ASIO 支持的独立版时，在首次配置前准备好 `ThirdParty/ASIOSDK/common/iasiodrv.h`。默认构建无需 ASIO SDK。

### 构建与处理器测试

从仓库根目录运行 [build.ps1](../build.ps1)。`-AmpOnly` 构建 Blessed 的 VST3 与独立版，`-Test` 同时构建离线测试并通过 CTest 运行。

```powershell
.\build.ps1 -AmpOnly -Test
```

构建成功后，脚本会把独立版和供本地测量使用的二进制文件复制到 `Release`。

- 独立版位于 `Release/Blessed.exe`。
- 完整的 VST3 插件包位于 `build/FjordAmp_artefacts/Release/VST3/Blessed.vst3`。安装到宿主时复制整个文件夹。
- 本地测量脚本直接加载 `Release/Blessed.vst3` 这个二进制文件。
- 处理器测试程序位于 `build/Release/FjordTests.exe`。

去掉 `-AmpOnly` 还会构建对照工具 **Fjord Link**。它在自己的窗口里加载本机的参照 VST3，声音、图形和授权均由参照插件提供。

修改代码并完成增量构建后，也可以单独运行处理器测试。

```powershell
ctest --test-dir build -C Release --output-on-failure
```

## 版本验证

Windows x64 1.5.4（[历史源码](https://github.com/R1F1E/Blessed/tree/v1.5.4)） 以 1.5.3 为回归基准。下表记录发布前在本机完成的检查。仓库里的 [Processor 测试](../Tests/ProcessorTest.cpp) 可独立运行，覆盖信号处理、预设、IR、A/B、参数切换和工程恢复等行为。

| 项目 | 条件 | 结果 |
| :--- | :--- | :--- |
| VST3 校验 | pluginval，严格度 10 | 通过 |
| 参数兼容 | 对比两版宿主可见参数 | 65 个参数的名称和顺序一致 |
| VST3 输出 | 7 种采样率，926 组对照 | 共 4,781,656 个样本，最大绝对差为 0 |
| 延迟补偿 | 48 kHz，分别启用 WORM 与 SHEEP | 均报告 371 个采样点，约 7.73 ms |

VST3 对照覆盖 22.05、32、44.1、48、88.2、96 和 192 kHz。处理延迟按 `371 / 48000` 换算。监听时还需计入驱动缓冲、硬件转换及宿主链路的延迟。

**发布包校验**　`Blessed-1.5.4-Win64.zip` 的 SHA-256 为 `b66fa4d5bd2fb02324c2414b04c6d42e87b26fe8d4b65280153ed1bd16ef589c`。

## 实时性能

### macOS 独立版

Mac 的箱头卷积直接使用 Accelerate 的实数 FFT，保持 JUCE 的交错步长，省去负频率镜像和多余的缩放、清零。独立版窗口最小化或完全遮挡时，界面计时器从 30 Hz 降到 5 Hz，暂停频谱数据传送和绘制。音频线程持续处理，自动增益和参考音频分析仍可完成。

### 低延迟移调（开发中）

WORM 在 Shape 和 Low Dirt 对齐之后记录移调历史。降调的读取位置逐渐落后于写入位置，按移调比调整初始位置即可沿用 1 ms 的门限预读。升调读取速度更快，预留 3.5 ms 用于 3 ms 的波形匹配和拼接余量。48 kHz 下，降调与单独低八度补偿为 59 点，升调为 190 点（11 点 Low Dirt 对齐、168 点预读、11 点箱头延迟）。保持原有 80 / 32 ms 的搜索历史。关闭低延迟时仍使用标准移调算法和完整延迟。

标准和低延迟模式都在 Shape 和 Low Dirt 处理后写入前瞻缓冲区。首次开启低延迟时，降调、原调和低八度都能读到连续的输入。与此前未开启过低延迟的标准模式相比，原调和降调时 Shape 和 Low Dirt 的参数变化也会经过前瞻延迟。验证自动化时应同时检查参数变化和持续音切换。

静音间隔达到两个匹配窗口时，把仍在播放旧音符的降调读头淡入间隔。达到三个窗口后，若移调输出也足够安静，重新对齐下一次拨弦。升调首个拼接根据读取速度调整启动时间。标准、原音、降调和升调共用 8 ms 的切换过程，旁通与 SHEEP 同步切换。

运行 `ctest --preset mac-universal`。其中 `checkLivePitch` 使用 44.1、48、96 kHz，验证初始拨弦、持续音音高和带底噪的重复闷音。`checkHostedMonitoring` 核对 AU / VST3 补偿、旁通、工程恢复和关窗后的参数自动化。音频回调直接切换路径，宿主仍通过消息线程接收补偿变化，不保证切换瞬间逐点对齐。

### 1.5.6 插件监听

AU、VST3 与独立版共用低延迟处理。插件只在工程根节点保存 `lowLatency`，未保存该字段时按关闭处理。预设和 A/B 不保存监听设置，监听开关不占用宿主参数。插件初始化时预分配移调历史。

标准模式下持续写入低延迟输入历史，首次开启时若正在升调，则把仍在发声的标准读头与预分配的升调读头交换，使原有声音完成淡出。开启监听时即使同时改变音程，标准读头也按原音程淡出，低延迟读头按新音程淡入。跨方向切换时，+12 半音的串联低八度对齐也随读头一起淡化。

如果在淡出完成前关闭低延迟，并且标准读头需要改调，则先完成当前淡出，再从下一个处理分段开始淡回标准模式。相同音程的反向切换仍可立即从当前混合比例继续。切换时音频回调不分配内存。

从界面或工程切换时立即更新宿主延迟。开启后，处理器每秒在消息线程检查 50 次移调和音色参数，编辑器关闭时仍能跟踪自动化。宿主补偿生效时间取决于消息调度和宿主实现，不能保证自动化切换期间逐采样对齐。`checkHostedMonitoring` 覆盖开关、旁通、宿主通知、工程兼容和采样率变化。

### 1.5.5 独立版监听

独立版在 WORM 的 Shape 和 Low Dirt 之后读取长短两个延迟位置，给升调保留独立的连续输入历史。短路径保留约 1 ms 的噪声门预读及箱头处理时间。干声旁通、SHEEP 和 WORM 共享 8 ms 的交叉淡化。移调或低八度生效时，保留完整的基础延迟。输入菜单的选择只写入本地设置。1.5.5 的插件仍按原路径运行，宿主参数与延迟补偿不变。

`FjordTests` 中的 `checkMonitoring` 验证多个采样率和缓冲大小下的旁通及湿声起点、箱体响应、SHEEP、移调切换和连续性。48 kHz 下普通监听为 59 点，标准模式为 371 点。底栏读取当前目标值，音频回调不发送宿主延迟变更通知。

### 移调拼接的计算峰值（开发中）

小缓冲下，少数需要拼接波形的音频块可能接近时限。拼接搜索先每隔 8 个位置比较一次分段误差，用完整计算得到的距离收紧后续筛选阈值。随后仍检查每个位置。对通过分段筛选的候选，先用 8 路独立累加估计误差下界，给浮点舍入保留余量，再按原来的累加顺序精算所有可能胜出的候选。分数相同时选最早的位置。搜索历史、交叉淡化、音高和补偿值不变。

`PitchSearchTest` 用逐点穷举核对最终拼接位置，覆盖静音、噪声、重复波形、缓慢变化的信号、环形缓冲区跨界和并列最优。建议在同一台机器上交替运行优化前后的 `--benchmark`。记录各轮 P99.9 和超时总块数，检查极端耗时是否集中在单次运行。离线测试不能替代声卡回环和驱动丢帧记录。

### 独立版性能基准

用 `build-universal/FjordTests --benchmark` 测量音频处理。Apple M5 上优化前后交替各运行 5 次，取每轮平均处理时间的中位数。下表为 48 kHz、单路吉他输入、双声道输出的离线结果，每块单位为微秒。测量不包含 CoreAudio、界面绘制和硬件监听延迟。

| 场景 | 缓冲帧数 | 优化前 | 优化后 |
| --- | ---: | ---: | ---: |
| WORM 默认 | 64 | 17.51 | 16.63 |
| WORM 加 DOUBLE 和 TONE | 64 | 17.70 | 16.84 |
| WORM 默认 | 128 | 23.87 | 23.01 |
| WORM 并联八度，WHAMMY −5 | 128 | 43.40 | 41.81 |

### 箱头卷积与小缓冲（开发中）

箱头使用 128 帧输入块和 384 点响应分段。当前分段仍随每次回调即时输出。第一个延迟分段只会用到三个块之前的输入，因此可以提前一个块准备。每个输出轮换两份尾部频谱，按原顺序累加。前 32 帧给同一周期更新历史的箱体卷积留出时间，其余 96 帧按实际回调进度分摊工作。整个过程使用预分配空间，不增加缓冲或宿主补偿。Mac 的逆变换直接读取分离的实部和虚部，仅在块末缩放下一块需要的重叠区。

运行 `FjordTests --amp-cycle`，查看 32、64 帧行的 `cycle medians`。这些值为 128 帧周期内各次回调耗时的中位数，单位为微秒。对比周期内最忙的一次、P99、P99.9 和超时总数。`checkAmpTailSchedule` 对照时域卷积检查分段边界、非整齐块长、静音唤醒和中途重置。`checkStereoAmpSplit` 检查单路历史拆分到双路时能否延续已完成的部分。

### 版本间对照

在 Intel Core i9-13900H 上，将处理线程固定到同一个逻辑处理器。每次用同一段吉他 DI 离线处理 6 秒，采样率 48 kHz，缓冲 64 帧。排除首秒预热后，先算每次运行的平均耗时，再取 5 次运行的中位数。下表单位是每个音频块的微秒数。

| 输入与效果 | 1.5.3 | 1.5.4 | 耗时变化 |
| :--- | ---: | ---: | ---: |
| WORM · 单输入，默认音色 | 34.66 | 28.57 | −17.6% |
| WORM · 立体声，两侧为同一条 DI | 56.14 | 33.81 | −39.8% |
| SHEEP · 单输入，默认音色 | 9.52 | 8.99 | −5.5% |
| SHEEP · 单输入，压缩、DOUBLE、合唱和混响全开 | 13.25 | 12.66 | −4.5% |

另用 **Zen Quadro Synergy Core** 的 ASIO 回调运行 10 组场景。48 kHz、64 帧时每块有约 1,333 µs 的处理时间。测试从内存回放 DI，关闭硬件输入，硬件输出静音，频谱面板保持开启。共计时 52,500 个块，`processBlock` 最长耗时 364 µs，超出单块预算的次数为 0。驱动没有提供 xrun 计数。

### 在本机运行基准测试

```powershell
.\build\Release\FjordTests.exe --benchmark
```

内置基准使用固定随机种子的输入，便于在不同机器或改动前后重跑。它连续处理四秒，首秒预热。每行显示平均耗时、99 和 99.9 分位耗时、最大耗时、每块可用时间和超时块数，时间单位为微秒。并联八度测试启用 THICKEN 32% 和 PARALLEL，测试 WHAMMY −5 和 +24 半音。48 和 96 kHz 的独立版 32 帧测试还覆盖 +7 半音。`one jack` 表示独立版单插口、双声道输出。

比较不同缓冲大小和采样率时，单块预算为 `1,000,000 × 缓冲帧数 / 采样率` 微秒。同时查看 `p99`、`p99.9`、`max` 和 `late`，判断偶发的处理峰值是否会跨过这个预算。例如在本机 192 kHz、64 帧的离线压力测试中，单块预算约为 333 µs，曾出现超时块。

### 排查回调超时与输出跳变

分别运行 `FjordTests --callback-probe` 和 `FjordTests --callback-noise`，将标准输出保存为 CSV。两者都用独立版单插口、−5 半音、THICKEN 32%，覆盖 48 / 96 kHz、32 / 64 帧。前者输入 110 Hz 持续音和三次谐波，后者输入固定种子噪声。每组预热一秒，再测三秒。依次对照宿主旁通、关闭箱头与箱体、串联、并联和并联加箱体。宿主旁通仍可能执行内部处理。

- 时间单位为微秒。`max_us` 与 `cpu_at_max_us` 是同一块的经过时间和线程 CPU 时间。后者包含读时钟的少量开销，无线程时钟时 CPU 指标记为 −1。`late` 和 `cpu_late` 分别统计超出每块预算的次数。
- `worst_block` 和 `step_sample` 从输入开头按零起算，包含预热。`phase_frame` 是最慢块起点在 128 帧卷积周期中的位置。`step_at_max` 为最慢块左声道最大相邻样本差。`max_step` 是测量期内左声道最大相邻差，包含块边界，`wall_at_step_us` 是发生该差值时的整块耗时。
- 对照持续音和噪声，确认高耗时是否随同一输入位置重复。失真和噪声本身会带来较大差值，不能仅凭幅度认定有爆音。实际丢帧还要检查声卡与宿主记录。

### 处理与绘图

1.5.4 在 WORM 的左右输入完全相同时共用箱头计算，联动动态检测仍计入两路电平。声道分开前会同步卷积历史、削波器和音调电路状态。Windows x64 版根据处理器支持情况选择 AVX2 或 SSE2 加速卷积和频谱分析。SHEEP 的混响并行计算八路反馈。调音器把每次音高计算分摊到 16 个小段，降低单次音频回调的负载峰值。

独立版或插件窗口隐藏、最小化时，界面计时器降到 5 Hz，暂停显示用 FFT 和音频传送。macOS 也检查窗口是否完全被遮挡。恢复时按当前图表决定是否重新接收音频。自动增益与导入任务仍能更新。

频谱分析在界面线程执行。低音使用约 200 ms 的分析窗口，频率分辨率约 5 Hz，240–480 Hz 之间平滑过渡到 4096 点实时分析。历史曲线只绘制可见部分，并按窗口缩放比例缓存。切换到 EQ、PROFILES 或关闭面板后，音频线程停止向频谱传递样本。

<details>
<summary>早期版本的性能改动</summary>

1.2.5 使用 SSE2 并行计算卷积所需的 512 点实数 FFT，多个箱头和箱体共用只读系数表。移调在拼接前分四段比较候选波形，提前排除误差过大的位置。箱头仍使用四倍过采样，48 kHz 下宿主延迟为 371 个样本。

1.2.6 对单路吉他只计算一次箱头及其前面的处理，在进入箱体前扩展到双声道，支持左右响应不同的立体声 IR。独立版在单路输入和双路输入之间切换时会重置处理历史。频谱复用历史曲线，左右声道相同时只做一次频谱分析。

1.4.2 的箱头三段动态共用输入频谱和历史缓冲。固定响应的卷积每 128 帧更新一次历史分段，当前分段随声卡回调即时计算。48 kHz 下插件报告的延迟为 371 个采样点，约 7.73 ms。声卡输入输出和驱动缓冲也会影响实际监听延迟。

1.5.1 缓存 SHEEP 的滤波器系数，拖动 NYLON 和 BLEND 时复用当前响应。混响只在 DECAY 变化期间更新反馈增益。WORM 的移调和低八度共用输入历史，主箱头和并联箱头共用只读卷积系数。数字静音时，卷积会等历史和尾音完全输出后再跳过空块。

1.5.2 在左右声道输入完全相同时共用一份尼龙弦模拟。遇到第一个不同的音频块时，先复制滤波器状态、拨弦包络和参数的过渡进度，再独立处理左右声道，保留各自的余音。拖动 NYLON 和 BLEND 时，EQ 图复用琴体、琴桥和 TONE 的复数响应。两个分析窗口和低通滤波器的历史清空后，频谱会跳过全静音块。

</details>

## 源码索引

从 [Engine::processChunk](../Source/Engine.cpp) 追踪音频流。两条路径共用输入增益、输出增益、旁通和电平计。

- **WORM**　DI PROFILE → SHAPE → PITCH → AMP → CAB IR → LO-FI → DOUBLE → WARM → LO CUT / HI CUT → REFERENCE
- **SHEEP**　拾音器与尼龙弦混合 → TONE → COMP → DOUBLE → CHORUS → REVERB

[WARM](../Source/WarmBand.h) 在箱体与 DOUBLE 之后选出一个频段，采用 4 倍过采样软削波，估计并扣除与该频段原声相关的分量，只把去直流后的残差混回。主路保持原时间对齐。原 65 个参数的顺序和 ID 不变，末尾追加 `warm_on`、`warm_a`、`warm_b` 和 `warm_depth`。用 `build-mac/FjordTests --warm-benchmark` 对比单输入、64 帧下默认状态与开启 WARM 的回调耗时。

WORM 在主路切频之后、参考校正之前测量湿声。再次采集时，上一条校正曲线不会参与新的频带比较。

| 职责 | 实现 |
| :--- | :--- |
| 参数与状态 | [Controls.h](../Source/Controls.h) 定义 69 个参数、单位、范围与默认值。[Amp.cpp](../Source/Amp.cpp) 负责参数同步、预设、用户 IR、A/B 和工程恢复。 |
| WORM 箱头 | [Engine.cpp](../Source/Engine.cpp) 中的 `Amplifier::process` 处理输入软削波、前级滤波、四倍过采样与三段动态。[AmpTone.cpp](../Source/AmpTone.cpp) 实现三电容音调网络、前级负载和后级高频反馈。 |
| 卷积与移调 | [AmpConvolution.cpp](../Source/AmpConvolution.cpp) 处理箱头和 LOW DIRT 的固定脉冲响应。[Pitch.cpp](../Source/Pitch.cpp) 处理移调、低八度和波形拼接。起音检测、连续变调和部分极端设置仍有偏差。 |
| SHEEP 与共享效果 | [Sheep.cpp](../Source/Sheep.cpp) 实现尼龙弦模拟、压缩、合唱和混响。[Doubler.cpp](../Source/Doubler.cpp) 实现起音检测与双延时扩宽。[Filters.h](../Source/Filters.h) 提供共享滤波器。 |
| 匹配与显示 | [Reference.cpp](../Source/Reference.cpp) 分析参考录音和当前湿声。[EqResponse.h](../Source/EqResponse.h) 从滤波器系数和音调模型计算小信号响应。[Spectrum.h](../Source/Spectrum.h) 在界面线程计算频谱。 |
| 面板与独立版 | [Editor.cpp](../Source/Editor.cpp) 绘制共用面板。[WormArt.zip](../Source/WormArt.zip) 的图形资源在编译时嵌入。[Standalone.cpp](../Source/Standalone.cpp) 与 [AudioMemory.h](../Source/AudioMemory.h) 负责声卡设置和恢复。 |
| 校准数据 | [Calibration/Data](../Calibration/Data/) 按采样率保存 NumPy 数据。构建直接使用 [Profiles.bin](../Source/Profiles.bin)。修改校准数据后安装 NumPy，运行 `python Calibration/export.py` 并重新编译。 |

### 首页波形

[页首图](blessed.svg) 的字标沿用面板的 `wordMark` 轮廓。红蓝两条曲线取自同一条测试信号经过 Blessed 1.5.4 两种模式后的输出。测试使用 48 kHz、64 帧缓冲，200 Hz 基频叠加第 2、4、7 次谐波。WORM 的 DRIVE 为 65%，SHEEP 的 NYLON 为 80%，混响关闭。每条曲线从上升过零点附近开始，截取两个基频周期，各自按峰值归一化，便于比较形状。

## 离线对比

[Tests/compare.py](../Tests/compare.py) 将同一段合成探针依次送入本机参照插件与 Blessed 或 Fjord Link，输出电平、残差、相关系数和延迟。脚本默认使用本机安装的 thall amp VST3。请先确认参照插件能正常加载并处理音频。测试 Link 时需要在构建脚本中去掉 `-AmpOnly`。

```powershell
python -m pip install numpy scipy pedalboard
python Tests/compare.py Amp --out amp-results.json
python Tests/compare.py Link --out link-results.json
```

默认音色测试只代表对应探针和参数。听辨有差异时，先核对输入增益、声道输入方式、门限、音色曲线、箱体和移调。

### 用自己的录音离线对比

[Calibration/reamp.py](../Calibration/reamp.py) 可以处理单声道或双声道干声。准备一份 WAV 录音和一个新的输出目录名。以下命令从仓库根目录运行。

```powershell
python Calibration/reamp.py --di "guitar.wav" --stage head --drive 50 --out head-50
python Calibration/reamp.py --di "double.wav" --channel left --stage cab --drive 75 --out left-75
python Calibration/reamp.py --di "full-take.wav" --stage cab --drive 50 --aligned-24 --out daw-pair
```

输出目录中的 `DI.wav` 保留输入电平，`A-reference.wav` 和 `B-Fjord.wav` 供等 RMS 试听。`measurement.json` 给出配平前的误差和宿主延迟。去掉 `--channel` 会保留录音本身的声道布局。选择 `--stage default` 可用默认效果链。

第三条命令适合把整首歌送回 Cubase。`--aligned-24` 输出两条 24 位 WAV 和测量记录。两个文件都从原录音第一个样本起算，帧数与原文件相同。把它们拖到与 DI 相同的起点，轮流独听。默认模式会在结尾多留半秒，便于检查尾音。

### 音色与测量资料

SHEEP 的音色参照是 Archetype Tim Henson X 1.1.0 的 Roses 箱头。用测试信号和同一段干声，分别测量琴体、琴桥、拨弦强弱及混合后的响应，再用独立的滤波、包络和空间效果代码实现。Blessed 可独立运行。参考资料见 [Neural DSP 的 Roses 说明](https://neuraldsp.com/manual/archetype-tim-henson-x)。

早期 WORM 前级沿用 Fjord Amp 的开发记录。以下文档中的参照版本、测试输入和结果对应当时的工程。

[前级开发笔记](../开发笔记.md) · [Fjord Amp 1.2 验证报告](../验证报告.md) · [历史测量数据](../Tests/Results/)

[返回项目首页](../README.md) · [使用手册](guide.md)
