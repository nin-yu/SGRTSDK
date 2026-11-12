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
/// @param mode BPS_MODE_ONESHOT（单次）或 BPS_MODE_ONLINE（连续）
BPS_API int bpsStartRecon(BpsHandle h, int mode);

/// 停止重建。内部时序：先停投影仪，再停管线（保证不丢末批）
BPS_API int bpsStopRecon(BpsHandle h);

/// @return 1=运行中, 0=已停止, <0=句柄无效
BPS_API int bpsIsReconRunning(BpsHandle h);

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

#ifdef __cplusplus
}
#endif
