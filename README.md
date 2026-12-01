# SGRTSdk

放疗视觉 SDK 的统一交付面。**不存放算法源码**：算法始终来自开发平台 Mono-BPS，构建时直接引用源码，避免第二份实现。

- `monobps` → `BPSSDK.dll`：单目结构光的设备启动与重建编排
- `monobps` → `RegistrationDLL.dll`：点云配准（ICP / GICP / NDT）

kV 标记球检测/跟踪暂不纳入本 SDK 的交付范围。

公共 C 头收敛到 `include\sgrt\`（伞头 `SgrtSdk.h`）；托管层收敛到
`SgrtSdk`（net8.0）与 `SgrtSdk.Wpf`（net8.0-windows）。两个模块 DLL 保留，暂不新增 facade。

## 目录

```text
include\sgrt\          公共 C 头（交付布局）
  SgrtSdk.h            伞头
  sgrt_version.h       交付版本 / 公共 ABI
  bps\                 BPS C API
  registration\        打包时从 Mono-BPS 装配（源码不在本仓库）
native\                C ABI 外壳与 qmake 工程（算法源在开发平台）
  bps\
csharp\
  SgrtSdk.sln
  src\SgrtSdk\         托管绑定：Core / Bps / Registration（无 WPF）
  src\SgrtSdk.Wpf\     Dispatcher 适配
examples\
  csharp\SgrtSdk.Smoke\     统一无硬件冒烟
  wpf\SgrtSdk.WpfDemo\      最小 WPF 示例
tests\
  consumer_qmake\           外部 qmake 消费方门禁
docs\                  architecture / wpf-integration / verification
licenses\              第三方许可证与 THIRD_PARTY_NOTICES.md
scripts\               构建、打包、验证
build\release\         原生构建产物（gitignore）
out\SGRTSdk\           交付包（gitignore）
```

## 使用

```bat
scripts\verify_all.bat
```

只构建 / 打包：

```bat
scripts\build_native.bat
scripts\package_sdk.bat
```

交付包内容：

```text
out\SGRTSdk\
  bin\core\              SDK DLL + 算法运行库（OpenCV/PCL/VTK/Qt）+ platforms\qwindows.dll
  bin\driver\            相机厂商运行库（海康 MVS / IMV），接设备时必需
  include\sgrt\          公共 C 头
  lib\                   2 个导入库
  lib\net8.0-windows\    SgrtSdk.dll + SgrtSdk.Wpf.dll
  examples\ docs\ licenses\
  VERSION.txt
```

## C 接口

```c
#include "SgrtSdk.h"          /* INCLUDEPATH 指向 include\sgrt 或 include */

if (bps_abi_version() != 1 || reg_abi_version() != 1) {
    /* 拒绝使用 */
}
```

外部 qmake 工程只需 `include(SGRTSdk.pri)`：自动添加头文件路径、链接 2 个导入库，
并在构建后复制运行库。

## WPF 接入

```csharp
using SgrtSdk;
using SgrtSdk.Bps;
using SgrtSdk.Wpf;

SgrtVersion.RequireAll();

using var session = new BpsSession(BpsDeviceConfig.Create(camSN, projSN));
session.LoadCalibration(calibXml, 1.0);

// 回调在原生线程触发，转到 UI；点云已在回调内拷贝
using var sub = session.ForwardToUiThread(
    SynchronizationContext.Current,
    cloud => RenderPoints(cloud.Points, cloud.Count));

session.StartOneShot();
```

详见 [docs/wpf-integration.md](docs/wpf-integration.md)。

## 验证分层

1. `SgrtSdk.Smoke.exe`：两个 ABI、结构体 layout、BPS 枚举、Registration 单位变换、异常映射。
2. `BpsSdkTestApp.exe`：无参数只枚举；`set SGRT_BPS_ARGS=<camSN> <projSN> <calibXml>` 做完整重建。
   已知 D7：CameraControlDLL 在 `DLL_PROCESS_DETACH` 调用 `MV_CC_Finalize`，退出码 `0xC0000409`，按 `[KNOWN]` 接受。
3. `verify_wpf.bat`：构建 WPF 宿主；`set SGRT_WPF_APP=<前端 exe>` 时启动真实前端做人工检查。
4. `verify_consumer.bat`：外部 qmake 工程只依赖交付包。

详细命令与期望见 [docs/verification.md](docs/verification.md)。

## 环境变量

| 变量 | 默认值 |
| --- | --- |
| `SGRT_MONOBPS_ROOT` | `D:\qt\code\aBPS\Mono-BPS` |
| `SGRT_QT_BIN` | `D:\qt\6.7.3\msvc2022_64\bin` |
| `SGRT_JOM` | `D:\qt\Tools\QtCreator\bin\jom\jom.exe` |
| `SGRT_OPENCV_BIN` | `D:\opencv\newbuild\install\x64\vc16\bin` |
| `SGRT_PCL_BIN` | `E:\PCL1.15.1\bin` |
| `SGRT_PCL_3RD` | `E:\PCL1.15.1\3rdParty` |
| `SGRT_OPENNI2_BIN` | `E:\PCL1.12.1\3rdParty\OpenNI2\Tools` |
| `SGRT_INCLUDE_DIR` | `<仓库>\include\sgrt` |
| `SGRT_CSHARP_DIR` | `<仓库>\csharp` |
| `SGRT_BUILD_DIR` | `<仓库>\build\release` |
| `SGRT_OUT_DIR` | `<仓库>\out\SGRTSdk` |
| `SGRT_WPF_APP` | 空 |

## 边界

- 本仓库只做 C ABI 外壳、托管绑定、构建编排与验证，不改算法源码。
- 两个模块的负数状态码语义不同，未做数值归一；托管层用 `SgrtSdkException` 保留模块名与原生码。
- 暂不提供 `SGRTSDK.dll` facade，也不统一 `sgrt_*` 会话 API。
- 第三方许可证见 [licenses/THIRD_PARTY_NOTICES.md](licenses/THIRD_PARTY_NOTICES.md)；Qt 的 LGPL/商业授权需在分发前确认。
