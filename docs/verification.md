# 验证手册

所有脚本用 `cmd` 运行（Git Bash 下用 `cmd //c "scripts\\xxx.bat"`）。

## 1. 构建

```bat
scripts\build_native.bat
```

产物：

- `build\release\`：`BPSSDK.dll/.lib`、`RegistrationDLL.dll/.lib`、`BpsSdkTestApp.exe`
- `csharp\src\SgrtSdk\bin\Release\net8.0\SgrtSdk.dll`
- `csharp\src\SgrtSdk.Wpf\bin\Release\net8.0-windows\SgrtSdk.Wpf.dll`
- `examples\...\bin\Release\...`

任一步失败即非零退出；最后 `[6/6]` 会列出缺失产物。

## 2. 打包

```bat
scripts\package_sdk.bat
```

检查 `out\SGRTSdk`：

```text
bin\core\            SDK + 算法运行库（必需）
bin\driver\          相机厂商运行库（接设备时必需）
include\sgrt\SgrtSdk.h
include\sgrt\{bps,registration}\*.h
lib\*.lib
lib\net8.0-windows\SgrtSdk.dll
lib\net8.0-windows\SgrtSdk.Wpf.dll
examples\ docs\ licenses\
VERSION.txt   (sgrtsdk/monobps commit + managed 版本 + sgrt abi)
```

## 3. 原生 + 托管功能验证

```bat
scripts\verify_native.bat
```

| 步骤 | 程序 | 期望 |
| --- | --- | --- |
| 1 | `SgrtSdk.Smoke` | 两个 ABI=1；layout 断言通过；Registration 单位变换；BPS 枚举不崩溃 |
| 2 | `BpsSdkTestApp` | 无硬件时仅枚举；有硬件时见第 5 节 |

运行时 `PATH` 只包含交付包的 `bin\core` 与 `bin\driver`，任何遗漏的第三方 DLL 都会在这里暴露，
不会被开发机上的安装目录掩盖。

注意：`SgrtSdk.Smoke` 会加载 CameraControlDLL，进程退出时同样可能被 D7 的
`0xC0000409` 覆盖退出码。脚本已改为同时检查日志中的 `FAIL` 行，逻辑失败不会被
负退出码掩盖。

## 4. WPF

```bat
scripts\verify_wpf.bat
```

- 构建 WPF 宿主 `examples\wpf\SgrtSdk.WpfDemo`（GUI 程序，只做构建门禁，不自动运行）；
- 设置 `SGRT_WPF_APP` 时启动真实前端做人工检查（两份托管 DLL 可加载、一次结构光重建、点云回调到达 UI 线程）。

## 5. BPS 硬件

```bat
set SGRT_BPS_ARGS=EF59667AAK00012 LCR2 D:\qt\code\aBPS\Mono-BPS\release\SLCalibParams.xml
scripts\verify_native.bat
```

- 期望功能跑通；
- 退出码 `0xC0000409` 是已知问题（CameraControlDLL 退出期 `MV_CC_Finalize`），脚本按 `[KNOWN]` 接受。

## 6. 外部 qmake 消费方

```bat
scripts\verify_consumer.bat
```

`tests\consumer_qmake` 只 `include(SGRTSdk.pri)` 并 `#include "SgrtSdk.h"`，
验证：头文件可解析、2 个 lib 可链接、post-link 自动复制 DLL、两个 ABI=1。

## 7. 全量

```bat
scripts\verify_all.bat
```

顺序：build → package → verify_native → verify_wpf → verify_consumer。

## 8. 常见失败

| 失败 | 处理 |
| --- | --- |
| `dotnet not found` | 安装 .NET 8 SDK 并重启终端 |
| `vcvars64 not found` | 修改 `scripts\_env.bat` 的 `SGRT_VCVARS` |
| `RegistrationDLL.lib missing` | 先跑 Mono-BPS 的 `Shared\RegistrationPanel\build_dll.bat`（连同 CameraControlDLL / ProjectorControlDLL） |
| `DllNotFoundException` | PATH 未指向 `out\SGRTSdk\bin\core`（接设备时还需 `bin\driver`） |
| ABI mismatch | 重新 `build_native` + `package_sdk`，整体替换托管/原生 DLL |
