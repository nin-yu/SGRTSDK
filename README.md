# SGRTSdk

放疗视觉 SDK 的统一打包与验证仓库。**不存放算法源码**：算法始终来自两个开发平台，打包时直接构建并收集产物，避免出现第二份实现。

- `monobps` → `BPSSDK.dll`：单目结构光的设备启动与重建编排
- `monobps` → `RegistrationDLL.dll`：点云配准（ICP / Point-to-Plane / GICP / NDT）C ABI
- `triotrack` → `KvProcessing.dll`：kV 标记球检测/跟踪

## 目录

```
scripts\
  _env.bat          路径配置，可用环境变量覆盖
  build_native.bat  调用两个平台现有构建入口
  package_sdk.bat   收集 DLL / 头文件 / 导入库 / 运行库到 out\SGRTSdk
  verify_native.bat 逐模块验证（无硬件 / 硬件可选）
  verify_wpf.bat    WPF 冒烟 + 真实前端启动（可选）
  verify_all.bat    构建 → 打包 → 验证
native\             全部 SDK 工程（算法源在各开发平台，不存副本）
  bps\              BPSSDK 工程与 testapp（算法源在 Mono-BPS）
  registration\     RegistrationDLL 工程（算法源在 Mono-BPS）
  kv_processing\    KvProcessing 的 C ABI 外壳与 kv_processing.pro（算法源在 Trio-Track）
  common\           跨模块公共头
  c_test\           kv_regress（等价回归）/ kv_realdata（真实 DICOM）/ test_kv
csharp\             消费端绑定与验证（KvSample / WpfProcessor / WpfSmoke），不存算法源码
build\release\      本仓库全部构建产物（DLL / LIB / 测试 exe），已 gitignore
out\                交付包，已 gitignore
```

`native\kv_processing` 编译时直接引用 `%SGRT_TRIOTRACK_ROOT%\engine\perception\kv_circle_detector.cpp`，
找不到该源文件会直接报错，避免出现第二份算法实现。

## 使用

```bat
scripts\verify_all.bat
```

只重新打包：

```bat
scripts\build_native.bat
scripts\package_sdk.bat
```

## 验证分层

1. `kv_regress.exe`：KvProcessing 与进程内实现逐帧等价比对；`test_kv.exe`：纯 C ABI 生命周期测试。均无需硬件。
2. `kv_realdata.exe`：真实 kV DICOM 序列上的等价性与跟踪率测试（需指定 `--dir`，默认不跑）。
3. `WpfSmoke.exe`：WPF BitmapSource → SDK 的两条路径，无需 UI/Dispatcher。
4. `BpsSdkTestApp.exe`：不带参数只枚举相机（无需硬件）；设置 `SGRT_BPS_ARGS` 后执行完整重建：
   ```bat
   set SGRT_BPS_ARGS=<camSN> <projSN> <calibXml>
   ```
   已知问题（D7）：CameraControlDLL 在 `DLL_PROCESS_DETACH` 中调用 `MV_CC_Finalize` 抛异常，
   进程退出码为 `0xC0000409`；调用期功能正常，`verify_native.bat` 将其记为 `[KNOWN]` 而非失败。
5. 真实 WPF 前端：设置 `SGRT_WPF_APP=<exe 路径>` 后由脚本启动，人工集中验证。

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
| `SGRT_BUILD_DIR` | `<仓库>\build\release` |
| `SGRT_OUT_DIR` | `<仓库>\out\SGRTSdk` |
| `SGRT_WPF_APP` | 空 |

## 边界

- 本仓库只做构建编排、产物收集和验证，不改算法源码。
- 统一 C ABI facade 尚未落地，当前包内是三个独立 DLL 的集合。
- `csharp\` 是消费端绑定与验证（不含算法）：KvProcessing 已有 C# P/Invoke 绑定（`WpfProcessor`）与无头冒烟（`WpfSmoke`）；BPSSDK 仍只有 C 接口。
- BPSSDK 运行期会连带 Qt6 Widgets、OpenCV world、PCL IO、VTK 和相机厂商 DLL；KvProcessing 只依赖 OpenCV core/imgproc。
- VC++ 2015-2022 x64 运行库需由安装包提供，不在本仓库内打包。
