# SGRTSdk 1.2 迁移指南

适用于从 **1.1.0** 升级到 **1.2.0** 的 C/C++、Python 与 .NET 宿主。公共契约以 `include/sgrt/bps/bps_c_api.h` 和 `bps_config.h` 为准。

## 版本与 ABI

| 项目 | 1.1.0 | 1.2.0 |
| --- | --- | --- |
| 包版本 | 1.1.0 | **1.2.0** |
| 公共头 ABI（sgrt） | 1 | 1 |
| BPS layout ABI | 1 | **2（不兼容）** |
| Registration ABI | 2 | 2 |

启动时分别校验 `bps_abi_version() == BPS_ABI_VERSION`、`reg_abi_version() == REG_ABI_VERSION`。C# 的 `BpsSession` 构造器通过 `SgrtVersion.RequireBps()` 只校验 `bps=2`；同时使用 Registration 的宿主调用 `SgrtVersion.RequireAll()` 校验 `bps=2 / reg=2`。公共头 ABI 常量仍为 `sgrt=1`。必须整体替换原生 DLL、托管 DLL 与公共头，不要修改版本号绕过检查。

## 结构体与绑定

- `BpsDeviceInfo`、`BpsDeviceConfig`、`BpsProjectorInfo` 追加 ABI 2 字段，旧二进制不能直接复用。
- 新增 `BpsCameraParams`、`BpsProjectorParams`、`BpsDeviceSnapshot`、`BpsCloudBuffer`、`BpsHealthStatus`、`BpsStatsSnapshot`；统计快照为 80 字节，包含投影仪状态、序号和最近耗时。
- 新增 `bpsEnumerateProjectors`；独立投影仪枚举会初始化并退出 USB，因此仅允许在没有活动会话时调用。
- `BpsErrorInfo` 新增结构化错误输出，ABI 2 布局为 356 字节，包含 `device` 相机 SN；错误按“调用线程 + 会话句柄”隔离。
- 带 `structSize` 的结构体必须先设置 `sizeof(...)`；这不是可选初始化。
- ctypes 必须重新定义 POD 并检查 x64 layout；Python 示例内置 11 个结构体的 sizeof/offsetof 断言。
- C# 结构、枚举与 P/Invoke 已同步到 ABI 2，重新编译并替换 `SgrtSdk.dll`，不要复用旧托管程序集。

## 参数 API 迁移

保留一个版本窗口的 deprecated 接口：

- `bpsSetCameraParams` / `bpsGetCameraParams`
- `bpsSetProjectorParams`

新代码改用：

- `bpsSetCameraParamsV2` / `bpsGetCameraParamsV2`
- `bpsSetProjectorParamsV2` / `bpsGetProjectorParamsV2`

V2 使用 `validFields` 部分写入，不要求重写整个快照；`appliedFields` 回报最近成功接受的字段，`capabilities` 表示设备能力。设置成功后用 Get 读取当前快照。

```c
BpsCameraParams p = {0};
p.structSize = sizeof(p);
p.exposureUs = 25000.0f;
p.validFields = BPS_CAMERA_FIELD_EXPOSURE;
if (bpsSetCameraParamsV2(h, &p) != BPS_OK) { /* 用负错误码处理 */ }
```

运行中只有相机曝光/增益和投影仪 LED/亮度可立即修改；触发、采集模式、分辨率、图案、曝光等需停止态。运行中修改返回 `BPS_ERR_BUSY`，不支持的字段返回 `BPS_ERR_UNSUPPORTED`；独立投影仪帧周期和相机双边沿触发当前均不属于外部依赖可暴露能力。LED 0..255、亮度 0..100 等越界值返回 `BPS_ERR_INVALID_ARGUMENT`，不再钳制。

## 错误码与事件分离

BPS 函数返回 `-1..-10`；状态/警告/错误事件仍为 `1001..1006 / 2001 / 2002 / 3001..3005`。迁移时不要把正值事件码当作函数返回值，也不要继续沿用 1.1 的旧负错误语义。使用 `BPS_ERR_*` 分支，并通过 `bpsGetLastErrorInfo` 获取模块和上下文。

Registration 仍保持自己的负数语义；.NET 用 `SgrtSdkException.Module/NativeCode/NativeMessage` 保留差异。

## 同步采集

1.2 新增 `bpsCaptureOneShot`、`bpsWaitCloud`、`bpsGetCloud`、`bpsCancelPending`。调用者分配 `BpsCloudBuffer.xyz`，SDK 拷贝点云并尊重 capacity；回调缓冲区不能跨回调保留。

异步 OneShot 的 1006/D6 契约不变：宿主收到后调用 `bpsStopRecon`。同步 `bpsCaptureOneShot` 在调用者线程完成 start → wait → stop，无需再手动 stop。

## 非 Qt 宿主事件循环

公共头已明确 CameraControl 预览桥接依赖 Qt 事件循环：

1. 在固定宿主线程调用 `bpsInitializeEventLoop()`；
2. 在该线程的事件循环中定期调用 `bpsPumpEventLoop()`；
3. 用 `bpsCheckEventLoop()` 诊断缺失或线程不符。

Qt 宿主继续运行自己的 Qt 事件循环即可。点云/状态回调本身在处理线程直接调用，不应等待 Qt 队列派发。

## 构建与部署变化

- `scripts\build_mock.bat` 生成自包含原生 mock：`build\mock\BPSSDK.dll` 与 `Qt6Core.dll`，无需真机驱动。
- `scripts\verify_mock.bat` 运行 mock matrix 与 Python ctypes 冒烟；`scripts\verify_cpp_mock.bat` 验证 C++ RAII。
- WPF Demo 默认加载 `native\mock`；只有 `--real` 才加载 `native\real`。UI 内的 Mock 开关是应用层模拟器，不改变启动时选择的原生 DLL。
- 完整交付仍是 `out\SGRTSdk`，真机部署需要 `bin\core` 与 `bin\driver`；mock 不能替代真机验收。

## 外部能力缺口与已知问题

当前外部 C API 未提供触发源/极性回读、ROI/Binning/像素格式 setter；ProjectorControl 未提供图案/曝光/触发参数 get。快照对未回读字段给出最近成功应用值；不支持的 setter 明确返回 `BPS_ERR_UNSUPPORTED`。

- **D7 未修复**：外部 Hikvision factory DLL 在析构/退出期触发 `0xC0000409`。1.2 验证脚本将逻辑结果与退出码分开记录，按 `[KNOWN]` 单独报告；这不是本轮已修复项。
- **P7 待验收**：真机预览、OneShot、暂停/恢复与 3005 停机仍需明确测试窗口。现有 mock、C++/Python 冒烟通过不能作为真机通过证据。
