<p align="center">
  <img src="docs/images/icon.png" width="76" alt="">
</p>
<h1 align="center">StatBar</h1>
<p align="center">
  在 Windows 11 任务栏看网速、CPU 和 GPU 使用率与温度、磁盘读写。全屏时可选常显或自动暂停。
</p>
<p align="center">
  <a href="https://github.com/chenyang-charles/StatBar/releases/latest/download/StatBar.exe"><strong>下载 StatBar.exe</strong></a> ·
  <a href="https://github.com/chenyang-charles/StatBar/releases/latest">全部下载与校验值</a> ·
  <a href="README.md">English</a>
</p>
<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/bar-dark.png">
    <img src="docs/images/bar-light.png" width="476" alt="双行网速，蓝色 CPU 和青绿色 GPU 扇形，磁盘 R/W 速率">
  </picture>
</p>
<p align="center"><sub>Windows 11 x64 · 单文件，免安装 · 无需管理员权限 · MIT</sub></p>

## 下载停了，还是正在解压？

游戏更新时，下载速度突然降到零，看看旁边的 **W** 就知道磁盘是否还在写入。单击状态栏可以查看最近 60 个采样点。全屏看视频时也能继续查看读数，想隐藏时可以在设置里开启自动暂停。

<p align="center">
  <img src="docs/images/overview-zh.png" width="43%" alt="浅色实时概览与四组趋势曲线">
  &nbsp;&nbsp;
  <img src="docs/images/settings-zh.png" width="43%" alt="深色设置界面，支持选择网卡、刷新间隔与停靠位置">
</p>
<p align="center"><sub>浅色概览与深色设置。以上界面由程序使用示例数据绘制。</sub></p>

## 快速开始

