# SGRTSdk 架构

## 1. 定位

SGRTSdk 是单目结构光（BPS）与点云配准的**交付面**，不是算法开发平台。

- 算法源码留在开发平台 Mono-BPS（`Shared/RegistrationPanel`、`Shared/ReconDLL`、`Shared/CameraControl` 等）。
- 本仓库只放 C ABI 外壳、公共头、托管绑定、构建/打包脚本、示例、文档与许可证。
- 同一份算法只有一处源码；本仓库不复制、不改写算法实现。
- kV 标记球检测/跟踪不在交付范围内。

```text
Mono-BPS ──(编译期引用源码)──► native/*.pro ──► BPSSDK.dll
                                      │
RegistrationPanel ──(开发平台构建)─────┴──► RegistrationDLL.dll
                                      │
                         include/sgrt/*.h + lib/*.lib
                                      ▼
                     csharp/src/SgrtSdk (net8.0)
                                      │
                     csharp/src/SgrtSdk.Wpf (net8.0-windows)
                                      ▼
                         WPF / 控制台 / 服务 / C++ / Python
```

## 2. 模块边界

| 模块 | 产物 | 职责 | 不负责 |
| --- | --- | --- | --- |
| BPS | `BPSSDK.dll` | 相机 + 投影仪启停、结构光重建编排、预览、点云/状态/帧回调 | 配准、追踪、UI |
| Registration | `RegistrationDLL.dll`（Mono-BPS 构建） | 一个 DLL 双接口：`REGENGINE_API` C++ 算法类 + `REG_C_API` 句柄式 C 函数 | 采集、重建、UI |
| 托管层 | `SgrtSdk.dll` / `SgrtSdk.Wpf.dll` | P/Invoke、POD 映射、异常映射；WPF Dispatcher 适配 | 重复实现原生 ABI |
| Mock | `build/mock/BPSSDK.dll` | 用保留 `MOCK-*` SN 运行同一 BPS C API 的确定性场景 | 真机能力或性能证明 |

`RegistrationDLL` 的算法与 C ABI 外壳在同一份 Mono-BPS 源码树中，只产出一个 DLL；SGRTSdk 只收集打包，不编译配准代码。

### 真机运行期依赖

```text
BPSSDK ─► CameraControlDLL ─► 厂商相机运行库 / OpenCV / Qt6Widgets
        ├► ProjectorControlDLL
        └► ReconDLL ─► PCL / Qt6Core / OpenMP

RegistrationDLL ─► PCL 配准子集 / Qt6Core
                └► pcl_io / pcl_io_ply ─► VTK（文件点云加载路径）
```

完整分层与逐 DLL 来源见 [dependencies.md](dependencies.md)。原生 mock 只依赖同目录 `BPSSDK.dll` 与 `Qt6Core.dll`，不加载厂商驱动或算法 DLL。

真实后端与 mock 已共享三项内部契约：

- `bps_callback_registry.*`：订阅 ID、注销、快照回调与用户回调异常隔离。
- `bps_contract.h`：相机/投影仪参数掩码、范围、运行态 busy 规则与 requestId 分配。
- `bps_error_store.h`：按“线程 + 句柄”隔离的错误状态与统一 `module: context` 文本格式。
- 公共 C API、错误码、结构体 layout 与 testapp 判定口径。

设备、帧、点云来源和会话状态机实现仍分别位于真实后端与 `native/bps/mock`；该边界仍属于待收敛架构项。

## 3. 公共头与独立 ABI

```text
include/sgrt/
  SgrtSdk.h                伞头，只聚合
  sgrt_version.h           SGRTSDK_VERSION_* / SGRTSDK_ABI_VERSION
  bps/{bps_c_api.h,bps_config.h,BPSSDK_exports.h}
  registration/{registration_c_api.h,RegistrationDLL_exports.h}  # 打包时装配
```

- `include/sgrt/` 是集成方唯一公共头布局。Registration 公共头源码不在本仓库，打包时从 Mono-BPS `Shared/RegistrationPanel/c_api` 收集。
- 包版本 **1.2.0**；三个 ABI 各自独立：`sgrt=1 / bps=2 / reg=2`。
- `BPS_ABI_VERSION` → `bps_abi_version()`；`REG_ABI_VERSION` → `reg_abi_version()`。
- `SGRTSDK_ABI_VERSION=1` 只标识公共头层契约，不代表 BPS/Registration ABI 已合并。
- `SgrtVersion.RequireAll()` 同时校验 BPS 与 Registration；`BpsSession` 构造时只调用 `SgrtVersion.RequireBps()`。不匹配抛 `SgrtSdkException(module, actualAbi, ...)`。
- `manifest.json` 从版本头、BPS 头和 Registration 头解析 `version/abiVersion/bpsAbiVersion/regAbiVersion`；`VERSION.txt` 写入相同版本与 ABI、DLL 计数和源码 commit。

