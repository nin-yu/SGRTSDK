# 依赖清单与运行时分层

交付包 `out\SGRTSdk` 的原生运行库分两层存放。分层的依据是**来源与使用场景**，不是重要程度：

| 目录 | 内容 | 什么时候需要 |
| --- | --- | --- |
| `bin\core` | 本仓库自研 DLL + 算法运行库（OpenCV / PCL / VTK / Qt） | 任何调用方 |
| `bin\driver` | 相机厂商运行库（海康 MVS / GenICam、IMV）及其老旧 CRT | 进程要加载 `BPSSDK.dll` 时 |

当前规模：`core` 29 个 DLL，`driver` 39 个 DLL，合计 68。每次打包都会把这两个数字写进 `VERSION.txt`，用于横向对比包体变化。

## bin\core（29）

### 自研 DLL（5）

| DLL | 构建位置 | 职责 |
| --- | --- | --- |
| `BPSSDK.dll` | `native/bps` | 设备启动 + 重建编排，对外 C API（`bps_c_api.h`） |
| `RegistrationDLL.dll` | Mono-BPS `Shared/RegistrationPanel` | 配准：一个 DLL 双接口——`REGENGINE_API` C++ 类（ICP / GICP / NDT 算法本体）+ `REG_C_API` 句柄式 C 函数 |
| `ReconDLL.dll` | Mono-BPS `Shared/ReconDLL` | 结构光解码与点云重建，被 `BPSSDK` 调用 |
| `CameraControlDLL.dll` | Mono-BPS `Shared/CameraControl` | GigE 相机采集 |
| `ProjectorControlDLL.dll` | Mono-BPS `Shared/ProjectorControl` | DLP4500 投影控制 |

### Qt 6.7.3（4）

`Qt6Core.dll`、`Qt6Gui.dll`、`Qt6Widgets.dll`、`platforms\qwindows.dll`

`CameraControlDLL` 使用 QtWidgets（含厂商 UI 组件），因此三件套无法裁剪。`RegistrationDLL` 只用到 `Qt6Core`（引擎里用了 `QDebug`）——如果将来把那个日志调用换成 `std::` 或裸 C，Qt 依赖可以整条去掉。

### OpenCV 4.5.5（1）

`opencv_world455.dll`。`BPSSDK` 用它承载帧与 `xyzMap`（`cv::Mat`），`ReconDLL` 内部也使用。

> 注意：这是**单库、固定版本**。宿主进程里只能存在一个 `opencv_world`，集成方若自身依赖别的 OpenCV 版本会直接冲突。这是当前包最大的一处兼容性风险，详见下文「待优化项」。

### PCL 1.15.1（8）

`pcl_common`、`pcl_io`、`pcl_io_ply`、`pcl_registration`、`pcl_search`、`pcl_features`、`pcl_filters`、`pcl_kdtree`

`ReconDLL` 需要 `common/io/io_ply`，`RegistrationDLL` 需要配准相关的那几个（`registration/search/features/filters/kdtree`）
外加 `io/io_ply`——后者只服务于 C API 的 PCD 文件加载，是这个 DLL 引入 VTK 的唯一通道。

### VTK 9.4（10）

`vtkCommonCore`、`vtkCommonDataModel`、`vtkCommonExecutionModel`、`vtkIOCore`、`vtkIOGeometry`、`vtkIOImage`、`vtkIOLegacy`、`vtkIOPLY`、`vtkImagingCore`、`vtksys`

这 10 个**不是** SDK 自己用，而是 `pcl_io` 读写 PLY/OBJ 时静态引用的下游。是包体膨胀的主要来源。

### 其他（2）

`OpenNI2.dll`（PCL 深度相机后端）、`vcomp140.dll`（PCL 的 OpenMP 并行运行时）。

## bin\driver（39）

### 海康 MVS + GenICam（27）

`MvCameraControl.dll`、`MvRender.dll`、`MVSDKmd.dll`、`MVSDKGuiQtmd.dll`、`MVlog4cppmd.dll`、
`GenApi_*`、`GCBase_*`、`GenCP_*`、`NodeMapData_*`、`XmlParser_*`、`MathParser_*`、`Log_*`、
`CLAllSerial_*`、`CLProtocol_*`、`CLSerCOM.dll`、`clserVsp.dll`、
`ImageConvert.dll`、`ImageSave.dll`、`VideoRender.dll`、`NetCfgLib.dll`、`DeCompressFile.dll`、
`iImageProcessing64.dll`、`spcDll.dll`、`pthreadVC2.dll`

