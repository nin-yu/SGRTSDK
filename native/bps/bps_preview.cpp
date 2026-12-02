#include "bps_preview.h"

#include <QThread>

namespace {
constexpr int kFlushSleepMs = 50;   ///< 停流后等待流管道关闭、清 SDK 帧缓存
}

BpsPreviewController::~BpsPreviewController()
{
    stop();
}

void BpsPreviewController::setCamera(CC_SessionHandle camera)
{
    if (camera == m_camera) {
        return;
    }
    if (m_previewing) {
        stop();
    }
    m_camera = camera;
}

bool BpsPreviewController::start(FrameSink sink, std::string& err)
{
    if (m_camera == CC_INVALID_SESSION) {
        err = "camera not open";
        return false;
    }
    if (m_previewing) {
        m_frameSink = std::move(sink);
        return true;
    }

    // 先停流清缓存：硬件触发采集残留的帧不能混进预览
    CCS_StopCapture(m_camera);
    QThread::msleep(kFlushSleepMs);

    m_frameSink = std::move(sink);
    if (CCS_RegisterFrameCallback(m_camera, &BpsPreviewController::frameThunk, this) != 1) {
        m_frameSink = nullptr;
        err = "CCS_RegisterFrameCallback failed";
        return false;
    }
    if (CCS_StartCapture(m_camera, CC_MODE_Continuous) != 1) {
        CCS_RegisterFrameCallback(m_camera, nullptr, nullptr);
        m_frameSink = nullptr;
        err = "CCS_StartCapture(Continuous) failed";
        return false;
    }
    m_previewing = true;
    return true;
}

void BpsPreviewController::stop()
{
    if (m_camera == CC_INVALID_SESSION) {
        m_previewing = false;
        m_frameSink = nullptr;
        return;
    }
    if (!m_previewing) {
        return;
    }
    CCS_RegisterFrameCallback(m_camera, nullptr, nullptr);
    CCS_StopCapture(m_camera);
    QThread::msleep(kFlushSleepMs);   // 清缓存：随后 startRecon 的硬触发不能取到预览残留帧
    m_frameSink = nullptr;
    m_previewing = false;
}

void BpsPreviewController::frameThunk(CC_SessionHandle, const unsigned char* data,
                                      int width, int height, int step, float fps,
                                      void* userData)
{
    auto* self = static_cast<BpsPreviewController*>(userData);
    if (self && self->m_frameSink && data) {
        self->m_frameSink(data, width, height, step, fps);
    }
}
