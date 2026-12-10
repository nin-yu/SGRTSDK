#pragma once

#include <stdint.h>

#include "BPSSDK_exports.h"
#include "bps_config.h"

/// 结构体 layout（BpsDeviceConfig / BpsDeviceInfo / BpsCameraParams 等）变化时递增
#define BPS_ABI_VERSION 2

// ============================================================
// BPSSDK — BPS 设备启动 + 重建编排 C API
//
// 依赖（运行期）：
//   CameraControlDLL.dll    相机
//   ProjectorControlDLL.dll 投影仪（DLPC350，不依赖 Qt）
//   ReconDLL.dll            重建算法 + 管线
//
// 线程模型：
//   - SDK 状态/点云回调在处理线程直接调用；CameraControl 的预览帧桥接使用
//     qApp + Qt::QueuedConnection，宿主必须运行 Qt 事件循环。控制台宿主创建
//     QCoreApplication 后应在轮询中调用 processEvents()，或用 bpsCheckEventLoop 自检。
//   - 预览帧桥接使用 qApp + Qt::QueuedConnection；SDK 为每次预览注册进程级回调 ID，
//     停止/销毁后晚到的 queued 事件按 ID 查找失败并直接丢弃，不访问已释放对象。
//   - 回调内禁止调用 bpsStopRecon / bpsDestroy / 同步采集 API。
//   - 一个 BpsHandle 的控制函数应串行调用；统计、错误与取消接口线程安全。
//   - 预览与重建互斥：重建中 bpsStartPreview 返回 BPS_ERR_BUSY；bpsStartRecon 会自动停预览。
//   - 暂停只停投影仪并挂起批次源；恢复会重启重建管线并重新 loadCalibration。
//
// 状态回调 code 分段：
//   1001..1006 正常状态；2001/2002 可恢复警告；3001..3005 错误。
//   - 1006 OneShot 完成：异步宿主仍在收到后调用 bpsStopRecon；sink 不自停（D6）。
//   - bpsCaptureOneShot 在调用者线程内完成 start → wait → stop，绝不从 worker 停管线。
//   - 3005 后宿主应调用 bpsStopRecon 释放管线。
//
// 点云数据契约：
//   - 紧凑 xyz 三元组：float[count*3]，单位 mm，行优先无 padding。
//   - 回调缓冲区返回即失效；bpsWaitCloud/bpsGetCloud 写入调用者缓冲，由调用者持有。
// ============================================================

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned long long BpsHandle;
#define BPS_INVALID_HANDLE ((BpsHandle)0)

typedef void (*BpsCloudCallback)(BpsHandle h, const float* xyz, int count,
                                 double fps, void* userData);
typedef void (*BpsStatusCallback)(BpsHandle h, int code, const char* msg, void* userData);

/// 结构化日志回调；字符串仅在回调期间有效，异常由 SDK 隔离。
/// timestampMs 为 UTC epoch 毫秒；requestId 为 0 表示非请求日志。
/// generation 标识一次采集/重建代次；operation 为稳定操作名；elapsedMs 为操作耗时
/// （非请求日志为 0）；result 为 BPS_OK 或负错误码（非终态日志为 BPS_OK）。
typedef void (*BpsLogCallback)(int level, const char* module, int64_t timestampMs,
                               BpsHandle h, uint64_t requestId, uint64_t generation,
                               const char* operation, int64_t elapsedMs, int result,
                               const char* message, void* userData);

// ─────────────────────────────────────────────
// 版本与错误
// ─────────────────────────────────────────────

BPS_API int32_t bps_abi_version(void);
BPS_API int bpsSdkVersion(char* buf, int bufSize);

/// 取本线程在该句柄上的最近错误文本（无需释放）；其他线程的错误不可见。
BPS_API const char* bpsGetLastError(BpsHandle h);

/// 取本线程在该句柄上的最近错误码、模块、上下文与设备 SN。
BPS_API int bpsGetLastErrorInfo(BpsHandle h, BpsErrorInfo* out);

/// 注册 SDK 结构化日志回调；cb=NULL 恢复默认输出。
BPS_API int bpsSetLogCallback(BpsLogCallback cb, void* userData);

// ─────────────────────────────────────────────
// 设备
// ─────────────────────────────────────────────

BPS_API int bpsEnumerateCameras(BpsDeviceInfo* out, int capacity, int* outCount);

/// 独立枚举投影仪。仅在没有活动会话时允许；存在会话时返回 BPS_ERR_BUSY，
/// 避免重新初始化 USB 破坏已打开的投影仪。枚举结束会退出 USB 子系统。
BPS_API int bpsEnumerateProjectors(BpsProjectorInfo* out, int capacity, int* outCount);

BPS_API BpsHandle bpsCreate(const BpsDeviceConfig* cfg);
BPS_API void bpsDestroy(BpsHandle h);
BPS_API int bpsIsCameraOpen(BpsHandle h);
BPS_API int bpsIsProjectorReady(BpsHandle h);

/// 返回创建时缓存的设备快照，不触发二次枚举。
BPS_API int bpsGetDeviceInfo(BpsHandle h, BpsDeviceSnapshot* out);

/// 1=事件循环可用，0=缺少/不在正确线程，<0=内部错误。
BPS_API int bpsCheckEventLoop(void);

/// 在调用线程创建 QCoreApplication（若尚不存在）；进程生命周期内不得换线程。
/// 非 Qt 宿主初始化后，应在同一线程的事件循环中定期调用 bpsPumpEventLoop。
BPS_API int bpsInitializeEventLoop(void);

