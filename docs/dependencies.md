# 依赖清单与运行时分层

完整交付包 `out\SGRTSdk` 的原生运行库按来源与用途分层。当前清单为 **core 29 个 DLL、driver 39 个 DLL**；每次打包将计数写入 `VERSION.txt`，逐文件版本与 sha256 写入 `manifest.json`。

| 目录 | 内容 | 部署场景 |
| --- | --- | --- |
| `bin\core` | 两个 SDK DLL、三个算法/设备 DLL、OpenCV/PCL/VTK/Qt 运行库 | 完整 SDK 真机运行必需 |
| `bin\driver` | 海康 MVS / GenICam、IMV 厂商运行库及老旧 CRT/OpenSSL | 加载真机 `BPSSDK.dll` 时必需 |
| `build\mock` | `BPSSDK.dll`、`BPSSDK.lib`、`Qt6Core.dll`、mock 测试程序 | 无真机依赖的隔离 mock，不是完整交付包 |

## bin\core（29）

### 自研 DLL（5）

| DLL | 构建位置 | 职责 |
| --- | --- | --- |
| `BPSSDK.dll` | `native/bps` | BPS C ABI、设备与重建编排 |
| `RegistrationDLL.dll` | Mono-BPS `Shared/RegistrationPanel` | 配准算法 + C/C++ 双接口 |
| `ReconDLL.dll` | Mono-BPS `Shared/ReconDLL` | 结构光解码与点云重建 |
| `CameraControlDLL.dll` | Mono-BPS `Shared/CameraControl` | 工业相机采集与 Qt 预览桥接 |
| `ProjectorControlDLL.dll` | Mono-BPS `Shared/ProjectorControl` | DLP4500 投影控制 |

### Qt 6.7.3（4）

根目录 `Qt6Core.dll`、`Qt6Gui.dll`、`Qt6Widgets.dll`，以及 `platforms\qwindows.dll`。

CameraControlDLL 使用 QtWidgets，因此真机部署需要 GUI 三件套与平台插件；BPSSDK/ReconDLL/RegistrationDLL 只直接需要 Qt6Core。原生 mock 仅依赖 Qt6Core。

### OpenCV 4.5.5（1）

`opencv_world455.dll`：帧与 `xyzMap` 等图像数据结构。宿主进程只能加载一个 `opencv_world`，与其他 OpenCV 版本共存是当前主要兼容性风险。

### PCL 1.15.1（8）

`pcl_common`、`pcl_io`、`pcl_io_ply`、`pcl_registration`、`pcl_search`、`pcl_features`、`pcl_filters`、`pcl_kdtree`。

ReconDLL 需要 `common/io/io_ply`；RegistrationDLL 需要配准子集与文件加载分支。后者通过 `pcl_io` 引入 VTK；使用 `regLoad*CloudFromBuffer` 可避开文件加载路径。

### VTK 9.4（10）

`vtkCommonCore`、`vtkCommonDataModel`、`vtkCommonExecutionModel`、`vtkIOCore`、`vtkIOGeometry`、`vtkIOImage`、`vtkIOLegacy`、`vtkIOPLY`、`vtkImagingCore`、`vtksys`。

这些 DLL 是 `pcl_io` 读写文件点云的下游依赖，不是 SDK 自己的算法实现。

### 其他（2）

`OpenNI2.dll`（PCL 深度相机后端）、`vcomp140.dll`（OpenMP 运行时）。

## bin\driver（39）

| 分组 | 数量 | 内容与来源 |
| --- | --- | --- |
| 海康 MVS + GenICam | 27 | `MvCameraControl.dll`、`MVSDKmd.dll`、`GenApi_*`、`GCBase_*`、`GenCP_*`、`NodeMapData_*`、渲染/转换/网络组件及 `pthreadVC2.dll`；来源 `Mono-BPS/installer/package/hikvision` |
| IMV 附属组件 | 4 | `libGLESv2.dll`、`libmmd.dll`、`qwt.dll` 等；来源 `Mono-BPS/installer/package/device` |
| 老旧 CRT / OpenSSL | 5 | `msvcp120.dll`、`msvcr120.dll`、`msvcr100.dll`、`libeay32.dll`、`ssleay32.dll`；海康 SDK 运行依赖 |

`libGLESv2` / `qwt` 不是 Qt 官方发行版组件，因此归入 driver 而非 core。

## 部署规则

- **真机 BPS**：加载完整 `BPSSDK.dll` 时需要 `bin\core` 与 `bin\driver`。CameraControlDLL 静态导入厂商 SDK，不能只复制 core。
- **纯 Registration**：不加载 `BPSSDK.dll` 时可省 driver；但 .NET 的 `SgrtVersion.RequireAll()` 会同时探测两个模块，调用方仍需提供可解析的 BPS 运行库或自行处理校验失败。
- **原生 mock**：将 `build\mock\BPSSDK.dll` 与 `Qt6Core.dll` 放在可搜索目录；不需要 `bin\driver`、OpenCV/PCL/VTK 或 Mono-BPS。
- **完整部署**：把 core 与 driver 加入 `PATH`，或复制到 exe 同目录；`platforms\qwindows.dll` 必须保持子目录结构。

```bat
set PATH=D:\qt\code\SGRTSdk\out\SGRTSdk\bin\core;D:\qt\code\SGRTSdk\out\SGRTSdk\bin\driver;%PATH%
```

qmake 消费方使用 `SGRTSdk.pri` 时默认复制两层；`SGRTSDK_NO_DRIVER=1` 可跳过 driver，但这不会消除 `BPSSDK.dll` 对厂商运行库的加载需求。

## 版本与 manifest

| 字段 | 来源 | 作用 |
| --- | --- | --- |
| 包版本 `1.2.0` | `include/sgrt/sgrt_version.h` | 交付版本单一来源 |
| `abiVersion=1` | `SGRTSDK_ABI_VERSION` | 公共头层契约 |
| `bpsAbiVersion=2` | `bps_c_api.h` | BPS 结构 layout |
| `regAbiVersion=2` | Registration C 头 | 配准结构 layout |
| 组件版本 / sha256 | DLL VERSIONINFO / 实际文件 | 追溯与完整性校验 |

`make_manifest.ps1` 从公共头解析包版本与三个 ABI，从 DLL 实际读取 FileVersion，输出 `manifest.json` 和 `out/releases/SGRTSdk-1.2.0.zip(.sha256)`。`VERSION.txt` 不写托管版本别名，而是记录包版本、三个 ABI、两层 DLL 计数和源码 commit。

自研 DLL 的版本资源由各自 `.rc` 维护；`make_manifest.ps1` 对缺失 VERSIONINFO 的自研组件直接失败。改版本时应同时更新 `FILEVERSION` 与显示字符串，不能只改 `.pro`。

## 构建顺序

1. 在 Mono-BPS 构建 `RegistrationDLL`（算法与 C ABI 同一产物），并准备 CameraControlDLL / ProjectorControlDLL / ReconDLL。
2. 执行 `scripts\build_native.bat`，脚本收集 Registration DLL 与导入库到 `build\release`。
3. 执行 `scripts\build_mock.bat` 生成隔离 mock。
4. 执行 `scripts\package_sdk.bat` 组装完整交付包。

缺少 Registration 导入库或公共头时构建/打包直接失败，不会退化为仓库内的第二份实现。
