# Blessed 1.5.4 · Windows x64

**吉他效果器 · 独立版和 VST3**　[下载 Windows 版](https://github.com/R1F1E/Blessed/releases/tag/v1.5.4) · [6 个预设](Presets/) · [从源码编译](#编译) · [实时性能](#实时性能)

| WORM · 高增益箱头 | SHEEP · 尼龙弦模拟 |
| :---: | :---: |
| ![WORM 的 DRIVE、频谱和移调面板](docs/WORM.png) | ![SHEEP 的 NYLON、EQ 和合唱面板](docs/SHEEP.png) |

解压 `Blessed-1.5.4-Win64.zip` 后，双击 `Blessed.exe` 即可使用独立版。用宿主时，把 `VST3` 目录里的整个 `Blessed.vst3` 文件夹复制到 `%LOCALAPPDATA%\Programs\Common\VST3`，重新扫描插件。把 `Presets` 中的预设拖到面板上就能切换音色。

在左上角切换 **WORM** 和 **SHEEP**。红色 WORM 使用 1.4.2 的高增益箱头、箱体、MATCH、SHAPE 和 PITCH。蓝色 SHEEP 把电吉他的拾音器信号变成尼龙弦质感，下方从上到下依次是 COMP 压缩、CHORUS 合唱和 REVERB 混响。Blessed 有独立的 VST3 标识，可以和原来的 WORM 一起使用。

两个模式各自保留主刻度、音色、DOUBLE 和模块参数，共用输入、输出、总电源和调音器。切换采用约 22 ms 的交叉淡化。重新启用高增益箱头时，先填充它的前瞻缓冲区。48 kHz 下两个模式向宿主报告相同的 371 个采样点延迟。

## SHEEP 尼龙弦

打开 MODEL，按住 **NYLON** 下方的刻度左右拖动。按住 Shift 可以微调。上方的大号百分比显示尼龙弦模拟的占比。可以加载 Sheep - Bare 试听。

- 左端 **CLEAN PICKUP（0%）** 只把拾音器原声送入 TONE。此时 BODY、SOFTEN 和 BLEND 会变暗。
- 中点 **EQUAL MIX（50%）** 把原声和模拟信号的振幅各减半后相加。两路的响度和相位不同，听感上可能有一路更突出。
- 右端 **NYLON MODEL（100%）** 只把尼龙弦模拟送入 TONE。这是默认位置。试着交替轻拨和重拨，听起音和琴体共鸣随力度变化。

**BLEND** 调节模拟内部的琴桥成分，默认 30%。两路混合后经过 TONE，再依次经过已开启的 COMP、DOUBLE、CHORUS 和 REVERB。关闭 MODEL 时，输入信号直接进入后面的效果链。

- **BODY** 调节琴体低频共振的频率、强度和低中频厚度。
- **SOFTEN** 向右推，拨片的高频棱角减弱，琴体对强拨的响应更快。
- **BLEND** 向右加入明亮的琴桥支路。最后四分之一段逐渐淡出琴体，100% 时只听琴桥。两条支路的相位会影响合成后的频谱。
- **LOW / MID / HIGH / PRESENCE** 分别控制低弦的圆润度、中频轮廓、拨弦的清晰度和高频泛音。EQ 用当前两路滤波器的复数响应计算小信号曲线。动态压缩和空间效果可以在 SPECTRUM 中观察。
- **COMP** 可调门限、压缩比、起压时间、释放时间和补偿增益。REDUCTION 实时显示增益衰减。模拟自身已有随力度变化的动态，额外的压缩器默认关闭。
- **CHORUS** 可调混合量、速率、深度、基础延时和宽度。图形展示三秒内的左右调制轨迹。WIDTH 需要立体声输出。
- **REVERB** 可调混合量、衰减、预延时、明暗和宽度。DECAY 表示混响尾音衰减 60 dB 所需的时间。预延时给起音留出空间。

面板左边的小方块用于开关效果，点模块名可单独查看和编辑该页。Sheep - Bare 适合单听箱头，Sheep - Halo 有较长的尾音，Sheep - Bloom 打开压缩、合唱和混响。可将这些预设文件拖到面板中。

插件使用 C++17 和 JUCE 8.0.8。Sheep 的音色参照是 Archetype Tim Henson X 1.1.0 的 Roses 箱头。用测试信号和同一段干声，分别测量琴体、琴桥、拨弦强弱及混合后的响应，再用独立的滤波、包络和空间效果代码实现。Blessed 可独立运行。参考资料见 [Neural DSP 的 Roses 说明](https://neuraldsp.com/manual/archetype-tim-henson-x)。

## 试用

1. 运行 `Blessed.exe`。在左下角输入菜单或左上角 Options 打开 Audio/MIDI Settings，选择驱动、声卡、输入输出通道、采样率和缓冲大小。例如选择 ASIO、Zen Quadro Synergy Core、48 kHz、64 帧。如果窗口显示输入静音，关掉 Mute audio input。建议先用耳机监听。
2. 左下角输入菜单显示启用的物理通道号。声卡启用第 3、4 口，吉他接在第 4 口时，选 **Input 4 | Mono**。单路吉他默认居中。要给一把吉他做立体声效果，启用两个输出通道，打开 DOUBLE。
3. 点击 Auto gain，大力扫弦和闷音 3 秒，调整目标为峰值 −12 dBFS。若底部亮起 DI PEAK，调低声卡输入，再测一次。用 Tuner 调弦。
4. 按住 DRIVE 底部 0–100 的刻度左右拖动，向右增加失真，向左减小。按住 Shift 可以慢调。Drive 的鼠标操作只在这条刻度上生效。点左侧模块名切换页面，点方块开关模块。Gate 显示调节输入增益后的 DI 峰值历史。把箱体脉冲拖到 MATCH 上方的 CAB IR 条，把参考吉他拖到 MATCH 区域。
5. 在 Cubase 的 VST3 扫描目录安装 `Blessed.vst3` 后，建单声道音频轨，选择吉他所在的 **Left - Stereo In** 或 **Right - Stereo In**。输出设成 Stereo Out，全景居中。插入效果里选择 **Blessed**，点亮轨道扬声器图标。若原轨已通过其他箱头，可另建一条直出轨试听。
6. `Fjord Link` 供原版对照使用。它在自己的窗口中加载本机原版 VST3，声音、图形和原版授权均由原版提供。WORM 可独立处理音频，也能选择性读取电脑中已有的 .afx 和 .odtp 文件。

## 调整 WORM 箱头音色

打开 AMP。右侧四根推子从 0.0 到 10.0，每档 0.1。点 **NOON** 将四项同时回到 5.0。四项都在中点、DOUBLE 关闭时，沿用 1.2.6 的基准声音。旧工程、预设和自动化中的推子值会舍入到最近的一位小数，例如 4.38 变成 4.4。

- **LOW** 控制闷音分量。调大时，低弦也会更早推动前级失真。
- **MID** 控制琴音的厚度，同时改变高低频调节的幅度。试听时把 MID 放在 1，来回推 HIGH 从 2 到 8，再把 MID 放在 9 重复一次。
- **HIGH** 控制进入失真的高频比例和和弦颗粒。它与 LOW、MID 共用一套三电容音调网络，部分响应在削波前生效，削波后再进入三段动态。
- **PRESENCE** 控制箱体前的后级高频反馈。反馈量也随信号包络变化，影响拨片边缘和延音的亮度。

四个推子采用约 15 ms 的平滑过渡。AMP 关闭或插件旁通时推子变暗。

## DOUBLE 单轨扩宽

在 TONE 右边打开 **DOUBLE**，点选 **6 ms**（紧凑）、**12 ms**（默认）或 **24 ms**（宽松）。再点一次开关回到原声场。1.3 版预设和工程保存的间距会就近选档，9 和 18 ms 取 12 ms，原先的 0 ms 自动关闭 DOUBLE。

独立版可以直接选择一个吉他输入口。宿主支持单声道输入、双声道输出时可以直接插入。若插槽只有单声道输出，可把吉他送到立体声编组，在编组上插入 Blessed。

DOUBLE 从与湿声对齐的干声判断拨弦，在所选档位内随起音微调两路延时，持续音期间保持间距。箱体后的信号生成左右差异，低频以中央信号为主。两侧相加取平均时可以恢复原来的中央信号。DOUBLE 默认关闭，开关和档位跟随预设、A/B 与宿主工程保存。

## 独立版的设备记忆

Blessed 首次运行会从已有的 WORM 设置中读取音频设备、输入口和监听静音状态。声卡打开成功后，把实际驱动、设备名称、采样率、缓冲帧数和输入输出通道写入 `%APPDATA%\Blessed\Blessed.settings`。面板输入口与监听静音也会自动保存。下次启动直接恢复。已经开着 Blessed 时，再次双击会回到当前窗口。

如果上次的声卡被占用或断开，Blessed 会保留上次可用的设置，并暂时静音。重新接好设备后，在左下角选 **Retry saved device**。也可以打开 **Audio / MIDI Settings** 选择其他声卡。预设和 A/B 音色切换都沿用当前输入口。VST3 的音频设备由宿主管理。

## 读数与操作

每次打开面板，DRIVE 或 NYLON 右侧的图形默认显示 **SPECTRUM**。点图形上方的标签手动切换。浏览预设、切换模块或采集参考音时，图形沿用当前选择。

WORM 可查看以下三张图。SHEEP 可查看 SPECTRUM 和 EQ。所有图形共享 20 Hz 到 16 kHz 的对数横轴。频率每翻一倍，横向移动的距离相同。采样率低于 32 kHz 时，曲线止于采样率的一半。每张图内，纵向相同的距离代表相同的 dB 变化。

- **SPECTRUM** 显示最终输出的实时频谱。前排彩色线对应当前声音，后排蓝线记录最近的历史。纵轴从 −60 到 0 dB，每格 10 dB。以 1 kHz 为基准，显示时每升一个八度抬高 1.5 dB。频率范围和倾斜只作用于绘图。调弦请使用 TUNER。
- **EQ** 显示当前启用的音调电路、两层匹配和主输出低切、高切合成的频率响应。纵轴为 dB，0 线上方提升、下方衰减。TONE 以四项 5.0 为参照，按小信号条件计算。即使停下演奏，也能看见推子的作用。失真谐波、随力度变化的动态、箱体 IR 和音量对实际输出的影响可在 SPECTRUM 中观察。
- **MATCH EQ** 单独显示当前所选的参考校正或干声校正。调节 AMOUNT 和 SMOOTH 时曲线随之更新。选择 BEFORE 时，参考校正回到 0 dB。

EQ 通常显示 ±12 dB，MATCH EQ 从 ±6 dB 起。音调或匹配校正幅度较大时，量程可以扩大到 ±30 dB。低切和高切的陡降部分在图框边缘截断，便于读出中频的细小变化。

观察 LOW DIRT 时，打开 SHAPE，循环同一段闷音，比较 0% 和 25% 时前排曲线在 50–130 Hz 附近的高度。LO CUT 会影响这里的能量。启用 CLEANSE 且 WHAMMY 正在移调时，LOW DIRT 会暂停混入。

其余连续参数可用滚轮或方向键逐档调整，右击键入，双击复位。TONE 每档 0.1，按住 Shift 拖动时动作更慢。输入输出增益每档 0.5 dB，微调 0.1 dB。WHAMMY 每档 1 半音，微调 0.1 半音。频率可按 1 Hz 微调。

IN 和 OUT 上排是保持的采样峰值（dBFS），到达 0 dBFS 时亮红。点击对应的表条或峰值数字清除记录，下排是增益。底栏显示当前采样率及插件向宿主报告的延迟。COPY 按钮标明将被覆盖的目标。

## 用 MATCH 对照一段吉他

点亮 MATCH 左边的小方块，再点模块名。**REFERENCE** 让当前音色靠近你挑的吉他湿声。**DI PROFILE** 保留原有的干声校正。两个处理可以叠加，各有独立的 AMOUNT 和 SMOOTH。标签后的 + 表示已有校正曲线，CLEAR 清除当前页的数据。

1. 在 REFERENCE 页点 **01 LOAD WET GUITAR**，或把单声道或立体声 WAV、AIFF、FLAC 拖到 MATCH 上。WORM 在后台分析整份录音。请选择单独的吉他湿声，混音里的鼓、贝斯和人声都会影响匹配结果。
2. 点 **02 CAPTURE**，通过 WORM 弹同一段 riff，或在宿主中播放 5 秒 DI。插件在箱体、DOUBLE 和主路切频之后、参考校正与输出增益之前测量当前音色。再次点按钮可以取消。重新采集时沿用上一条曲线，采集成功后替换。采集期间请保持输入和处理开启。
3. 点击 **BEFORE** 听原音色，再点 **AFTER** 听匹配后的音色。两者使用同一套 DI、箱头和箱体设置。AMOUNT 调节校正强度，默认 70%。SMOOTH 把相邻频段的增减量混合，推高会让局部起伏变缓。改过箱头或箱体后可用 RE-CAPTURE 重新测量。

REFERENCE 分析 60 Hz 到 6.15 kHz 的 10 个频带，分别累加左右声道的能量，再按总能量归一化。两段录音的相对频带能量差决定校正方向。算法限制每个频带的差值，减轻两段演奏音符不同造成的过度补偿。它匹配整体频率平衡，演奏、失真质感和动态仍来自当前处理链。预设、A/B 和宿主工程保存参考文件名、频带数据和校正曲线，原文件移走后仍可用。

**DI PROFILE** 提供 **LEARN DI** 和旧版 `.odtp` 导入。LEARN DI 采集 5 秒输入干声，按每倍频程约下降 4.5 dB 的固定目标计算校正，送入箱头前生效。原有 `.worm` 和 `.fjord` 的匹配数据在此页显示。

## 模块与预设

点模块文字切换页面，点左侧方块开关处理。把鼠标放在控件上可在底栏看到相关的生效条件。

- SHAPE 的 GATE 控制停顿，CHUG 收紧拨弦时的低频，FREQ 决定收紧范围。CHUG 为零时分频停止工作。LOW DIRT 混入低频失真。
- PITCH 的 WHAMMY 改变主音高，THICKEN 混入低八度。这个页面的 HI CUT 只处理低八度。打开 AMP 和 PARALLEL 可让低八度单走箱头。CLEANSE 在 WHAMMY 移调时移除低八度和 LOW DIRT。FAST 把移调搜索范围从 80 ms 缩至 32 ms，48 kHz 下宿主延迟为 371 个样本。
- CAB IR 位于 DRIVE 和 TONE 下方、MATCH 上方。这里的 LO CUT 和 HI CUT 处理主输出。独立版的真实单路输入会送到左右两侧。宿主单声道轨显示 MONO INPUT，双通道输入可选择立体声或左右合并。

演奏时切换 AMP、CAB IR、LO-FI、LOW DIRT 和旁通，或快速调节主路与低八度的截止频率，过渡时间约为 8 毫秒。48 kHz 下宿主报告的总延迟为 371 个样本。

以 48 kHz 为基准，1.2.4 分别校准了高采样率的箱头输出和内置箱体电平。打开以前使用 88.2、96 或 192 kHz 的工程时，若同时启用箱头和内置箱体，输出会比 1.2.3 低约 9–10 dB。使用外部 IR 时只对启用的箱头做这项校准。

将 `Presets` 下的三份 `.worm` 拖入窗口即可试用。放在系统文档目录的 `Blessed/Presets` 后，可直接从预设菜单选用。SPLIT - Rhythm 侧重右手起音，SPLIT - Crush 加厚闷音。两者的 MATCH 曲线均为手工设计，WHAMMY 均为零。预设以《福佑》干声调试，使用自己的琴时可在载入后点 AUTO GAIN 重新校准输入。

## 只听前级变化

让同一段干声 DI 循环播放。关闭 Match、Shape 和 Pitch，AMP 打开，先保留 Cab IR 以便试听。将 Drive 调到 25%，按 **Copy** 把 A 复制到 B。点 B 调到 65%，用 Output 把两边的听感响度拉近，再按 A 和 B 来回切换。Copy 总是用当前音色覆盖另一边。工程记住两边的模式、参数、箱体和音色曲线。

点击预设名或左右箭头切换音色，使用 Save 保存 `.blessed` 预设。预设保存当前 A 或 B 中的两套模式参数和选中模式。菜单扫描文档目录下的 `Blessed/Presets`、`WORM/Presets` 和 `Fjord Amp/Presets`。打开旧版 `.worm` 或 `.fjord` 时会切到 WORM，并保留当前 SHEEP 的参数。

若要接自己的箱体插件，可关掉 Cab IR。查看 [前级开发笔记](开发笔记.md) 和 [实测结果](验证报告.md) 可了解各项测量的输入条件。

### 用自己的录音离线对比

安装下方的 Python 测量依赖，准备可正常加载的参照插件和一个新的输出目录名。以下命令分别对比单声道箱头和双轨录音的左声道。

```powershell
python Calibration/reamp.py --di "guitar.wav" --stage head --drive 50 --out head-50
python Calibration/reamp.py --di "double.wav" --channel left --stage cab --drive 75 --out left-75
python Calibration/reamp.py --di "full-take.wav" --stage cab --drive 50 --aligned-24 --out daw-pair
```

输出目录中的 `DI.wav` 保留输入电平，`A-reference.wav` 和 `B-Fjord.wav` 供等 RMS 试听。`measurement.json` 给出配平前的误差和宿主延迟。去掉 `--channel` 会保留录音本身的声道布局。选择 `--stage default` 可用默认效果链。

第三条命令适合把整首歌送回 Cubase。`--aligned-24` 输出两条 24 位 WAV 和测量记录。两个文件都从原录音第一个样本起算，帧数与原文件相同。把它们拖到与 DI 相同的起点，轮流独听。默认模式会在结尾多留半秒，便于检查尾音。

## 编译

Windows 需要 Git、Visual Studio 2022 的 C++ 桌面开发工作负载、Windows SDK 和 CMake 3.22 或更新版本。用有仓库访问权限的 GitHub 账号登录后，在 PowerShell 中运行以下命令。

```powershell
git clone https://github.com/R1F1E/Blessed.git
cd Blessed
.\build.ps1 -AmpOnly -Test
```

首次配置时，CMake 通过 Git 获取 JUCE 8.0.8。离线构建可以预先把 JUCE 8.0.8 的源码放在 `ThirdParty/JUCE`。如需自行编译带 ASIO 的版本，请在运行脚本前放入 ASIO SDK 2.3.4，确认 `ThirdParty/ASIOSDK/common/iasiodrv.h` 存在。发布页的 Windows 版已启用 ASIO。

`-Test` 会运行离线处理器测试。`-AmpOnly` 构建 Blessed 独立版与 VST3，去掉它还会构建对照工具 Fjord Link。脚本使用静态 C++ 运行库，生成 `Release/Blessed.exe` 和 `Release/Blessed.vst3`。完整的 VST3 包位于 `build/FjordAmp_artefacts/Release/VST3/Blessed.vst3`。

## 实时性能

1.2.5 使用 SSE2 并行计算卷积所需的 512 点实数 FFT，多个箱头和箱体共用只读系数表。移调在拼接前分四段比较候选波形，提前排除误差过大的位置。箱头仍使用四倍过采样，48 kHz 下宿主延迟为 371 个样本。

1.2.6 对单路吉他只计算一次箱头及其前面的处理，在进入箱体前扩展到双声道，支持左右响应不同的立体声 IR。独立版在单路输入和双路输入之间切换时会重置处理历史。频谱复用历史曲线，左右声道相同时只做一次频谱分析。

1.4.2 的箱头三段动态共用输入频谱和历史缓冲。固定响应的卷积每 128 帧更新一次历史分段，当前分段随声卡回调即时计算。48 kHz 下插件报告的延迟为 371 个采样点，约 7.73 ms。声卡输入输出和驱动缓冲也会影响实际监听延迟。

1.5.1 缓存 SHEEP 的滤波器系数，拖动 NYLON 和 BLEND 时复用当前响应。混响只在 DECAY 变化期间更新反馈增益。WORM 的移调和低八度共用输入历史，主箱头和并联箱头共用只读卷积系数。数字静音时，卷积会等历史和尾音完全输出后再跳过空块。

1.5.2 在左右声道输入完全相同时共用一份尼龙弦模拟。遇到第一个不同的音频块时，先复制滤波器状态、拨弦包络和参数的过渡进度，再独立处理左右声道，保留各自的余音。拖动 NYLON 和 BLEND 时，EQ 图复用琴体、琴桥和 TONE 的复数响应。两个分析窗口和低通滤波器的历史清空后，频谱会跳过全静音块。

1.5.4 在 WORM 的左右输入完全相同时共用箱头计算，联动动态检测仍计入两路电平。声道分开前会同步卷积历史、削波器和音调电路状态。Windows x64 版根据处理器支持情况选择 AVX2 或 SSE2 加速卷积和频谱分析。SHEEP 的混响并行计算八路反馈。调音器把每次音高计算分摊到 16 个小段，降低单次音频回调的负载峰值。

频谱分析在界面线程执行。低音使用约 200 ms 的分析窗口，频率分辨率约 5 Hz，240–480 Hz 之间平滑过渡到 4096 点实时分析。历史曲线只绘制可见部分，并按窗口缩放比例缓存。切换到 EQ、MATCH EQ 或关闭面板后，音频线程停止向频谱传递样本。

以 `-Test` 构建后，运行 `.\build\Release\FjordTests.exe --benchmark`。测试以固定种子的输入连续处理四秒，首秒用于预热。每行显示平均耗时、99 分位耗时、最大耗时、每块可用时间和超时块数，时间单位为微秒。并联八度测试启用 THICKEN 32% 和 PARALLEL，分别测 WHAMMY −5 和 +24 半音。one jack 表示独立版单插口、双声道输出。

## 改声音

- `Source/Sheep.cpp` 负责尼龙弦模拟、压缩、合唱和混响。`Source/Filters.h` 提供两种模式公用的滤波器。
- 从 `Source/Engine.cpp` 的 `Engine::processChunk` 进入整条音频链。在 `Amplifier::process` 查看输入软削波、前级滤波、四倍过采样和三段动态处理。
- `Source/AmpConvolution.cpp` 处理箱头和 LOW DIRT 的固定脉冲响应。`Source/Spectrum.h` 处理频谱分析与三张图的显示。
- `Source/Pitch.cpp` 管移调、低八度和波形拼接。起音检测、连续变调和部分极端设置的输出仍有偏差。
- `Source/AmpTone.cpp` 实现三电容音调网络、前级负载和后级高频反馈。`Source/Doubler.cpp` 实现干声起音检测与双延时扩宽。
- `Source/Standalone.cpp` 和 `Source/AudioMemory.h` 负责 Windows 独立版的设备恢复与存储。
- `Source/Controls.h` 定义 65 个宿主参数、单位和默认值。修改范围或默认值时，在这里同步修改显示和换算。
- `Source/Reference.cpp` 负责参考吉他文件与现场湿声的同频带分析。`Source/EqResponse.h` 使用音频引擎的音调模型和滤波器系数计算响应。只有 SPECTRUM 视图需要传输输出波形。
- `Source/Amp.cpp` 负责 VST3 参数、预设、用户 IR 读入和工程恢复。`Source/Editor.cpp` 绘制 VST3 与独立版共用的面板。`Source/Spectrum.h` 在界面线程计算双声道输出的 4096 点频谱。`Source/WormArt.zip` 保存字标和乐队标志，编译时嵌入程序。
- `Calibration/Data` 中的 NumPy 数据按采样率保存。工程自带已生成的 `Source/Profiles.bin`。只有修改校准数据时才需要安装 NumPy，运行 `python Calibration/export.py` 后再编译。
- `Tests/ProcessorTest.cpp` 可以独立运行。`Tests/compare.py` 使用 NumPy、SciPy 和 Pedalboard，将同一段合成探针依次送进本机参照插件与本项目，输出电平、残差、相关系数和延迟。

```powershell
python -m pip install numpy scipy pedalboard
python Tests/compare.py Amp --out amp-results.json
python Tests/compare.py Link --out link-results.json
```

默认音色测试只代表对应探针和参数。听辨有差异时，先核对输入增益、声道输入方式、门限、音色曲线、箱体和移调。
