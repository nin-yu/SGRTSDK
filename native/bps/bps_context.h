#pragma once

#include "bps_config.h"
#include "bps_callback_registry.h"
#include "bps_orchestrator.h"
#include "bps_stats.h"

#include <atomic>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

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

    /// pipeline 接管 source 所有权后，这里保留裸指针供 bpsGetStats 读取丢弃计数；
    /// bpsStopRecon / bpsDestroy 时清空，避免悬空
    BpsCameraBatchSource* sourceRaw = nullptr;

    BpsStats stats;

    /// ── 连续错误状态机（S1 / issue #1，对应 BPS_ERR_RECON_ABORT 3005）──
    /// 可恢复错误（2001/2002/3002/3003/3004）连续累计到阈值即发 3005 并停机；
    /// 成功产出一次点云则清零。设计性丢批（暂停半批、恢复首批、外差首帧瞬态）
    /// 只累加 discardCount，不计入本计数，否则 P7-④ 暂停期必然误触发 3005。
    static constexpr int   kErrorThreshold = 5;
    std::atomic<int>       consecutiveErrors{0};
    std::atomic<long long> lastWarnTimeMs{0};   ///< 2001/2002 的 1Hz 限流时间戳
    std::atomic<bool>      reconAborted{false}; ///< 已发 3005，等待宿主调 bpsStopRecon

    BpsReconParams reconParams{};        ///< bpsSetReconParams 记录，start 时落到引擎
    bool           reconParamsSet = false;

    std::string calibPath;               ///< bpsLoadCalibration 记录，start 时真正加载
    double      calibScale  = 1.0;
    bool        calibSet    = false;

    int              mode = -1;
    std::atomic<bool> running{false};
    std::atomic<bool> paused{false};
    bool              previewing = false;

    BpsHandle   handle = BPS_INVALID_HANDLE;
    mutable std::mutex snapshotMutex;

    BpsDeviceSnapshot deviceSnapshot{};
    BpsCameraParams cameraParams{};
    BpsProjectorParams projectorParams{};

    mutable std::mutex captureMutex;
    mutable std::mutex cloudMutex;
    std::condition_variable cloudCv;
    std::vector<float> latestCloud;
    double latestCloudFps = 0.0;
    long long latestCloudSequence = 0;
    std::atomic<uint64_t> requestId{1};
    std::atomic<uint64_t> generation{0};
    std::atomic<uint64_t> pendingRequest{0};
    std::atomic<long long> pendingStartedMs{0};
    std::atomic<bool> cancelRequested{false};
    std::atomic<int> captureState{0};

    ~BpsContext();
};

namespace bps {

/// 注册会话，返回其句柄（从 1 开始，0 保留为无效）
BpsHandle registerSession(std::unique_ptr<BpsContext> ctx);

/// 查找会话（不转移所有权）；未找到返回 nullptr
BpsContext* findSession(BpsHandle h);

/// 取出会话并从注册表移除（调用方接管所有权）；未找到返回 nullptr
std::unique_ptr<BpsContext> takeSession(BpsHandle h);

/// 当前注册表中的活动会话数。
size_t activeSessionCount();

/// 记录错误：句柄有效时写入会话，否则写入线程级全局缓冲
void setError(BpsHandle h, const std::string& msg);
void setError(BpsHandle h, int code, const std::string& module, const std::string& msg);
void getErrorInfo(BpsHandle h, BpsErrorInfo* out);

/// 记录结构化日志；回调异常在 SDK 内隔离。
void logMessage(int level, const char* module, BpsHandle h, uint64_t requestId,
                uint64_t generation, const char* operation, int64_t elapsedMs,
                int result, const std::string& message);
void setLogCallback(BpsLogCallback cb, void* userData);

/// 取错误描述（返回指针无需释放；会话销毁后失效）
const char* getError(BpsHandle h);

} // namespace bps
