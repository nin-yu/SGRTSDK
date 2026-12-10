# Python 接入指南

Python 通过 `ctypes` 调用 BPS C ABI 2，不需要托管层。参考实现：`examples/python/sgrt_smoke.py`。

## 1. 环境与运行

- Windows x64、64 位 Python（`ctypes.sizeof(c_void_p) == 8`）。
- 原生 mock：`build\mock\BPSSDK.dll` 与同目录 `Qt6Core.dll`。
- 真机：完整 `out\SGRTSdk\bin\core` 与 `bin\driver`，并确保厂商设备可用。

```bat
scripts\build_mock.bat
py -3 examples\python\sgrt_smoke.py --dll build\mock\BPSSDK.dll --mock
scripts\verify_cpp_mock.bat
```

不带 `--mock` 或显式 SN 时，示例只检查 layout/枚举/错误 API，不打开设备。`--mock` 选择 `MOCK-NORMAL` / `MOCK-PROJECTOR`，绝不回退到真实硬件。

真机示例（只创建会话并读取快照，不执行重建）：

```bat
py -3 examples\python\sgrt_smoke.py --dll out\SGRTSdk\bin\core\BPSSDK.dll ^
  --camera-sn DJ56140AAK00003 --projector-sn LCR2@monobps
```

## 2. 加载与 ABI 校验

```python
import ctypes as C

lib = C.CDLL(r"D:\qt\code\SGRTSdk\build\mock\BPSSDK.dll")
lib.bps_abi_version.restype = C.c_int32
lib.bps_abi_version.argtypes = []
if lib.bps_abi_version() != 2:
    raise RuntimeError("BPSSDK ABI mismatch")
```

不要靠默认 `c_int` 猜句柄或指针：`BpsHandle` 是 `c_ulonglong`，回调必须使用 `CFUNCTYPE`，参数指针必须显式声明。示例的 `bind()` 给出所用函数的 `restype/argtypes`，`check_layout()` 校验 11 个 POD 的 sizeof/offsetof。

Windows 下若依赖 DLL 不在 Python 搜索路径，使用 `os.add_dll_directory()`，并保持返回的上下文对象存活到 `CDLL` 释放之后。示例会加入 DLL 所在目录、同级 `driver` 与可选 `SGRT_QT_BIN`；mock 同目录已有 Qt6Core.dll，无需额外 Qt 安装路径。

## 3. POD 与会话

示例定义的 `BpsDeviceConfig`、`BpsCameraParams`、`BpsProjectorParams`、`BpsDeviceSnapshot`、`BpsCloudBuffer` 等必须与 `include/sgrt/bps/bps_config.h` 字段顺序和类型完全一致。

```python
cfg = BpsDeviceConfig()
cfg.cameraSerialNumber = utf8("MOCK-NORMAL", BPS_MAX_SERIAL_LEN)
cfg.projectorSerialNumber = utf8("MOCK-PROJECTOR", BPS_MAX_SERIAL_LEN)
handle = lib.bpsCreate(C.byref(cfg))
if not handle:
    raise RuntimeError("bpsCreate failed")

try:
    snapshot = BpsDeviceSnapshot(structSize=C.sizeof(BpsDeviceSnapshot))
    rc = lib.bpsGetDeviceInfo(handle, C.byref(snapshot))
    if rc != 0:
        raise RuntimeError(f"bpsGetDeviceInfo rc={rc}")
finally:
    lib.bpsDestroy(handle)
```

`Session` 上下文管理器持有句柄、`CFUNCTYPE` 对象与订阅 ID；退出时先注销回调，再销毁句柄，最后释放回调引用。不要把已注销或已销毁会话的句柄传给原生函数。

## 4. 回调所有权

- `xyz` 与状态 `msg` 都是借用指针，只在回调内使用；需要保留时必须立即拷贝/解码。
- `CFUNCTYPE` 对象必须存活到注销完成，否则 Python 回调可能被垃圾回收。
- 回调内不要调用 `bpsDestroy`、`bpsStopRecon` 或同步采集接口。
- 同一会话控制接口串行调用。

## 5. V2 快照与同步 API

读取快照：

```python
camera = BpsCameraParams(structSize=C.sizeof(BpsCameraParams))
if lib.bpsGetCameraParamsV2(handle, C.byref(camera)) != 0:
    raise RuntimeError("camera snapshot failed")
```

`validFields` 指定写入字段，`appliedFields` 回报最近成功接受的字段，`capabilities` 表示能力。公共 C API 还提供：

- `bpsSetCameraParamsV2` / `bpsGetCameraParamsV2`
- `bpsSetProjectorParamsV2` / `bpsGetProjectorParamsV2`
- `bpsCaptureOneShot` / `bpsWaitCloud` / `bpsGetCloud` / `bpsCancelPending`

这些 setter/同步函数**未包含在当前 smoke 的绑定子集中**；集成时需按 C 头补充签名，不能直接调用未绑定的 `lib.bps*`。同步点云使用调用者分配的 `BpsCloudBuffer.xyz`（`capacity*3` 个 float），SDK 不拥有该缓冲。

## 6. 事件循环与错误

CameraControl 预览桥接仍需要 Qt 事件循环。非 Qt Python 宿主在固定线程调用 `bpsInitializeEventLoop()`，并在自己的循环中调用 `bpsPumpEventLoop()`；不要在等待同步采集时阻塞唯一的事件循环线程。

BPS 函数返回 `-1..-10`，事件码为 `1001..1006 / 2001 / 2002 / 3001..3005`。用 `bpsGetLastErrorInfo` 读取数值码、模块和上下文，用 `bpsGetLastError` 读取文本。异步 OneShot 收到 `1006` 后调用 `bpsStopRecon`；同步 `bpsCaptureOneShot` 会自行停止。

## 7. 验证边界

当前 Python mock 冒烟通过：ABI 2、11 个结构体 layout、84 个枚举值、相机/投影仪枚举、设备/参数/统计快照、同步 OneShot、回调注册与销毁。它没有执行真机重建；P7 仍待明确测试窗口。D7 外部 Hikvision factory DLL 析构退出码 `0xC0000409` 是未修复的独立已知问题。
