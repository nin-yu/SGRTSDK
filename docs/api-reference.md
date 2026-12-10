# BPS API 参考（ABI 2 / SGRTSdk 1.2.0）

权威定义：`include/sgrt/bps/bps_c_api.h`、`include/sgrt/bps/bps_config.h`。本页只列公共 C ABI；语言封装见 [C++](cpp-integration.md)、[Python](python-integration.md)、[WPF](wpf-integration.md)。

## 版本与错误码

- 包版本 `1.2.0`；公共头 ABI `sgrt=1`，BPS layout ABI `bps=2`，Registration ABI `reg=2`，三者独立。
- `bps_abi_version()` 返回 `2`，必须与 `BPS_ABI_VERSION` 比较，不能只检查大于 0。
- BPS 控制/同步函数成功通常返回 `BPS_OK (0)`；枚举数量、订阅 ID、布尔状态等按各函数说明返回非负值。

| 返回码 | 宏 | 含义 |
| --- | --- | --- |
| `-1` | `BPS_ERR_INVALID_ARGUMENT` | 参数、模式、`structSize` 或字段值非法 |
| `-2` | `BPS_ERR_INVALID_HANDLE` | 无效会话句柄 |
| `-3` | `BPS_ERR_UNSUPPORTED` | 字段/能力不支持，不钳制、不伪装成功 |
| `-4` | `BPS_ERR_BUSY` | 运行中禁止、已有请求或当前状态不允许 |
| `-5` | `BPS_ERR_TIMEOUT` | 同步等待超时 |
| `-6` | `BPS_ERR_CANCELLED` | 请求被取消 |
| `-7` | `BPS_ERR_DEVICE` | 相机/投影仪设备错误 |
| `-8` | `BPS_ERR_RECON` | 重建失败或无有效点云 |
| `-9` | `BPS_ERR_CALIBRATION` | 标定错误 |
| `-10` | `BPS_ERR_INTERNAL` | SDK 内部错误 |

状态回调使用另一组**正值**，不能当作函数返回码：

| code | 含义 |
| --- | --- |
| `1001..1006` | started / stopped / device info / paused / resumed / OneShot done |
| `2001 / 2002` | 取帧停滞丢批 / 空点云（可恢复警告，SDK 内 1Hz 限流） |
| `3001..3005` | 设备 / 重建 / 投影仪 / 相机中断 / 连续错误停机 |

## 结构体与所有权

- 带 `structSize` 的结构体（`BpsCameraParams`、`BpsProjectorParams`、`BpsDeviceSnapshot`、`BpsCloudBuffer`、`BpsHealthStatus`）在调用前必须设为 `sizeof(...)`。`BpsDeviceConfig`、`BpsDeviceInfo`、`BpsProjectorInfo`、`BpsReconParams`、`BpsErrorInfo` 没有该字段。
- `BpsErrorInfo` 为 356 字节：`code/module/context/device`；错误按“调用线程 + 会话句柄”隔离，`device` 为相机 SN，其他线程看不到本线程错误。
- 字符串均为定长 UTF-8 字节数组；输入不得超出数组容量，SDK 输出保证 NUL 终止。
- `BpsCameraParams` / `BpsProjectorParams`：`validFields` 指定本次写入字段；`appliedFields` 是最近一次成功写入实际接受的字段；`capabilities` 表示设备能力。设置成功后调用对应 Get 查询快照。
- 点云为紧凑 `float[count*3]`，单位 mm。回调指针/消息仅在回调内有效；同步 API 写入调用者缓冲，调用者负责分配和释放。

## 线程与事件循环

