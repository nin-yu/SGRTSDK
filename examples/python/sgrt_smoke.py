#!/usr/bin/env python3
r"""BPSSDK ABI 2 ctypes smoke; only explicitly requested devices are opened.

Examples (Windows):
  py -3 examples\python\sgrt_smoke.py
  py -3 examples\python\sgrt_smoke.py --dll out\SGRTSdk\bin\core\BPSSDK.dll --mock

--mock selects MOCK-CAMERA / MOCK-PROJECTOR in the same DLL; it does not fall
back to real hardware. Without --mock or explicit SNs, no device is opened.
"""

from __future__ import annotations

import argparse
import contextlib
import ctypes as C
from enum import IntEnum
import os
from pathlib import Path
import sys

BPS_MAX_SERIAL_LEN = 64
BPS_MAX_NAME_LEN = 64
BPS_MAX_TRIG_LEN = 16
BPS_MAX_PATH_LEN = 512
BPS_ABI_VERSION = 2
BPS_INVALID_HANDLE = 0


class Vendor(IntEnum):
    UNKNOWN = 0
    IMV = 1
    HIKVISION = 2


class InterfaceType(IntEnum):
    UNKNOWN = 0
    GIGE = 1
    USB3 = 2


class TriggerSource(IntEnum):
    UNKNOWN = 0
    SOFTWARE = 1
    LINE0 = 2
    LINE1 = 3
    LINE2 = 4
    LINE3 = 5


class TriggerActivation(IntEnum):
    UNKNOWN = 0
    RISING = 1
    FALLING = 2
    BOTH = 3


class CaptureMode(IntEnum):
    CONTINUOUS = 0
    SOFTWARE = 1
    HARDWARE = 2


class ProjectorTrigger(IntEnum):
    INTERNAL = 0
    EXTERNAL = 1


class ProjectorState(IntEnum):
    STOPPED = 0
    PLAYING = 1
    QUERY_FAILED = -1


class ReconMode(IntEnum):
    ONESHOT = 0
    ONLINE = 1
    ONESHOT_SKIP_FIRST = 2


class StatusCode(IntEnum):
    RECON_STARTED = 1001
    RECON_STOPPED = 1002
    DEVICE_INFO = 1003
    RECON_PAUSED = 1004
    RECON_RESUMED = 1005
    ONESHOT_DONE = 1006
    WARN_BATCH_DROPPED = 2001
    WARN_EMPTY_CLOUD = 2002
    ERR_DEVICE = 3001
    ERR_RECON = 3002
    ERR_PROJECTOR = 3003
    ERR_CAMERA = 3004
    ERR_RECON_ABORT = 3005


class ErrorCode(IntEnum):
    OK = 0
    INVALID_ARGUMENT = -1
    INVALID_HANDLE = -2
    UNSUPPORTED = -3
    BUSY = -4
    TIMEOUT = -5
    CANCELLED = -6
    DEVICE = -7
    RECON = -8
    CALIBRATION = -9
    INTERNAL = -10


class ConfigField(IntEnum):
    CAMERA_TRIGGER_SOURCE = 1 << 0
    CAMERA_TRIG_ACTIVATION = 1 << 1
    CAMERA_CAPTURE_MODE = 1 << 2
    PROJECTOR_TRIGGER_SOURCE = 1 << 3
    PROJECTOR_TRIG_ACTIVATION = 1 << 4
    LED_R = 1 << 5
    LED_G = 1 << 6
    LED_B = 1 << 7
    LED_BRIGHTNESS = 1 << 8


class CameraField(IntEnum):
    EXPOSURE = 1 << 0
    GAIN = 1 << 1
    TRIGGER_SOURCE = 1 << 2
    TRIGGER_ACTIVATION = 1 << 3
    CAPTURE_MODE = 1 << 4
    RESOLUTION = 1 << 5
    PIXEL_FORMAT = 1 << 6
    FRAME_RATE = 1 << 7
    ROI = 1 << 8
    BINNING = 1 << 9
    TRIGGER_DELAY = 1 << 10
    PACKET_SIZE = 1 << 11
    FRAME_TIMEOUT = 1 << 12
    CAP_HW_READBACK = 1 << 31


