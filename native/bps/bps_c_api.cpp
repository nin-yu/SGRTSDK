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

#include <cstring>
#include <memory>
#include <string>

namespace {

const char* const kSdkVersionString = "1.0.0";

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
    if (cfg->projectorSerialNumber[0] == '\0') {
        bps::setError(BPS_INVALID_HANDLE, "bpsCreate: projectorSerialNumber is empty");
        return BPS_INVALID_HANDLE;
    }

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

    // 运行中先按 不变式 4 的顺序停下（停投影仪 → 停管线）
    if (ctx->running.load() || ctx->pipeline) {
        ctx->orchestrator.stopProjector();
        if (ctx->pipeline) {
            ctx->pipeline->stop();
        }
        ctx->running.store(false);
    }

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

    if (mode != BPS_MODE_ONESHOT && mode != BPS_MODE_ONLINE) {
        ctx->lastError = "bpsStartRecon: invalid mode (expect 0=OneShot or 1=Online)";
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

    // ── 组装 sink 与 source ──
    ctx->sink.reset(new BpsCloudSink(&ctx->callbacks, h,
                                     ctx->reconParams.cloudOutputDecimate,
                                     &ctx->running));
    ctx->source.reset(new BpsCameraBatchSource(ctx->orchestrator.camera(),
                                              ctx->orchestrator.framesPerBatch(),
                                              ctx->orchestrator.triggerSource()));

    // ── 按模式创建管线（所有权转移给管线）──
    if (mode == BPS_MODE_ONESHOT) {
        ctx->pipeline.reset(new OneShotReconPipeline(std::move(ctx->source),
                                                     std::move(ctx->sink)));
    } else {
        ctx->pipeline.reset(new OnlineReconPipeline(std::move(ctx->source),
                                                   std::move(ctx->sink)));
    }
    ReconPipeline* pipe = ctx->pipeline.get();
    BpsContext*    c    = ctx;

    // ── 管线信号 → 状态回调。DirectConnection：宿主无 Qt 事件循环也能收到 ──
    QObject::connect(pipe, &ReconPipeline::errorOccurred, pipe,
                     [c](const QString& msg) {
                         c->callbacks.emitStatus(c->handle, BPS_ERR_RECON,
                                                 msg.toUtf8().constData());
                     },
                     Qt::DirectConnection);
    QObject::connect(pipe, &ReconPipeline::statusChanged, pipe,
                     [c](const QString& msg) {
                         c->lastError = msg.toStdString();
                     },
                     Qt::DirectConnection);

    // ── 标定 + 参数落到引擎 ──
    if (!pipe->loadCalibration(QString::fromStdString(ctx->calibPath), ctx->calibScale)) {
        ctx->lastError = "bpsStartRecon: loadCalibration failed: " + ctx->calibPath;
        ctx->pipeline.reset();
        return -4;
    }
    pipe->engine()->setReconParams(toReconParams(ctx->reconParams));

    // ── 先置运行标志（OneShot 可能在 start 后极快完成并清零该标志）──
    ctx->running.store(true);

    // ── 启动管线：内部先 source->start() 武装相机（不变式 1）──
    if (!pipe->start()) {
        ctx->running.store(false);
        ctx->lastError = "bpsStartRecon: pipeline start failed (camera arm failed)";
        ctx->pipeline.reset();
        return -5;
    }

    // ── 再启动投影仪（相机必须先于投影仪就绪，否则丢首帧触发）──
    std::string perr;
    if (!ctx->orchestrator.startProjector(perr)) {
        pipe->stop();
        ctx->running.store(false);
        ctx->pipeline.reset();
        ctx->lastError = "bpsStartRecon: " + perr;
        return -6;
    }

    ctx->mode = mode;
    ctx->callbacks.emitStatus(h, BPS_STATUS_RECON_STARTED,
                              (mode == BPS_MODE_ONESHOT) ? "oneshot recon started"
                                                         : "online recon started");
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
    ctx->running.store(false);
    ctx->mode = -1;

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

} // extern "C"
