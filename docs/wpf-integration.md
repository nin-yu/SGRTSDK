# WPF 接入指南

## 1. 前置条件

- Windows 10/11 x64，.NET 8 SDK；
- 宿主进程必须是 **x64**（原生 DLL 只有 x64，AnyCPU 会触发 `BadImageFormatException`）；
- 原生 DLL 及其第三方依赖可被找到：放在 exe 同目录，或把 `bin\x64` 加入 `PATH`。

## 2. 引用

从交付包引用两个托管库：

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

或在源码仓库内直接引用工程：

```xml
<ProjectReference Include="..\..\csharp\src\SgrtSdk.Wpf\SgrtSdk.Wpf.csproj" />
```

`SgrtSdk`（net8.0）不含 WPF，可在控制台/服务里复用；`SgrtSdk.Wpf` 只提供
`KvProcessor` 与 Dispatcher 适配。

## 3. 启动时校验 ABI

```csharp
using SgrtSdk;

try
{
    SgrtVersion.RequireAll();   // 三个原生 DLL 的 ABI 必须均为 1
}
catch (SgrtSdkException e)
{
    MessageBox.Show($"{e.Module} ABI {e.NativeCode}: {e.NativeMessage}");
    Application.Current.Shutdown(1);
}
```

## 4. kV：BitmapSource 路径

```csharp
using SgrtSdk.Kv;
using SgrtSdk.Wpf;

// 每次开始新测量前 Reset；首帧成功跟踪即位移基准
using var kv = new KvProcessor();          // 默认 WL=800 / WW=500
kv.Reset();

KvDetectResult r = kv.Process(bitmapSource, timestampMs);
if (r.IsTracking)
{
    double x = r.FullX;                    // 原图坐标
    double y = r.FullY;
    DrawCross(x, y);
}
```

支持输入：`Gray16`、`Gray8`、`Bgra32`、`Bgr24`；`Indexed8` 自动转 `Gray8`；
`Gray32Float` 不受支持（请先转 `Gray16`）。

### DICOM 路径（零拷贝）

已有解码器时直接送本机缓冲：

```csharp
KvDetectResult r = kv.Process(pixelPtr, width, height, stride,
                              KvPixelFormat.Gray16, timestampMs);
```

`pixelPtr` 在调用返回后即可复用，DLL 不保存指针。

### 参数

```csharp
KvConfig cfg = KvProcessor.CreateDefaultConfig();
cfg.windowLevel = 800;     // 真实 kV 数据集常用
cfg.windowWidth = 500;
cfg.houghMaxRadius = 20;
kv.Reconfigure(cfg);
```

真实数据集 `bps6mm5skv12mm5s/20251024_133639` 的调试结论：窗宽窗位是主因；
`--wl 800 --ww 500 --hough-max 20` 可达到 99/99 跟踪。

## 5. BPS：采集 + 重建

```csharp
using SgrtSdk.Bps;
using SgrtSdk.Wpf;

using var session = new BpsSession(
    BpsDeviceConfig.Create("EF59667AAK00012", "LCR2"));

session.LoadCalibration(@"D:\...\SLCalibParams.xml", 1.0);

// 回调在原生线程；转发到 UI 线程，返回对象用于取消订阅
using var sub = session.ForwardToUiThread(
    SynchronizationContext.Current,
    cloud => RenderPoints(cloud.Points, cloud.Count),
    status => Log(status.Code, status.Message));

session.StartOneShot();    // 或 StartOnline()
```

约束：

- 回调内禁止调用 `Stop` / `Dispose` / 任何 `bps*`；
- `CloudReceived.Points` 已是拷贝（紧凑 xyz，mm），可跨线程保留；
- 同一会话调用串行化；UI 线程上 `Stop()` 会等待原生线程收敛。

## 6. Registration：点云配准

```csharp
using SgrtSdk.Registration;

using var reg = new RegistrationEngine();
reg.LoadTargetCloudFromBuffer(baseXyz);       // float[]，xyz 三元组，mm
reg.SetParams(new RegParamsC { mode = (int)RegMode.DynamicTrack });

float[] last = null;
foreach (float[] frame in frames)
{
    reg.LoadSourceCloudFromBuffer(frame);
    if (last != null) reg.SetInitialGuess(last);
    RegResult r = reg.Register();
    last = r.Transform16;                      // 行主序 4x4
}
```

BPS 回调与配准可以直接衔接：`BpsCloudEventArgs.Points` 与
`LoadSourceCloudFromBuffer` 使用同一布局，无需转换。

## 7. 部署

把交付包 `bin\x64` 的全部内容放到 exe 同目录（或加入 `PATH`）：

- 3 个 SDK DLL：`BPSSDK.dll`、`RegistrationDLL.dll`、`KvProcessing.dll`
- 依赖：`CameraControlDLL.dll`、`ProjectorControlDLL.dll`、`ReconDLL.dll`
- OpenCV / PCL / VTK / OpenNI2 / Qt / 厂商相机运行库
- `platforms\qwindows.dll`（CameraControlDLL 的 Qt GUI 依赖）

只做 kV 时，最小集合是 `KvProcessing.dll + opencv_core455.dll + opencv_imgproc455.dll + SgrtSdk.dll`。

## 8. 已知问题

| 现象 | 说明 |
| --- | --- |
| 进程退出码 `0xC0000409` | CameraControlDLL 在 `DLL_PROCESS_DETACH` 中调用 `MV_CC_Finalize`，已知问题；功能不受影响，验证脚本按 `[KNOWN]` 接受。 |
| `BadImageFormatException` | 宿主不是 x64，或加载了 x86 DLL。 |
| `DllNotFoundException` | 原生 DLL 不在 exe 目录/PATH；用 `bin\x64` 补齐。 |
| ABI mismatch | 托管库与原生 DLL 版本不一致；重新打包并整体替换。 |