## 4. 线程与所有权

| 模块 | 规则 |
| --- | --- |
| BPS | 同一会话控制接口串行调用。点云/状态/帧回调在原生处理线程直接调用；回调内禁止 `Stop` / `Dispose` / 同步采集。回调缓冲返回即失效，托管层已在回调内拷贝。 |
| Qt 事件循环 | CameraControl 预览桥接使用 Qt queued events。非 Qt 宿主固定线程调用 `bpsInitializeEventLoop()`，并在循环中调用 `bpsPumpEventLoop()`。 |
| 同步采集 | `bpsCaptureOneShot` 在调用者线程 start → wait → stop；`bpsWaitCloud` / `bpsGetCloud` 写调用者缓冲；`bpsCancelPending` 唤醒等待者。 |
| Registration | 单个实例非线程安全；多线程各自实例化。C `RegHandle` 与 C++ `RegistrationEngine` 是同一实现。 |

WPF 通过 `SgrtSdk.Wpf.DispatcherExtensions.ForwardToUiThread` 把点云/状态事件转到 UI 上下文；WPF Demo 还在 UI timer 中调用 `BpsSession.PumpEventLoop()`。

## 5. 状态码与错误模型

BPS 函数返回值与事件码是两套编号：

| 值 | 含义 |
| --- | --- |
| `0` | `BPS_OK`；计数/订阅 ID/布尔函数按各自语义返回非负值 |
| `-1..-10` | 无效参数 / 无效句柄 / 不支持 / busy / 超时 / 取消 / 设备 / 重建 / 标定 / 内部错误 |
| `1001..1006` | started / stopped / device info / paused / resumed / OneShot done |
| `2001 / 2002` | 可恢复警告：取帧停滞丢批 / 空点云（1Hz 限流） |
| `3001..3005` | 设备 / 重建 / 投影仪 / 相机中断 / 连续错误停机 |

Registration 保留自身 `0 / -1 / -2 / -3 / -4` 语义，不与 BPS 归一；托管异常保留模块名与原生码。

### 停机与恢复

`BpsContext` 持有连续错误计数（阈值 5）、警告限流时间、`reconAborted`。错误汇入 `noteError()` 后，达阈值只停投影仪与批次源、置 `running=false` 并发 3005，不在 worker 回调中调用 `pipeline->stop()`。

- 宿主收到异步 OneShot `1006` 或 `3005` 后调用 `bpsStopRecon` 释放管线（D6）。
- 成功产出点云复位连续错误计数；设计性丢批只计入 `droppedBatches`，不发 2001、不计连续错误。
- D4 暂停/恢复采用「停管线 → 重启重建」，重新 `loadCalibration`，避免厂商 `PC_CloseProjector → PC_InitProjector` 原地恢复失败；标定路径与文件不变。

## 6. 构建与交付

- 原生构建通过 `SGRT_MONOBPS_ROOT` 引用开发平台源码；Mock 与真机构建输出分离。
- 托管层只在 `csharp/src/SgrtSdk/{Bps,Registration}` 定义 ABI，示例与 WPF 不重复 P/Invoke。
- `scripts/package_sdk.bat` 从 `build/release`、`csharp/src`、`include`、`examples`、`docs`、`licenses` 组装交付包。
- `scripts/verify_all.bat` 依次执行原生构建、mock 构建、打包、mock/Python、包校验、原生验证、WPF 构建与 qmake 消费方门禁。

```text
out/SGRTSdk/
  bin/core/          SDK DLL + 算法运行库（OpenCV/PCL/VTK/Qt）+ platforms/qwindows.dll
  bin/driver/        相机厂商运行库（海康 MVS / IMV）
  include/sgrt/      公共 C 头
  lib/*.lib          BPSSDK.lib / RegistrationDLL.lib
  lib/net8.0-windows/ SgrtSdk.dll + SgrtSdk.Wpf.dll（含 xml/pdb）
  SGRTSdk.pri        外部 qmake 一行 include
  manifest.json      版本、独立 ABI、组件 sha256、分层清单
  examples/ docs/ licenses/
  VERSION.txt
```

## 7. 验收边界

- C++ RAII 与 Python ctypes mock 冒烟已验证 ABI 2 layout、枚举、快照与会话生命周期；mock matrix 覆盖同步采集和错误路径。
- **P7 真机验收待明确测试窗口**，不能由 mock 结果推断真机通过。
- **D7 未修复**：外部 Hikvision factory DLL 在析构/退出期触发 `0xC0000409`，作为独立已知问题记录。
