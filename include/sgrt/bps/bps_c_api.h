#pragma once

#include <stdint.h>

#include "BPSSDK_exports.h"
#include "bps_config.h"

/// 结构体 layout（BpsDeviceConfig / BpsDeviceInfo / BpsReconParams）变化时递增
#define BPS_ABI_VERSION 1

// ============================================================
// BPSSDK — BPS 设备启动 + 重建编排 C API
//
// 定位：把「相机 + 投影仪的设备启动」与「结构光重建」编排放到一个 DLL 里，
// 点云通过 C 函数指针回调推给调用方（Trio-Track / WPF）。
// 本 SDK 不实现追踪/配准，那部分由调用方复用 RegistrationDLL。
//
// 依赖（运行期）：
//   CameraControlDLL.dll    相机（v2 四层架构的 C 边界）
//   ProjectorControlDLL.dll 投影仪（DLPC350，不依赖 Qt）
//   ReconDLL.dll            重建算法 + 管线
//
// 线程模型：
//   - 回调在处理线程上**直接调用**，不经 Qt 队列信号，故宿主无需 Qt 事件循环
//   - 回调内禁止调用 bpsStopRecon / bpsDestroy（同线程重入死锁）
//   - 一个 BpsHandle 的所有 bps* 函数非线程安全，调用方需串行化
//   - 预览与重建互斥：重建中 bpsStartPreview 返回 -2；bpsStartRecon 会自动停预览
//   - 暂停只停投影仪并挂起批次源；恢复会重启重建管线并重新 loadCalibration
//     （厂商 PC_CloseProjector → PC_InitProjector 失败所致，见 D4 口径说明）
//
// 状态回调 code 分段（定义见 bps_config.h）：
//   1001..1006 正常状态；2001/2002 可恢复警告（SDK 内按 1Hz 限流发射）；
//   3001..3005 错误。其中：
//     - 1006 OneShot 完成：宿主**必须**在收到后调用 bpsStopRecon 释放管线，
//       否则下一次 bpsStartRecon 返回 -2。sink 不自停是刻意设计（D6）：
//       pipeline->stop() 在 worker 线程会自等待死锁。
//     - 3005 连续可恢复错误（2001/2002/3002/3003/3004）达到 5 次：SDK 会先停
//       投影仪与批次源、置 running=false，然后发 3005；宿主同样应调用
//       bpsStopRecon 释放管线。3005 的处理函数不在回调线程调用 pipeline->stop()。
//     - 成功产出一次点云即复位连续错误计数；start/stop 重建也会复位。
//     - 设计性丢批（暂停半批、恢复首批、外差首帧瞬态）只计入
//       bpsGetStats.droppedBatches，不发 2001、不计连续错误。
//
// 点云数据契约：
//   - 紧凑 xyz 三元组：float[count*3]，单位 mm，行优先无 padding
//     与 ReconDLL reconReconstruct 输出、RegistrationDLL regGetAlignedPoints
//     输出布局一致，可零转换直传 regLoadSourceCloudFromBuffer
//   - 注意不是 pcl::PointXYZ 的 16 字节对齐布局
//   - **缓冲区回调返回即失效**：DLL 内部复用缓冲，调用方需留存必须自行拷贝
// ============================================================

