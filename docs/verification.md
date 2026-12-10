# 验证手册

所有 `.bat` 用 `cmd` 运行（Git Bash 下可用 `cmd //c "scripts\\xxx.bat"`）。脚本失败返回非零；带 `[SKIP]` 的项不代表通过真机测试。

## 1. 构建与隔离 mock

```bat
scripts\build_native.bat
scripts\build_mock.bat
scripts\package_sdk.bat
```

- `build\release\`：真机 `BPSSDK.dll/.lib`、`RegistrationDLL.dll/.lib`、`BpsSdkTestApp.exe`。
- `build\mock\`：`BPSSDK.dll/.lib`、`Qt6Core.dll`、`BpsSdkTestAppMock.exe`。mock 自包含，不需要厂商驱动或完整算法运行库。
- `csharp\src\...\bin\Release\...`：托管库与示例。

无 Mono-BPS/OpenCV/PCL 头库时只需：

```bat
scripts\build_mock.bat
scripts\verify_mock.bat
scripts\verify_cpp_mock.bat
```

## 2. Mock、C++ 与 Python

```bat
scripts\verify_mock.bat
scripts\verify_cpp_mock.bat
```

`verify_mock.bat` 执行 `BpsSdkTestAppMock.exe --matrix`、JSON/CSV health、20 次会话/回调压力测试和 Python ctypes 冒烟，日志位于 `build\mock\logs\`。

| 检查 | 期望 |
| --- | --- |
| ABI / layout | `bps=2`；Python 11 个 POD 的 sizeof/offsetof、C++ static_assert、84 个枚举值通过 |
| Mock matrix | 11 个确定性场景通过：正常/延迟/空云/超时/断连/1006 空云/取消/退出竞态、无效句柄、运行中触发参数 busy |
| 同步采集 | 正常返回点云；空云 `-8`、超时 `-5`、断连 `-7`、取消 `-6`、busy `-4`；请求结束后 requestId 归零 |
| 错误与统计 | 错误按“线程 + 句柄”隔离并包含设备 SN；`BpsErrorInfo=356B`、`BpsStatsSnapshot=80B`；统计含投影仪状态、序号与最近耗时 |
| 标定 | XML `cameraSN` 与设备不一致时返回 `-9`，且不覆盖现有标定快照 |
| 会话压力 | 20 次 create/register/unregister/destroy；回调重复注销与销毁后句柄均按契约失败 |
| Python 会话 | `--mock` 打开 `MOCK-NORMAL` / `MOCK-PROJECTOR`，读取设备/参数/统计快照，注册回调并销毁句柄；不保留借用缓冲 |
| C++ RAII | `sgrt_smoke.exe --mock` 通过；回调注册生命周期与句柄销毁正常 |

这些结果只证明 mock 与 ABI 绑定，不证明真机性能或重建质量。

## 3. 打包与完整性

```bat
scripts\package_sdk.bat
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\verify_package.ps1 -Dest out\SGRTSdk -Archive out\releases\SGRTSdk-1.2.0.zip -SelfTest
```

检查：

```text
bin/core/            SDK + 算法运行库（当前 29 DLL）
bin/driver/          厂商相机运行库（当前 39 DLL）
include/sgrt/        公共头，含 bps 与 registration
lib/                 BPSSDK.lib / RegistrationDLL.lib
lib/net8.0-windows/  SgrtSdk.dll + SgrtSdk.Wpf.dll
examples/ docs/ licenses/
SGRTSdk.pri
VERSION.txt          package 1.2.0 / sgrt abi 1 / bps abi 2 / reg abi 2 + 计数/commit
manifest.json        version / abiVersion / bpsAbiVersion / regAbiVersion / 组件 sha256
```

`verify_package.ps1` 校验版本与独立 ABI、每个组件 sha256、归档与 sidecar hash，并用篡改副本验证负例必须被拒绝。

## 4. 原生真机门禁

```bat
scripts\verify_native.bat
```

| 步骤 | 程序 | 无 `SGRT_BPS_ARGS` 时 | 有设备参数时 |
| --- | --- | --- | --- |
| 1 | `SgrtSdk.Smoke` | ABI `sgrt 1 / bps 2 / reg 2`、layout、枚举、相机/投影仪枚举、Registration 四算法、PCD 回读与异常映射 | 同左 |
| 2 | `BpsSdkTestApp` | 只枚举，不打开设备 | 枚举并执行指定设备流程 |
| 3 | 四子命令 | 只验证参数解析并打印 `[SKIP]` | `--preview 3 --pause --oneshot --stats` |

原生门禁的 `PATH` 使用交付包 core/driver，不用开发机安装目录掩盖缺失 DLL。脚本同时检查日志逻辑失败与退出码；D7 退出异常不会掩盖 `[FAIL]`。

### 4.1 宿主事件循环

CameraControl 预览桥接依赖 Qt 事件循环：

- Qt GUI 宿主运行自身事件循环。
- 非 Qt 宿主在固定线程调用 `bpsInitializeEventLoop()`，并在循环中调用 `bpsPumpEventLoop()`。
- `BpsSdkTestApp` 轮询中始终处理 Qt events；`--with-event-loop` 仅保留为兼容标记。
- 用 `bpsCheckEventLoop()` 诊断缺失/线程不符，用 `--health` 检查缓存设备、标定、事件循环与状态。

### 4.2 真机场景判据（P7，待执行）

| 子命令 | 判据 |
| --- | --- |
| `--preview [SEC]` | 预览帧数 >0、fps >0、`bpsIsPreviewing()==1`；重建中 `bpsStartPreview` 返回 `BPS_ERR_BUSY (-4)` |
| `--pause` | Online → 暂停 → 恢复；暂停 10s 无 2001/2002/300x 刷屏；恢复首帧 ≤2s，恢复前后点数 ±5%，标定路径/XML mtime 不变 |
| `--oneshot` | 异步 15s 内收到 1006 与点云；宿主调用 `bpsStopRecon`；投影仪停止且可重新预览 |
| `--stats` | `bpsGetStats.batches` 递增；周期输出 fps、点数、批次、丢批与投影仪状态 |
| 同步 API | `bpsCaptureOneShot` 在调用者线程停止；超时 `-5`、取消 `-6`、无云 `-8`、容量不足 busy |

3005 判据：连续 5 次可恢复错误（2001/2002/3002/3003/3004）后停投影仪与批次源、`running=false`，再发 3005；成功点云复位计数；宿主随后调用 `bpsStopRecon`。设计性丢批只增加 `droppedBatches`，不发 2001、不计连续错误。

## 5. P7 测试窗口与设备参数

**P7 尚未完成真机验收，需明确测试窗口后执行。** 现有日志只证明无设备参数时的枚举/跳过路径，不能写成硬件测试通过。

提供的标定文件：

```text
D:\qt\code\aBPS\Mono-BPS\release\SLCalibParams.xml
```

同目录 `config.ini` 的设备/重建参数：

| 参数 | 值 |
| --- | --- |
| 相机 SN | `DJ56140AAK00003` |
| 投影仪 Tag/SN | `LCR2@monobps` |
| 相机曝光 | `25000 us` |
| 相机增益 | `1` |
| 投影仪曝光 | `40000 us` |
| 投影仪亮度 | `100` |
| 格雷码 / 相移 | 5 / 4 |

确认测试窗口后，可运行：

```bat
set SGRT_BPS_ARGS=DJ56140AAK00003 LCR2@monobps D:\qt\code\aBPS\Mono-BPS\release\SLCalibParams.xml
scripts\verify_native.bat
```

该命令只传位置设备参数，不会自动读取 `config.ini`；曝光/增益等需由宿主参数或 V2 setter 明确设置。验收时保存日志并记录测试窗口、实际参数、点云统计和异常码。

## 6. WPF 与外部消费方

```bat
set SGRT_WPF_SMOKE=1
scripts\verify_wpf.bat
scripts\verify_consumer.bat
```

- `verify_wpf.bat` 构建 Demo；默认不自动运行 GUI。设置 `SGRT_WPF_APP` 后启动指定外部前端做人工检查；设置 `SGRT_WPF_SMOKE=1` 可对仓库 Demo 执行 UI Automation Mock 启动/关闭冒烟，并检查退出码。
- WPF Demo 默认加载输出目录 `native\mock\BPSSDK.dll` 与 `Qt6Core.dll`；`--real` 才加载 `native\real`。应用内 Mock 开关使用 UI 模拟器，不代表原生真机路径。取消 Mock 勾选后，托管 `BpsSession` 只调用 `SgrtVersion.RequireBps()`，因此原生 mock 不再要求 `RegistrationDLL.dll`；需要配准时才显式调用 `RequireAll()`。
- 真机人工检查：托管 DLL 加载、设备连接、预览、OneShot 点云到 UI、参数应用、停止/断开与日志导出。
- `tests\consumer_qmake` 只依赖 `SGRTSdk.pri` 与 `SgrtSdk.h`，验证头文件、两个导入库、post-link 复制及 `bps==2 / reg==2`。

## 7. 全量顺序

```bat
scripts\verify_all.bat
```

实际顺序：`build_native` → `build_mock` → `package_sdk` → `verify_mock` → `verify_cpp_mock` → `verify_export` → `verify_package -SelfTest` → `verify_native` → `verify_wpf` → `verify_consumer`。

## 8. 已知问题与失败处理

| 现象 | 处理 |
| --- | --- |
| 退出码 `0xC0000409` | **D7 未修复**：外部 Hikvision factory DLL 在析构/退出期触发；脚本按 `[KNOWN]` 单独记录，仍需检查日志逻辑结果 |
| P7 未执行 | 不得将 `[SKIP]` 或 mock 通过写成真机通过；先确认测试窗口 |
| `dotnet not found` | 安装 .NET 8 SDK 并重启终端 |
| `vcvars64 not found` | 修正 `scripts\_env.bat` 的 `SGRT_VCVARS` |
| `RegistrationDLL.lib missing` | 先在 Mono-BPS `Shared\RegistrationPanel` 构建，再重跑原生构建/打包 |
| `DllNotFoundException` | 真机补齐 core/driver；mock 确保 `BPSSDK.dll` 与 `Qt6Core.dll` 同目录可搜索 |
| ABI mismatch | 整体重建/打包，替换原生 DLL、托管 DLL 与公共头 |

## 9. 本地证据索引

2026-12-08 的确定性 mock 与 WPF 证据保存在 `docs/acceptance/raw/`：

- `mock-matrix.json`：有 `QCoreApplication` 的参数阶梯、非法值、暂停/运行规则、投影仪枚举、标定 SN 阻断、错误线程隔离、统计快照、捕获结果、延迟分位数与日志计数。
- `mock-matrix-no-qt.json`：不构造 `QCoreApplication` 的同一矩阵，用于验证无 Qt 应用对象路径。
- `mock-matrix.csv`、`mock-matrix-no-qt.csv`：对应机器可 diff 的 CSV。
- `mock-matrix-summary.txt`、`mock-matrix-no-qt-summary.txt`：对应控制台结论。
- `mock-health.json`：缓存设备/标定、事件循环、预览、相机硬触发、投影仪触发、OneShot 与结束态。
- `mock-stress.log`：20 次会话创建、三类回调注册/注销、销毁后句柄失效检查。
- `wpf-ui-smoke.log`：WPF UI Automation 的一键 Mock、ONLINE/点云、Stop、OneShot、Preview、曝光滑块联动、Apply 与关闭退出码证据。

这些文件只证明 mock 与契约门禁，不证明真机 P7。真机测试窗口、`SGRT_BPS_ARGS`、标定 XML 和实际参数确认前，P7 状态保持 **NOT RUN**；D7 与外部能力缺口也不能被 mock 结果覆盖。

## 10. 阶段进度（2026-12-08）

| 阶段 | 本地状态 | 证据 / 剩余项 |
| --- | --- | --- |
| P0 契约与版本 | PASS | 包 `1.2.0 / sgrt 1 / bps 2 / reg 2`；C/C#/Python 共 11 个 POD layout 与 84 个枚举一致 |
| P1 参数/设备/错误 | mock PASS；真机停止态 NOT RUN | 参数阶梯、非法值、部分写回、busy、统一错误码、标定 SN 阻断、线程级错误、独立投影仪枚举；真机回归并入 P7 |
| P2 真实/mock 后端 | mock PASS；架构部分收敛 | 已共享回调注册表、参数契约、requestId 分配和线程级错误存储；设备/帧/点云来源与会话状态机仍分离 |
| P3 同步采集/线程 | mock PASS；真机 NOT RUN | requestId 修复并归零、deadline、取消、销毁竞态、20 次压力；预览 queued 事件改用进程级回调 ID |
| P4 矩阵/健康/日志 | mock PASS；真机 NOT RUN | JSON/CSV、generation/requestId/elapsedMs/result、完整 health 与统计快照；真机矩阵并入 P7 |
| P5 WPF/三语言 | 三语言 mock 与 WPF Mock UI PASS | WPF 已切换浅色医疗主题；C++/Python 同步 OneShot、C# WPF 完整采集、滑块联动、Registration 四算法与 PCD 回读；真机 WPF 并入 P7 |
| P6 文档/包/CI | 本地 PASS；远端 CI NOT RUN | `verify_all.bat` 全绿，包 hash 负例通过；workflow 已覆盖 mock/示例/导出/WPF，版本校验改为解析公共头；远端尚未执行 |
| P7 真机验收 | **NOT RUN** | 必须重新确认设备参数、标定 XML 和测试窗口，不能用枚举/跳过路径代替 |
| D7 | **OPEN / external-abort** | `0xC0000409` 与逻辑 PASS 分开记录；外部修复未授权 |

2026-12-08 本地全量门禁：`build_native → build_mock → package_sdk → verify_mock → verify_cpp_mock → verify_export → verify_package -SelfTest → verify_native → verify_wpf → verify_consumer` 返回 0，并启用 `SGRT_WPF_SMOKE=1`。原生枚举阶段再次复现 D7，脚本输出 `[KNOWN] ... exit 0xC0000409`，随后逻辑检查 `[PASS] SgrtSdk.Smoke`；这不能被写成 D7 已修复。

本地交付包：`out\releases\SGRTSdk-1.2.0.zip`。归档 SHA256 以同目录 `SGRTSdk-1.2.0.zip.sha256` sidecar 为准；不要在包内文档回写归档 hash，否则文档变化会再次改变归档内容并形成自引用。后续代码或包内容变化必须重新打包并刷新 sidecar。
