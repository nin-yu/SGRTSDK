#include "bps_camera_batch_source.h"
#include "bps_config.h"          // BPS_WARN_BATCH_DROPPED / BPS_EVENT_ERROR_CAMERA

#include <QDebug>
#include <QString>
#include <QThread>

#include <opencv2/core.hpp>

namespace {
constexpr int  kFlushSleepMs      = 50;    ///< 停流后等待流管道关闭
constexpr int  kFrameRetrySleepMs = 10;    ///< 取帧失败重试间隔
constexpr int  kPausePollMs       = 20;    ///< 暂停期间轮询间隔
constexpr int  kDefaultFrameTimeoutMs = 500; ///< 单次取帧超时（有界，保证 stop 可退出）
constexpr unsigned int kInitialFrameBufferSize = 8u * 1024u * 1024u;
}

BpsCameraBatchSource::BpsCameraBatchSource(CC_SessionHandle camera,
                                           int framesPerBatch,
                                           const std::string& hwTriggerSource,
                                           std::atomic<bool>* paused,
                                           bool skipFirstBatch,
                                           std::function<void(int, const char*)> issueReporter,
                                           QObject* parent,
                   int triggerActivation,
                   int captureMode)
    : IImageBatchSource(parent)
    , m_camera(camera)
    , m_framesPerBatch(framesPerBatch > 0 ? framesPerBatch : 9)
    , m_hwTriggerSource(hwTriggerSource)
    , m_paused(paused)
    , m_skipFirstBatch(skipFirstBatch)
    , m_triggerActivation(triggerActivation)
    , m_captureMode(captureMode)
    , m_issueReporter(std::move(issueReporter))
{
}

BpsCameraBatchSource::~BpsCameraBatchSource()
{
    stop();
    delete[] m_frameBuffer;
    m_frameBuffer = nullptr;
    m_frameBufferSize = 0;
}

void BpsCameraBatchSource::setError(const std::string& msg)
{
    std::lock_guard<std::mutex> lock(m_errMutex);
    m_lastError = msg;
}

std::string BpsCameraBatchSource::lastError() const
{
    std::lock_guard<std::mutex> lock(m_errMutex);
    return m_lastError;
}

void BpsCameraBatchSource::reportIssue(int code, const char* msg)
{
    if (m_issueReporter) {
        m_issueReporter(code, msg);
    }
}

bool BpsCameraBatchSource::start()
{
    if (m_camera == CC_INVALID_SESSION) {
        setError("camera handle invalid");
        emit errorOccurred(QStringLiteral("BpsCameraBatchSource: camera handle invalid"));
        return false;
    }

    m_stopped = false;

    // 不变式 1：无条件先停流，清空 SDK 内部帧缓存
    CCS_StopCapture(m_camera);
    QThread::msleep(kFlushSleepMs);

    // 不变式 3：触发源由调用方预设
    if (!m_hwTriggerSource.empty()
        && CCS_SetTriggerSource(m_camera, m_hwTriggerSource.c_str()) != 1) {
        setError("CCS_SetTriggerSource failed");
        reportIssue(BPS_EVENT_ERROR_CAMERA, "CCS_SetTriggerSource failed");
        emit errorOccurred(QStringLiteral("BpsCameraBatchSource: failed to set trigger source"));
        return false;
    }

    if (m_triggerActivation != BPS_TRIG_ACTIVATION_RISING
        && m_triggerActivation != BPS_TRIG_ACTIVATION_FALLING) {
        setError("unsupported trigger activation");
        return false;
    }
    if (CCS_SetTriggerActivation(m_camera,
            m_triggerActivation == BPS_TRIG_ACTIVATION_RISING) != 1) {
        setError("CCS_SetTriggerActivation failed");
        reportIssue(BPS_EVENT_ERROR_CAMERA, "CCS_SetTriggerActivation failed");
        emit errorOccurred(QStringLiteral("BpsCameraBatchSource: failed to set trigger activation"));
        return false;
    }

    if (m_captureMode != BPS_CAPTURE_MODE_HARDWARE
        && m_captureMode != BPS_CAPTURE_MODE_SOFTWARE) {
        setError("reconstruction requires hardware or software trigger capture");
        return false;
    }
    const int nativeMode = m_captureMode == BPS_CAPTURE_MODE_SOFTWARE
        ? CC_MODE_SoftTrigger : CC_MODE_HardwareTrigger;
    if (CCS_StartCapture(m_camera, nativeMode) != 1) {
        setError("CCS_StartCapture failed");
        reportIssue(BPS_EVENT_ERROR_CAMERA, "CCS_StartCapture failed");
        emit errorOccurred(QStringLiteral("BpsCameraBatchSource: failed to start trigger capture"));
        return false;
    }

    m_started = true;
    return true;
}

void BpsCameraBatchSource::stop()
{
    // 不变式 4：先置停止标志，再停流，使阻塞中的 nextBatch 能退出
    m_stopped = true;

    if (m_camera == CC_INVALID_SESSION || !m_started) {
        return;
    }

    CCS_StopCapture(m_camera);
    QThread::msleep(kFlushSleepMs);
    m_started = false;
}