来源：`Mono-BPS/installer/package/hikvision`。这是海康机器视觉的完整运行时，无法裁剪——相机驱动就是这样。

### IMV 相机包附属（4）

`libGLESv2.dll`、`libmmd.dll`、`qwt.dll`、`OpenNI2` 之外的厂商组件。来源：`Mono-BPS/installer/package/device`。

`libGLESv2` 和 `qwt` **不属于 Qt 官方发行版**，是 IMV 包自带的渲染/图表依赖，因此归入驱动层而非 core。

### 老旧 CRT 与 OpenSSL（5）

`msvcp120.dll`、`msvcr120.dll`、`msvcr100.dll`、`libeay32.dll`、`ssleay32.dll`

海康 SDK 用 VC2010/VC2013 编译，`libeay32/ssleay32` 是它的 GenICam 网络加密依赖。这些文件无法按需剔除。

## 部署场景

| 场景 | 需要的层 | 说明 |
| --- | --- | --- |
| 采集 + 重建 + 配准（全功能） | `core` + `driver` | 常规用法 |
| 仅点云配准（读文件/内存） | `core` | 只要不 `LoadLibrary(BPSSDK.dll)` 就能省掉整层 driver |
| 离线重建（读已有图像序列） | `core` + `driver` | **注意**：`BPSSDK.dll` 的导入表里有 `CameraControlDLL.dll`，后者又静态导入 `MvCameraControl.dll`，缺 driver 时加载 `BPSSDK.dll` 会直接失败 |

最后一行很重要：**driver 目前只在"完全不使用 BPSSDK"时才能省**。原因不是设计意图，而是 `CameraControlDLL` 对厂商 SDK 是静态导入（`#include` + 链接导入库），不是运行时按需加载。

### 推荐部署方式

```bat
set PATH=D:\qt\code\SGRTSdk\out\SGRTSdk\bin\core;D:\qt\code\SGRTSdk\out\SGRTSdk\bin\driver;%PATH%
```

或把两个目录的 DLL 平铺到宿主 exe 同目录（`platforms\qwindows.dll` 必须保持子目录结构）。

Qt 集成方用 `SGRTSdk.pri` 时，两层会自动复制；纯配准场景可传 `SGRTSDK_NO_DRIVER=1` 跳过驱动层。

## 待优化项

按投入产出比排序：

1. **`CameraControlDLL` 改为运行时加载厂商 SDK**。把 `MvCameraControl.dll` 的静态导入改成 `LoadLibrary` + 函数指针，`core` 就能独立支撑离线重建，驱动层才真正可选。这是分层从"目录分类"变成"真解耦"的关键一步。
2. **去掉 VTK（-10 个 DLL）**。VTK 是被 `pcl_io` 的 PLY/OBJ 读写拉进来的。若 `ReconDLL` 只读 PLY，用自写的 PLY 解析器替掉 `pcl_io`，这 10 个文件可以整条移除。
3. **静态链接 PCL / OpenCV（-9 个 DLL）**。两者都支持 static runtime。代价是每个自研 DLL 体积增大，收益是宿主不必管理这些库的版本。
4. **OpenCV 版本隔离**。若集成方无法接受 `opencv_world455`，可在 C API 边界完成 `cv::Mat` → 裸指针/`float[3n]` 的转换，让 OpenCV 只存在于 DLL 内部且静态链接。`bps_c_api.h` 目前已经是 POD 布局，这一步不需要改接口。

## 版本与发布

三个版本号各管一件事，不要混用：

| 版本 | 存在位置 | 作用 | 谁读写 |
| --- | --- | --- | --- |
| 发行版本 | DLL 的 VERSIONINFO 资源（文件属性） | 追溯"装的是哪一版" | 人、manifest、安装程序 |
| ABI 版本 | `bps_abi_version()` / `reg_abi_version()` / `SGRTSDK_ABI_VERSION` | 判断能否与旧头文件混用 | 运行时校验 |
| 构建标识 | `VERSION.txt` / `manifest.json` 的 commit 字段 | 定位到具体一行代码 | 排障 |

