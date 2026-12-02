#include "bps_c_api.h"

#include "bps_camera_batch_source.h"
#include "bps_cloud_sink.h"
#include "bps_context.h"

#include "CameraControlAPI.h"                              // CCM_* / CCS_*
#include "reconstruction/pipeline/oneshot_recon_pipeline.h" // ReconDLL
#include "reconstruction/pipeline/online_recon_pipeline.h"
#include "reconstruction/recon_types.h"

#include <QObject>
#include <QString>
#include <QDebug>
#include <QThread>

#include <cstring>
#include <chrono>
#include <memory>
#include <string>

namespace {

const char* const kSdkVersionString = "1.1.0";

/// SDK 参数 → ReconDLL 参数。约定：<=0（或 <0）表示沿用引擎默认值
ReconParams toReconParams(const BpsReconParams& p)
{
    ReconParams r;   // 默认构造已带引擎默认值（5GC+4PS / 16 周期 / 阈值 70 等）
    if (p.method >= 0 && p.method <= 1) {
        r.method = static_cast<ReconMethod>(p.method);
    }
    if (p.device >= 0 && p.device <= 1) {
        r.device = static_cast<ComputeDevice>(p.device);
    }
    if (p.nGrayCode > 0)      { r.nGrayCode     = p.nGrayCode; }
    if (p.nPhaseShift > 0)    { r.nPhaseShift   = p.nPhaseShift; }
    if (p.projFrequency > 0)  { r.projFrequency = p.projFrequency; }
    if (p.lowFrequency > 0)   { r.lowFrequency  = p.lowFrequency; }
    if (p.modulationThreshold > 0.0) { r.modulationThreshold = p.modulationThreshold; }
    if (p.minDepth > 0.0)     { r.minDepth = static_cast<float>(p.minDepth); }
    if (p.maxDepth > 0.0)     { r.maxDepth = static_cast<float>(p.maxDepth); }
    return r;
}

void copyToBuf(const std::string& s, char* buf, int bufSize)
{
    if (!buf || bufSize <= 0) {
        return;
    }
    const int n = (static_cast<int>(s.size()) < bufSize - 1)
                      ? static_cast<int>(s.size())
                      : bufSize - 1;
    std::memcpy(buf, s.data(), static_cast<size_t>(n));
    buf[n] = '\0';
}

void copyCStr(const char* src, char* dst, size_t dstSize)
{
    if (!dst || dstSize == 0) {
        return;
    }
    if (!src) {
        dst[0] = '\0';
        return;
    }
    std::strncpy(dst, src, dstSize - 1);
    dst[dstSize - 1] = '\0';
}

/// 取出会话并把错误写入会话/全局缓冲
#define BPS_REQUIRE_SESSION(h, fn)                                             \
    BpsContext* ctx = bps::findSession(h);                                     \
    if (!ctx) {                                                                \
        bps::setError(h, std::string(fn) + ": invalid or destroyed handle");    \
        return -1;                                                              \
    }

// ─────────────────────────────────────────────
// 连续错误状态机（S1 / issue #1）
//
// 发射点：2001 取帧停滞（批次源）、2002 空云（sink）、3002 管线错误、
//         3003 投影仪、3004 相机中断。达到 5 次连续错误发 3005 并停机。
// 复位：成功产出一次点云，或 start/stop 重建时。
// 限流：2001/2002 按 1Hz 同时限制「发射」与「计数」，避免硬触发等待期
//       正常取帧超时在一秒内刷满阈值误触发 3005。
// ─────────────────────────────────────────────

long long nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

/// 发射状态回调；返回本次是否应计入连续错误
bool reportIssue(BpsContext* c, int code, const char* msg)
{
    if (!c) {
        return false;
    }
    if (code == BPS_WARN_BATCH_DROPPED || code == BPS_WARN_EMPTY_CLOUD) {
        const long long now = nowMs();
        if (now - c->lastWarnTimeMs.load() < 1000) {
            return false;   // 限流：既不发射，也不累计
        }
        c->lastWarnTimeMs.store(now);
    }
    c->callbacks.emitStatus(c->handle, code, msg ? msg : "");
    return true;
}

/// 可恢复错误：累计计数，达阈值发 3005 并停机
void noteError(BpsContext* c, int code, const char* msg)
{
    if (!c || !reportIssue(c, code, msg) || c->reconAborted.load()) {
        return;
    }
    const int n = c->consecutiveErrors.fetch_add(1) + 1;
    if (n < BpsContext::kErrorThreshold) {
        return;
    }
    if (c->reconAborted.exchange(true)) {
        return;
    }

    // 停机顺序与 bpsStopRecon 一致：先停投影仪，再停批次源。
    // 绝不在此调用 pipeline->stop()：本函数可能运行在 worker 回调线程，
    // 管线 stop 会等待自身线程退出导致死锁（同 D6 约束）。
    c->orchestrator.stopProjector();
    if (c->sourceRaw) {
        c->sourceRaw->stop();
    }
    c->paused.store(false);
    c->running.store(false);
    c->callbacks.emitStatus(c->handle, BPS_ERR_RECON_ABORT,
        "consecutive recoverable errors reached threshold (3005); "
        "projector and batch source stopped; call bpsStopRecon to release pipeline");
}

/// 成功一帧 → 复位连续错误计数
void noteFrameSuccess(BpsContext* c)
{
    if (c) {
        c->consecutiveErrors.store(0);
    }
}

/// start/stop 时清空状态机，避免跨会话残留
void resetErrorState(BpsContext* c)
{
    if (!c) {
        return;
    }
    c->consecutiveErrors.store(0);
    c->lastWarnTimeMs.store(0);
    c->reconAborted.store(false);
}

} // namespace