- 同一句柄的控制接口必须串行调用；统计、错误与取消接口线程安全。
- 回调内禁止调用 `bpsStopRecon`、`bpsDestroy` 或同步采集 API。托管层在回调内已拷贝点云/帧。
- 异步 OneShot 收到 `1006` 后宿主调用 `bpsStopRecon`（D6）。同步 `bpsCaptureOneShot` 在调用者线程完成 start → wait → stop。
- 3005 后宿主应调用 `bpsStopRecon`；worker 内不直接停管线，避免自等待死锁。
- CameraControl 预览桥接依赖 Qt 事件循环。Qt 宿主运行自身事件循环；非 Qt 宿主固定在一个线程调用 `bpsInitializeEventLoop()`，并在循环中调用 `bpsPumpEventLoop()`。`bpsPumpEventLoop()` 在无事件循环或线程不符时返回 `BPS_ERR_BUSY`。
- 预览停止/会话销毁后，CameraControl 已排队的旧帧事件仍可能到达；SDK 使用进程级回调 ID 注册表，晚到事件查表失败后直接丢弃，不解引用已释放控制器。

## 版本、错误与日志

| API | 说明 |
| --- | --- |
| `bps_abi_version` | BPS layout ABI，当前为 2 |
| `bpsSdkVersion` | 写入 SDK 版本字符串，返回写入长度 |
| `bpsGetLastError` | 最近错误文本，无需释放 |
| `bpsGetLastErrorInfo` | 结构化错误：数值码、模块、上下文 |
| `bpsSetLogCallback` | 注册结构化日志；`cb=NULL` 恢复默认输出 |
| `bpsCheckEventLoop` | `1` 可用，`0` 缺失/线程不符，`<0` 内部错误 |
| `bpsInitializeEventLoop` | 在调用线程创建 `QCoreApplication`（若尚不存在）；进程内不得换线程 |
| `bpsPumpEventLoop` | 派发该线程的 Qt queued events |

## 设备与健康

| API | 说明 |
| --- | --- |
| `bpsEnumerateCameras` | 两阶段枚举；不打开设备，返回设备总数 |
| `bpsEnumerateProjectors` | 独立枚举投影仪；仅在无活动会话时允许，否则返回 `BPS_ERR_BUSY` |
| `bpsCreate` / `bpsDestroy` | 按相机/投影仪 SN 创建/销毁会话；投影仪 SN 可为空自动选择 |
| `bpsIsCameraOpen` / `bpsIsProjectorReady` | 连接状态 |
| `bpsGetDeviceInfo` | 返回创建时缓存的设备、分辨率、触发配置、标定路径/mtime 与能力；不二次枚举 |
| `bpsGetHealthStatus` | 设备、投影仪、事件循环、标定、重建、预览与投影仪状态 |
| `bpsGetProjectorCount` / `bpsGetProjectorSerial` | 会话内投影仪数量与信息 |
| `bpsGetCameraResolution` | 相机当前分辨率 |
| `bpsGetProjectorStateV2` | `0=Stopped`、`1=Playing`、`-1=QueryFailed` |

### bpsCreate 配置语义

`BpsDeviceConfig` 的 ABI 2 字段（相机触发源/极性/采集模式、投影仪触发源/极性、LED、亮度）仅在 `validFields` 声明时生效；未声明时：

- 相机触发源由设备能力反推（SW 系列 `Line0`、CDM 系列 `Line1`），触发极性取下降沿；
- 相机采集模式按触发源推导：软件触发 → 软触发采集，否则硬触发采集（连续模式不能用于重建）；
- 投影仪触发源/极性由旧字段 `projectorTrigger` 推导（`0`=内触发、`1`=外触发上升沿、`2`=外触发下降沿）。

声明的字段值越界返回 `BPS_ERR_INVALID_ARGUMENT`，相机双边沿返回 `BPS_ERR_UNSUPPORTED`。`BpsProjectorInfo.firmwareVersion` 为解码后的 `app=… api=… swcfg=… seqcfg=…`（厂商按 major/minor/patch 编码）。点云缓冲容量不足时 `bpsCaptureOneShot` / `bpsWaitCloud` / `bpsGetCloud` 返回 `BPS_ERR_BUSY` 并在错误文本中给出所需点数与容量。

## V2 参数快照

| API | 说明 |
| --- | --- |
| `bpsSetCameraParamsV2` / `bpsGetCameraParamsV2` | 相机参数部分写入/快照读取 |
| `bpsSetProjectorParamsV2` / `bpsGetProjectorParamsV2` | 投影仪参数部分写入/快照读取 |

