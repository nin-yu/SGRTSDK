# WPF 接入指南

## 1. 前置条件

- Windows 10/11 x64，.NET 8 SDK；宿主与原生 DLL 都必须为 x64。
- 真机：完整部署 `out\SGRTSdk\bin\core` 与 `bin\driver`。
- Mock：`build\mock\BPSSDK.dll` 与 `Qt6Core.dll`，无需真机驱动。通过托管 `BpsSession` 创建原生 mock 会话时只校验 BPS ABI，不要求 `RegistrationDLL.dll`；需要同时使用配准时再调用 `SgrtVersion.RequireAll()`。
- 包版本 1.2.0，ABI 为 `sgrt 1 / bps 2 / reg 2`。

## 2. 引用托管层

交付包引用：

```xml
<ItemGroup>
  <Reference Include="SgrtSdk">
    <HintPath>lib\net8.0-windows\SgrtSdk.dll</HintPath>
  </Reference>
  <Reference Include="SgrtSdk.Wpf">
    <HintPath>lib\net8.0-windows\SgrtSdk.Wpf.dll</HintPath>
  </Reference>
</ItemGroup>
```

源码仓库内可使用 `ProjectReference` 引用 `csharp\src\SgrtSdk.Wpf\SgrtSdk.Wpf.csproj`。`SgrtSdk`（net8.0）不含 WPF；`SgrtSdk.Wpf` 提供 Dispatcher/SynchronizationContext 适配。

## 3. ABI 校验与事件循环

`BpsSession` 构造器自动调用 `SgrtVersion.RequireBps()`；同时使用 Registration 的宿主可在启动时显式校验：

```csharp
using SgrtSdk;

try
{
    SgrtVersion.RequireAll(); // 校验 bps=2、reg=2；公共头 ABI 常量 sgrt=1
}
catch (SgrtSdkException e)
{
    MessageBox.Show($"{e.Module} ABI {e.NativeCode}: {e.NativeMessage}");
    Application.Current.Shutdown(1);
}
```

WPF 消息循环不是 Qt 事件循环。CameraControl 预览桥接仍需 Qt queued events：

```csharp
// 在固定 UI 线程初始化一次；不要换线程
BpsSession.InitializeEventLoop();

// 在 DispatcherTimer / 其他 UI 事件循环中定期调用
BpsSession.PumpEventLoop();
```

可用 `BpsSession.CheckEventLoop()` 诊断。非 WPF 宿主也使用同一对 API，在固定线程维护自己的事件循环。

## 4. 连接与 V2 参数

```csharp
using SgrtSdk.Bps;

var config = BpsDeviceConfig.Create("DJ56140AAK00003", "LCR2@monobps");
using var session = new BpsSession(config);

BpsCameraParams camera = session.GetCameraParamsV2();
camera.exposureUs = 25000;
camera.gainDb = 1;
camera.validFields = BpsCameraFields.Exposure | BpsCameraFields.Gain;
session.SetCameraParamsV2(camera);

BpsProjectorParams projector = session.GetProjectorParamsV2();
projector.ledCurrent = new[] { 100, 100, 100 };
projector.ledBrightnessPercent = 100;
projector.exposureUs = 40000;
projector.framePeriodUs = 40000;
projector.validFields = BpsProjectorFields.LedR | BpsProjectorFields.LedG
    | BpsProjectorFields.LedB | BpsProjectorFields.Brightness
    | BpsProjectorFields.Exposure | BpsProjectorFields.FramePeriod;
session.SetProjectorParamsV2(projector);
session.LoadCalibration(@"D:\qt\code\aBPS\Mono-BPS\release\SLCalibParams.xml");
```

以上数值来自提供的 `config.ini`，不是已验证的真机结果。`structSize` 由托管 V2 方法设置。运行中仅相机曝光/增益与投影仪 LED/亮度可改；其他参数需停止态，busy/unsupported 会映射为 `SgrtSdkException`。

## 5. 回调与 OneShot

```csharp
using SgrtSdk.Wpf;

// 必须在有 UI SynchronizationContext 的线程捕获
var context = SynchronizationContext.Current;
using var sub = session.ForwardToUiThread(
    context,
    cloud => RenderPoints(cloud.Points, cloud.Count),
    status => Log(status.Code, status.Message));

// 同步 API 会等待，放在 UI 线程会卡顿 Dispatcher；用 Task.Run
BpsCloudEventArgs cloud = await Task.Run(() =>
    session.CaptureOneShot((int)BpsReconMode.OneShot, 15000, 1_500_000));
RenderPoints(cloud.Points, cloud.Count);
```