#ifdef __cplusplus
extern "C" {
#endif

/// 会话句柄（0 表示无效）。沿用 CameraControlDLL 的 uint64 强类型句柄范式
typedef unsigned long long BpsHandle;
#define BPS_INVALID_HANDLE ((BpsHandle)0)

/// 点云回调
/// @param h        触发的会话句柄
/// @param xyz      紧凑 xyz 三元组（mm），回调返回后失效
/// @param count    点数
/// @param fps      当前重建帧率（滚动统计）
/// @param userData 注册时传入的用户数据指针
typedef void (*BpsCloudCallback)(BpsHandle h, const float* xyz, int count,
                                 double fps, void* userData);

/// 状态/错误回调
/// @param code     BPS_STATUS_* / BPS_WARN_* / BPS_ERR_*，见 bps_config.h
typedef void (*BpsStatusCallback)(BpsHandle h, int code, const char* msg, void* userData);

// ─────────────────────────────────────────────
// 版本与错误
// ─────────────────────────────────────────────

/// ABI 版本。结构体 layout 变化时会递增；调用方初始化时应比对。
BPS_API int32_t bps_abi_version(void);

/// 写入 SDK 版本字符串（如 "1.0.0"），返回写入字节数
BPS_API int bpsSdkVersion(char* buf, int bufSize);

/// 取会话最近一次错误描述（线程级缓冲，返回的指针无需释放）
BPS_API const char* bpsGetLastError(BpsHandle h);

// ─────────────────────────────────────────────
// 设备
// ─────────────────────────────────────────────

/// 枚举相机（不含投影仪），写入 out[0..min(count,capacity))
/// @return 发现的相机总数；<0 失败
BPS_API int bpsEnumerateCameras(BpsDeviceInfo* out, int capacity, int* outCount);

/// 创建会话并打开设备：打开相机 + 初始化投影仪（USB init → detect → init）
/// 失败时返回 BPS_INVALID_HANDLE，可用 bpsGetLastError(BPS_INVALID_HANDLE) 取原因
BPS_API BpsHandle bpsCreate(const BpsDeviceConfig* cfg);

/// 停止重建、停止投影仪、关闭设备并释放会话
BPS_API void bpsDestroy(BpsHandle h);

/// @return 1=相机已打开, 0=否, <0=句柄无效
BPS_API int bpsIsCameraOpen(BpsHandle h);

/// @return 1=投影仪已初始化, 0=否, <0=句柄无效
BPS_API int bpsIsProjectorReady(BpsHandle h);

/// 取实际使用的硬件触发源（"Line0"/"Line1"）
BPS_API int bpsGetTriggerSource(BpsHandle h, char* buf, int bufSize);

// ─────────────────────────────────────────────
// 投影仪 / 相机运行时参数
// ─────────────────────────────────────────────

/// 会话内已探测到的投影仪数量（bpsCreate 内已完成 USB init + detect）
BPS_API int bpsGetProjectorCount(BpsHandle h);

/// 取第 index 个投影仪信息（index 从 0 开始）
/// @return 0=成功, <0=失败（句柄无效/索引越界）
BPS_API int bpsGetProjectorSerial(BpsHandle h, int index, BpsProjectorInfo* out);

/// 运行时设置相机曝光/增益（<=0 表示保持当前值）；采集运行中也可调用
BPS_API int bpsSetCameraParams(BpsHandle h, float exposureUs, float gainDb);

/// 读取相机当前曝光/增益（指针可为 NULL）
BPS_API int bpsGetCameraParams(BpsHandle h, float* exposureUs, float* gainDb);

/// 读取相机分辨率（用于 UI 显示与标定一致性自检）
BPS_API int bpsGetCameraResolution(BpsHandle h, int* width, int* height);

/// 设置投影仪运行参数（各项 <=0 表示保持当前值）
/// 未运行时全部生效；运行中仅 ledCurrent 立即生效，其余下次 start 生效
BPS_API int bpsSetProjectorParams(BpsHandle h, int ledCurrent, int projTag,
                                  int exposureUs, int trigger);

/// 播放状态：DLPC350_PatternDisplay 原值。0=已停止播放（PC_PauseProjector 下发，
/// 即重建结束后的正常态、投影仪不常亮）；2=正在播放；<0 查询失败。
/// 厂商固件未提供 1=Pause 状态，宿主不应假定停止后等于 1。
BPS_API int bpsGetProjectorState(BpsHandle h);

// ─────────────────────────────────────────────
// 重建
// ─────────────────────────────────────────────

/// 记录标定 XML 路径（字段约定同 ReconDLL ReconEngine::loadCalibration）
/// 说明：真正加载发生在 bpsStartRecon（管线在此时才创建），加载失败由
///       bpsStartRecon 返回 -4 并给出原因
BPS_API int bpsLoadCalibration(BpsHandle h, const char* xmlPath, double scale);

/// 记录重建参数（必须在 bpsStartRecon 之前调用；传 NULL 恢复默认）
/// 说明：字段语义同 ReconDLL ReconParamsC；<=0 表示沿用引擎默认值
BPS_API int bpsSetReconParams(BpsHandle h, const BpsReconParams* params);

/// 启动重建。内部时序：先武装相机（source->start），再启动投影仪
/// @param mode BPS_MODE_ONESHOT / BPS_MODE_ONESHOT_SKIP_FIRST / BPS_MODE_ONLINE
/// 说明：OneShot 完成后会发 BPS_STATUS_ONESHOT_DONE(1006)，此时相机与投影仪
///       仍需宿主调用 bpsStopRecon 释放管线，否则下一次 start 返回 -2
BPS_API int bpsStartRecon(BpsHandle h, int mode);

/// 停止重建。内部时序：先停投影仪，再停管线（保证不丢末批）
BPS_API int bpsStopRecon(BpsHandle h);

/// @return 1=运行中, 0=已停止, <0=句柄无效
BPS_API int bpsIsReconRunning(BpsHandle h);

/// 设置每批帧数（GC+PS=9 / 外差=6）。必须在 bpsStartRecon 之前调用；运行中返回 -2
BPS_API int bpsSetFramesPerBatch(BpsHandle h, int framesPerBatch);

/// 暂停：只停投影仪并丢弃半批，**保留管线与标定**（不重载）。仅 ONLINE 有效
BPS_API int bpsPauseRecon(BpsHandle h);

/// 恢复：重启重建管线（会重新加载标定），保证恢复后点云质量与首次启动一致
BPS_API int bpsResumeRecon(BpsHandle h);

/// @return 1=已暂停, 0=否, <0=句柄无效
BPS_API int bpsIsReconPaused(BpsHandle h);

// ─────────────────────────────────────────────
// 回调（多订阅者）
// ─────────────────────────────────────────────

/// 注册点云回调
/// @return 订阅 id（>0）；<0 失败。支持多订阅者，各自独立 id
BPS_API int bpsRegisterCloudCallback(BpsHandle h, BpsCloudCallback cb, void* userData);

/// 注销点云回调
/// @return 0=成功, <0=失败或 id 不存在
BPS_API int bpsUnregisterCloudCallback(BpsHandle h, int subscriptionId);

/// 注册状态回调
/// @return 订阅 id（>0）；<0 失败
BPS_API int bpsRegisterStatusCallback(BpsHandle h, BpsStatusCallback cb, void* userData);

/// 注销状态回调
BPS_API int bpsUnregisterStatusCallback(BpsHandle h, int subscriptionId);

// ─────────────────────────────────────────────
// 预览（Continuous 采集，与重建互斥）
// ─────────────────────────────────────────────

#define BPS_PIXEL_MONO8 1
#define BPS_PIXEL_BGR8  2

/// 预览帧回调
/// @param data        图像数据，**回调返回后失效**，需要留存必须自行拷贝
/// @param step        每行字节数
/// @param pixelFormat BPS_PIXEL_MONO8 / BPS_PIXEL_BGR8
typedef void (*BpsFrameCallback)(BpsHandle h, const unsigned char* data,
                                 int width, int height, int step,
                                 int pixelFormat, double fps, void* userData);

BPS_API int bpsRegisterFrameCallback(BpsHandle h, BpsFrameCallback cb, void* userData);
BPS_API int bpsUnregisterFrameCallback(BpsHandle h, int subscriptionId);

/// 启动连续预览（内部先停流 50ms 清缓存）。重建中调用返回 -2
BPS_API int bpsStartPreview(BpsHandle h);

/// 停止预览
BPS_API int bpsStopPreview(BpsHandle h);

/// @return 1=预览中, 0=否, <0=句柄无效
BPS_API int bpsIsPreviewing(BpsHandle h);

// ─────────────────────────────────────────────
// 统计
// ─────────────────────────────────────────────

/// 读取最近统计；任一指针可为 NULL
/// droppedBatches 为批次源丢弃的半批次数（暂停/恢复首帧/外差首帧等设计性丢弃，
/// 不含管线内部队列满丢批）。成功点云批次数见 batches（由 bpsGetStats.batches 累加）
BPS_API int bpsGetStats(BpsHandle h, double* fps, int* pointCount,
                        long long* batches, long long* droppedBatches);

#ifdef __cplusplus
}
#endif
