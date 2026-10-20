#include "bps_context.h"

#include "bps_camera_batch_source.h"
#include "bps_cloud_sink.h"
#include "reconstruction/pipeline/oneshot_recon_pipeline.h"
#include "reconstruction/pipeline/online_recon_pipeline.h"

#include <cstring>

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

/// 句柄无效/未创建场景的错误缓冲（线程级）
thread_local char g_globalError[512] = {0};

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

void setError(BpsHandle h, const std::string& msg)
{
    BpsContext* ctx = findSession(h);
    if (ctx) {
        ctx->lastError = msg;
        return;
    }
    std::snprintf(g_globalError, sizeof(g_globalError), "%s", msg.c_str());
}

const char* getError(BpsHandle h)
{
    BpsContext* ctx = findSession(h);
    if (ctx) {
        return ctx->lastError.c_str();
    }
    return g_globalError;
}

} // namespace bps