约束：

- 点云/状态/帧回调在原生线程触发；托管层已在回调内拷贝，`CloudReceived.Points` 可跨线程保留。
- 回调内禁止调用 `Stop`、`Dispose` 或同步采集 API。
- 同一会话控制接口串行调用；WPF Demo 使用 `SemaphoreSlim` 串行化。
- 异步 `StartOneShot()` 收到 `1006` 后宿主调用 `Stop()`（D6）；同步 `CaptureOneShot` 自行停止。
- `WaitCloud` / `GetCloud` 返回拷贝点云；`CancelPending` 可取消等待。负错误码通过 `SgrtSdkException.NativeCode` 保留。

## 6. WPF Demo 的两种 Mock

源码示例：`examples\wpf\SgrtSdk.WpfDemo`。

- **启动参数决定原生运行时**：无参数默认加载 `native\mock\BPSSDK.dll` + `Qt6Core.dll`；`--real` 加载 `native\real\BPSSDK.dll` + `RegistrationDLL.dll`。`Program.cs` 在首次 P/Invoke 前配置解析器与 PATH。
- **UI 的“Mock 模式”是应用层模拟器**：`MockBpsSource` 直接生成演示数据，用于无原生会话的界面演练。取消勾选后，才会通过 `BpsSession` 调用启动时选定的原生 DLL。
- 因此默认启动 + 取消 Mock 勾选才会调用原生 mock，不是真机；该路径只需原生 mock 与 Qt6Core。真机必须用 `--real` 启动并填写真实 SN/标定。
- 示例连接/参数操作支持 V2 快照，OneShot 使用 `Task.Run(session.CaptureOneShot)`，UI timer 调用 `PumpEventLoop()`，点云可导出 PCD/PLY，日志可导出 CSV。

```bat
scripts\build_mock.bat
dotnet build examples\wpf\SgrtSdk.WpfDemo\SgrtSdk.WpfDemo.csproj -c Release
examples\wpf\SgrtSdk.WpfDemo\bin\Release\net8.0-windows\SgrtSdk.WpfDemo.exe
```

## 7. Registration

```csharp
using SgrtSdk.Registration;

using var reg = new RegistrationEngine();
reg.LoadTargetCloudFromBuffer(baseXyz); // float[]，紧凑 xyz，mm
reg.SetParams(new RegParamsC { mode = (int)RegMode.DynamicTrack });

foreach (float[] frame in frames)
{
    reg.LoadSourceCloudFromBuffer(frame);
    RegResult result = reg.Register();
    // result.Transform16：行主序 4x4
}
```

BPS 点云与 `LoadSourceCloudFromBuffer` 使用同一布局。Registration ABI 保持 2；1.1.0 的枚举修正继续有效：`RegMode` 为 0..4，`DynamicFree=4`；`RegAlgorithm` 为 `0=PointToPointIcp, 1=PointToPlaneIcp, 2=Gicp, 3=Ndt`。

## 8. 部署与已知问题

- 真机部署 core/driver；只做 Registration 且不加载 BPS 时可省 driver，但 `RequireAll()` 仍需能解析两个模块。
- 原生 mock 只需 `BPSSDK.dll` 与 `Qt6Core.dll`，不能替代真机运行库。
- `platforms\qwindows.dll` 必须保持子目录结构。

| 现象 | 说明 |
| --- | --- |
| 退出码 `0xC0000409` | **D7 未修复**：外部 Hikvision factory DLL 在析构/退出期触发；验证脚本按 `[KNOWN]` 单独记录，并检查逻辑失败 |
| P7 真机未验收 | 待明确测试窗口；默认 Mock 或 `--mock` 通过不代表真机通过 |
| `BadImageFormatException` | 宿主不是 x64，或加载了 x86 DLL |
| `DllNotFoundException` | 真机补齐 core/driver；mock 确保 BPSSDK.dll 与 Qt6Core.dll 可搜索 |
| ABI mismatch | 整体替换原生 DLL、托管 DLL 与公共头后重新构建 |
