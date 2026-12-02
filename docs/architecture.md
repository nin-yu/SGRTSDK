# SGRTSdk 架构

## 1. 定位

SGRTSdk 是单目结构光（BPS）与点云配准的**交付面**，不是算法开发平台。

- 算法源码始终留在开发平台 Mono-BPS（`Shared/RegistrationPanel`、`Shared/ReconDLL`、`Shared/CameraControl` 等）。
- 本仓库只放：C ABI 外壳、构建脚本、公共头、托管绑定、示例、文档、许可证。
- 同一份算法只有一处源码；本仓库不复制、不改写算法实现。
- kV 标记球检测/跟踪不在本 SDK 的交付范围内。

```text
Mono-BPS  ──(编译期引用源码)──►  native/*.pro  ──►  2 个原生 DLL
                                                     │
                                   include/sgrt/*.h  │
                                                     ▼
                                    csharp/src/SgrtSdk  (net8.0)
                                                     │
                                    csharp/src/SgrtSdk.Wpf (net8.0-windows)
                                                     │
                                      WPF / 控制台 / 服务
```

## 2. 模块边界

| 模块 | 产物 | 职责 | 不负责 |
| --- | --- | --- | --- |
| BPS | `BPSSDK.dll` | 相机 + 投影仪启停、结构光重建编排、点云回调 | 配准、追踪、UI |
| Registration | `RegistrationDLL.dll`（由 Mono-BPS 构建） | 配准：一个 DLL 两套接口——`REGENGINE_API` C++ 类（算法本体）+ `REG_C_API` C 函数（句柄、错误码、POD 转换） | 采集、重建、UI |

`RegistrationDLL` 的算法与 C ABI 外壳在同一份源码树里（`Mono-BPS/Shared/RegistrationPanel`），
因此只产出一个 DLL。SGRTSdk 对它**只打包、不编译**：`native/` 下没有配准工程。

依赖链（运行期）：

```text
BPSSDK ─► CameraControlDLL ─► MVSDKmd / MVCameraControl / opencv_world / Qt6Widgets
        ├► ProjectorControlDLL
        └► ReconDLL ─► pcl_common / pcl_io / Qt6Core / vcomp140

RegistrationDLL ─► pcl_common / pcl_registration / pcl_features / pcl_filters /
                   pcl_search / pcl_kdtree / Qt6Core
                └► pcl_io / pcl_io_ply ─► VTK(10 DLL)   ← 仅 C API 的 PCD/PLY 文件读取
```

配准算法本身（`registration_engine.cpp`）只用 PCL 的算法子集，不碰 `pcl_io`；
VTK 那 10 个 DLL 完全由 C API 里的文件加载函数（`regLoadSourceCloud` / `regLoadTargetCloud`）引入。
调用方改用 `regLoad*CloudFromBuffer` 直传内存点云后，删掉文件加载分支即可整条断掉 VTK。

## 3. 公共头与版本

```text
include/sgrt/                      ← 交付包里的布局
  SgrtSdk.h                伞头，只聚合，不新增类型
  sgrt_version.h           SGRTSDK_VERSION_* / SGRTSDK_ABI_VERSION
  bps/{bps_c_api.h,bps_config.h,BPSSDK_exports.h}
  registration/{registration_c_api.h,RegistrationDLL_exports.h}
```

- `include/sgrt/` 是集成方看到的唯一公共头布局。其中 `registration/` 下的两个头
  **源码不落在本仓库**：它们与 `registration_c_api.cpp` 同龄，都住在 `Mono-BPS/Shared/RegistrationPanel/c_api/`，
  打包时由 `scripts/package_sdk.bat` 装配进交付包。本仓库 `include/` 在源码态缺这一层，是设计选择。
- `native/` 下不保留任何公共头。
- 结构体 layout 变化时递增各自模块的 ABI 宏：
  - `BPS_ABI_VERSION` → `bps_abi_version()`（1.1.0：1）
  - `REG_ABI_VERSION` → `reg_abi_version()`（1.1.0：**2**，因配准算法枚举语义修正）
- 托管层 `SgrtVersion.RequireAll()` 在初始化时同时校验两者，任一不匹配立即抛
  `SgrtSdkException(module, actualAbi, ...)`；`tests/consumer_qmake` 也做
  `bps==1 && reg==2` 的运行时断言。
- `SGRTSDK_ABI_VERSION`（sgrt 公共头层，1.1.0：1）只标识公共头这一层的契约，
  不代表两个模块 ABI 已合并。三者互不相等是允许的：`sgrt 1 / bps 1 / reg 2`。
- `manifest.json` 由 `scripts/make_manifest.ps1` 从两个 C 头解析 ABI 后生成，
  `VERSION.txt` 同步写入 `managed 1.1.0 / bps abi 1 / reg abi 2`。

## 4. 线程模型

| 模块 | 规则 |
| --- | --- |
| BPS | 同一 `BpsSession` 的所有 `bps*` 调用需串行化。点云/状态回调在原生处理线程上**直接调用**，不经 Qt 队列；回调内禁止调用 `Stop` / `Dispose` / 任何 `bps*`（同线程重入死锁）。点云缓冲在回调返回后失效，托管层已在回调内拷贝为 `float[]`。 |
| Registration | 单个 `RegistrationDLL` 实例非线程安全；多线程请各自实例化。C ABI 的 `RegHandle` 与 C++ 的 `RegistrationEngine` 是同一份实现。 |

