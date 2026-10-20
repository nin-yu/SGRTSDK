#pragma once

#include "bps_config.h"
#include "bps_callback_registry.h"
#include "bps_orchestrator.h"

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>

class BpsCameraBatchSource;
class BpsCloudSink;
class ReconPipeline;

/// 一个 SDK 会话的全部状态
struct BpsContext
{
    BpsOrchestrator     orchestrator;
    BpsCallbackRegistry callbacks;

    std::unique_ptr<BpsCameraBatchSource> source;
    std::unique_ptr<BpsCloudSink>         sink;
    std::unique_ptr<ReconPipeline>        pipeline;   ///< OneShot / Online 多态

    BpsReconParams reconParams{};        ///< bpsSetReconParams 记录，start 时落到引擎
    bool           reconParamsSet = false;

    std::string calibPath;               ///< bpsLoadCalibration 记录，start 时真正加载
    double      calibScale  = 1.0;
    bool        calibSet    = false;

    int              mode = -1;
    std::atomic<bool> running{false};

    BpsHandle   handle = BPS_INVALID_HANDLE;
    std::string lastError;

    ~BpsContext();
};

namespace bps {

/// 注册会话，返回其句柄（从 1 开始，0 保留为无效）
BpsHandle registerSession(std::unique_ptr<BpsContext> ctx);

/// 查找会话（不转移所有权）；未找到返回 nullptr
BpsContext* findSession(BpsHandle h);

/// 取出会话并从注册表移除（调用方接管所有权）；未找到返回 nullptr
std::unique_ptr<BpsContext> takeSession(BpsHandle h);

/// 记录错误：句柄有效时写入会话，否则写入线程级全局缓冲
void setError(BpsHandle h, const std::string& msg);

/// 取错误描述（返回指针无需释放；会话销毁后失效）
const char* getError(BpsHandle h);

} // namespace bps
