#pragma once

#include "bps_config.h"
#include "reconstruction/io/batch_source.h"   // ReconDLL: IImageBatchSource

#include "CameraControlAPI.h"                 // CameraControlDLL: CCS_*

#include <atomic>
#include <functional>
#include <mutex>
#include <string>

/// 相机图像批次采集源（BPSSDK 版）
///
/// 与 SLCalibration 侧 CameraBatchSource 的区别：本类只依赖 CameraControlDLL 的
/// C API（CC_SessionHandle），不依赖 cam::CameraSession，从而避免 BPSSDK 与
/// SLCalibration 各自编一份 v2 源码导致 CameraManager 单例分裂。
///
/// 必须保留的时序不变式（与 CameraBatchSource 逐条对齐，见重建规则 §3.1）：
///   1. start() 无条件先 CCS_StopCapture + msleep(50) 清 SDK 帧缓存
///      —— 不判断此前是否在预览，否则 OneShot 会取到上一轮残留旧帧
///   2. 触发沿固定下降沿（CCS_SetTriggerActivation(h, 0)）
///   3. 触发源由调用方预设（SW 系列 Line0 / CDM 系列 Line1）
///   4. stop() 先置 m_stopped 再停流（顺序颠倒会使 nextBatch 无限重试）
class BpsCameraBatchSource : public IImageBatchSource
{
    Q_OBJECT

public:
    BpsCameraBatchSource(CC_SessionHandle camera,
                         int framesPerBatch,
                         const std::string& hwTriggerSource,
                         std::atomic<bool>* paused = nullptr,
                         bool skipFirstBatch = false,
                         /// 异常观察器：上报 2001（取帧停滞）/ 3004（采集中断），
                         /// 由 bps_c_api.cpp 统一做 1Hz 限流、发射状态回调、
                         /// 递增连续错误计数并判定 3005。设计性丢批（暂停半批、
                         /// 恢复首批、外差首帧瞬态）不经过此通道。
                         std::function<void(int code, const char* msg)> issueReporter = nullptr,
                         QObject* parent = nullptr,
                         int triggerActivation = BPS_TRIG_ACTIVATION_FALLING,
                         int captureMode = BPS_CAPTURE_MODE_HARDWARE);
    ~BpsCameraBatchSource() override;

    bool start() override;
    void stop() override;
    ReconImageBatch nextBatch(int timeoutMs = -1) override;
    bool hasMore() const override;
    int batchSize() const override;
    void flushAndDiscard() override;

    /// 最近一次错误描述（线程安全）
    std::string lastError() const;

    /// 被丢弃的半批次数（暂停/重置批次时累加）
    long long discardCount() const { return m_discardCount.load(); }

private:
    void setError(const std::string& msg);
    void reportIssue(int code, const char* msg);

    CC_SessionHandle m_camera;
    int              m_framesPerBatch;
    std::string      m_hwTriggerSource;
    bool             m_started = false;

    std::atomic<bool> m_stopped{false};
    std::atomic<bool> m_discardCurrentBatch{false};

    /// 暂停标志（会话持有）；置位时 nextBatch 挂起而不是返回空批
    std::atomic<bool>* m_paused = nullptr;
    std::atomic<long long> m_discardCount{0};

    /// 丢弃首批（外差法启动瞬态）
    bool m_skipFirstBatch = false;
    int m_triggerActivation = BPS_TRIG_ACTIVATION_FALLING;
    int m_captureMode = BPS_CAPTURE_MODE_HARDWARE;
    bool m_skippedFirst = false;

    /// 暂停→恢复后的首批同样不可靠（投影仪重启瞬态）
    bool m_wasPaused = false;
    bool m_skipResumeBatch = false;

    mutable std::mutex m_errMutex;
    std::string        m_lastError;

    /// 异常观察器（会话持有，生命周期长于 source）
    std::function<void(int, const char*)> m_issueReporter;

    // 复用帧缓冲，避免每帧 malloc（一次批次 ~9 帧 × ~2.3MB）
    unsigned char* m_frameBuffer = nullptr;
    unsigned int   m_frameBufferSize = 0;
};