WPF 侧用 `SgrtSdk.Wpf.DispatcherExtensions.ForwardToUiThread` 把 BPS 事件转到 UI 上下文；
非 WPF 宿主可直接使用 `SynchronizationContext` 重载。

## 5. 状态码（不统一，只文档化）

两个模块的负数含义不同，**没有**做数值归一。托管层用
`SgrtSdkException.Module + NativeCode + NativeMessage` 保留原语义。

### BPS

| 值 | 含义 | 典型函数 |
| --- | --- | --- |
| `0` | 成功 | `bpsLoadCalibration` / `bpsSetReconParams` / `bpsStartRecon` / `bpsStopRecon` / 回调注册 |
| `>0` | 计数、写入长度、订阅 id 或布尔 1 | `bpsEnumerateCameras` / `bpsSdkVersion` / `bpsIs*` / `bpsRegister*Callback` |
| `-1` | 句柄无效或参数非法 | 所有带会话检查的函数；空标定路径；非法 `mode` |
| `-2` | 当前状态不允许（运行中改标定/参数、重复启动） | `bpsLoadCalibration` / `bpsSetReconParams` / `bpsStartRecon` |
| `-3` | 相机未打开或未设置标定 | `bpsStartRecon` |
| `-4` | 标定加载失败 | `bpsStartRecon` |
| `-5` | 管线启动/相机武装失败 | `bpsStartRecon` |
| `-6` | 投影仪启动失败 | `bpsStartRecon` |

状态回调 code 分段（定义见 `bps_config.h`）：

| 段 | code | 语义 |
| --- | --- | --- |
| 状态 | `1001/1002/1003/1004/1005/1006` | started / stopped / device info / paused / resumed / OneShot 完成 |
| 警告 | `2001/2002` | 取帧停滞丢批 / 空点云（SDK 内按 1Hz 限流发射） |
| 错误 | `3001/3002/3003/3004/3005` | 设备 / 重建 / 投影仪 / 相机中断 / 连续错误停机 |

`BpsContext` 持有 `consecutiveErrors`（阈值 5）、`lastWarnTimeMs`（限流）、
`reconAborted`。发射点集中在 `bps_c_api.cpp` 的 `noteError()`：
`BpsCloudSink` 上报空云与成功帧、`BpsCameraBatchSource` 上报取帧停滞/采集中断、
管线 `errorOccurred` 与投影仪启动失败也汇入此处。达阈值时只停投影仪与批次源、
置 `running=false` 并发 3005，**不调用 `pipeline->stop()`**（可能在 worker 回调
线程，重入死锁）；宿主收到 1006 / 3005 后统一调 `bpsStopRecon` 释放管线（D6）。

D4：厂商 `PC_CloseProjector → PC_InitProjector` 失败，`bpsResumeRecon` 因此重启
重建管线并重新 `loadCalibration`；标定路径/参数/mtime 不变，验收按「恢复首帧 ≤2s、
点数 ±5%」判定。

### Registration

| 值 | 含义 |
| --- | --- |
| `0` | 成功 |
| `-1` | 句柄无效、输出指针为空、路径为空 |
| `-2` | 前置条件缺失（源/目标点云未加载、无对齐结果）或参数非法（矩阵长度/ROI 边界） |
| `-3` | 操作失败（PCD 加载失败、粗对齐失败、保存失败） |
| `-4` | 内部异常（C++ 异常在边界内被捕获） |

## 6. 单一来源与构建

- 原生构建只引用开发平台源码：`native/*/*.pro` 通过 `SGRT_MONOBPS_ROOT` 定位。
- 托管层只有一个 ABI 定义：`csharp/src/SgrtSdk/{Bps,Registration}`；示例与 WPF 层只引用库，不重复 P/Invoke。
- 交付包由 `scripts/package_sdk.bat` 从 `build/release`、`csharp/src`、`include`、`examples`、`docs`、`licenses` 组装。

## 7. 交付包布局

```text
out/SGRTSdk/
  bin/core/          SDK DLL + 算法运行库（OpenCV/PCL/VTK/Qt）+ platforms/qwindows.dll
  bin/driver/        相机厂商运行库（海康 MVS / IMV），接设备时必需
  include/sgrt/      公共 C 头（伞头 SgrtSdk.h）
  lib/*.lib          2 个导入库
  lib/net8.0-windows SgrtSdk.dll + SgrtSdk.Wpf.dll（含 xml/pdb）
  SGRTSdk.pri        外部 qmake 一行 include
  manifest.json      sha256 / 版本 / ABI / 5 DLL 清单
  examples/          控制台与 WPF 示例源码
  docs/              架构、WPF 接入、验证
  licenses/          第三方许可证与声明
  VERSION.txt
```

运行库按 `bin/core` / `bin/driver` 分层，逐 DLL 的来源与必要性见 `docs/dependencies.md`。每次打包的层内 DLL 数量会写入 `VERSION.txt`。
