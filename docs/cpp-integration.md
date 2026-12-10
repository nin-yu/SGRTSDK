# C++ 接入指南

BPS 公共 ABI 为纯 C、POD，C++17 可直接包含。仓库提供：

- `examples/cpp/sgrt_raii.hpp`：仅头文件的句柄与回调 RAII 封装。
- `examples/cpp/sgrt_smoke.cpp`：编译期 layout 检查、枚举、快照与 mock 会话冒烟。

## 1. 构建

在 x64 Native Tools 命令提示符中，从仓库根目录执行。

原生 mock：

```bat
scripts\build_mock.bat
scripts\verify_cpp_mock.bat
```

等价的手动编译/运行：

```bat
cl /nologo /EHsc /std:c++17 /MD /utf-8 /I include examples\cpp\sgrt_smoke.cpp ^
  /link /LIBPATH:build\mock BPSSDK.lib /OUT:build\mock\examples\sgrt_smoke.exe
set PATH=D:\qt\code\SGRTSdk\build\mock;%PATH%
build\mock\examples\sgrt_smoke.exe --mock
```

真机交付包：

```bat
cl /nologo /EHsc /std:c++17 /MD /utf-8 /I out\SGRTSdk\include examples\cpp\sgrt_smoke.cpp ^
  /link /LIBPATH:out\SGRTSdk\lib BPSSDK.lib RegistrationDLL.lib
```

真机运行时需要 `out\SGRTSdk\bin\core` 与 `bin\driver`；示例只打开显式 SN，不会自动打开设备。

## 2. RAII 会话

```cpp
#include "sgrt_raii.hpp"

::BpsDeviceConfig config{};
std::memcpy(config.cameraSerialNumber, "MOCK-NORMAL", 11);
std::memcpy(config.projectorSerialNumber, "MOCK-PROJECTOR", 14);

sgrt::raii::BpsHandle session = sgrt::raii::BpsHandle::Create(config);
session.RegisterStatus([](::BpsHandle, int code, const char* message) {
    // message 仅在回调内有效
});

::BpsDeviceSnapshot snapshot{};
snapshot.structSize = sizeof(snapshot);
if (bpsGetDeviceInfo(session.get(), &snapshot) != BPS_OK) {
    throw std::runtime_error(bpsGetLastError(session.get()));
}
```

`BpsHandle` 禁止拷贝，支持移动；析构时先注销回调，再调用 `bpsDestroy`。也可显式 `Dispose()`。回调 trampoline 捕获并吞掉用户异常，避免异常穿越原生 worker 线程。不要在回调内销毁会话或调用同步采集。

## 3. V2 参数快照

```cpp
::BpsCameraParams camera{};
camera.structSize = sizeof(camera);
camera.exposureUs = 25000.0f;
camera.gainDb = 1.0f;
camera.validFields = BPS_CAMERA_FIELD_EXPOSURE | BPS_CAMERA_FIELD_GAIN;

int rc = bpsSetCameraParamsV2(session.get(), &camera);
if (rc != BPS_OK) { /* 使用 BPS_ERR_* 与 bpsGetLastErrorInfo */ }

camera.validFields = 0;
rc = bpsGetCameraParamsV2(session.get(), &camera);
// camera.appliedFields / camera.capabilities 来自最近快照
```

`validFields` 指定部分写入，`appliedFields` 回报实际接受字段，`capabilities` 表示设备能力。运行中只有曝光/增益等即时字段可改；触发、模式、分辨率、投影仪图案/曝光/触发参数需停止态。不支持返回 `BPS_ERR_UNSUPPORTED`，busy 返回 `BPS_ERR_BUSY`，不钳制。

## 4. 同步采集

```cpp
std::vector<float> xyz(3 * 1000000); // capacity=1000000 点
::BpsCloudBuffer cloud{};
cloud.structSize = sizeof(cloud);
cloud.xyz = xyz.data();
cloud.capacity = 100000;

int rc = bpsCaptureOneShot(session.get(), BPS_MODE_ONESHOT, 15000, &cloud);
if (rc == BPS_OK) {
    // cloud.count 个点，xyz 中为 count*3 个 float，单位 mm
}
```

调用者负责缓冲；容量不足时返回 busy，输出不能视为完整点云。`bpsWaitCloud` 等待下一批有效点云（默认 5000ms），`bpsGetCloud` 非阻塞读取最近点云，`bpsCancelPending` 取消等待。同步调用必须放在可等待的宿主线程，不要从 SDK 回调进入。

## 5. 事件循环与错误码

- CameraControl 预览桥接需要 Qt 事件循环。非 Qt 宿主固定线程调用 `bpsInitializeEventLoop()`，并在自己的循环中调用 `bpsPumpEventLoop()`。
- 同一会话控制接口串行调用；回调缓冲返回即失效。
- BPS 返回 `-1..-10`；事件为 `1001..1006 / 2001 / 2002 / 3001..3005`。
- 异步 OneShot 收到 `1006` 后调用 `bpsStopRecon`；同步 `bpsCaptureOneShot` 已自行停止。3005 后同样调用 `bpsStopRecon`。

## 6. 验证边界

C++ mock 冒烟覆盖 ABI 2 layout、84 个枚举值、相机/投影仪枚举、V2 快照、同步 OneShot、回调和 RAII 销毁。它不证明真机重建质量；P7 仍待明确测试窗口。D7 外部 Hikvision factory DLL 析构退出码 `0xC0000409` 是未修复的独立已知问题。
