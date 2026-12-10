#include "bps_preview.h"

#include <QThread>

#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace {
constexpr int kFlushSleepMs = 50;   ///< 停流后等待流管道关闭、清 SDK 帧缓存

using FrameSink = BpsPreviewController::FrameSink;

struct CallbackRegistry
{
    std::mutex mutex;
    std::unordered_map<std::uint64_t, FrameSink> sinks;
    std::uint64_t nextId = 1;
};

CallbackRegistry& callbackRegistry()
{
    // CameraControl 的 queued lambda 可能晚于控制器析构才派发，注册表保持到进程结束，
    // 旧事件按 ID 查找失败后直接返回，不依赖已释放的控制器地址。
    static auto* registry = new CallbackRegistry;
    return *registry;
}

std::uint64_t registerCallback(FrameSink sink)
{
    CallbackRegistry& registry = callbackRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    const std::uint64_t id = registry.nextId++;
    registry.sinks.emplace(id, std::move(sink));
    return id;
}

void replaceCallback(std::uint64_t id, FrameSink sink)
{
    CallbackRegistry& registry = callbackRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    registry.sinks[id] = std::move(sink);
}

void removeCallback(std::uint64_t id)
{
    if (id == 0) {
        return;
    }
    CallbackRegistry& registry = callbackRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    registry.sinks.erase(id);
}

FrameSink findCallback(std::uint64_t id)
{
    CallbackRegistry& registry = callbackRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    const auto it = registry.sinks.find(id);
    return it == registry.sinks.end() ? FrameSink{} : it->second;
}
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
        replaceCallback(m_callbackId, std::move(sink));
        return true;
    }

    // 先停流清缓存：硬件触发采集残留的帧不能混进预览
    CCS_StopCapture(m_camera);
    QThread::msleep(kFlushSleepMs);

    const std::uint64_t callbackId = registerCallback(std::move(sink));
    void* callbackToken = reinterpret_cast<void*>(static_cast<std::uintptr_t>(callbackId));
    if (CCS_RegisterFrameCallback(m_camera, &BpsPreviewController::frameThunk, callbackToken) != 1) {
        removeCallback(callbackId);
        err = "CCS_RegisterFrameCallback failed";
        return false;
    }
    if (CCS_StartCapture(m_camera, CC_MODE_Continuous) != 1) {
        CCS_RegisterFrameCallback(m_camera, nullptr, nullptr);
        removeCallback(callbackId);
        err = "CCS_StartCapture(Continuous) failed";
        return false;
    }
    m_callbackId = callbackId;
    m_previewing = true;
    return true;
}

void BpsPreviewController::stop()
{
    if (m_camera != CC_INVALID_SESSION && m_previewing) {
        CCS_RegisterFrameCallback(m_camera, nullptr, nullptr);
        CCS_StopCapture(m_camera);
        QThread::msleep(kFlushSleepMs);   // 清缓存：随后 startRecon 的硬触发不能取到预览残留帧
    }
    removeCallback(m_callbackId);
    m_callbackId = 0;
    m_previewing = false;
}

void BpsPreviewController::frameThunk(CC_SessionHandle, const unsigned char* data,
                                      int width, int height, int step, float fps,
                                      void* userData)
{
    const auto callbackId = static_cast<std::uint64_t>(
        reinterpret_cast<std::uintptr_t>(userData));
    const FrameSink sink = findCallback(callbackId);
    if (sink && data) {
        sink(data, width, height, step, fps);
    }
}
