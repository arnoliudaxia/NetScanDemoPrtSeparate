# NetScanDemoPrtSeparate 项目说明

> 项目路径：`D:\NetScanDemoPrtSeparate - 20250818\Dev-NetScanDemoPrtSeparate - 20250818`  
> 工程名称：`NetScanDemo`  
> 项目类型：Windows MFC 对话框应用程序

---

## 1. 项目定位

这是一个基于 **C++ / MFC / Win32 API** 开发的网络扫描式喷墨打印控制示例程序。项目通过厂商提供的 `RYPrtCtler` SDK，与打印控制板及相关硬件通信，实现扫描打印任务的图像加载、图层处理、PASS 打印、设备状态监控及维护控制。

主要功能包括：

- 打开、初始化和关闭打印控制设备；
- 获取打印控制板、驱动板、喷头等设备状态；
- 加载 BMP 图像和图层打印参数；
- 创建打印任务并向 SDK 写入图层数据；
- 将图层拆分为多个 PASS 后，逐 PASS 执行扫描打印；
- 通过 TCP 通知 Python/PLC 执行 X/Y 运动；
- 支持喷头温度、电压显示与设置；
- 支持波形重载、编码器复位、喷墨观察；
- 支持校准打印、气压/供墨、ADIB 板卡等控制功能。

根目录附带厂商文档：

- `单卡网络版扫描系统打印开发手册 .pdf`

---

## 2. 目录结构

```text
Dev-NetScanDemoPrtSeparate - 20250818/
├─ NetScanDemo.sln                 # Visual Studio 解决方案
├─ Inc/
│  ├─ RYPrtCtler.h                 # 打印控制 SDK 导出接口
│  ├─ ryprtapi.h                   # SDK 数据结构、常量和打印任务定义
│  ├─ pcs.tcf                      # 控制板相关配置
│  ├─ graycfg.grf                  # 灰阶配置
│  ├─ GrayConfig.exe               # 灰阶配置工具
│  ├─ SYSCFG.exe                   # 系统配置工具
│  └─ share/                       # SDK 共享资源
├─ lib/
│  ├─ x86/
│  │  ├─ Debug/RYPrtCtler.lib
│  │  └─ Release/RYPrtCtler.lib
│  └─ x64/
│     ├─ Debug/RYPrtCtler.lib
│     └─ Release/RYPrtCtler.lib
└─ NetScanDemo/
   ├─ NetScanDemo.cpp              # MFC 程序入口及参数持久化
   ├─ NetScanDemo.h                # 应用类声明
   ├─ NetScanDemoDlg.cpp/.h         # 主对话框、初始化和打印核心流程
   ├─ NetScanDemo.rc               # 窗体、控件及资源定义
   ├─ CPrtJobDlg.cpp/.h            # 打印任务设置对话框
   ├─ CImgLayerSetDlg.cpp/.h       # 图层参数设置对话框
   ├─ CAdjParamDlg.cpp/.h          # 校准参数/校准打印相关界面
   ├─ CSysParamDlg.cpp/.h          # 系统参数设置界面
   ├─ CVTSetDlg.cpp/.h             # 电压、温度设置界面
   ├─ CAirInkDialog.cpp/.h         # 气压、墨路控制界面
   ├─ CAdibCtrlDlg.cpp/.h          # ADIB 控制板界面
   ├─ CLackJetDlg.cpp/.h           # 缺喷相关界面
   ├─ PicScreen.cpp/.h             # 图像预览控件
   └─ 其他自定义控件源文件
```

---

## 3. 编译环境与依赖

### 3.1 工程配置

| 项目 | 配置 |
|---|---|
| 工程类型 | MFC Application（对话框程序） |
| 配置组合 | Debug / Release × Win32 / x64 |
| MFC | 动态链接（`UseOfMfc=Dynamic`） |
| Visual Studio 工具集 | `v145` |
| Win32 字符集 | Unicode |
| x64 字符集 | MultiByte |
| SDK 静态导入库 | `RYPrtCtler.lib` |

### 3.2 SDK 链接库

工程根据平台和配置链接以下库：

```text
Win32 Debug   : ../lib/x86/Debug/RYPrtCtler.lib
Win32 Release : ../lib/x86/Release/RYPrtCtler.lib
x64 Debug     : ../lib/x64/debug/RYPrtCtler.lib
x64 Release   : ../lib/x64/release/RYPrtCtler.lib
```

> 注意：目录实际名称为 `Debug`、`Release`，而工程中 x64 的路径使用了 `debug`、`release`。Windows 默认不区分目录大小写，因此通常不受影响。

### 3.3 运行依赖