class ProjectorField(IntEnum):
    LED_R = 1 << 0
    LED_G = 1 << 1
    LED_B = 1 << 2
    BRIGHTNESS = 1 << 3
    PATTERN = 1 << 4
    EXPOSURE = 1 << 5
    FRAME_PERIOD = 1 << 6
    TRIGGER_SOURCE = 1 << 7
    TRIGGER_ACTIVATION = 1 << 8
    CAP_HW_READBACK = 1 << 31


class BpsDeviceInfo(C.Structure):
    _fields_ = [("vendor", C.c_int), ("vendorName", C.c_char * BPS_MAX_NAME_LEN),
                ("serialNumber", C.c_char * BPS_MAX_SERIAL_LEN),
                ("modelName", C.c_char * BPS_MAX_NAME_LEN),
                ("ipAddress", C.c_char * 48), ("interfaceType", C.c_int),
                ("connected", C.c_int), ("width", C.c_int), ("height", C.c_int)]


class BpsDeviceConfig(C.Structure):
    _fields_ = [("cameraSerialNumber", C.c_char * BPS_MAX_SERIAL_LEN),
                ("projectorSerialNumber", C.c_char * BPS_MAX_SERIAL_LEN),
                ("hwTriggerSource", C.c_char * BPS_MAX_TRIG_LEN),
                ("framesPerBatch", C.c_int), ("projectorPatternIndex", C.c_int),
                ("projectorTrigger", C.c_int), ("exposureUs", C.c_int),
                ("cameraExposureUs", C.c_float), ("cameraGain", C.c_float),
                ("ledCurrent", C.c_int), ("validFields", C.c_uint32),
                ("cameraTriggerSource", C.c_int), ("cameraTriggerActivation", C.c_int),
                ("cameraCaptureMode", C.c_int), ("projectorTriggerSource", C.c_int),
                ("projectorTriggerActivation", C.c_int), ("ledCurrentR", C.c_int),
                ("ledCurrentG", C.c_int), ("ledCurrentB", C.c_int),
                ("ledBrightnessPercent", C.c_int)]


class BpsReconParams(C.Structure):
    _fields_ = [(name, C.c_int) for name in
                ("method", "device", "nGrayCode", "nPhaseShift", "projFrequency",
                 "lowFrequency")] + [
                ("modulationThreshold", C.c_double), ("minDepth", C.c_double),
                ("maxDepth", C.c_double), ("cloudOutputDecimate", C.c_int)]


class BpsProjectorInfo(C.Structure):
    _fields_ = [("serialNumber", C.c_char * BPS_MAX_SERIAL_LEN),
                ("connected", C.c_int), ("modelName", C.c_char * BPS_MAX_NAME_LEN),
                ("firmwareVersion", C.c_char * BPS_MAX_NAME_LEN),
                ("capabilities", C.c_uint32)]


class BpsCameraParams(C.Structure):
    _fields_ = [(name, C.c_uint32) for name in
                ("structSize", "validFields", "appliedFields", "capabilities")] + [
                ("exposureUs", C.c_float), ("gainDb", C.c_float),
                ("triggerSource", C.c_int), ("triggerActivation", C.c_int),
                ("captureMode", C.c_int), ("width", C.c_int), ("height", C.c_int),
                ("pixelFormat", C.c_int), ("frameRate", C.c_double),
                ("roiX", C.c_int), ("roiY", C.c_int), ("roiWidth", C.c_int),
                ("roiHeight", C.c_int), ("binning", C.c_int),
                ("triggerDelayUs", C.c_double), ("packetSize", C.c_int),
                ("frameTimeoutMs", C.c_int)]


class BpsProjectorParams(C.Structure):
    _fields_ = [(name, C.c_uint32) for name in
                ("structSize", "validFields", "appliedFields", "capabilities")] + [
                ("ledCurrent", C.c_int * 3), ("ledBrightnessPercent", C.c_int),
                ("patternIndex", C.c_int), ("exposureUs", C.c_int),
                ("framePeriodUs", C.c_int), ("triggerSource", C.c_int),
                ("triggerActivation", C.c_int), ("playbackState", C.c_int)]


