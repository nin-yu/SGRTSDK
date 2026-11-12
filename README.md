# SGRTSdk

放疗视觉 SDK 的统一交付面。**不存放算法源码**：算法始终来自两个开发平台，构建时直接引用源码，避免第二份实现。

- `monobps` → `BPSSDK.dll`：单目结构光的设备启动与重建编排
- `monobps` → `RegistrationDLL.dll`：点云配准（ICP / GICP / NDT）
- `triotrack` → `KvProcessing.dll`：kV 标记球检测/跟踪

公共 C 头收敛到 `include\sgrt\`（伞头 `SgrtSdk.h`）；托管层收敛到
`SgrtSdk`（net8.0）与 `SgrtSdk.Wpf`（net8.0-windows）。三个模块 DLL 保留，暂不新增 facade。

## 目录

```text
include\sgrt\          公共 C 头（唯一定义处）
  SgrtSdk.h            伞头
  sgrt_version.h       交付版本 / 公共 ABI
  bps\ registration\ kv\ common\
native\                C ABI 外壳与 qmake 工程（算法源在开发平台）
  bps\ registration\ kv_processing\ c_test\
csharp\
  SgrtSdk.sln
  src\SgrtSdk\         托管绑定：Core / Bps / Registration / Kv（无 WPF）
  src\SgrtSdk.Wpf\     KvProcessor + Dispatcher 适配
examples\
  csharp\SgrtSdk.Smoke\     统一无硬件冒烟
  csharp\SgrtSdk.KvSample\  kV 示例
  wpf\SgrtSdk.WpfDemo\      最小 WPF 示例
tests\
  wpf\SgrtSdk.WpfSmoke\     BitmapSource 两条路径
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
  bin\x64\               原生 DLL + 第三方运行库 + platforms\qwindows.dll
  include\sgrt\          公共 C 头
  lib\                   3 个导入库
  lib\net8.0-windows\    SgrtSdk.dll + SgrtSdk.Wpf.dll
  examples\ docs\ licenses\
  VERSION.txt
```

## C 接口

```c
#include "SgrtSdk.h"          /* INCLUDEPATH 指向 include\sgrt 或 include */

if (bps_abi_version() != 1 || reg_abi_version() != 1 || kv_abi_version() != 1) {
    /* 拒绝使用 */
}
```

外部 qmake 工程只需 `include(SGRTSdk.pri)`：自动添加头文件路径、链接 3 个导入库，
并在构建后复制运行库。

## WPF 接入

```csharp
using SgrtSdk;
using SgrtSdk.Kv;
using SgrtSdk.Wpf;

SgrtVersion.RequireAll();

using var kv = new KvProcessor();       // 默认 WL=800 / WW=500
KvDetectResult r = kv.Process(bitmap, timestampMs);
if (r.IsTracking) DrawCross(r.FullX, r.FullY);
```

BPS 回调在原生线程触发，用 `session.ForwardToUiThread(...)` 转到 UI；点云已在回调内拷贝。
详见 [docs/wpf-integration.md](docs/wpf-integration.md)。

## 验证分层

1. `kv_regress.exe` / `test_kv.exe`：KV 等价回归与 C ABI 生命周期，无需硬件。
2. `SgrtSdk.Smoke.exe`：三个 ABI、结构体 layout、BPS 枚举、KV 合成帧、Registration 单位变换、异常映射。
3. `SgrtSdk.WpfSmoke.exe`：Gray16 / Indexed8 两条 BitmapSource 路径。
4. `BpsSdkTestApp.exe`：无参数只枚举；`set SGRT_BPS_ARGS=<camSN> <projSN> <calibXml>` 做完整重建。
   已知 D7：CameraControlDLL 在 `DLL_PROCESS_DETACH` 调用 `MV_CC_Finalize`，退出码 `0xC0000409`，按 `[KNOWN]` 接受。
5. `kv_realdata.exe`：真实 DICOM 序列；`set SGRT_KV_DATA_DIR=<dir>` 后由 `verify_kv_realdata.bat` 跑，
   期望 99/99 Tracking、0 mismatch，峰峰值约 24.857 mm。数据不入 git。
6. `verify_consumer.bat`：外部 qmake 工程只依赖交付包。

详细命令与期望见 [docs/verification.md](docs/verification.md)。

## 环境变量

| 变量 | 默认值 |
| --- | --- |
| `SGRT_MONOBPS_ROOT` | `D:\qt\code\aBPS\Mono-BPS` |
| `SGRT_TRIOTRACK_ROOT` | `D:\qt\code\Trio-Track` |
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
| `SGRT_KV_DATA_DIR` | 空 |
| `SGRT_WPF_APP` | 空 |

## 边界

- 本仓库只做 C ABI 外壳、托管绑定、构建编排与验证，不改算法源码。
- 三个模块的负数状态码语义不同，未做数值归一；托管层用 `SgrtSdkException` 保留模块名与原生码。
- 暂不提供 `SGRTSDK.dll` facade，也不统一 `sgrt_*` 会话 API。
- 第三方许可证见 [licenses/THIRD_PARTY_NOTICES.md](licenses/THIRD_PARTY_NOTICES.md)；Qt 的 LGPL/商业授权需在分发前确认。