除生成的 EXE 外，运行时可能还需要：

- 与 `RYPrtCtler.lib` 匹配的 SDK DLL；
- `pcs.tcf`、`graycfg.grf` 等控制板配置文件；
- 正确配置网络、打印控制板、驱动板和喷头硬件。

### 3.4 JSON 库

工程内置 [nlohmann/json v3.12.0](https://github.com/nlohmann/json/releases/tag/v3.12.0) 的单头文件，位于 `third_party/nlohmann/json.hpp`，随附 `LICENSE.MIT`。工程内使用 `#include <nlohmann/json.hpp>`，无需安装库或部署额外 DLL。打印目录的 `config.json` 也使用此库解析，工程仍负责校验字段及取值。

可在 Visual Studio Developer Command Prompt 中从仓库根目录运行独立测试：

```bat
cl /EHsc /I third_party tests\test_nlohmann_json.cpp && test_nlohmann_json.exe
```

---

## 4. 核心 SDK 接口

SDK 头文件位于 `Inc/RYPrtCtler.h`，基础数据结构位于 `Inc/ryprtapi.h`。

### 4.1 设备控制

```cpp
DEV_OpenDevice(void* notifyhand, unsigned char* szDllFilePath);
DEV_InitDevice(unsigned int nXEncInitVal);
DEV_DeviceIsConnected();
DEV_CloseDevice();
DEV_UpdateParam(LPRYUSR_PARAM pParam);
DEV_GetCurParam(LPRYUSR_PARAM pParam);
DEV_GetDeviceInfo();
DEV_ReloadWaveForm(...);
DEV_ResetPrinterEncValue(unsigned int nPos);
DEV_SetVirtualPrtEncoder(...);
DEV_GetPrinterEncValue();
```

### 4.2 打印任务与图层

```cpp
IDP_SartPrintJob(LPPRTJOB_ITEM pJobItem);
IDP_StopPrintJob();
IDP_WriteImgLayerData(LPPRTIMG_LAYER lpLayerInfo,
                      unsigned char* pSrcBuf[], int nBytes);
IDP_WriteImgLayerFile(LPPRTIMG_LAYER lpLayerInfo, char* szFile);
IDP_StartLayerPrint(int nLayerIndex);
IDP_GetPassItem(unsigned int nLayerIndex, int nPassID);
IDP_DoPassPrint(LPPassDataItem pPassItem);
IDP_FreeImageLayer(int nLayerIndex);
IDP_GetPrintState(LPPrtRunInfo pRTinfo);
IDP_StartCalibration(LPRYCalbrationParam pParam);
```

### 4.3 喷头、温度、电压及辅助控制

```cpp
MVT_UpdatePhVoltage(...);
MVT_SetPhStdTemp(...);
MVT_CurPhVoltage(...);
MVT_GetCurPhTemp(...);
MVT_SetAirPressCtlVal(...);
MVT_SetOutPut(...);
DEV_AdibControl(...);
DEV_EnableInkWatch(...);
DEV_GenAllRegReport(...);
DEV_UpdateAppFile(...);
DEV_UpdateFpgaFile(...);
```

---

## 5. 程序启动与初始化流程

程序入口为 `NetScanDemo.cpp` 中的 `CNetScanDemoApp::InitInstance()`。

### 5.1 应用启动

1. 初始化 MFC 公共控件及 ActiveX 容器；
2. 获取 EXE 所在目录，保存到 `m_szAppPath`；
3. 若 EXE 同目录没有 `popularData.json`，创建一个内容为 `{}` 的 JSON 文件；已有文件不会被覆盖；
4. 创建并显示主对话框 `CNetScanDemoDlg`；
5. 主窗口关闭后保存系统、任务、图层和校准参数。

### 5.2 参数文件

程序使用二进制方式直接保存 C++ 结构体：

| 文件 | 对应结构体 | 用途 |
|---|---|---|
| `userparam.dat` | `RYUSR_PARAM` | 系统及喷头控制参数 |
| `job.dat` | `PRTJOB_ITEM` | 打印任务参数 |
| `pmc.dat` | `PRTIMG_LAYER` | 图层打印参数 |
| `Calibration.dat` | `RYCalbrationParam` | 校准参数 |

**维护约束：必须保持 `pmc.dat` 向后兼容。** 用户从旧版直接替换 EXE 后，新版必须能读取原有的 `pmc.dat` 并保留仍受支持的图层设置，不得要求用户删除配置或重新录入。当前程序按 `PRTIMG_LAYER` 的原始二进制布局读写文件，因此不得改变已保存字段的顺序、类型、大小、对齐或含义。移除界面设置时，不要同步删除其对应的结构体字段。修改图层配置相关代码时，应使用旧版生成的 `pmc.dat` 验证加载结果，不要只验证新版文件。

「校准与补偿」中的往返差、组偏移和组内偏移统一以 **X 轴光栅计数**输入和显示，支持带符号整数，不按光栅 DPI 或校准 DPI 换算。`userparam.dat` 和 SDK 原本使用的就是光栅计数，旧文件无需迁移。

### 5.3 主界面初始化

`CNetScanDemoDlg::OnInitDialog()` 的主要工作：

1. 读取上述参数文件；若文件不存在则加载默认值；
2. 初始化窗口图标和控件；
3. 调用 `InitSystem()` 初始化打印设备；
4. 启动设备和打印状态监控线程。

### 5.4 设备初始化

`CNetScanDemoDlg::InitSystem()` 的主要调用顺序：

```cpp
DEV_OpenDevice(m_hWnd, appPath);
DEV_DeviceIsConnected();
DEV_UpdateParam(&g_sysParam);
DEV_InitDevice(ZERO_POSITION);
g_pSysInfo = DEV_GetDeviceInfo();
AfxBeginThread(MonitorThread, this);
```

流程说明：

1. 打开设备并将主窗口句柄传给 SDK，用于可能的事件通知；
2. 轮询检查控制板连接状态；
3. 向设备下发系统参数 `g_sysParam`；
4. 使用零点位置 `ZERO_POSITION` 初始化设备；
5. 获取 `PRINTER_INFO`，读取系统颜色数、控制板、驱动板和喷头状态；
6. 启动 `MonitorThread`，持续查询打印状态、编码器位置和温度/电压信息。

---

## 6. 打印核心流程

主逻辑位于 `NetScanDemoDlg.cpp`。

### 6.1 启动任务

用户点击“开始任务”后，`OnBnClickedButtonStartjob()` 会执行：

1. 对 BMP 类型图像调用 `GetSrcData()`，读取源图像数据；
2. 检查图像是否加载成功；
3. 弹出 `CPrtJobDlg`，设置任务参数；
4. 创建命名互斥体 `Mutex`；
5. 同时启动两个线程：
   - `PrintThreadSeparate`：创建打印任务、写入图层数据；
   - `PrintThread`：启动图层打印、获取 PASS 并触发喷印。

### 6.2 图层写入线程：`PrintThreadSeparate`

核心调用顺序：

```cpp
IDP_SartPrintJob(&g_testJob);
IDP_WriteImgLayerData(pLayer, pBmpFile, m_nPrtDataSize);
```

说明：

- 先调用 `IDP_SartPrintJob()` 在 SDK 内创建任务；
- 针对每一个打印图层，设置 `nLayerIndex` 后调用 `IDP_WriteImgLayerData()`；
- 图像数据由 `m_pPrtData[MAX_COLORS]` 提供，最多支持 16 个颜色通道；
- `PrtBuffNum` 用于限制缓冲图层数，当前上限为 5；
- 图层数据写入和打印执行通过互斥体协调。

### 6.3 PASS 打印线程：`PrintThread`

核心调用顺序：

```cpp
passCount = IDP_StartLayerPrint(layerIndex);
pass = IDP_GetPassItem(layerIndex, passIndex);
IDP_DoPassPrint(pass);
IDP_FreeImageLayer(layerIndex);
```

详细逻辑：

1. 等待图层数据被写入 SDK 缓冲区；
2. 调用 `IDP_StartLayerPrint(layerIndex)` 请求 SDK 处理图层；
3. SDK 返回该图层需要执行的 PASS 数量；
4. 对每个 PASS 循环调用 `IDP_GetPassItem()`；
5. 当 PASS 数据状态满足可打印条件时，调用 `IDP_DoPassPrint()`；
6. 图层完成后，调用 `IDP_FreeImageLayer()` 释放 SDK 中的图层资源。

### 6.4 外部运动联动

MFC 程序不直接控制运动平台。打印时通过 TCP 向 Python/PLC 发送 PASS 就绪事件，并监测打印编码器位置来判断当前 PASS 是否完成。

---

## 7. 关键数据结构

定义于 `Inc/ryprtapi.h`。

| 结构体 | 作用 |
|---|---|
| `PRTIMG_LAYER` | 图层属性：分辨率、尺寸、颜色数、灰阶、打印方向、缩放、羽化、密度、扫描速度等 |
| `PassDataItem` | 单个 PASS 的状态、步进距离、起始编码器位置、打印列数、方向等 |
| `PRTJOB_ITEM` | 打印任务：名称、位置、裁切尺寸、输出 DPI、任务控制选项等 |
| `PRINTER_INFO` | 控制板、驱动板、喷头、系统状态、实时打印状态等信息 |
| `PrtRunInfo` | 当前打印运行状态、PASS 序号、剩余打印列、编码器值等 |
| `RYUSR_PARAM` | 系统和喷头控制参数，包括喷头电压、温度、色条、喷头偏移等 |
| `RYCalbrationParam` | 校准打印的类型、位置、DPI、速度、灰阶等参数 |
| `ADIB_PARAM` | ADIB 板的电压、温度、气压和状态信息 |

---

## 8. 维护注意事项与风险

### 8.1 源代码编码和字符集不统一

本工程约定代码文件使用 **CRLF 换行符 + GBK（ANSI）编码**。非代码文件可以使用GBK或者 UTF-8（含 BOM）。

修改或新增 `.cpp`/`.h` 等代码文件时，请保持 **CRLF 换行符 + GBK 编码** 约定不变：

- 新增源文件一律使用 CRLF 换行 + GBK（ANSI）编码保存；
- 编辑已有源文件时保留其原有编码与换行符，不要混用 UTF-8/LF；
- 如发现乱码，以 GBK 编码重新读取后再编辑。

同时工程配置中：

- Win32 使用 Unicode；
- x64 使用 MultiByte。

建议后续统一：

1. 全部源文件转换为 UTF-8；
2. Win32 和 x64 统一使用 Unicode；
3. 明确 SDK 的 ANSI/Unicode 接口边界，必要时使用 `CStringA` / `CStringW` 进行转换。

### 8.2 子线程直接操作界面

`MonitorThread` 中会直接调用 `UpdateVTListInfo()`、`UpdatePrtState()`，而这些函数会访问并更新 MFC 控件。

MFC 界面通常应只由主 UI 线程更新。建议使用 `PostMessage()` 或自定义消息通知主线程进行刷新，避免偶发界面卡死、跨线程访问异常或程序不稳定。

### 8.3 动态数组释放方式

代码中存在如下形式：

```cpp
LPBYTE pDataBuf = new BYTE[nBufSize];
// ...
delete pDataBuf;
```

对于 `new[]` 分配的数组，应使用：

```cpp
delete[] pDataBuf;
```

否则属于未定义行为，可能造成堆损坏。

### 8.4 参数文件的二进制兼容性

当前参数文件直接写入整个 C++ 结构体。这种方式依赖：

- 结构体字段顺序；
- 编译器对齐方式；
- 32/64 位平台；
- SDK 版本；
- `bool`、`long` 等基础类型大小。

若升级 SDK 或切换平台，旧 `.dat` 文件可能失效。建议至少增加文件头、版本号、长度、校验，并在加载时进行兼容性校验。

### 8.5 线程结束与资源回收

打印过程中涉及互斥体、图层缓冲、SDK 任务、MFC 工作线程。需要重点验证：

- 用户停止任务时，两个打印线程是否都能及时退出；
- 提前 `return` 是否遗漏 `ReleaseMutex()`；
- 图层失败或任务中止时，是否调用 `IDP_FreeImageLayer()`；
- 命名互斥体句柄是否在任务结束后关闭；
- 程序关闭时是否先停止监控线程和打印线程，再关闭设备。

### 8.6 设备连接超时判断

初始化中使用 `clock()` 和 `Sleep()` 处理连接超时。建议使用：

```cpp
GetTickCount64();
```

或：

```cpp
std::chrono::steady_clock;
```

以得到更清晰可靠的实际时间间隔判断。

---

## 9. 建议阅读顺序

如需继续理解或维护该项目，建议按以下顺序阅读：

1. `单卡网络版扫描系统打印开发手册 .pdf`；
2. `Inc/RYPrtCtler.h`：了解 SDK 可调用接口；
3. `Inc/ryprtapi.h`：了解设备、任务、图层和 PASS 数据结构；
4. `NetScanDemo/NetScanDemo.cpp`：了解程序入口与参数保存；
5. `NetScanDemo/NetScanDemoDlg.cpp`：重点阅读：
   - `OnInitDialog()`；
   - `InitSystem()`；
   - `OnBnClickedButtonStartjob()`；
   - `PrintThreadSeparate()`；
   - `PrintThread()`；
   - `MonitorThread()`；
6. 各功能对话框：`CPrtJobDlg`、`CImgLayerSetDlg`、`CSysParamDlg`、`CVTSetDlg` 等。

---

## 10. Socket 通信协议

### 10.1 服务端信息

程序启动后会自动启动 TCP Socket Server，程序关闭时会停止监听并断开所有客户端。

| 项目 | 当前值 |
| --- | --- |
| 协议 | TCP/IPv4 |
| 监听地址 | `127.0.0.1` |
| 监听端口 | `19090` |
| 文本编码 | 命令、响应和主动事件均为 ASCII |
| 命令分隔符 | `\r\n` 或 `\n` |
| 单个客户端接收缓存上限 | 4096 字节 |


### 10.2 建立连接

客户端连接成功后，服务端首先发送：

```text
NETSCAN_SERVER_READY\r\n
```

客户端应读取到该消息后再发送控制命令。

#### Python 双向建连与启动前确认

两端均可主动建立同一条双向通信通道：

- Python 主动连接 MFC：`127.0.0.1:19090`，保留原有方式；
- MFC 主动连接 Python：`127.0.0.1:19091`。Python 的 `[printer_listener]` 配置默认监听此地址；MFC 当前使用固定的本机地址和端口。

MFC 在没有已识别的 Python 通道时自动尝试连接 Python，重试间隔至少 1 秒；两端的启动顺序不受限制。Python 对主动连接和被动接受统一管理，只保留一条通道，避免同一打印事件被处理两次。两种连接方向上的 `EVENT`、`FLASH`、`PRESS_INK` 协议相同。

Python 在任一方向建连后立即发送身份帧，MFC 确认：

```text
Python -> MFC: HELLO PLC\r\n
MFC -> Python: OK HELLO PLC\r\n
```

用户确认任务参数后、启动 SDK 任务前，**Debug 和 Release 都必须完成本次往返探测**：

```text
MFC -> Python: PING TOKEN=1\r\n
Python -> MFC: PONG TOKEN=1\r\n
```

`TOKEN` 每次检查递增，只接受已发送 `HELLO PLC` 的通道返回的当前编号，旧回包不能通过新检查。探测等待时间为 3 秒；未收到匹配回包时，MFC 提示通信失败，不创建打印线程、不调用 SDK 启动任务，也不广播 `START_JOB`。检查期间冻结任务编辑，关闭窗口会取消启动。正在压墨时拒绝启动，应等待压墨完成后再试。握手由 Python 接收线程处理，不触发机械运动。

必须更新两端程序；旧版 Python 不支持握手，将无法通过启动检查。该检查确认 Python 通道在启动时可双向通信，不代表 PLC 设备已就绪，也不保证任务过程中永不断线；本次没有改变运行中的运动或急停策略。

#### Python“重置编码”流程

Python 的“重置编码”按钮位于轴控制的点动区域下方。它不是单独调用复位接口，而是按顺序执行：**预约维护 → PLC 移动到配置的零点并确认停稳 → 发送 MFC 复位指令 → Python 固定等待 2 秒 → PLC 移动到配置的起始位置并确认到位 → 释放预约**。两处 X 目标来自 Python `config.toml` 的 `[auto_cycle].x_zero` / `x_home`，不写死为 `0` / `-5`。

```text
Python -> MFC: ENCODER_RESET_BEGIN TOKEN=1\r\n
MFC -> Python: OK ENCODER_RESET_BEGIN TOKEN=1\r\n
# Python确认PLC的新POS在配置零点附近连续稳定之后：
Python -> MFC: RESET_ENCODER TOKEN=1\r\n
MFC -> Python: OK RESET_ENCODER TOKEN=1 ENC=1048576\r\n
# 兼容原有OK回包，但Python不等待/不依赖此成功回复；
# Python发完RESET指令起固定等待2秒，再移动X到配置的起始位置。
# Python确认PLC的新位置上报已到配置的起始位置之后：
Python -> MFC: ENCODER_RESET_END TOKEN=1\r\n
MFC -> Python: OK ENCODER_RESET_END TOKEN=1\r\n
```

- `TOKEN` 为正整数，每次新流程必须使用新编号。预约绑定当前 Python Socket 和编号；其他连接或旧编号不能执行或释放此预约。结果缓存限当前预约，完成后的 `END` 不提供重试补发；回包超时应取消流程，而不是重用编号执行。
- `BEGIN` 不执行硬件复位。设备必须已初始化成功且 SDK 当前报告连接正常；打印中、正在检查启动通信、墨路窗口打开、压墨活动、J62 IO反馈打开或已知关闭失败时均拒绝预约。SDK关闭J62失败会锁存未知状态，须排除输出故障后成功关闭或重启并初始化设备。预约期间禁用 MFC 启动任务和本地复位按钮，并拒绝本地/Socket 闪喷、墨路控制和 Socket 压墨。
- `RESET_ENCODER` 在 MFC UI 线程执行与本地按钮共用的 `DEV_ResetPrinterEncValue(ZERO_POSITION)`。MFC 沿用已有协议，只有 SDK 返回成功才发送 `OK`；同一预约的执行结果缓存，重复请求不再次改零点。`ENC` 是请求设置的目标值，不代表 PLC 的机械坐标或硬件读回确认。Python 不以该成功回包作为返程条件，而是在发完复位指令后用可取消定时器固定等待 2 秒，再返回配置的起始位置；2 秒等待不是硬件执行完成的证明。
- Python 停止、失败或超时时可发送 `ENCODER_RESET_CANCEL TOKEN=1`，MFC 回复同名 `OK`。取消幂等，旧取消不影响新预约；Socket 断开也释放该连接的预约。MFC 不替 Python 发送任何机械运动指令。
- 错误格式为 `ERR <命令> TOKEN=<编号> REASON=<原因>`，原因包括 `INVALID_TOKEN`、`NOT_READY`、`STOPPING`、`BUSY`、`NOT_RESERVED`、`NOT_RESET`、`FAILED`。未成功复位不能使用 `END` 完成流程，必须取消。
- MFC 原有“重置编码”按钮仍只复位编码器，不移动 X；打印、通信检查或 Python 复位流程期间不能单独执行。

可从仓库根目录运行无硬件处理器测试：`python -B -m unittest discover -s tests -p test_encoder_reset_mfc.py -v`。测试从真实 GBK 源码抽取预约/复位处理器，使用 MSVC 编译及假 SDK 验证，不启动 GUI、不加载厂商 DLL、不连接设备；未安装 Windows/MSVC 时跳过。

### 10.3 命令格式

每条命令必须以换行符结束。服务端能够处理 TCP 分包、粘包以及一次发送多条命令的情况。命令不区分大小写。

当前支持的命令：

| 命令 | 作用 |
| --- | --- |
| `HELLO PLC` | Python 通道身份确认，返回 `OK HELLO PLC` |
| `PONG TOKEN=<编号>` | Python 对本次启动通信探测的响应；不执行硬件操作 |
| `GET_ENCODER` | 返回当前 MFC 光栅尺读数，格式为 `ENCODER POS=0x<8位十六进制> DEC=<十进制>`；只读，不改变设备状态 |
| `ENCODER_RESET_BEGIN TOKEN=<编号>` | 预约 Python 重置编码流程，禁止启动打印，不执行硬件复位 |
| `RESET_ENCODER TOKEN=<编号>` | 在所属预约中复位编码器到 `ZERO_POSITION`，成功回复包含 `ENC=1048576` |
| `ENCODER_RESET_END TOKEN=<编号>` | 成功复位并由 Python 确认回程后释放预约 |
| `ENCODER_RESET_CANCEL TOKEN=<编号>` | 取消并释放所属预约，不执行运动 |
| `FLASH` | 将闪喷操作投递到 MFC 主界面线程，并调用 `CNetScanDemoDlg::OnBnClickedButtonFlash()` |
| `PRESS_INK <秒数>` | 打开 J62（`0x8`）压墨输出，到达指定时间后自动关闭；秒数范围为 `(0, 3600]` |

`GET_ENCODER` 由 Python 位置记录按钮每 100 ms 请求一次。MFC 读取
`DEV_GetPrinterEncValue()` 并立即返回，例如 `ENCODER POS=0x00123456 DEC=1193046`。

调用示例：

```text
FLASH\r\n
PRESS_INK 2.5\r\n
```

`FLASH` 是切换命令，其行为与用户点击界面上的“闪喷”按钮相同：

- 当前未处于闪喷状态时，调用 `IDP_FlashPrtCtl(true)` 启动闪喷；
- 当前已经处于闪喷状态时，调用 `IDP_FlashPrtCtl(false)` 关闭闪喷；
- 按钮文字会按照现有界面处理逻辑同步更新。

`PRESS_INK` 必须提供压墨时间，单位为秒，支持小数。服务端在 MFC 主界面线程中调用
`MVT_SetOutPut(0, 0x8, true)` 打开 J62，并以 100 ms 定时器检查时间；到时调用
`MVT_SetOutPut(0, 0x8, false)` 关闭。客户端会在压墨结束后收到最终响应，而不是只收到“已开始”。

### 10.4 服务端响应

| 响应 | 含义 |
| --- | --- |
| `OK FLASH BEFORE=OFF AFTER=ON\r\n` | 控制成功；修改前关闭，修改后开启 |
| `OK FLASH BEFORE=ON AFTER=OFF\r\n` | 控制成功；修改前开启，修改后关闭 |
| `ERR FLASH GET_STATE_FAILED BEFORE=UNKNOWN AFTER=UNKNOWN\r\n` | 无法读取当前闪喷状态，因此没有执行修改 |
| `ERR FLASH BUSY BEFORE=UNKNOWN AFTER=UNKNOWN\r\n` | 正在执行Python重置编码流程，未查询或改变闪喷状态 |
| `ERR FLASH CONTROL_FAILED BEFORE=OFF AFTER=OFF\r\n` | 启动闪喷失败，状态保持关闭 |
| `ERR FLASH CONTROL_FAILED BEFORE=ON AFTER=ON\r\n` | 关闭闪喷失败，状态保持开启 |
| `ENCODER POS=0x00123456 DEC=1193046\r\n` | 当前 MFC 光栅尺读数（十六进制和十进制） |
| `ERR GET_ENCODER REASON=NOT_READY\r\n` | Python 通道尚未完成身份确认 |
| `OK PRESS_INK SECONDS=2.500 RESULT=COMPLETED STATE=OFF\r\n` | 压墨执行完成，J62 已关闭 |
| `ERR PRESS_INK INVALID_TIME RANGE=(0,3600]\r\n` | 未提供时间、格式错误、时间不大于 0 或超过 3600 秒 |
| `ERR PRESS_INK BUSY\r\n` | 已有一个 Socket 压墨任务正在执行 |
| `ERR PRESS_INK START_FAILED STATE=OFF\r\n` | J62 打开失败或压墨定时器创建失败 |
| `ERR PRESS_INK STOP_FAILED STATE=UNKNOWN\r\n` | 到时关闭 J62 失败，实际输出状态未知 |
| `ERR PRESS_INK TIMEOUT STATE=OFF\r\n` | 服务端等待异常超时，已请求强制关闭 J62 |
| `ERR UNKNOWN_COMMAND\r\n` | 命令无法识别 |
| `ERR COMMAND_TOO_LONG\r\n` | 当前客户端尚未形成完整命令的数据超过 4096 字节，缓存已清空 |
| `ERR SERVER_STOPPING\r\n` | 程序正在退出，命令无法投递到主界面线程 |

其中 `BEFORE` 表示调用前的闪喷状态，`AFTER` 表示调用完成后的闪喷状态；`ON` 为开启，`OFF` 为关闭。Socket 线程会等待主界面线程完成 `IDP_GetPrintState()` 和 `IDP_FlashPrtCtl()` 调用后再发送响应，因此 `OK` 表示底层控制接口已经返回成功。

### 10.5 服务端主动事件

用户在界面中确认启动任务，且目录校验、作业参数确认和打印线程创建均成功后，服务端会向当时所有已连接的客户端广播：

```text
EVENT START_JOB TOTAL_LAYERS=3\r\n
```

`TOTAL_LAYERS` 是扫描打印根目录得到的数据总层数，即连续编号子文件夹的数量。

每一层的 PASS 计算完成并确认结果有效后，服务端会广播该层开始事件。层号与打印根目录中的子文件夹编号一致，从 1 开始：

```text
EVENT LAYER_START LAYER=1\r\n
```

每个 PASS 就绪时，服务端还会广播：

```text
EVENT PASS_READY CURRENT=3 TOTAL=16 STEP=1714 EMPTY=0\r\n
```

| 字段 | 含义 |
| --- | --- |
| `CURRENT` | 当前 PASS 序号，从 1 开始 |
| `TOTAL` | 当前图层的 PASS 总数 |
| `STEP` | 每层第一个 PASS 使用 `pPrtPassDes->fYMinJetImgPos * 1000`，表示该层的 Y 起始位置，发送单位为 um；其余 PASS 使用 `pPrtPassDes->nStpVector`，表示打印前的 Y 步进量，单位为 um |
| `EMPTY` | 当前 PASS 的 `bIsNullPass`，`1` 表示空 PASS，`0` 表示非空 PASS |

所有图层正常打印完成、显示“打印完成”弹窗时，服务端会在弹窗显示前广播：

```text
EVENT PRINT_JOB_COMPLETED TOTAL_LAYERS=3\r\n
```

该事件仅在全部图层正常完成时发送；用户中途停止任务或发生打印错误时不会发送。`TOTAL_LAYERS` 是本次打印任务的数据总层数。

主动事件会按产生顺序进入发送队列，因此连续就绪的 PASS 不会互相覆盖。主动事件不是客户端命令，客户端不需要回复。事件只发送给广播时已经连接的客户端，不提供持久化历史补发；新任务仍必须通过上述 Python 通信检查。运行中断线不会自动重放历史事件，也不在此处自动修改运动或急停策略。

---

## 11. 文件夹分层打印

BMP 打印数据改为从用户选择的根文件夹中自动发现。目录格式如下：

```text
打印根文件夹/
├─ 1/
│  ├─ 1.bmp
│  ├─ 2.bmp
│  └─ ...
├─ 2/
│  ├─ 1.bmp
│  └─ ...
└─ 3/
   └─ 1.bmp
```

规则如下：

- 图层子文件夹必须从 `1` 开始按正整数连续编号；每个子文件夹代表一个打印层；
- 图层数据类型固定为 BMP；每层的 BMP 必须从 `1.bmp` 开始连续编号，实际文件数量自动成为该层的 `nColorCnts`；
- 受 SDK 的 `MAX_COLORS` 限制，每层最多支持 16 个 BMP 颜色通道；
- 每层内的所有 BMP 必须具有完全一致的宽度和高度，并且必须是完整、未压缩的 1-bit BMP；
- 启动任务前会扫描并校验所有图层。任一目录序号、图片序号、格式或尺寸不符合要求时，会弹窗报警并且不启动任务；
- 打印采用严格的顺序流程：读取当前层、写入 SDK、执行该层全部 PASS、释放该层，确认当前层完成后才读取下一层；
- 作业设置中的图层数量由扫描到的子文件夹数量自动确定，颜色通道数由每层的 BMP 数量自动确定。

---

### 11.1 喷头状态图快捷目录（popularData.json）

点击主界面的「加载状态图」时，程序读取 EXE 同目录的 `popularData.json`，使用 `statusImgPath` 指定的打印根文件夹。如果没有此字段，会提示选择目录；确认后将路径保存到该字段，保留 JSON 中的其他字段。取消选择不改动文件或当前目录。

快捷按钮和手动选择打印目录共用同一套预览和 `config.json` 加载逻辑，不会自动开始打印。要重新选择快捷目录，可在程序空闲时从 `popularData.json` 删除 `statusImgPath` 字段，再点击按钮。

### 11.2 文件夹临时打印参数（config.json）

可在**打印根文件夹**（与 `1`、`2` 等图层子文件夹同级）放置 UTF-8 `config.json`：

```json
{
  "xdpi": 1200,
  "ydpi": 300,
  "inkRatio": 1,
  "featherLevel": 3,
  "repeatLayerNum": 4
}
```

- `xdpi` 对应图层设置的“图像 XDPI”，须为正数；`ydpi` 对应“图像 YDPI”，须为正整数。
- `inkRatio` 对应“图层墨量”：整数 `1` 表示原始墨量，`2`～`8` 表示相应倍数，不是百分比或像素抽取密度。
- `featherLevel` 对应“PASS 衔接羽化方式”：整数 `0` 表示不羽化，`1`～`6` 对应 L1～L6。不支持自定义羽化（`7`）。
- `repeatLayerNum` 是**总打印层数**，须为 `1`～`1000` 的整数，省略时为 `1`。根目录只有一个图层子目录 `1` 时，例如设置 `4`，会把同一层依次作为第 1～4 层打印：任务进度和 PLC 图层事件与实际有 4 个副本目录时相同，但不会在磁盘上复制文件。已有多个图层目录时，仍按实际目录逐层打印，不重复。
- 各项均可省略。不支持其他字段或注释；文件最大 64KB。
- 选择目录时读取并临时应用，图层设置窗口及预览物理尺寸随之更新；每次启动打印还会重新读取，支持修改配置后重复打印同一目录。
- 任务全部完成、用户停止并清理完成、SDK/线程启动失败、取消任务设置、通信检查失败，均恢复被覆盖字段的原值；切换目录或空闲退出时也会恢复。没有配置文件则按原设置打印。
- 临时覆盖不会保存到 `pmc.dat`；打开图层设置并确认时，保存副本会剔除文件夹覆盖，仅保留原默认值及其他图层设置的修改。
- 配置读取或校验失败会阻止启动，不会静默忽略错误后按其他参数打印。
- 打印及停止清理期间禁止修改目录和图层参数，也不能再次启动；如需退出，先停止并等待清理。完成提示和 Python 完成事件只在清理及参数恢复之后发出。

---

## 12. 总结

`NetScanDemo` 是一个围绕 `RYPrtCtler` SDK 建立的 MFC 打印控制演示程序。其最核心的架构是：

```text
设备初始化
  → 创建打印任务
  → 图层数据异步写入 SDK 缓冲
  → SDK 生成 PASS
  → 按 PASS 控制运动平台与喷印
  → 监控实时状态并释放图层资源
```

项目已具备较完整的工业打印控制示例功能，但在编码统一、线程 UI 更新、异常路径资源管理、参数文件兼容性等方面存在较明显的维护改进空间。