class BpsDeviceSnapshot(C.Structure):
    _fields_ = [("structSize", C.c_uint32), ("camera", BpsDeviceInfo),
                ("projector", BpsProjectorInfo), ("cameraWidth", C.c_int),
                ("cameraHeight", C.c_int), ("cameraTriggerSource", C.c_int),
                ("cameraTriggerActivation", C.c_int), ("projectorTriggerSource", C.c_int),
                ("projectorTriggerActivation", C.c_int),
                ("calibrationPath", C.c_char * BPS_MAX_PATH_LEN),
                ("calibrationMtimeMs", C.c_int64),
                ("calibrationSerialNumber", C.c_char * BPS_MAX_SERIAL_LEN),
                ("capabilities", C.c_uint32)]


class BpsCloudBuffer(C.Structure):
    _fields_ = [("structSize", C.c_uint32), ("xyz", C.POINTER(C.c_float)),
                ("capacity", C.c_int), ("count", C.c_int), ("fps", C.c_double),
                ("sequence", C.c_longlong)]


class BpsErrorInfo(C.Structure):
    _fields_ = [("code", C.c_int32), ("module", C.c_char * 32),
                ("context", C.c_char * 256), ("device", C.c_char * 64)]


class BpsHealthStatus(C.Structure):
    _fields_ = [("structSize", C.c_uint32), ("deviceOpen", C.c_int),
                ("projectorReady", C.c_int), ("eventLoopOk", C.c_int),
                ("calibrationLoaded", C.c_int), ("reconRunning", C.c_int),
                ("previewing", C.c_int), ("projectorState", C.c_int),
                ("message", C.c_char * 256)]


class BpsStatsSnapshot(C.Structure):
    _fields_ = [("structSize", C.c_uint32), ("fps", C.c_double),
                ("pointCount", C.c_int), ("projectorState", C.c_int),
                ("reconRunning", C.c_int), ("previewing", C.c_int),
                ("batches", C.c_longlong), ("droppedBatches", C.c_longlong),
                ("latestSequence", C.c_longlong), ("lastBatchIntervalMs", C.c_double),
                ("lastCloudLatencyMs", C.c_double), ("lastCaptureMs", C.c_double)]


BpsHandle = C.c_ulonglong
CloudCallback = C.CFUNCTYPE(None, BpsHandle, C.POINTER(C.c_float), C.c_int,
                           C.c_double, C.c_void_p)
StatusCallback = C.CFUNCTYPE(None, BpsHandle, C.c_int, C.c_char_p, C.c_void_p)
LogCallback = C.CFUNCTYPE(None, C.c_int, C.c_char_p, C.c_int64, BpsHandle,
                          C.c_uint64, C.c_uint64, C.c_char_p, C.c_int64,
                          C.c_int, C.c_char_p, C.c_void_p)


def utf8(value: str, size: int) -> bytes:
    raw = value.encode("utf-8")
    if len(raw) >= size:
        raise ValueError(f"UTF-8 value exceeds {size - 1} bytes: {value!r}")
    return raw + b"\0"


def text(raw: bytes | None) -> str:
    return (raw or b"").split(b"\0", 1)[0].decode("utf-8", errors="strict")


def c_text(field: bytes) -> str:
    return text(bytes(field))


def bind(lib: C.CDLL) -> None:
    signatures = {
        "bps_abi_version": (C.c_int32, []),
        "bpsSdkVersion": (C.c_int, [C.c_char_p, C.c_int]),
        "bpsGetLastError": (C.c_char_p, [BpsHandle]),
        "bpsGetLastErrorInfo": (C.c_int, [BpsHandle, C.POINTER(BpsErrorInfo)]),
        "bpsSetLogCallback": (C.c_int, [LogCallback, C.c_void_p]),
        "bpsEnumerateCameras": (C.c_int, [C.POINTER(BpsDeviceInfo), C.c_int, C.POINTER(C.c_int)]),
        "bpsEnumerateProjectors": (C.c_int, [C.POINTER(BpsProjectorInfo), C.c_int, C.POINTER(C.c_int)]),
        "bpsCreate": (BpsHandle, [C.POINTER(BpsDeviceConfig)]),
        "bpsDestroy": (None, [BpsHandle]),
        "bpsIsCameraOpen": (C.c_int, [BpsHandle]),
        "bpsIsProjectorReady": (C.c_int, [BpsHandle]),
        "bpsGetDeviceInfo": (C.c_int, [BpsHandle, C.POINTER(BpsDeviceSnapshot)]),
        "bpsCheckEventLoop": (C.c_int, []),
        "bpsGetHealthStatus": (C.c_int, [BpsHandle, C.POINTER(BpsHealthStatus)]),
        "bpsLoadCalibration": (C.c_int, [BpsHandle, C.c_char_p, C.c_double]),
        "bpsCaptureOneShot": (C.c_int, [BpsHandle, C.c_int, C.c_int, C.POINTER(BpsCloudBuffer)]),
        "bpsGetStatsV2": (C.c_int, [BpsHandle, C.POINTER(BpsStatsSnapshot)]),
        "bpsGetCameraParamsV2": (C.c_int, [BpsHandle, C.POINTER(BpsCameraParams)]),
        "bpsGetProjectorParamsV2": (C.c_int, [BpsHandle, C.POINTER(BpsProjectorParams)]),
        "bpsRegisterCloudCallback": (C.c_int, [BpsHandle, CloudCallback, C.c_void_p]),
        "bpsUnregisterCloudCallback": (C.c_int, [BpsHandle, C.POINTER(C.c_int)]),
        "bpsRegisterStatusCallback": (C.c_int, [BpsHandle, StatusCallback, C.c_void_p]),
        "bpsUnregisterStatusCallback": (C.c_int, [BpsHandle, C.POINTER(C.c_int)]),
    }
    for name, (restype, argtypes) in signatures.items():
        fn = getattr(lib, name)
        fn.restype, fn.argtypes = restype, argtypes


