#include "bps_camera_batch_source.h"

#include <QDebug>
#include <QString>
#include <QThread>

#include <opencv2/core.hpp>

namespace {
constexpr int  kFlushSleepMs      = 50;    ///< 停流后等待流管道关闭
constexpr int  kFrameRetrySleepMs = 10;    ///< 取帧失败重试间隔
constexpr int  kDefaultFrameTimeoutMs = 500; ///< 单次取帧超时（有界，保证 stop 可退出）
constexpr unsigned int kInitialFrameBufferSize = 8u * 1024u * 1024u;
}

BpsCameraBatchSource::BpsCameraBatchSource(CC_SessionHandle camera,
                                           int framesPerBatch,
                                           const std::string& hwTriggerSource,
                                           QObject* parent)
    : IImageBatchSource(parent)
    , m_camera(camera)
    , m_framesPerBatch(framesPerBatch > 0 ? framesPerBatch : 9)
    , m_hwTriggerSource(hwTriggerSource)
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
        qWarning() << "[BPSSDK] CCS_SetTriggerSource failed, source:" << m_hwTriggerSource.c_str();
    }

    // 不变式 2：固定下降沿（DMD 图案稳定后再曝光）
    if (CCS_SetTriggerActivation(m_camera, 0) != 1) {
        qWarning() << "[BPSSDK] CCS_SetTriggerActivation(Falling) failed";
    }

    if (CCS_StartCapture(m_camera, CC_MODE_HardwareTrigger) != 1) {
        setError("CCS_StartCapture(HardwareTrigger) failed");
        emit errorOccurred(QStringLiteral("BpsCameraBatchSource: failed to start hardware trigger capture"));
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
    batch.reserve(m_framesPerBatch);

    if (m_frameBuffer == nullptr) {
        m_frameBuffer = new unsigned char[kInitialFrameBufferSize];
        m_frameBufferSize = kInitialFrameBufferSize;
    }

    const int perFrameTimeout = (timeoutMs > 0) ? timeoutMs : kDefaultFrameTimeoutMs;

    int collected = 0;
    while (collected < m_framesPerBatch) {
        if (m_stopped) {
            break;
        }

        CC_FrameInfo info{};
        const int ok = CCS_GetFrame(m_camera, m_frameBuffer, m_frameBufferSize,
                                    &info, perFrameTimeout);
        if (ok != 1 || info.nWidth == 0 || info.nHeight == 0) {
            if (m_stopped) {
                break;
            }
            // 相机已停流时重试无意义，立即退出避免忙循环刷日志
            if (CCS_IsCapturing(m_camera) != 1) {
                setError("camera stopped during collection");
                emit errorOccurred(QStringLiteral("BpsCameraBatchSource: camera stopped during collection"));
                break;
            }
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

        // 暂停/恢复场景：丢弃半批次，从下一轮完整触发重新收集
        if (m_discardCurrentBatch.exchange(false)) {
            batch.clear();
            collected = 0;
        }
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