1. 下载 [StatBar.exe](https://github.com/chenyang-charles/StatBar/releases/latest/download/StatBar.exe)。也可以下载并解压[便携包](https://github.com/chenyang-charles/StatBar/releases/latest/download/StatBar-win-x64.zip)，其中包含程序、中英文说明和许可证。
2. 双击程序，约一秒后出现第一组读数。第一次启动会根据 Windows 显示语言选择中文或英文，旧版配置保留中文。
3. 单击状态栏打开详情，点击右上角调节图标进入设置。点击顶部的「中文」或「English」即可切换语言。

发布版未做代码签名。你可以用 `Get-FileHash .\StatBar.exe -Algorithm SHA256` 核对同一版本的 [SHA256SUMS.txt](https://github.com/chenyang-charles/StatBar/releases/latest/download/SHA256SUMS.txt)，也可以按下方步骤自行编译。

## 使用

- 默认停靠在主屏幕底部的天气与开始按钮之间。右键状态栏或托盘中的脉冲图标，选择「设置」可切换至「靠托盘」或「悬浮」。若开启鼠标穿透，可从托盘或再次运行程序进入设置。
- 悬停在缩短单位的读数上，可查看完整单位。单击打开最近 60 个采样点的曲线，再点右上角的调节图标可修改设置。按 Esc 关闭，Tab 选择控件，空格或回车确认。
- 在状态栏上按住左键拖动可以自定义悬浮位置。右键菜单的「回到右下角」会切换至悬浮模式。
- 默认跟随 Windows 系统主题。浅色和深色选项会加上独立背景。在任务栏内，显示大小受实际空位限制。
- 右键选择「退出 StatBar」可结束进程。若准备移动或删除程序，先关掉已开启的「登录 Windows 时启动」。

## 读数

| 标记 | 含义 |
| --- | --- |
| ↓、↑ | 下载、上传。自动模式优先合计已连接的物理网卡，也可在设置里指定一张网卡 |
| CPU 蓝色扇形 | 采样间隔内系统非空闲时间的占比，可能与计入频率的任务管理器读数略有差异 |
| GPU 青绿色扇形 | 按进程合并同一 GPU 引擎的运行时间，显示最忙引擎的利用率 |
| R、W | 所有可访问物理磁盘的读取和写入速率 |

速率使用十进制单位，K、M、G 分别按 1000 进位。网络默认按字节每秒，也可切到比特每秒。磁盘固定按字节每秒。首次采样或数据源不可用时显示「—」。扇形从正上方顺时针填充，单击可查看具体百分比。空间不足时，CPU、GPU 扇形上下排列。极窄时，紫色和橙色圆点表示磁盘读写活动，悬停可展开完整读数。

## 显示 CPU 和 GPU 温度

右键状态栏，进入 **设置 → 温度 (°C)**，分别勾选 **CPU** 或 **GPU**。温度显示在扇形旁和详情页中，曲线仍表示使用率。任务栏太窄时，悬停可查看完整读数。

<p align="center">
  <img src="docs/images/bar-temperature.png" width="524" alt="示例数据，CPU 57°C，GPU 43°C">
</p>

- **GPU** 直接读取 [Windows 显卡驱动提供的温度](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmthk/ns-d3dkmthk-_d3dkmt_adapter_perfdata)，优先选择支持温度的独立显卡。多显卡电脑上，最忙的 GPU 引擎可能在另一张卡上。
- **CPU 热区** 无需额外软件。如果固件向 [Windows 热区接口](https://learn.microsoft.com/zh-cn/windows-hardware/drivers/bringup/acpi-defined-devices)提供了明确标为 CPU 的热区，StatBar 会在详情中标注「CPU 热区」。这是区域温度，可能与核心或封装温度不同。`TZ00` 等通用热区可能返回固定值，StatBar 会忽略它们。
- **CPU 核心或封装温度** 可用时优先显示。StatBar 支持读取 [Core Temp](https://www.alcpu.com/CoreTemp/) 中最热核心的温度，也可以在 [HWiNFO](https://www.hwinfo.com/) 中开启 **Shared Memory Support**，读取 CPU 封装或芯片温度。[HWiNFO 64 位免费版](https://www.hwinfo.com/licenses/) 运行 12 小时后需重新开启共享。StatBar 不会安装或启动这些软件。

两个选项默认关闭。开启温度会同时显示对应的扇形，关闭扇形也会关闭对应温度。没有可用读数时显示「—」。StatBar 按原刷新间隔读取已启用的传感器，暂停时停止读取。外部传感器软件按自己的设置运行。

如果系统没有明确标为 CPU 的热区，也没有传感器软件提供读数，CPU 温度会显示「—」。以[第 13 代 Intel 酷睿处理器](https://cdrdv2-public.intel.com/743844/743844-015.pdf#page=83)为例，直接通过寄存器读取芯片传感器需要[内核权限](https://learn.microsoft.com/zh-cn/cpp/intrinsics/readmsr?view=msvc-170)。StatBar 在用户模式下运行。开启 CPU 温度后，如果没有检测到外部温度源，程序每 30 秒检查一次。重新开关该选项可立即检查。

## 布局与资源

StatBar 在任务栏空白区域上方绘制透明窗口。打开开始菜单后，任务栏里会同步显示一份可穿透鼠标的读数。再次点开始按钮收起菜单时，Windows 有时会让任务栏继续停留在前面。这时两处共用同一张实时更新的图像，等主窗口稳定回到前面再隐藏副本。StatBar 不向 Explorer 注入代码，不会自行修改 Windows 图标对齐方式，也不会给自己预留固定位置。

任务栏新增按钮时，状态栏会及时缩小。空位变大时，等布局稳定后再展开。资源管理器短暂不可用时，最多保留原位置 900 毫秒。左侧没有合适空位时会尝试右侧，两侧都无法停靠时会回到右下角悬浮。

默认每 2 秒刷新。关闭某个指标会停止对应采样。常驻条只在显示值或布局变化时重绘，趋势图只在打开详情时绘制。采样线程使用较低优先级，绘图缓存随窗口释放。监控历史仅存在内存中。

采样线程会请求使用 Windows 的节能调度模式 EcoQoS。透明任务栏会复用未变化的栏目。宽度充足时，只有速率数字变化就只重绘数字，复用箭头、R/W 和单位。GPU 计数器已有序时跳过排序。连续 16 次采样所需空间不足缓冲区一半时，程序会释放高峰期多分配的空间。

### 全屏显示与自动暂停

- 新安装或恢复默认设置后，**全屏时默认常显**。如果全屏时任务栏移出屏幕，状态栏可暂时悬浮在右下角，任务栏回来后恢复停靠。需要时可在设置中开启「全屏时隐藏并暂停」。升级会保留已保存的选择。
- 独占全屏游戏或层级更高的窗口仍可能遮住读数。状态栏被完全遮挡、非全屏时停靠的任务栏自动收起、锁屏、断开会话、显示器关闭和睡眠时都会暂停。多显示器环境以状态栏所在的主屏为准。
- 暂停期间停止硬件采样和重绘，释放计数器与位图缓存，降低进程内存优先级。前台与窗口位置变化触发重新检测。全屏和遮挡时每 30 秒额外检查一次可见性，防止漏掉系统通知。锁屏或息屏时不保留周期定时器。
- 短暂中断后，状态栏可在计数器预热的约一秒内显示最近一次读数。恢复时重新建立计数基线，趋势图从新的采样开始。

程序使用 C++17、Win32 和 GDI+。采集接口包括 GetSystemTimes、GetIfEntry2、GPU Engine PerfLib v2 和 IOCTL_DISK_PERFORMANCE。

## 配置与构建

设置即时保存到 `%LOCALAPPDATA%\StatBar\settings.ini`。也可先退出程序，再编辑文件。登录自启开关单独写入当前用户的 Windows Run 项，恢复默认设置不会改变语言和自启选项。

| 键 | 可用值 |
| --- | --- |
| Metrics | 网络 1、CPU 2、GPU 4、磁盘 8，取所选项之和。全部为 15 |
| CpuTemperature、GpuTemperature | 独立控制 CPU、GPU 温度。默认 0 关，1 开。Metrics 需包含对应项 |
| Interval | 1、2、5 或 10 秒 |
| Scale | 90、100 或 120 |
| Theme | 0 跟随系统，1 浅色，2 深色 |
| Position | 0 右下角悬浮，1 靠托盘，2 拖动自定义，3 靠天气 |
| X、Y | 自定义位置相对主屏工作区左上角的逻辑像素 |
| Adapter | 留空自动选择，或通过界面选择网卡后保存其 GUID |
| HideFullscreen | 默认 0，全屏时继续显示。设为 1 时全屏隐藏并暂停 |
| Bits、PassThrough | 分别控制网速比特单位和鼠标穿透。1 开，0 关 |
| English | 0 简体中文，1 英文 |

命令行参数支持 `--settings`、`--details`、`--quit`。使用 Visual Studio 2022 的 C++ 桌面工具和 Windows SDK 运行 `build.cmd` 生成单文件程序。编译前先退出运行中的实例。运行 `build.cmd test` 验证配置读写、数值格式、任务栏布局、硬件读取和指标开关。

`build.cmd visibility` 编译可见性测试。StatBar 正在运行时，可以执行 `build\visibility.exe --always` 测试默认设置下的全屏持续采样，或用 `--occlusion` 测试遮挡和恢复。开启「全屏时隐藏并暂停」后，执行 `build\visibility.exe --interactive` 并激活测试窗口，可模拟同一窗口切换全屏及还原。

状态栏停靠时，可运行 `build\visibility.exe --taskbar` 测试窗口层级。测试会最小化并还原自己的窗口，分别在切换开始、动画期间及 750 毫秒后模拟任务栏遮挡。运行 `build\visibility.exe --lower` 可检查遮挡窗口仅退到后方、位置不变时，采样是否恢复。

运行 `build\visibility.exe --start` 后，点开始按钮，等待两秒后再点一次收起菜单。也可用 Windows 键重复测试。测试会检查任务栏在前面时读数副本的位置和尺寸，以及任务栏退回后主窗口能否持续显示。测试不会自动发送按键。

卸载前关闭「登录 Windows 时启动」，从托盘退出，删除程序及配置目录即可。

## 参与项目

欢迎[报告问题、提出想法](https://github.com/chenyang-charles/StatBar/issues)或提交 Pull Request。反馈显示问题时，请附上 Windows 版本、显示缩放比例和任务栏对齐方式。截图时请遮挡个人信息。

采用 [MIT 许可证](LICENSE)。

分享 StatBar 时，可以配上[中文介绍图](https://raw.githubusercontent.com/chenyang-charles/StatBar/main/media/StatBar-zh.png)或[英文介绍图](https://raw.githubusercontent.com/chenyang-charles/StatBar/main/media/StatBar-en.png)，附上[最新版下载链接](https://github.com/chenyang-charles/StatBar/releases/latest)。