def check_layout() -> list[str]:
    if C.sizeof(C.c_void_p) != 8:
        raise RuntimeError("BPSSDK ABI 2 smoke requires a 64-bit Python")
    expected = {
        BpsDeviceInfo: (260, {"vendor": 0, "vendorName": 4, "serialNumber": 68,
                              "modelName": 132, "ipAddress": 196, "interfaceType": 244,
                              "connected": 248, "width": 252, "height": 256}),
        BpsDeviceConfig: (212, {"cameraSerialNumber": 0, "projectorSerialNumber": 64,
                                "hwTriggerSource": 128, "validFields": 172,
                                "cameraTriggerSource": 176, "ledCurrentR": 196,
                                "ledBrightnessPercent": 208}),
        BpsReconParams: (56, {"modulationThreshold": 24, "minDepth": 32,
                              "maxDepth": 40, "cloudOutputDecimate": 48}),
        BpsProjectorInfo: (200, {"serialNumber": 0, "connected": 64, "modelName": 68,
                                 "firmwareVersion": 132, "capabilities": 196}),
        BpsCameraParams: (96, {"structSize": 0, "validFields": 4, "appliedFields": 8,
                               "capabilities": 12, "exposureUs": 16, "gainDb": 20,
                               "triggerSource": 24, "frameRate": 48, "triggerDelayUs": 80}),
        BpsProjectorParams: (56, {"structSize": 0, "ledCurrent": 16,
                                  "playbackState": 52}),
        BpsDeviceSnapshot: (1080, {"camera": 4, "projector": 264, "cameraWidth": 464,
                                   "cameraTriggerSource": 472, "projectorTriggerSource": 480,
                                   "calibrationPath": 488, "calibrationMtimeMs": 1000,
                                   "calibrationSerialNumber": 1008, "capabilities": 1072}),
        BpsCloudBuffer: (40, {"structSize": 0, "xyz": 8, "capacity": 16,
                              "count": 20, "fps": 24, "sequence": 32}),
        BpsErrorInfo: (356, {"code": 0, "module": 4, "context": 36, "device": 292}),
        BpsHealthStatus: (288, {"structSize": 0, "projectorState": 28, "message": 32}),
        BpsStatsSnapshot: (80, {"structSize": 0, "fps": 8, "batches": 32,
                                "latestSequence": 48, "lastCaptureMs": 72}),
    }
    for struct, (size, offsets) in expected.items():
        if C.sizeof(struct) != size:
            raise RuntimeError(f"{struct.__name__}: got {C.sizeof(struct)}, expected {size}")
        for field, offset in offsets.items():
            actual = getattr(struct, field).offset
            if actual != offset:
                raise RuntimeError(f"{struct.__name__}.{field}: got {actual}, expected {offset}")
    return [f"{s.__name__}={v[0]}B" for s, v in expected.items()]


