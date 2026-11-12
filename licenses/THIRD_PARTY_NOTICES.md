# Third-Party Notices

SGRTSdk 交付包内含若干第三方二进制。本文件记录组件、版本、许可证与随包许可证文件。
**在对外分发前，请由法务/合规确认每一项的授权范围；本文件不是法律意见。**

## 随包组件

| 组件 | 版本 | 许可证 | 随包文件 | 说明 |
| --- | --- | --- | --- | --- |
| Qt (Core / Gui / Widgets / qwindows plugin) | 6.7.3 | LGPL-3.0-only **或** 商业许可 | `Qt-LGPL-3.0-only.txt` | 安装目录同时带有 LGPL 与商业许可引用。若贵司持有 Qt 商业许可，按商业条款执行；否则按 LGPL-3.0 履行（保留版权声明、允许替换 Qt DLL、提供许可证文本与源码获取方式）。**分发前必须确认实际授权模式。** |
| OpenCV | 4.5.5 | Apache-2.0 | `OpenCV-LICENSE.txt` | 使用 `opencv_world455.dll`、`opencv_core455.dll`、`opencv_imgproc455.dll`。 |
| PCL (Point Cloud Library) | 1.15.1 | BSD-3-Clause | 本机安装未附带许可证原文 | 上游：<https://github.com/PointCloudLibrary/pcl>。分发前请从上游补齐 LICENSE.txt。 |
| Eigen | 3.4.0 | MPL-2.0（部分模块 LGPL-3.0） | 本机安装未附带许可证原文 | 仅头文件使用，未直接分发 Eigen 二进制。上游：<https://gitlab.com/libeigen/eigen>。 |
| FLANN | 1.9.2 | BSD-3-Clause | 本机安装未附带许可证原文 | 仅头文件使用。上游：<https://github.com/flann-lib/flann>。 |
| VTK | 9.4 | BSD-3-Clause | `VTK-Copyright.txt` | 仅分发 PCL 运行所需的 10 个 DLL。 |
| OpenNI2 | 2.2 | Apache-2.0 | `OpenNI2-LICENSE.txt` | 仅 `OpenNI2.dll`。 |
| Boost | 1.87 | Boost Software License 1.0 | 未分发二进制 | 头文件使用。 |
| IMV MVSDK | 厂商随包版本 | 厂商专有许可 | 未随包 | `MVSDKmd.dll` 等来自 IMV SDK 安装包；再分发受厂商 EULA 约束。 |
| Hikvision MVS SDK | 厂商随包版本 | 厂商专有许可 | 未随包 | `MvCameraControl.dll` 等来自海康 MVS SDK；再分发受厂商 EULA 约束。 |
| MSVC / OpenMP runtime | VS 2022 | Microsoft 可再分发组件条款 | 未随包 | `vcomp140.dll`、MSVC 运行库。 |

## 交付包中的二进制来源

- Qt / OpenCV / PCL / VTK / OpenNI2：来自本机开发环境安装目录，未做修改。
- IMV / Hikvision：来自 Mono-BPS 的 `installer/package/{device,hikvision}`。
- 厂商 SDK 的许可证文件未随安装目录提供；对外交付前需从厂商安装包或合同中补充。

## LGPL 合规提示（Qt）

若按 LGPL-3.0 分发：

1. 随包保留 `Qt-LGPL-3.0-only.txt` 与 Qt 版权声明；
2. 不修改 Qt DLL，并允许最终用户用兼容版本替换；
3. 提供获取 Qt 6.7.3 源码的方式（官方发布页或书面要约）；
4. 动态链接（本包即动态链接）。

若已购买 Qt 商业许可，则以商业许可条款为准，并删除/替换本节的 LGPL 说明。
