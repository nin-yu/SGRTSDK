# SGRTSdk

放疗视觉 SDK 的统一交付面。**不存放算法源码**：算法始终来自开发平台 Mono-BPS，构建时直接引用源码，避免第二份实现。

- `monobps` → `BPSSDK.dll`：单目结构光的设备启动与重建编排
- `monobps` → `RegistrationDLL.dll`：点云配准（ICP / GICP / NDT）

kV 标记球检测/跟踪暂不纳入本 SDK 的交付范围。

当前版本 **1.2.0**，三个 ABI 独立：`sgrt=1 / bps=2 / reg=2`。公共 C 头位于 `include/sgrt/`（伞头 `SgrtSdk.h`）；托管层为 `SgrtSdk`（net8.0）与 `SgrtSdk.Wpf`（net8.0-windows）。

## 下载

预编译交付包见 [Releases](https://github.com/nin-yu/SGRTSDK/releases)：

- `SGRTSdk-1.2.0.zip`：完整交付包（DLL、公共 C 头、导入库、托管层、示例、文档、许可证）
- `SGRTSdk-1.2.0.zip.sha256`：归档 SHA256 校验值

解压后直接调用：外部 qmake 工程 `include(SGRTSdk.pri)`；C# 引用 `lib/net8.0-windows/SgrtSdk.dll`；Python 参考 `examples/python/`。

## 目录

```text
include/sgrt/          公共 C 头（交付布局）
  SgrtSdk.h            伞头
  sgrt_version.h       包版本 / 公共 ABI
  bps/                 BPS C API（ABI 2）
  registration/        打包时从 Mono-BPS 装配（源码不在本仓库）
native/                C ABI 外壳与 qmake 工程（算法源在开发平台）
csharp/
  src/SgrtSdk/         托管绑定：Core / Bps / Registration（无 WPF）
  src/SgrtSdk.Wpf/     Dispatcher 适配
examples/
  cpp/                 RAII 与最小 C++ 示例
  python/              ctypes ABI 2 示例
  csharp/SgrtSdk.Smoke 统一无硬件冒烟
  wpf/SgrtSdk.WpfDemo  BPS 采集工作台（默认原生 mock，--real 选真机）
tests/
  consumer_qmake/      外部 qmake 消费方门禁
  mock/                无设备 mock 测试程序
docs/                  API、迁移、架构、依赖、验证与各语言接入
licenses/              第三方许可证与声明
scripts/               构建、打包、验证
build/mock/            原生 mock（BPSSDK.dll + Qt6Core.dll 等，gitignore）
build/release/         原生真机构建产物（gitignore）
out/SGRTSdk/           交付包（gitignore）
```

## 使用

```bat
scripts\verify_all.bat
```

只构建 / 打包：

```bat
scripts\build_native.bat
scripts\build_mock.bat
scripts\package_sdk.bat
```

无 Mono-BPS / OpenCV / PCL / Boost 头库时，可构建隔离 mock 并运行 Python 验证：

```bat
scripts\build_mock.bat
scripts\verify_mock.bat
scripts\verify_cpp_mock.bat
```

mock 构建产物为 `build\mock\BPSSDK.dll`，同目录带 `Qt6Core.dll`，运行 mock 不需要真机驱动或完整算法运行库。`--mock` 只选择保留的 `MOCK-*` SN，不回退到真实设备。

交付包 `out\SGRTSdk\` 包含：

```text
bin/core/              SDK DLL + 算法运行库（OpenCV/PCL/VTK/Qt）+ platforms/qwindows.dll
bin/driver/            相机厂商运行库（海康 MVS / IMV），真机部署需要
include/sgrt/          公共 C 头
lib/                   2 个导入库
lib/net8.0-windows/    SgrtSdk.dll + SgrtSdk.Wpf.dll
SGRTSdk.pri            外部 qmake 工程一行 include 即可接入
manifest.json          版本、独立 ABI、组件 sha256 与分层清单
examples/ docs/ licenses/
VERSION.txt            包版本、sgrt/bps/reg ABI、DLL 计数与源码 commit
```

## C 接口与 ABI 2

```c
#include "SgrtSdk.h"          /* INCLUDEPATH 指向 include\sgrt 或 include */

if (bps_abi_version() != BPS_ABI_VERSION || reg_abi_version() != REG_ABI_VERSION) {
    /* 拒绝使用；BPS_ABI_VERSION=2，REG_ABI_VERSION=2 */
}
```

外部 qmake 工程只需 `include(SGRTSdk.pri)`：自动添加头文件路径、链接两个导入库，并在构建后复制运行库。

| BPS API 分组 | 主要接口 |
| --- | --- |
| 参数快照 | `bpsSetCameraParamsV2`、`bpsGetCameraParamsV2`、`bpsSetProjectorParamsV2`、`bpsGetProjectorParamsV2` |
| 设备 / 健康 | `bpsEnumerateCameras`、`bpsEnumerateProjectors`、`bpsGetDeviceInfo`、`bpsGetHealthStatus`、`bpsGetProjectorStateV2` |
| 同步采集 | `bpsCaptureOneShot`、`bpsWaitCloud`、`bpsGetCloud`、`bpsCancelPending` |
| 错误 / 日志 / 统计 | `bpsGetLastErrorInfo`、`bpsSetLogCallback`、`bpsGetStatsV2` |

结构体必须设置 `structSize`。V2 快照以 `validFields` 指定写入字段，`appliedFields` 回报实际接受字段，`capabilities` 表示设备能力。旧参数 API 保留一个版本窗口并标为 deprecated，内部转调 V2。相机触发源/极性/采集模式、分辨率、投影仪图案/曝光/帧周期/触发参数需在停止态修改；运行中返回 `BPS_ERR_BUSY`，不支持的能力返回 `BPS_ERR_UNSUPPORTED`。

BPS 函数返回值使用负错误码 `-1..-10`；状态/警告/错误事件仍使用正值 `1001..1006 / 2001 / 2002 / 3001..3005`，两者不要混用。详见 [API 参考](docs/api-reference.md) 与 [1.2 迁移指南](docs/migration-1.2.md)。

### 非 Qt 宿主与停机语义

CameraControl 预览桥接需要 Qt 事件循环。非 Qt 宿主在固定线程调用 `bpsInitializeEventLoop()`，并在自己的事件循环中定期调用 `bpsPumpEventLoop()`；不要跨线程初始化/派发。

- **1006 / D6**：异步 OneShot 完成后宿主必须调 `bpsStopRecon`；sink 不自停，避免 worker 调 `pipeline->stop()` 自等待死锁。同步 `bpsCaptureOneShot` 在调用者线程完成 start → wait → stop。
- **3005**：连续 5 次可恢复错误（2001/2002/3002/3003/3004）后停投影仪与批次源、置 `running=false`，再发 3005；宿主应调 `bpsStopRecon`。成功产出点云即复位计数。
- **D4**：暂停/恢复采用「停管线 → 重启重建」，会重新 `loadCalibration`，但标定路径与文件不变。真机性能判据见 [验证手册](docs/verification.md)。

## 各语言接入

- C++：[RAII 与原生示例](docs/cpp-integration.md)
- Python：[ctypes 示例](docs/python-integration.md)
- WPF：[托管绑定与 UI 转发](docs/wpf-integration.md)

## 验证分层

1. `SgrtSdk.Smoke.exe`：校验 `sgrt 1 / bps 2 / reg 2`、结构体 layout、BPS 枚举、Registration 单位变换与异常映射。
2. `BpsSdkTestAppMock.exe --matrix`：确定性 mock 场景，覆盖同步 OneShot、超时/取消、运行中改参 busy；`verify_mock.bat` 同时运行 Python ctypes 示例。
3. `verify_cpp_mock.bat`：C++17 编译并运行 RAII mock 冒烟。
4. `BpsSdkTestApp.exe`：无参数只枚举；设置 `SGRT_BPS_ARGS=<camSN> <projSN> <calibXml>` 才运行真机场景。支持 `--preview [SEC]` / `--pause` / `--oneshot` / `--stats`，无设备参数时明确 `[SKIP]`。
5. `verify_wpf.bat`：构建 WPF 宿主；GUI 检查需人工启动。`SGRT_WPF_APP` 可指定外部前端。
6. `verify_consumer.bat` / `verify_package.ps1`：外部 qmake 消费、manifest 组件 hash、归档 hash 与篡改负例。

**P7 真机验收仍待明确测试窗口确认**；当前 mock 通过不代表真机通过。D7 是独立记录的已知问题：外部 Hikvision factory DLL 在析构/进程退出期触发 `0xC0000409`，本轮未修复，验证脚本按 `[KNOWN]` 单独记录。

## 环境变量

| 变量 | 默认值 |
| --- | --- |
| `SGRT_MONOBPS_ROOT` | `D:\qt\code\aBPS\Mono-BPS` |
| `SGRT_QT_BIN` | `D:\qt\6.7.3\msvc2022_64\bin` |
| `SGRT_JOM` | `D:\qt\Tools\QtCreator\bin\jom\jom.exe` |
| `SGRT_VCVARS` | VS 2022 Community `vcvars64.bat` |
| `SGRT_BUILD_DIR` | `<仓库>\build\release` |
| `SGRT_OUT_DIR` | `<仓库>\out\SGRTSdk` |
| `SGRT_BPS_ARGS` | 空（未设置时不打开真机） |
| `SGRT_WPF_APP` | 空（不自动启动 GUI） |

其余第三方路径见 `scripts/_env.bat`。

## 边界

- 本仓库只做 C ABI 外壳、托管绑定、构建编排、示例与验证，不改算法源码。
- BPS 负返回码已收敛；Registration 保留自身负数语义，托管层通过 `SgrtSdkException` 保留模块名与原生码。
- 暂不提供 `SGRTSDK.dll` facade，也不统一 `sgrt_*` 会话 API。
- 第三方许可证见 [licenses/THIRD_PARTY_NOTICES.md](licenses/THIRD_PARTY_NOTICES.md)；Qt 的 LGPL/商业授权需在分发前确认。