def check_enums() -> int:
    groups = (Vendor, InterfaceType, TriggerSource, TriggerActivation, CaptureMode,
              ProjectorTrigger, ProjectorState, ReconMode, StatusCode, ErrorCode,
              ConfigField, CameraField, ProjectorField)
    count = 0
    for group in groups:
        values = [int(member) for member in group]
        if len(values) != len(set(values)):
            raise RuntimeError(f"{group.__name__} has inconsistent enum values")
        count += len(values)
    return count


class Session:
    """Owns one handle and the CFUNCTYPE objects until after unregistration."""

    def __init__(self, lib: C.CDLL):
        self.lib = lib
        self.handle = BpsHandle(BPS_INVALID_HANDLE)
        self.cloud_callback = None
        self.status_callback = None
        self.cloud_id = None
        self.status_id = None
        self.status_messages: list[str] = []

    def __enter__(self) -> "Session":
        return self

    def __exit__(self, *exc) -> None:
        self.close()

    def create(self, camera_sn: str, projector_sn: str) -> None:
        cfg = BpsDeviceConfig()
        cfg.cameraSerialNumber = utf8(camera_sn, BPS_MAX_SERIAL_LEN)
        cfg.projectorSerialNumber = utf8(projector_sn, BPS_MAX_SERIAL_LEN)
        self.handle = self.lib.bpsCreate(C.byref(cfg))
        if not self.handle:
            raise RuntimeError(f"bpsCreate failed: {self.error()}")

    def register_callbacks(self) -> None:
        if not self.handle:
            raise RuntimeError("register_callbacks requires an open session")

        def on_cloud(_h, xyz, count, fps, _user):
            # xyz is borrowed: never retain it after this callback returns.
            if xyz and count > 0:
                _ = (xyz[0], float(fps))

        def on_status(_h, code, msg, _user):
            # Decode immediately; msg is borrowed and invalid after return.
            self.status_messages.append(f"{code}: {text(msg)}")

        self.cloud_callback = CloudCallback(on_cloud)
        self.status_callback = StatusCallback(on_status)
        self.cloud_id = C.c_int(-1)
        self.status_id = C.c_int(-1)
        rc = self.lib.bpsRegisterCloudCallback(
            self.handle, self.cloud_callback, C.byref(self.cloud_id))
        if rc < ErrorCode.OK:
            raise RuntimeError(f"register cloud callback rc={rc}: {self.error()}")
        rc = self.lib.bpsRegisterStatusCallback(
            self.handle, self.status_callback, C.byref(self.status_id))
        if rc < ErrorCode.OK:
            raise RuntimeError(f"register status callback rc={rc}: {self.error()}")

    def _unregister(self) -> None:
        if not self.handle:
            return
        if self.status_id is not None:
            self.lib.bpsUnregisterStatusCallback(self.handle, C.byref(self.status_id))
            self.status_id = None
        if self.cloud_id is not None:
            self.lib.bpsUnregisterCloudCallback(self.handle, C.byref(self.cloud_id))
            self.cloud_id = None

    def close(self) -> None:
        # Unregister while the session is alive, drop borrowed references, then
        # destroy the handle. Callback objects stay alive for all native calls.
        try:
            self._unregister()
        finally:
            if self.handle:
                self.lib.bpsDestroy(self.handle)
                self.handle = BpsHandle(BPS_INVALID_HANDLE)
            self.cloud_callback = None
            self.status_callback = None

    def error(self) -> str:
        info = BpsErrorInfo()
        self.lib.bpsGetLastErrorInfo(self.handle, C.byref(info))
        raw = text(self.lib.bpsGetLastError(self.handle))
        return (f"code={info.code} module={c_text(info.module)} device={c_text(info.device)} "
                f"context={c_text(info.context)} text={raw}")


def enumerate_cameras(lib: C.CDLL) -> list[BpsDeviceInfo]:
    count = C.c_int(0)
    rc = lib.bpsEnumerateCameras(None, 0, C.byref(count))
    if rc < 0:
        raise RuntimeError(f"bpsEnumerateCameras(count) rc={rc}")
    if rc == 0:
        return []
    infos = (BpsDeviceInfo * rc)()
    written = C.c_int(0)
    rc2 = lib.bpsEnumerateCameras(infos, rc, C.byref(written))
    if rc2 < 0 or not 0 <= written.value <= rc:
        raise RuntimeError(f"bpsEnumerateCameras(items) rc={rc2}, count={written.value}")
    return list(infos[:written.value])