相机当前支持曝光、增益、触发源、触发极性、采集模式与同分辨率确认；运行中仅曝光/增益可改。ROI、像素格式、帧率、Binning、触发延迟、包大小、帧超时等字段虽在 POD 中，setter 尚不支持，设置其 mask 返回 `BPS_ERR_UNSUPPORTED`。

投影仪支持 R/G/B LED、亮度、图案、曝光与触发配置；运行中仅 LED/亮度可改。外部 `PC_SendAndPlay` 只接受单一曝光值，不提供独立帧周期 setter，因此 `BPS_PROJECTOR_FIELD_FRAME_PERIOD` 返回 `BPS_ERR_UNSUPPORTED`。相机 `BPS_TRIG_ACTIVATION_BOTH` 同样未被外部布尔极性 setter 暴露，返回 `BPS_ERR_UNSUPPORTED`。LED 越界、亮度越界、非正曝光等返回 `BPS_ERR_INVALID_ARGUMENT`，不钳制。未提供硬件 get 的投影仪字段返回最近成功应用值，不伪装硬件回读。

以下旧接口保留一个版本窗口并标为 deprecated，内部转调 V2：`bpsSetCameraParams`、`bpsGetCameraParams`、`bpsSetProjectorParams`。`bpsGetProjectorState` 保留 DLPC350 原值语义；新代码使用 V2。

## 重建

| API | 说明 |
| --- | --- |
| `bpsLoadCalibration` | 记录标定 XML 与 scale；启动时加载，运行中禁止更换；XML 中 `cameraSN` 与已打开相机不一致时返回 `BPS_ERR_CALIBRATION`，不覆盖现有标定快照 |
| `bpsSetReconParams` | 设置重建参数；运行中禁止更换 |
| `bpsStartRecon` | `BPS_MODE_ONESHOT=0`、`ONLINE=1`、`ONESHOT_SKIP_FIRST=2` |
| `bpsStopRecon` | 停止投影仪、释放管线 |
| `bpsIsReconRunning` | 是否运行中 |
| `bpsSetFramesPerBatch` | 设置每批帧数；停止态使用 |
| `bpsPauseRecon` / `bpsResumeRecon` / `bpsIsReconPaused` | Online 暂停/恢复；恢复会重启管线并重新加载标定 |
| `bpsGetStats` | fps、最近点数、累计批次、丢批 |
| `bpsGetStatsV2` | 80 字节完整快照：投影仪状态、运行态、累计/丢批/序号、批次间隔、云到达耗时、同步采集耗时 |

## 同步采集

| API | 说明 |
| --- | --- |
| `bpsCaptureOneShot` | 仅接受 OneShot / OneShotSkipFirst；`timeoutMs<=0` 默认 15000ms；在调用者线程完成 start → wait → stop |
| `bpsWaitCloud` | 等待下一批有效点云；`timeoutMs<=0` 默认 5000ms |
| `bpsGetCloud` | 非阻塞复制最近有效点云；无点云返回 `BPS_ERR_BUSY` |
| `bpsCancelPending` | 立即返回并唤醒等待者；`bpsCaptureOneShot` 随后在调用者线程停管线，硬件取帧最多再等单帧超时（默认 500ms）与停流缓冲 |

`BpsCloudBuffer.xyz` 由调用者分配，容量为 `capacity*3` 个 float；容量不足时返回 busy，输出不能视为完整点云。不要从 SDK 回调内调用这些同步接口。

## 回调与预览

- `bpsRegisterCloudCallback` / `bpsUnregisterCloudCallback`
- `bpsRegisterStatusCallback` / `bpsUnregisterStatusCallback`
- `bpsRegisterFrameCallback` / `bpsUnregisterFrameCallback`
- `bpsStartPreview` / `bpsStopPreview` / `bpsIsPreviewing`

注册返回订阅 ID，注销时使用该 ID。预览与重建互斥；像素格式为 `BPS_PIXEL_MONO8` 或 `BPS_PIXEL_BGR8`，每行字节数为 `step`。