ReconImageBatch BpsCameraBatchSource::nextBatch(int timeoutMs)
{
    ReconImageBatch batch;

    if (m_frameBuffer == nullptr) {
        m_frameBuffer = new unsigned char[kInitialFrameBufferSize];
        m_frameBufferSize = kInitialFrameBufferSize;
    }

    const int perFrameTimeout = (timeoutMs > 0) ? timeoutMs : kDefaultFrameTimeoutMs;

    // 外层：处理暂停挂起。暂停期间**不能返回空批**——OnlineReconPipeline 收到
    // 空批会 break 并自停（其队列消费循环把空批当作相机断流）。
    while (!m_stopped.load()) {
        while (!m_stopped.load() && m_paused && m_paused->load()) {
            m_wasPaused = true;
            QThread::msleep(kPausePollMs);
        }
        // 从暂停恢复：相机在暂停期仍处于硬触发模式，SDK 内部可能残留半批帧。
        // 必须重新武装（停流 50ms 清缓存 → 重设触发 → 重启硬触发），再从第一批开始收。
        if (m_wasPaused) {
            m_wasPaused = false;
            CCS_StopCapture(m_camera);
            QThread::msleep(kFlushSleepMs);
            if (!m_hwTriggerSource.empty()) {
                CCS_SetTriggerSource(m_camera, m_hwTriggerSource.c_str());
            }
            if (CCS_SetTriggerActivation(m_camera,
                    m_triggerActivation == BPS_TRIG_ACTIVATION_RISING) != 1) {
                setError("CCS_SetTriggerActivation failed on resume");
                return ReconImageBatch{};
            }
            const int nativeMode = m_captureMode == BPS_CAPTURE_MODE_SOFTWARE
                ? CC_MODE_SoftTrigger : CC_MODE_HardwareTrigger;
            if (CCS_StartCapture(m_camera, nativeMode) != 1) {
                setError("CCS_StartCapture failed on resume");
                return ReconImageBatch{};
            }
            m_skipResumeBatch = true;
        }
        if (m_stopped.load()) {
            break;
        }

        batch.clear();
        batch.reserve(m_framesPerBatch);
        int collected = 0;

        while (collected < m_framesPerBatch && !m_stopped.load()) {
            // 收集中被暂停：丢弃半批，回到外层挂起，避免恢复后帧序错位
            if (m_paused && m_paused->load()) {
                batch.clear();
                collected = 0;
                m_discardCount.fetch_add(1);
                break;
            }

            CC_FrameInfo info{};
            const int ok = CCS_GetFrame(m_camera, m_frameBuffer, m_frameBufferSize,
                                        &info, perFrameTimeout);
            if (ok != 1 || info.nWidth == 0 || info.nHeight == 0) {
                if (m_stopped.load()) {
                    break;
                }
                // 相机已停流时重试无意义，立即退出避免忙循环刷日志
                if (CCS_IsCapturing(m_camera) != 1) {
                    setError("camera stopped during collection");
                    reportIssue(BPS_EVENT_ERROR_CAMERA, "camera stopped during collection");
                    emit errorOccurred(QStringLiteral("BpsCameraBatchSource: camera stopped during collection"));
                    return ReconImageBatch{};
                }
                // 硬触发等待期出现取帧超时是正常现象，本身不算故障；交给
                // bps_c_api.cpp 按 1Hz 限流上报 2001（同时控制 3005 计数），
                // 避免一秒内多次超时就瞬间累到阈值。
                reportIssue(BPS_WARN_BATCH_DROPPED,
                            "frame acquisition stalled; batch incomplete");
                QThread::msleep(kFrameRetrySleepMs);
                continue;
            }

            // 由帧长反推通道数：1=Mono8, 3=BGR8（SDK 内部已转换，不依赖原生像素类型）
            const unsigned int pixels = info.nWidth * info.nHeight;
            const int channels = (pixels > 0 && info.nFrameLen >= pixels)
                                     ? static_cast<int>(info.nFrameLen / pixels)
                                     : 1;
            const int type = (channels == 3) ? CV_8UC3 : CV_8UC1;

            // clone：SDK 内部 buffer 与 m_frameBuffer 都会被复用，必须持有独立数据
            cv::Mat view(static_cast<int>(info.nHeight), static_cast<int>(info.nWidth),
                         type, m_frameBuffer);
            batch.append(view.clone());
            ++collected;

            // 显式丢弃请求（暂停/恢复场景）：从下一轮完整触发重新收集
            if (m_discardCurrentBatch.exchange(false)) {
                batch.clear();
                collected = 0;
                m_discardCount.fetch_add(1);
            }
        }

        if (m_stopped.load()) {
            break;
        }
        if (collected == m_framesPerBatch) {
            // 暂停恢复后的首批：丢弃，等下一轮稳定触发
            if (m_skipResumeBatch) {
                m_skipResumeBatch = false;
                m_discardCount.fetch_add(1);
                continue;
            }
            // 外差法首帧瞬态：丢弃第一批，再收一批作为结果
            if (m_skipFirstBatch && !m_skippedFirst) {
                m_skippedFirst = true;
                m_discardCount.fetch_add(1);
                continue;
            }
            return batch;
        }
        // collected == 0 且因暂停跳出 → 继续外层挂起；其它异常情况也重试
    }

    return batch;
}

bool BpsCameraBatchSource::hasMore() const
{
    return true;
}

int BpsCameraBatchSource::batchSize() const
{
    return m_framesPerBatch;
}

void BpsCameraBatchSource::flushAndDiscard()
{
    m_discardCurrentBatch.store(true);
}
