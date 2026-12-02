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
VERSION.txt   (sgrtsdk/monobps commit + managed 1.1.0 + sgrt abi 1 / bps abi 1 / reg abi 2)
manifest.json (sha256 / 版本 / ABI / 5 DLL 清单)
SGRTSdk.pri   (外部 qmake 工程一行 include)
```

`verify_consumer.bat` 会校验 `reg_abi_version() == 2`（1.1.0 配准算法枚举语义修正）。

## 3. 原生 + 托管功能验证

```bat
scripts\verify_native.bat
```

| 步骤 | 程序 | 期望 |
| --- | --- | --- |
| 1 | `SgrtSdk.Smoke` | `sgrt 1 / bps 1 / reg 2`；layout 断言通过；Registration 单位变换；BPS 枚举不崩溃 |
| 2 | `BpsSdkTestApp` | 无硬件时仅枚举；有硬件时见第 5 节 |
| 3 | `BpsSdkTestApp` 四子命令 | `--preview/--pause/--oneshot/--stats` 组合；无设备参数时 `[SKIP]` 参数解析 |

第 3 步由 `verify_native.bat` 接入：`set SGRT_BPS_ARGS` 时跑真机场景，未设置时只验证
参数解析并打印 `[SKIP]`（不打开设备）。四子命令判据：

| 子命令 | 判据 |
| --- | --- |
| `--preview [SEC]` | 预览帧数 >0、fps >0；`bpsIsPreviewing()==1`；重建中 `bpsStartPreview` 返回 `-2` |
| `--pause` | ONLINE 3s → 暂停 5s → 恢复 → 3~6s；暂停期 300x 错误数为 0；恢复后有新点云 |
| `--oneshot` | 15s 内收到 1006 与点云；`bpsStopRecon` 后 `bpsGetProjectorState()!=2`（已停止播放、投影仪不常亮；厂商 `PC_PauseProjector` 下发 0，固件无 1=Pause 态）；相机可立即回预览且帧数 >0 |
| `--stats` | `bpsGetStats.batches` 递增；周期打印 fps / pointCount / batches / 投影仪状态 |

运行时 `PATH` 只包含交付包的 `bin\core` 与 `bin\driver`，任何遗漏的第三方 DLL 都会在这里暴露，
不会被开发机上的安装目录掩盖。

### 3.1 宿主事件循环契约（1.1.0，真机判定必读）

`CameraControlDLL` 的帧回调（`CCS_RegisterFrameCallback`）与重建管线的部分信号以 `qApp`
为 receiver 使用 `Qt::QueuedConnection`。**宿主必须运行 Qt 事件循环**：

- Qt GUI 宿主（如 Trio-Track 的 `QApplication::exec()`）天然满足；
- 纯控制台 / 非 Qt 宿主若创建了 `QCoreApplication` 却只做轮询，必须在循环里定期调用
  `QCoreApplication::processEvents()`，否则帧/点云回调永不派发，表现为「预览 0 帧、
  重建 0 点云、2001 取帧停滞」的**假故障**（设备与 DLL 其实都正常）。

`BpsSdkTestApp` 的所有轮询循环已默认无条件调用 `processEvents()`（`--with-event-loop`
保留为兼容标记）；`verify_native.bat` 在设置 `SGRT_BPS_ARGS` 时显式带该标记。
切换四子命令时还会在会话销毁前 `drainPendingEvents()` 排空残留 queued 事件——注销回调
不会移除已排队的 `QMetaCallEvent`，否则下一个 fresh session 的 `processEvents()` 会把
它们派发到已释放对象，触发 `0xC0000005`。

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
set SGRT_BPS_ARGS=DJ56140AAK00003 LCR2@monobps D:\qt\code\aBPS\Mono-BPS\release\SLCalibParams.xml
scripts\verify_native.bat
```

- 期望功能跑通；
- 退出码 `0xC0000409` 是已知问题（CameraControlDLL 退出期 `MV_CC_Finalize`），脚本按 `[KNOWN]` 接受。

### 5.1 状态码与停机语义（1.1.0）

| 段 | code | 语义 |
| --- | --- | --- |
| 状态 | 1001 / 1002 / 1003 / 1004 / 1005 / 1006 | started / stopped / device info / paused / resumed / OneShot 完成 |
| 警告 | 2001 / 2002 | 取帧停滞丢批 / 空点云（SDK 内 1Hz 限流发射） |
| 错误 | 3001 / 3002 / 3003 / 3004 / 3005 | 设备 / 重建 / 投影仪 / 相机中断 / 连续错误达阈值停机 |

- **3005**：连续 5 次可恢复错误（2001/2002/3002/3003/3004）后，SDK 停投影仪与
  批次源、`running=false`，然后发 3005；宿主收到后调用 `bpsStopRecon` 释放管线。
  成功一帧复位计数；`bpsStartRecon` / `bpsStopRecon` 也会复位。
  2001/2002 的 1Hz 限流同时限制计数，避免硬触发等待期的正常取帧超时误触发 3005。
- **D6（sink 等价实现）**：OneShot 的 1006 由 sink 发出，但**不自停**；宿主收 1006 后
  调 `bpsStopRecon`。worker 线程调 `pipeline->stop()` 会自等待死锁，故不改 sink。
- **D4（暂停/恢复口径调整）**：厂商 `PC_CloseProjector → PC_InitProjector` 会失败，
  原地重启投影仪会使点云从约 148k 退化到 17k，因此 `bpsResumeRecon` 采用
  「停管线 → 重启重建」，会重新 `loadCalibration`（标定文件路径/参数/mtime 均不变）。
  验收记录须标注此偏离原因，并实测：暂停 10s 无 2001/2002/300x 刷屏、恢复首帧
  **T ≤ 2s**、恢复前后点数 **±5%**、标定 XML mtime 未变。若 T>2s 或点数偏差 >5%，
  判该项不通过，回 S1 优化恢复链路，不得以改口径掩盖性能退化。

## 6. 外部 qmake 消费方

```bat
scripts\verify_consumer.bat
```

`tests\consumer_qmake` 只 `include(SGRTSdk.pri)` 并 `#include "SgrtSdk.h"`，
验证：头文件可解析、2 个 lib 可链接、post-link 自动复制 DLL、
`bps_abi_version()==1` 且 `reg_abi_version()==2`。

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