发行版本升级不代表 ABI 变化。例如修 bug 只升 patch，ABI 不动；改动结构体布局才升 ABI 和 major。

### 各组件版本号维护位置

| 组件 | 声明位置 |
| --- | --- |
| `BPSSDK` | `native/bps/BPSSDK.rc`（`.pro` 里 `RC_FILE = BPSSDK.rc`） |
| `RegistrationDLL` | Mono-BPS `Shared/RegistrationPanel/RegistrationDLL.rc` |
| `ReconDLL` / `CameraControlDLL` / `PointCloudQualityDLL` | 各自目录下的 `<TARGET>.rc` |
| `ProjectorControlDLL` | `ProjectorControlDLL.rc`（VS 工程，`ResourceCompile`） |

**每个 DLL 的版本资源都是手写 `.rc`**，不再用 qmake 的 `VERSION` 自动生成。原因有两个，
都是自动生成绕不过去的：显示版本会被补成 `1.0.0.0`（要的是 `1.0.0`），
`OriginalFilename` 会拼成 `<TARGET><版本首段>.dll`（例如 `RegistrationEngine1.dll`）。

改一个组件的版本，要同时改 `.rc` 里的两处：

```
 FILEVERSION 1,0,0,0                                   ← 二进制资源，Windows 强制 4 段
 VALUE "FileVersion", "1.0.0\0"                        ← 文件属性页显示的字符串
 VALUE "ProductVersion", "1.0.0\0"
```

**构建门禁**：`Mono-BPS/build_all.ps1` 在产物校验后会逐个读自研 DLL 的 `FileVersion`，
为空直接失败；`scripts/make_manifest.ps1` 在打包时做同样的检查，缺版本号则打包失败并列出文件名。
新增 DLL 时忘写 `.rc` 会当场被拦住，而不是交付后才发现手上这份不可追溯。

### 交付包版本

包版本来自 `include/sgrt/sgrt_version.h` 的 `SGRTSDK_VERSION_MAJOR/MINOR/PATCH`，是**单一来源**。

打包结束时 `scripts/make_manifest.ps1` 会：

1. 从 `sgrt_version.h` 解析包版本；
2. **从每个 DLL 的二进制实际读取** `FileVersion`，不去读 `.pro`，避免清单与实际产物不一致；
3. 写 `manifest.json`（无 BOM，UTF-8）；
4. 产出 `out/releases/SGRTSdk-<version>.zip` 用于留档，让新旧包可以并存对比。

`manifest.json` 结构：

```json
{
  "package": "SGRTSdk",
  "version": "1.0.0",
  "abiVersion": 1,
  "builtAt": "2026-12-01T11:35:35+08:00",
  "layers": { "core": 29, "driver": 39 },
  "sources": { "sgrtsdk": "ee5dcf9", "monobps": "ff7120d" },
  "components": [
    { "file": "ReconDLL.dll", "layer": "core", "version": "1.0.0.0",
      "product": "Mono-BPS", "sizeBytes": 123456, "sha256": "..." }
  ]
}
```

自研 DLL 若没有版本资源，脚本会打印告警并列出文件名——这是"忘了加 `VERSION`"的早期信号。

## 构建依赖顺序

`RegistrationDLL.dll` 由 Mono-BPS 构建（算法 + C ABI 同一产物），SGRTSdk 只收集打包，不编译任何配准代码。
首次构建，或改过 `registration_engine.{h,cpp}` / `c_api/*` 之后，先跑：

```bat
cd D:\qt\code\aBPS\Mono-BPS\Shared\RegistrationPanel
build_dll.bat
```

再执行 `scripts\build_native.bat`。脚本会在缺少 `Release\RegistrationDLL.lib`（或 `c_api\registration_c_api.h`）时
直接报错退出，不会退化成"编一份自己的实现"。收集步骤把 DLL 与导入库复制进 `build\release`，
之后 `package_sdk.bat` 以该目录为唯一输入。

## 重新生成

```bat
scripts\package_sdk.bat
```

脚本会在 `VERSION.txt` 里写入 `bin\core dlls` / `bin\driver dlls` 两个计数和两个仓库的 commit。包体数量异常变化时，先看这两个数。