/// 派发该线程的 Qt queued events；无事件循环或线程不符返回 BPS_ERR_BUSY。
BPS_API int bpsPumpEventLoop(void);

BPS_API int bpsGetHealthStatus(BpsHandle h, BpsHealthStatus* out);

// ─────────────────────────────────────────────
// 投影仪 / 相机运行时参数
// ─────────────────────────────────────────────

BPS_API int bpsGetProjectorCount(BpsHandle h);
BPS_API int bpsGetProjectorSerial(BpsHandle h, int index, BpsProjectorInfo* out);

/// @deprecated 使用 bpsSetCameraParamsV2；保留一个版本窗口。
BPS_API int bpsSetCameraParams(BpsHandle h, float exposureUs, float gainDb);
/// @deprecated 使用 bpsGetCameraParamsV2。
BPS_API int bpsGetCameraParams(BpsHandle h, float* exposureUs, float* gainDb);

BPS_API int bpsSetCameraParamsV2(BpsHandle h, const BpsCameraParams* params);
BPS_API int bpsGetCameraParamsV2(BpsHandle h, BpsCameraParams* params);
BPS_API int bpsGetCameraResolution(BpsHandle h, int* width, int* height);

/// @deprecated 使用 bpsSetProjectorParamsV2。
BPS_API int bpsSetProjectorParams(BpsHandle h, int ledCurrent, int projTag,
                                  int exposureUs, int trigger);
BPS_API int bpsSetProjectorParamsV2(BpsHandle h, const BpsProjectorParams* params);
BPS_API int bpsGetProjectorParamsV2(BpsHandle h, BpsProjectorParams* params);

/// 旧接口：DLPC350 原值 0/2，<0 查询失败。
BPS_API int bpsGetProjectorState(BpsHandle h);
/// 新接口：BPS_PROJECTOR_STATE_*。
BPS_API int bpsGetProjectorStateV2(BpsHandle h);

// ─────────────────────────────────────────────
// 重建
// ─────────────────────────────────────────────

BPS_API int bpsLoadCalibration(BpsHandle h, const char* xmlPath, double scale);
BPS_API int bpsSetReconParams(BpsHandle h, const BpsReconParams* params);
BPS_API int bpsStartRecon(BpsHandle h, int mode);
BPS_API int bpsStopRecon(BpsHandle h);
BPS_API int bpsIsReconRunning(BpsHandle h);
BPS_API int bpsSetFramesPerBatch(BpsHandle h, int framesPerBatch);
BPS_API int bpsPauseRecon(BpsHandle h);
BPS_API int bpsResumeRecon(BpsHandle h);
BPS_API int bpsIsReconPaused(BpsHandle h);

// ─────────────────────────────────────────────
// 同步采集（调用者线程完成等待与释放）
// ─────────────────────────────────────────────

/// 在调用者线程完成 start → wait → stop；timeoutMs<=0 使用默认 15000ms。
BPS_API int bpsCaptureOneShot(BpsHandle h, int mode, int timeoutMs, BpsCloudBuffer* out);

/// 等待下一批有效点云；timeoutMs<=0 使用默认 5000ms。
BPS_API int bpsWaitCloud(BpsHandle h, int timeoutMs, BpsCloudBuffer* out);

/// 非阻塞复制最近一批有效点云；无点云返回 BPS_ERR_BUSY。
BPS_API int bpsGetCloud(BpsHandle h, BpsCloudBuffer* out);

/// 取消当前同步等待/采集请求。调用立即返回；bpsCaptureOneShot 被唤醒后在调用者线程
/// 停止管线，硬件取帧最多再等待单帧超时（默认 500ms）与停流缓冲时间。
BPS_API int bpsCancelPending(BpsHandle h);

// ─────────────────────────────────────────────
// 回调（多订阅者）
// ─────────────────────────────────────────────

BPS_API int bpsRegisterCloudCallback(BpsHandle h, BpsCloudCallback cb, void* userData);
BPS_API int bpsUnregisterCloudCallback(BpsHandle h, int subscriptionId);
BPS_API int bpsRegisterStatusCallback(BpsHandle h, BpsStatusCallback cb, void* userData);
BPS_API int bpsUnregisterStatusCallback(BpsHandle h, int subscriptionId);

// ─────────────────────────────────────────────
// 预览（Continuous 采集，与重建互斥）
// ─────────────────────────────────────────────

#define BPS_PIXEL_MONO8 1
#define BPS_PIXEL_BGR8  2

typedef void (*BpsFrameCallback)(BpsHandle h, const unsigned char* data,
                                 int width, int height, int step,
                                 int pixelFormat, double fps, void* userData);

BPS_API int bpsRegisterFrameCallback(BpsHandle h, BpsFrameCallback cb, void* userData);
BPS_API int bpsUnregisterFrameCallback(BpsHandle h, int subscriptionId);
BPS_API int bpsStartPreview(BpsHandle h);
BPS_API int bpsStopPreview(BpsHandle h);
BPS_API int bpsIsPreviewing(BpsHandle h);

// ─────────────────────────────────────────────
// 统计
// ─────────────────────────────────────────────

BPS_API int bpsGetStats(BpsHandle h, double* fps, int* pointCount,
                        long long* batches, long long* droppedBatches);

/// 返回完整统计快照；调用前必须设置 out->structSize。
BPS_API int bpsGetStatsV2(BpsHandle h, BpsStatsSnapshot* out);

#ifdef __cplusplus
}
#endif