def enumerate_projectors(lib: C.CDLL) -> list[BpsProjectorInfo]:
    count = C.c_int(0)
    rc = lib.bpsEnumerateProjectors(None, 0, C.byref(count))
    if rc < 0:
        raise RuntimeError(f"bpsEnumerateProjectors(count) rc={rc}")
    if rc == 0:
        return []
    infos = (BpsProjectorInfo * rc)()
    written = C.c_int(0)
    rc2 = lib.bpsEnumerateProjectors(infos, rc, C.byref(written))
    if rc2 < 0 or not 0 <= written.value <= rc:
        raise RuntimeError(f"bpsEnumerateProjectors(items) rc={rc2}, count={written.value}")
    return list(infos[:written.value])


def check_error_api(lib: C.CDLL) -> None:
    info = BpsErrorInfo()
    rc = lib.bpsGetLastErrorInfo(BpsHandle(BPS_INVALID_HANDLE), C.byref(info))
    if rc != ErrorCode.OK:
        raise RuntimeError(f"bpsGetLastErrorInfo(invalid handle) rc={rc}")
    print(f"[error] code={info.code} module={c_text(info.module)} device={c_text(info.device)} "
          f"text={text(lib.bpsGetLastError(0))}")


def exercise_session(lib: C.CDLL, camera_sn: str, projector_sn: str) -> None:
    with Session(lib) as session:
        session.create(camera_sn, projector_sn)
        session.register_callbacks()
        snapshot = BpsDeviceSnapshot(structSize=C.sizeof(BpsDeviceSnapshot))
        camera = BpsCameraParams(structSize=C.sizeof(BpsCameraParams))
        projector = BpsProjectorParams(structSize=C.sizeof(BpsProjectorParams))
        if lib.bpsGetDeviceInfo(session.handle, C.byref(snapshot)) != ErrorCode.OK:
            raise RuntimeError(f"bpsGetDeviceInfo: {session.error()}")
        if lib.bpsGetCameraParamsV2(session.handle, C.byref(camera)) != ErrorCode.OK:
            raise RuntimeError(f"bpsGetCameraParamsV2: {session.error()}")
        if lib.bpsGetProjectorParamsV2(session.handle, C.byref(projector)) != ErrorCode.OK:
            raise RuntimeError(f"bpsGetProjectorParamsV2: {session.error()}")
        print(f"[device] camera={c_text(snapshot.camera.serialNumber)} "
              f"projector={c_text(snapshot.projector.serialNumber)} "
              f"resolution={snapshot.cameraWidth}x{snapshot.cameraHeight} "
              f"cameraOpen={lib.bpsIsCameraOpen(session.handle)}")
        print(f"[params] exposureUs={camera.exposureUs:g} gainDb={camera.gainDb:g} "
              f"captureMode={camera.captureMode} "
              f"LED={list(projector.ledCurrent)} brightness={projector.ledBrightnessPercent}")
        stats = BpsStatsSnapshot(structSize=C.sizeof(BpsStatsSnapshot))
        if lib.bpsGetStatsV2(session.handle, C.byref(stats)) != ErrorCode.OK:
            raise RuntimeError(f"bpsGetStatsV2: {session.error()}")
        print(f"[stats] batches={stats.batches} points={stats.pointCount} "
              f"projectorState={stats.projectorState} lastCaptureMs={stats.lastCaptureMs:g}")
        if camera_sn.startswith("MOCK-"):
            calibration = utf8("mock-calibration.xml", 512)
            if lib.bpsLoadCalibration(session.handle, calibration, 1.0) != ErrorCode.OK:
                raise RuntimeError(f"bpsLoadCalibration: {session.error()}")
            capacity = 4096
            xyz = (C.c_float * (capacity * 3))()
            cloud = BpsCloudBuffer(structSize=C.sizeof(BpsCloudBuffer),
                                   xyz=C.cast(xyz, C.POINTER(C.c_float)), capacity=capacity)
            rc = lib.bpsCaptureOneShot(session.handle, ReconMode.ONESHOT_SKIP_FIRST,
                                       1500, C.byref(cloud))
            if rc != ErrorCode.OK or cloud.count <= 0:
                raise RuntimeError(f"bpsCaptureOneShot rc={rc}: {session.error()}")
            print(f"[capture] points={cloud.count} fps={cloud.fps:g} sequence={cloud.sequence}")
        print("[callbacks] registered; borrowed buffers/messages are not retained")
    print("[close] bpsDestroy completed")


