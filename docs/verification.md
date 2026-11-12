# 验证手册

所有脚本用 `cmd` 运行（Git Bash 下用 `cmd //c "scripts\\xxx.bat"`）。

## 1. 构建

```bat
scripts\build_native.bat
```

产物：

- `build\release\`：`BPSSDK.dll/.lib`、`RegistrationDLL.dll/.lib`、`KvProcessing.dll/.lib`、
  `BpsSdkTestApp.exe`、`kv_regress.exe`、`test_kv.exe`、`kv_realdata.exe`
- `csharp\src\SgrtSdk\bin\Release\net8.0\SgrtSdk.dll`
- `csharp\src\SgrtSdk.Wpf\bin\Release\net8.0-windows\SgrtSdk.Wpf.dll`
- `examples\...\bin\Release\...` 与 `tests\wpf\...\bin\Release\...`

任一步失败即非零退出；最后 `[8/8]` 会列出缺失产物。

## 2. 打包

```bat
scripts\package_sdk.bat
```

检查 `out\SGRTSdk`：

```text
bin\x64\
include\sgrt\SgrtSdk.h
include\sgrt\{bps,registration,kv,common}\*.h
lib\*.lib
lib\net8.0-windows\SgrtSdk.dll
lib\net8.0-windows\SgrtSdk.Wpf.dll
examples\ docs\ licenses\
VERSION.txt   (sgrtsdk/monobps/triotrack commit + managed 版本 + sgrt abi)
```

## 3. 原生 + 托管功能验证

```bat
scripts\verify_native.bat
```

| 步骤 | 程序 | 期望 |
| --- | --- | --- |
| 1 | `kv_regress` | 60 帧 × 2 轮，`mismatches=0` |
| 2 | `test_kv` | 全部 `ok` |
| 3 | `SgrtSdk.Smoke` | 三个 ABI=1；layout 断言通过；KV 锁定；Registration 单位变换；BPS 枚举不崩溃 |
| 4 | `SgrtSdk.WpfSmoke` | Gray16 / Indexed8 两条路径 PASS |
| 5 | `BpsSdkTestApp` | 无硬件时仅枚举；有硬件时见第 5 节 |

运行时 `PATH` 只包含交付包的 `bin\x64`，任何遗漏的第三方 DLL 都会在这里暴露，
不会被开发机上的安装目录掩盖。

注意：`SgrtSdk.Smoke` 会加载 CameraControlDLL，进程退出时同样可能被 D7 的
`0xC0000409` 覆盖退出码。脚本已改为同时检查日志中的 `FAIL` 行，逻辑失败不会被
负退出码掩盖。

## 4. WPF

```bat
scripts\verify_wpf.bat
```

- 跑 `tests\wpf\SgrtSdk.WpfSmoke`；
- 设置 `SGRT_WPF_APP` 时启动真实前端做人工检查（两份托管 DLL 可加载、一次结构光重建、一帧 kV 跟踪）。

## 5. BPS 硬件

```bat
set SGRT_BPS_ARGS=EF59667AAK00012 LCR2 D:\qt\code\aBPS\Mono-BPS\release\SLCalibParams.xml
scripts\verify_native.bat
```

- 期望功能跑通；
- 退出码 `0xC0000409` 是已知问题（CameraControlDLL 退出期 `MV_CC_Finalize`），脚本按 `[KNOWN]` 接受。

## 6. 真实 kV 数据

```bat
set SGRT_KV_DATA_DIR=D:\qt\code\Trio-Track\build\release\20251024\bps6mm5skv12mm5s\20251024_133639
scripts\verify_kv_realdata.bat
```

或直接传参：

```bat
scripts\verify_kv_realdata.bat --dir <dcm_dir>
```

默认附带 `--wl 800 --ww 500 --hough-max 20`。期望：

- `99/99` 帧 Tracking；
- `mismatches=0`；
- 峰峰值约 `24.857 mm`。

真实数据不入 git。数据集不存在时 `kv_realdata` 以 `RC=2` 退出；
`verify_all.bat` 只在设置了 `SGRT_KV_DATA_DIR` 时才调用本脚本。

## 7. 外部 qmake 消费方

```bat
scripts\verify_consumer.bat
```

`tests\consumer_qmake` 只 `include(SGRTSdk.pri)` 并 `#include "SgrtSdk.h"`，
验证：头文件可解析、3 个 lib 可链接、post-link 自动复制 DLL、三个 ABI=1。

## 8. 全量

```bat
scripts\verify_all.bat
```

顺序：build → package → verify_native → verify_wpf → verify_consumer；
设置了 `SGRT_KV_DATA_DIR` 时追加真实数据验证。

## 9. 常见失败

| 失败 | 处理 |
| --- | --- |
| `dotnet not found` | 安装 .NET 8 SDK 并重启终端 |
| `vcvars64 not found` | 修改 `scripts\_env.bat` 的 `SGRT_VCVARS` |
| `RegistrationDLL.lib missing` | 先构建 Mono-BPS 的 CameraControlDLL / ProjectorControlDLL |
| `DllNotFoundException` | PATH 未指向 `out\SGRTSdk\bin\x64` |
| ABI mismatch | 重新 `build_native` + `package_sdk`，整体替换托管/原生 DLL |
