# WPF 接入指南

## 1. 前置条件

- Windows 10/11 x64，.NET 8 SDK；
- 宿主进程必须是 **x64**（原生 DLL 只有 x64，AnyCPU 会触发 `BadImageFormatException`）；
- 原生 DLL 及其第三方依赖可被找到：放在 exe 同目录，或把 `bin\core` 与 `bin\driver` 都加入 `PATH`。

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
Dispatcher 适配（原生线程回调转 UI 线程）。

## 3. 启动时校验 ABI

```csharp
using SgrtSdk;

try
{
    SgrtVersion.RequireAll();   // sgrt abi 1 / bps abi 1 / reg abi 2（1.1.0）
}
catch (SgrtSdkException e)
{
    MessageBox.Show($"{e.Module} ABI {e.NativeCode}: {e.NativeMessage}");
    Application.Current.Shutdown(1);
}
```

## 4. BPS：采集 + 重建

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

## 5. Registration：点云配准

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

1.1.0 修正了配准枚举语义，接入时须注意：

- `RegMode` 取值 `0..4`，新增 `DynamicFree = 4`：沿用 DynamicTrack 预设但按
  `algorithm` 字段选算法；`DynamicTrack = 3` 仍固定使用 ICP。
- `RegAlgorithm` 现为 `0=PointToPointIcp, 1=PointToPlaneIcp, 2=Gicp, 3=Ndt`；
  旧名 `GeneralizedIcp` 保留为 `Gicp` 的 `[Obsolete]` 别名（1.0.0 里值 1 是错的）。
- 托管层构造 `RegParamsC` 时会对 `algorithm` 做 `0..3` 合法性校验，拒绝静默映射。
- `SgrtVersion.RequireAll()` 会校验 `reg_abi_version() == 2`，混用 1.0.0 原生 DLL
  会在初始化时抛 `SgrtSdkException`。

## 6. 部署

把交付包 `bin\core` 与 `bin\driver` 的全部内容放到 exe 同目录（或都加入 `PATH`）：

- 2 个 SDK DLL：`BPSSDK.dll`、`RegistrationDLL.dll`
- 依赖：`CameraControlDLL.dll`、`ProjectorControlDLL.dll`、`ReconDLL.dll`
- OpenCV / PCL / VTK / OpenNI2 / Qt / 厂商相机运行库
- `platforms\qwindows.dll`（CameraControlDLL 的 Qt GUI 依赖）

逐 DLL 清单与分层说明见 `docs/dependencies.md`。仅做点云配准、不加载 `BPSSDK.dll` 时，可以只部署 `bin\core`。

## 7. 已知问题

| 现象 | 说明 |
| --- | --- |
| 进程退出码 `0xC0000409` | CameraControlDLL 在 `DLL_PROCESS_DETACH` 中调用 `MV_CC_Finalize`，已知问题；功能不受影响，验证脚本按 `[KNOWN]` 接受。 |
| `BadImageFormatException` | 宿主不是 x64，或加载了 x86 DLL。 |
| `DllNotFoundException` | 原生 DLL 不在 exe 目录/PATH；用 `bin\core`（接设备时加 `bin\driver`）补齐。 |
| ABI mismatch | 托管库与原生 DLL 版本不一致；重新打包并整体替换。 |