class LoadedDll:
    """Drop the CDLL reference (unloading it) before directory cookies close."""

    def __init__(self, path: Path):
        self.path = path
        self.lib: C.CDLL | None = None

    def __enter__(self) -> C.CDLL:
        self.lib = C.CDLL(str(self.path))
        return self.lib

    def __exit__(self, *exc) -> None:
        self.lib = None


def find_dll(explicit: str | None) -> Path:
    if explicit:
        path = Path(explicit).expanduser().resolve()
        if not path.is_file():
            raise FileNotFoundError(f"DLL not found: {path}")
        return path
    root = Path(__file__).resolve().parents[2]
    candidates = [Path.cwd() / "BPSSDK.dll",
                  root / "out/SGRTSdk/bin/core/BPSSDK.dll",
                  root / "build/release/BPSSDK.dll"]
    for path in candidates:
        if path.is_file():
            return path.resolve()
    raise FileNotFoundError("BPSSDK.dll not found; pass --dll <path>")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dll", help="BPSSDK.dll path (same DLL for real or mock)")
    parser.add_argument("--mock", action="store_true", help="open MOCK-CAMERA / MOCK-PROJECTOR")
    parser.add_argument("--camera-sn", help="explicitly open this camera SN (UTF-8)")
    parser.add_argument("--projector-sn", help="explicit projector SN (UTF-8)")
    args = parser.parse_args(argv)
    camera_sn = args.camera_sn or ("MOCK-NORMAL" if args.mock else "")
    projector_sn = args.projector_sn or ("MOCK-PROJECTOR" if args.mock else "")
    try:
        layouts = check_layout()
        enum_count = check_enums()
        print(f"[layout] PASS ({', '.join(layouts)})")
        print(f"[enums] PASS ({enum_count} values)")
        dll = find_dll(args.dll)
        # Keep every AddDllDirectory cookie alive until after CDLL is unloaded.
        # Python's os.add_dll_directory returns an object whose close() removes it.
        with contextlib.ExitStack() as stack:
            dirs = {dll.parent}
            qt_bin = os.environ.get("SGRT_QT_BIN")
            if qt_bin:
                dirs.add(Path(qt_bin))
            if os.name == "nt":
                for path in (dll.parent, dll.parent.parent / "driver"):
                    if path.is_dir():
                        dirs.add(path.resolve())
            for directory in sorted(dirs, key=str):
                if os.name == "nt" and hasattr(os, "add_dll_directory"):
                    stack.enter_context(os.add_dll_directory(str(directory)))
                elif os.name == "nt":
                    # Python <3.8 fallback; the directory must remain in PATH.
                    os.environ["PATH"] = str(directory) + os.pathsep + os.environ.get("PATH", "")
            lib = stack.enter_context(LoadedDll(dll))
            bind(lib)
            abi = int(lib.bps_abi_version())
            if abi != BPS_ABI_VERSION:
                raise RuntimeError(f"bps_abi_version={abi}, expected {BPS_ABI_VERSION}")
            buf = C.create_string_buffer(128)
            length = lib.bpsSdkVersion(buf, len(buf))
            print(f"[abi] PASS (bps={abi}, sdk={text(buf.raw[:max(length, 0)])})")
            cameras = enumerate_cameras(lib)
            print(f"[enumerate] PASS ({len(cameras)} cameras)")
            for index, camera in enumerate(cameras):
                print(f"  [{index}] SN={c_text(camera.serialNumber)} "
                      f"model={c_text(camera.modelName)} vendor={camera.vendor} "
                      f"interface={camera.interfaceType} connected={camera.connected}")
            projectors = enumerate_projectors(lib)
            print(f"[enumerate-projectors] PASS ({len(projectors)} projectors)")
            for index, projector in enumerate(projectors):
                print(f"  [{index}] SN={c_text(projector.serialNumber)} "
                      f"model={c_text(projector.modelName)} connected={projector.connected}")
            check_error_api(lib)
            if camera_sn or projector_sn:
                exercise_session(lib, camera_sn, projector_sn)
            else:
                print("[device] SKIP (no explicit SN; use --mock or --camera-sn)")
        print("PASS: Python BPSSDK smoke")
        return 0
    except (OSError, RuntimeError, ValueError, UnicodeError) as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
