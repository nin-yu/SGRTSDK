#include "bps_context.h"

#include "bps_camera_batch_source.h"
#include "bps_cloud_sink.h"
#include "bps_error_store.h"
#include "reconstruction/pipeline/oneshot_recon_pipeline.h"
#include "reconstruction/pipeline/online_recon_pipeline.h"

#include <cstring>
#include <chrono>
#include <utility>

// ============================================================
// 会话注册表
// ============================================================

namespace {

std::mutex& registryMutex()
{
    static std::mutex m;
    return m;
}

std::map<BpsHandle, std::unique_ptr<BpsContext>>& registry()
{
    static std::map<BpsHandle, std::unique_ptr<BpsContext>> r;
    return r;
}

unsigned long long& nextHandleValue()
{
    static unsigned long long v = 0;
    return v;
}

struct LogState {
    std::mutex mutex;
    BpsLogCallback callback = nullptr;
    void* userData = nullptr;
};

LogState& logState()
{
    static LogState state;
    return state;
}

} // namespace

BpsContext::~BpsContext()
{
    // 依赖完整类型，故析构定义放在本 .cpp（source/sink/pipeline 在此可见）
}

namespace bps {

BpsHandle registerSession(std::unique_ptr<BpsContext> ctx)
{
    if (!ctx) {
        return BPS_INVALID_HANDLE;
    }
    std::lock_guard<std::mutex> lock(registryMutex());
    // 从 1 开始，0 保留为无效句柄
    const BpsHandle h = ++nextHandleValue();
    ctx->handle = h;
    registry()[h] = std::move(ctx);
    return h;
}

BpsContext* findSession(BpsHandle h)
{
    if (h == BPS_INVALID_HANDLE) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(registryMutex());
    auto it = registry().find(h);
    return (it == registry().end()) ? nullptr : it->second.get();
}

std::unique_ptr<BpsContext> takeSession(BpsHandle h)
{
    if (h == BPS_INVALID_HANDLE) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(registryMutex());
    auto it = registry().find(h);
    if (it == registry().end()) {
        return nullptr;
    }
    std::unique_ptr<BpsContext> ctx = std::move(it->second);
    registry().erase(it);
    return ctx;
}

size_t activeSessionCount()
{
    std::lock_guard<std::mutex> lock(registryMutex());
    return registry().size();
}

void setError(BpsHandle h, const std::string& msg)
{
    setError(h, BPS_ERR_INTERNAL, "BPS", msg);
}

void setError(BpsHandle h, int code, const std::string& module, const std::string& msg)
{
    contract::threadErrorStore().set(h, code, module, msg);
}

void getErrorInfo(BpsHandle h, BpsErrorInfo* out)
{
    if (!out) {
        return;
    }
    std::memset(out, 0, sizeof(*out));
    const contract::ErrorState state = contract::threadErrorStore().get(h);
    out->code = state.code;
    std::snprintf(out->module, sizeof(out->module), "%s", state.module.c_str());
    std::snprintf(out->context, sizeof(out->context), "%s", state.context.c_str());
    if (BpsContext* ctx = findSession(h)) {
        std::lock_guard<std::mutex> lock(ctx->snapshotMutex);
        std::snprintf(out->device, sizeof(out->device), "%s",
                      ctx->deviceSnapshot.camera.serialNumber);
    }
}

const char* getError(BpsHandle h)
{
    thread_local std::string text;
    text = contract::threadErrorStore().text(h);
    return text.c_str();
}

void setLogCallback(BpsLogCallback cb, void* userData)
{
    LogState& state = logState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.callback = cb;
    state.userData = userData;
}

void logMessage(int level, const char* module, BpsHandle h, uint64_t requestId,
                uint64_t generation, const char* operation, int64_t elapsedMs,
                int result, const std::string& message)
{
    LogState& state = logState();
    BpsLogCallback callback = nullptr;
    void* userData = nullptr;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        callback = state.callback;
        userData = state.userData;
    }
    if (!callback) {
        return;
    }
    const int64_t timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    try {
        callback(level, module ? module : "BPS", timestamp, h, requestId, generation,
                 operation ? operation : "", elapsedMs, result, message.c_str(), userData);
    } catch (...) {
    }
}

} // namespace bps