extern "C" {

// ─────────────────────────────────────────────
// 版本与错误
// ─────────────────────────────────────────────

int32_t bps_abi_version(void)
{
    return BPS_ABI_VERSION;
}

int bpsSdkVersion(char* buf, int bufSize)
{
    if (!buf || bufSize <= 0) {
        return 0;
    }
    const std::string v(kSdkVersionString);
    copyToBuf(v, buf, bufSize);
    return static_cast<int>(v.size());
}

const char* bpsGetLastError(BpsHandle h)
{
    return bps::getError(h);
}

// ─────────────────────────────────────────────
// 设备
// ─────────────────────────────────────────────

int bpsEnumerateCameras(BpsDeviceInfo* out, int capacity, int* outCount)
{
    if (outCount) {
        *outCount = 0;
    }
    const int found = CCM_Enumerate();
    if (found < 0) {
        bps::setError(BPS_INVALID_HANDLE, "bpsEnumerateCameras: CCM_Enumerate failed");
        return -1;
    }
    if (!out || capacity <= 0) {
        if (outCount) {
            *outCount = found;
        }
        return found;
    }

    const int n = (found < capacity) ? found : capacity;
    int written = 0;
    for (int i = 0; i < n; ++i) {
        CC_DeviceInfo di{};
        if (CCM_GetDeviceInfo(i, &di) != 1) {
            continue;
        }
        BpsDeviceInfo& bi = out[written];
        std::memset(&bi, 0, sizeof(BpsDeviceInfo));
        bi.vendor        = di.vendor;
        bi.interfaceType = di.interfaceType;
        copyCStr(di.vendorName,     bi.vendorName,     sizeof(bi.vendorName));
        copyCStr(di.serialNumber,   bi.serialNumber,   sizeof(bi.serialNumber));
        copyCStr(di.modelName,      bi.modelName,      sizeof(bi.modelName));
        copyCStr(di.ipAddress,      bi.ipAddress,      sizeof(bi.ipAddress));
        ++written;
    }
    if (outCount) {
        *outCount = written;
    }
    return found;
}

BpsHandle bpsCreate(const BpsDeviceConfig* cfg)
{
    if (!cfg) {
        bps::setError(BPS_INVALID_HANDLE, "bpsCreate: cfg is NULL");
        return BPS_INVALID_HANDLE;
    }
    if (cfg->cameraSerialNumber[0] == '\0') {
        bps::setError(BPS_INVALID_HANDLE, "bpsCreate: cameraSerialNumber is empty");
        return BPS_INVALID_HANDLE;
    }
    // projectorSerialNumber 允许为空：openDevices 会自动选择第一台投影仪，
    // 便于宿主先用最小配置打开设备、再通过 bpsGetProjectorSerial 枚举。

    auto ctx = std::make_unique<BpsContext>();
    ctx->reconParams = BpsReconParams{};   // 全 0 → toReconParams 走引擎默认

    std::string err;
    if (!ctx->orchestrator.openDevices(*cfg, err)) {
        bps::setError(BPS_INVALID_HANDLE, "bpsCreate: " + err);
        return BPS_INVALID_HANDLE;
    }

    const BpsHandle h = bps::registerSession(std::move(ctx));
    BpsContext* c = bps::findSession(h);
    if (c) {
        c->callbacks.emitStatus(h, BPS_STATUS_DEVICE_INFO, "devices opened");
    }
    qDebug() << "[BPSSDK] session created, handle=" << static_cast<unsigned long long>(h);
    return h;
}

void bpsDestroy(BpsHandle h)
{
    std::unique_ptr<BpsContext> ctx = bps::takeSession(h);
    if (!ctx) {
        return;
    }

    // 预览会占用相机流，必须先停预览再停投影仪/管线
    if (ctx->previewing) {
        ctx->orchestrator.stopPreview();
        ctx->previewing = false;
    }

    // 运行中先按 不变式 4 的顺序停下（停投影仪 → 停管线）
    if (ctx->running.load() || ctx->pipeline) {
        ctx->orchestrator.stopProjector();
        if (ctx->pipeline) {
            ctx->pipeline->stop();
        }
        ctx->running.store(false);
    }

    ctx->paused.store(false);
    ctx->sourceRaw = nullptr;

    ctx->orchestrator.closeDevices();   // 投影仪 → USB → 相机
    ctx->callbacks.clear();
    // ctx 析构：pipeline（停线程）→ sink → source → orchestrator（已关闭）
    qDebug() << "[BPSSDK] session destroyed, handle=" << static_cast<unsigned long long>(h);
}

int bpsIsCameraOpen(BpsHandle h)
{
    BPS_REQUIRE_SESSION(h, "bpsIsCameraOpen")
    return ctx->orchestrator.isCameraOpen() ? 1 : 0;
}

int bpsIsProjectorReady(BpsHandle h)
{
    BPS_REQUIRE_SESSION(h, "bpsIsProjectorReady")
    return ctx->orchestrator.isProjectorReady() ? 1 : 0;
}

int bpsGetTriggerSource(BpsHandle h, char* buf, int bufSize)
{
    BPS_REQUIRE_SESSION(h, "bpsGetTriggerSource")
    const std::string& src = ctx->orchestrator.triggerSource();
    copyToBuf(src, buf, bufSize);
    return static_cast<int>(src.size());
}

// ─────────────────────────────────────────────
// 重建
// ─────────────────────────────────────────────

int bpsLoadCalibration(BpsHandle h, const char* xmlPath, double scale)
{
    BPS_REQUIRE_SESSION(h, "bpsLoadCalibration")
    if (!xmlPath || xmlPath[0] == '\0') {
        ctx->lastError = "bpsLoadCalibration: xmlPath is empty";
        return -1;
    }
    if (ctx->running.load()) {
        ctx->lastError = "bpsLoadCalibration: cannot change calibration while running";
        return -2;
    }
    ctx->calibPath  = xmlPath;
    ctx->calibScale = (scale > 0.0) ? scale : 1.0;
    ctx->calibSet   = true;
    return 0;   // 实际加载在 bpsStartRecon（需要管线实例）
}

int bpsSetReconParams(BpsHandle h, const BpsReconParams* params)
{
    BPS_REQUIRE_SESSION(h, "bpsSetReconParams")
    if (ctx->running.load()) {
        ctx->lastError = "bpsSetReconParams: cannot change params while running";
        return -2;
    }
    if (!params) {
        ctx->reconParams    = BpsReconParams{};
        ctx->reconParamsSet = false;
        return 0;
    }
    ctx->reconParams    = *params;
    ctx->reconParamsSet = true;
    return 0;
}

int bpsStartRecon(BpsHandle h, int mode)
{
    BPS_REQUIRE_SESSION(h, "bpsStartRecon")

    // 新一次重建：清空上一轮的连续错误状态，避免 3005 跨会话残留
    resetErrorState(ctx);

    if (mode != BPS_MODE_ONESHOT && mode != BPS_MODE_ONLINE
        && mode != BPS_MODE_ONESHOT_SKIP_FIRST) {
        ctx->lastError = "bpsStartRecon: invalid mode (0=OneShot, 1=Online, 2=OneShotSkipFirst)";
        return -1;
    }
    if (ctx->pipeline) {
        ctx->lastError = "bpsStartRecon: reconstruction already configured/running";
        return -2;
    }
    if (ctx->running.load()) {
        ctx->lastError = "bpsStartRecon: already running";
        return -2;
    }
    if (!ctx->orchestrator.isCameraOpen()) {
        ctx->lastError = "bpsStartRecon: camera is not open";
        return -3;
    }
    if (!ctx->calibSet) {
        ctx->lastError = "bpsStartRecon: calibration not set (call bpsLoadCalibration first)";
        return -3;
    }

    // ── 预览与重建互斥：停预览并清缓存（orchestrator 内部 msleep 50）──
    if (ctx->previewing) {
        ctx->orchestrator.stopPreview();
        ctx->previewing = false;
    }

    // ── framesPerBatch 与解码器参数交叉校验：配错会导致每批 3002 ──
    const int fpb = ctx->orchestrator.framesPerBatch();
    if (ctx->reconParamsSet) {
        if (ctx->reconParams.method == 1) {
            if (fpb != 6) {
                ctx->lastError = "bpsStartRecon: framesPerBatch must be 6 for heterodyne (3+3)";
                return -1;
            }
        } else {
            const int gc = (ctx->reconParams.nGrayCode > 0) ? ctx->reconParams.nGrayCode : 5;
            const int ps = (ctx->reconParams.nPhaseShift > 0) ? ctx->reconParams.nPhaseShift : 4;
            if (fpb != gc + ps) {
                ctx->lastError = "bpsStartRecon: framesPerBatch (" + std::to_string(fpb)
                               + ") != nGrayCode+nPhaseShift (" + std::to_string(gc + ps) + ")";
                return -1;
            }
        }
    }

    const bool oneshot = (mode != BPS_MODE_ONLINE);

    // ── 组装 sink 与 source ──
    // resultReporter / issueReporter 把空云、取帧停滞、采集中断统一交给
    // noteError 处理（限流 + 计数 + 3005 判定），成功一帧则 noteFrameSuccess 复位。
    BpsContext* c = ctx;
    ctx->sink.reset(new BpsCloudSink(&ctx->callbacks, h,
                                     ctx->reconParams.cloudOutputDecimate,
                                     &ctx->running,
                                     &ctx->stats,
                                     oneshot,
                                     [c](bool ok, int code, const char* msg) {
                                         if (ok) { noteFrameSuccess(c); }
                                         else    { noteError(c, code, msg); }
                                     }));
    ctx->source.reset(new BpsCameraBatchSource(ctx->orchestrator.camera(),
                                              ctx->orchestrator.framesPerBatch(),
                                              ctx->orchestrator.triggerSource(),
                                              &ctx->paused,
                                              (mode == BPS_MODE_ONESHOT_SKIP_FIRST),
                                              [c](int code, const char* msg) {
                                                  noteError(c, code, msg);
                                              }));
    ctx->sourceRaw = ctx->source.get();

    // ── 按模式创建管线（所有权转移给管线）──
    if (mode == BPS_MODE_ONESHOT) {
        ctx->pipeline.reset(new OneShotReconPipeline(std::move(ctx->source),
                                                     std::move(ctx->sink)));
    } else {
        ctx->pipeline.reset(new OnlineReconPipeline(std::move(ctx->source),
                                                   std::move(ctx->sink)));
    }
    ReconPipeline* pipe = ctx->pipeline.get();

    // ── 管线信号 → 状态回调。DirectConnection：宿主无 Qt 事件循环也能收到 ──
    QObject::connect(pipe, &ReconPipeline::errorOccurred, pipe,
                     [c](const QString& msg) {
                         noteError(c, BPS_ERR_RECON, msg.toUtf8().constData());
                     },
                     Qt::DirectConnection);
    QObject::connect(pipe, &ReconPipeline::statusChanged, pipe,
                     [c](const QString& msg) {
                         c->lastError = msg.toStdString();
                     },
                     Qt::DirectConnection);

    // ── 参数先落到引擎，再加载标定（解码器在 loadCalibration 内按当前参数创建）──
    pipe->engine()->setReconParams(toReconParams(ctx->reconParams));
    if (!pipe->loadCalibration(QString::fromStdString(ctx->calibPath), ctx->calibScale)) {
        ctx->lastError = "bpsStartRecon: loadCalibration failed: " + ctx->calibPath;
        ctx->sourceRaw = nullptr;
        ctx->pipeline.reset();
        return -4;
    }

    // ── 先置运行标志（OneShot 可能在 start 后极快完成并清零该标志）──
    ctx->paused.store(false);
    ctx->running.store(true);

    // ── 启动管线：内部先 source->start() 武装相机（不变式 1）──
    if (!pipe->start()) {
        ctx->running.store(false);
        ctx->lastError = "bpsStartRecon: pipeline start failed (camera arm failed)";
        ctx->sourceRaw = nullptr;
        ctx->pipeline.reset();
        return -5;
    }

    // ── 再启动投影仪（相机必须先于投影仪就绪，否则丢首帧触发）──
    std::string perr;
    if (!ctx->orchestrator.startProjector(perr)) {
        pipe->stop();
        ctx->running.store(false);
        ctx->sourceRaw = nullptr;
        ctx->pipeline.reset();
        ctx->lastError = "bpsStartRecon: " + perr;
        noteError(ctx, BPS_ERR_PROJECTOR, perr.c_str());
        return -6;
    }

    ctx->mode = mode;
    const char* startedMsg = (mode == BPS_MODE_ONLINE)
                                 ? "online recon started"
                                 : (mode == BPS_MODE_ONESHOT_SKIP_FIRST
                                        ? "oneshot(skip first) recon started"
                                        : "oneshot recon started");
    ctx->callbacks.emitStatus(h, BPS_STATUS_RECON_STARTED, startedMsg);
    return 0;
}

int bpsStopRecon(BpsHandle h)
{
    BPS_REQUIRE_SESSION(h, "bpsStopRecon")

    // 不变式 4：先停投影仪（不再产生触发脉冲），再停管线
    ctx->orchestrator.stopProjector();

    if (ctx->pipeline) {
        ctx->pipeline->stop();
        ctx->pipeline.reset();
    }
    ctx->sourceRaw = nullptr;
    ctx->paused.store(false);
    ctx->running.store(false);
    ctx->mode = -1;
    resetErrorState(ctx);

    ctx->callbacks.emitStatus(h, BPS_STATUS_RECON_STOPPED, "recon stopped");
    return 0;
}

int bpsIsReconRunning(BpsHandle h)
{
    BPS_REQUIRE_SESSION(h, "bpsIsReconRunning")
    if (!ctx->pipeline) {
        return 0;
    }
    return ctx->pipeline->isRunning() ? 1 : 0;
}

// ─────────────────────────────────────────────
// 回调
// ─────────────────────────────────────────────

int bpsRegisterCloudCallback(BpsHandle h, BpsCloudCallback cb, void* userData)
{
    BPS_REQUIRE_SESSION(h, "bpsRegisterCloudCallback")
    const int id = ctx->callbacks.addCloud(cb, userData);
    if (id < 0) {
        ctx->lastError = "bpsRegisterCloudCallback: cb is NULL";
    }
    return id;
}

int bpsUnregisterCloudCallback(BpsHandle h, int subscriptionId)
{
    BPS_REQUIRE_SESSION(h, "bpsUnregisterCloudCallback")
    if (!ctx->callbacks.removeCloud(subscriptionId)) {
        ctx->lastError = "bpsUnregisterCloudCallback: subscription id not found";
        return -2;
    }
    return 0;
}

int bpsRegisterStatusCallback(BpsHandle h, BpsStatusCallback cb, void* userData)
{
    BPS_REQUIRE_SESSION(h, "bpsRegisterStatusCallback")
    const int id = ctx->callbacks.addStatus(cb, userData);
    if (id < 0) {
        ctx->lastError = "bpsRegisterStatusCallback: cb is NULL";
    }
    return id;
}

int bpsUnregisterStatusCallback(BpsHandle h, int subscriptionId)
{
    BPS_REQUIRE_SESSION(h, "bpsUnregisterStatusCallback")
    if (!ctx->callbacks.removeStatus(subscriptionId)) {
        ctx->lastError = "bpsUnregisterStatusCallback: subscription id not found";
        return -2;
    }
    return 0;
}

// ─────────────────────────────────────────────
// 投影仪 / 相机运行时参数
// ─────────────────────────────────────────────

int bpsGetProjectorCount(BpsHandle h)
{
    BPS_REQUIRE_SESSION(h, "bpsGetProjectorCount")
    return ctx->orchestrator.projectorCount();
}

int bpsGetProjectorSerial(BpsHandle h, int index, BpsProjectorInfo* out)
{
    BPS_REQUIRE_SESSION(h, "bpsGetProjectorSerial")
    if (!out) {
        ctx->lastError = "bpsGetProjectorSerial: out is NULL";
        return -1;
    }
    std::string sn;
    if (!ctx->orchestrator.projectorSerial(index, sn)) {
        ctx->lastError = "bpsGetProjectorSerial: index out of range";
        return -2;
    }
    std::memset(out, 0, sizeof(*out));
    copyToBuf(sn, out->serialNumber, static_cast<int>(sizeof(out->serialNumber)));
    out->connected = 1;
    return 0;
}

int bpsSetCameraParams(BpsHandle h, float exposureUs, float gainDb)
{
    BPS_REQUIRE_SESSION(h, "bpsSetCameraParams")
    std::string err;
    if (!ctx->orchestrator.setCameraParams(exposureUs, gainDb, err)) {
        ctx->lastError = "bpsSetCameraParams: " + err;
        return -1;
    }
    return 0;
}

int bpsGetCameraParams(BpsHandle h, float* exposureUs, float* gainDb)
{
    BPS_REQUIRE_SESSION(h, "bpsGetCameraParams")
    if (!ctx->orchestrator.getCameraParams(exposureUs, gainDb)) {
        ctx->lastError = "bpsGetCameraParams: camera not open";
        return -1;
    }
    return 0;
}

int bpsGetCameraResolution(BpsHandle h, int* width, int* height)
{
    BPS_REQUIRE_SESSION(h, "bpsGetCameraResolution")
    if (!ctx->orchestrator.getResolution(width, height)) {
        ctx->lastError = "bpsGetCameraResolution: query failed";
        return -1;
    }
    return 0;
}

int bpsSetProjectorParams(BpsHandle h, int ledCurrent, int projTag,
                          int exposureUs, int trigger)
{
    BPS_REQUIRE_SESSION(h, "bpsSetProjectorParams")
    const bool ledOk = ctx->orchestrator.setProjectorParams(
        ledCurrent, projTag, exposureUs, trigger);
    if (!ledOk) {
        // LED 下发失败不阻断播放（与 1.0.0 行为一致），但必须发 3003 让宿主可见
        noteError(ctx, BPS_ERR_PROJECTOR, "PC_SetLedCurrents failed");
    }
    return 0;
}

int bpsGetProjectorState(BpsHandle h)
{
    BPS_REQUIRE_SESSION(h, "bpsGetProjectorState")
    return ctx->orchestrator.patternDisplayState();
}

// ─────────────────────────────────────────────
// 批次 / 暂停 / 恢复
// ─────────────────────────────────────────────

int bpsSetFramesPerBatch(BpsHandle h, int framesPerBatch)
{
    BPS_REQUIRE_SESSION(h, "bpsSetFramesPerBatch")
    if (framesPerBatch <= 0) {
        ctx->lastError = "bpsSetFramesPerBatch: framesPerBatch must be > 0";
        return -1;
    }
    if (ctx->running.load() || ctx->pipeline) {
        ctx->lastError = "bpsSetFramesPerBatch: cannot change while running";
        return -2;
    }
    ctx->orchestrator.setFramesPerBatch(framesPerBatch);
    return 0;
}

int bpsPauseRecon(BpsHandle h)
{
    BPS_REQUIRE_SESSION(h, "bpsPauseRecon")
    if (ctx->mode != BPS_MODE_ONLINE) {
        ctx->lastError = "bpsPauseRecon: only ONLINE mode can be paused";
        return -2;
    }
    if (!ctx->pipeline || !ctx->running.load()) {
        ctx->lastError = "bpsPauseRecon: not running";
        return -2;
    }
    if (ctx->paused.load()) {
        return 0;
    }
    ctx->paused.store(true);
    ctx->orchestrator.stopProjector();
    if (auto* online = dynamic_cast<OnlineReconPipeline*>(ctx->pipeline.get())) {
        online->discardPendingBatches();
    }
    ctx->callbacks.emitStatus(h, BPS_STATUS_RECON_PAUSED, "recon paused (pipeline kept)");
    return 0;
}

int bpsResumeRecon(BpsHandle h)
{
    BPS_REQUIRE_SESSION(h, "bpsResumeRecon")
    if (!ctx->paused.load()) {
        return 0;
    }
    if (!ctx->pipeline) {
        ctx->lastError = "bpsResumeRecon: no pipeline";
        return -2;
    }

    // 投影仪无法在不重建会话的情况下重置 Pattern 序列（PC_CloseProjector 后
    // PC_InitProjector 会失败），因此恢复采用「停管线 → 重启重建」：
    // 会重新加载标定，但能保证恢复后的点云质量与首次启动一致。
    const int mode = ctx->mode;
    ctx->paused.store(false);
    ctx->orchestrator.stopProjector();
    ctx->pipeline->stop();
    ctx->pipeline.reset();
    ctx->sourceRaw = nullptr;
    ctx->running.store(false);
    ctx->mode = -1;

    const int rc = bpsStartRecon(h, mode);
    if (rc != 0) {
        ctx->lastError = "bpsResumeRecon: restart failed: " + ctx->lastError;
        return -3;
    }
    ctx->callbacks.emitStatus(h, BPS_STATUS_RECON_RESUMED,
                              "recon resumed (pipeline restarted)");
    return 0;
}

int bpsIsReconPaused(BpsHandle h)
{
    BPS_REQUIRE_SESSION(h, "bpsIsReconPaused")
    return ctx->paused.load() ? 1 : 0;
}

// ─────────────────────────────────────────────
// 预览
// ─────────────────────────────────────────────

int bpsRegisterFrameCallback(BpsHandle h, BpsFrameCallback cb, void* userData)
{
    BPS_REQUIRE_SESSION(h, "bpsRegisterFrameCallback")
    const int id = ctx->callbacks.addFrame(cb, userData);
    if (id < 0) {
        ctx->lastError = "bpsRegisterFrameCallback: cb is NULL";
    }
    return id;
}

int bpsUnregisterFrameCallback(BpsHandle h, int subscriptionId)
{
    BPS_REQUIRE_SESSION(h, "bpsUnregisterFrameCallback")
    if (!ctx->callbacks.removeFrame(subscriptionId)) {
        ctx->lastError = "bpsUnregisterFrameCallback: subscription id not found";
        return -2;
    }
    return 0;
}

int bpsStartPreview(BpsHandle h)
{
    BPS_REQUIRE_SESSION(h, "bpsStartPreview")
    if (ctx->running.load() || ctx->pipeline) {
        ctx->lastError = "bpsStartPreview: reconstruction is active";
        return -2;
    }
    if (ctx->previewing) {
        return 0;
    }
    BpsContext* c = ctx;
    auto sink = [c](const unsigned char* data, int w, int hgt, int step, float fps) {
        const int channels = (w > 0 && step >= w) ? (step / w) : 1;
        const int fmt = (channels == 3) ? BPS_PIXEL_BGR8 : BPS_PIXEL_MONO8;
        c->callbacks.emitFrame(c->handle, data, w, hgt, step, fmt, fps);
    };
    std::string err;
    if (!ctx->orchestrator.startPreview(std::move(sink), err)) {
        ctx->lastError = "bpsStartPreview: " + err;
        return -1;
    }
    ctx->previewing = true;
    return 0;
}

int bpsStopPreview(BpsHandle h)
{
    BPS_REQUIRE_SESSION(h, "bpsStopPreview")
    if (!ctx->previewing) {
        return 0;
    }
    ctx->orchestrator.stopPreview();
    ctx->previewing = false;
    return 0;
}

int bpsIsPreviewing(BpsHandle h)
{
    BPS_REQUIRE_SESSION(h, "bpsIsPreviewing")
    return ctx->previewing ? 1 : 0;
}

// ─────────────────────────────────────────────
// 统计
// ─────────────────────────────────────────────

int bpsGetStats(BpsHandle h, double* fps, int* pointCount,
                long long* batches, long long* droppedBatches)
{
    BPS_REQUIRE_SESSION(h, "bpsGetStats")
    if (fps) { *fps = ctx->stats.fps.load(); }
    if (pointCount) { *pointCount = ctx->stats.pointCount.load(); }
    if (batches) { *batches = ctx->stats.batches.load(); }
    if (droppedBatches) {
        *droppedBatches = ctx->sourceRaw ? ctx->sourceRaw->discardCount() : 0;
    }
    return 0;
}

} // extern "C"
