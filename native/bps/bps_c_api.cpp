#include "bps_c_api.h"

#include "bps_camera_batch_source.h"
#include "bps_cloud_sink.h"
#include "bps_context.h"
#include "bps_contract.h"

#include "CameraControlAPI.h"                              // CCM_* / CCS_*
#include "ProjectorControlAPI.h"
#include "reconstruction/pipeline/oneshot_recon_pipeline.h" // ReconDLL
#include "reconstruction/pipeline/online_recon_pipeline.h"
#include "reconstruction/recon_types.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QString>
#include <QDebug>
#include <QThread>
#include <QXmlStreamReader>

#include <algorithm>
#include <cstring>
#include <chrono>
#include <cmath>
#include <memory>
#include <string>

namespace {

const char* const kSdkVersionString = "1.2.0";

// 设备打开/关闭与独立投影仪枚举都会初始化或退出 USB，必须串行。
std::mutex g_deviceLifecycleMutex;

bool validStructSize(const void* ptr, size_t expected)
{
    return ptr && *static_cast<const uint32_t*>(ptr) == expected;
}

int copyCloud(BpsContext* ctx, BpsCloudBuffer* out)
{
    if (!out || !validStructSize(out, sizeof(BpsCloudBuffer)) || !out->xyz
        || out->capacity < 0) {
        return BPS_ERR_INVALID_ARGUMENT;
    }
    std::lock_guard<std::mutex> lock(ctx->cloudMutex);
    if (ctx->latestCloud.empty()) {
        bps::setError(ctx->handle, BPS_ERR_BUSY, "BPS",
                      "cloud buffer: no point cloud available yet");
        return BPS_ERR_BUSY;
    }
    const int count = static_cast<int>(ctx->latestCloud.size() / 3);
    out->count = count > out->capacity ? out->capacity : count;
    if (out->count > 0) {
        std::memcpy(out->xyz, ctx->latestCloud.data(),
                    static_cast<size_t>(out->count) * 3 * sizeof(float));
    }
    out->fps = ctx->latestCloudFps;
    out->sequence = ctx->latestCloudSequence;
    if (out->count != count) {
        bps::setError(ctx->handle, BPS_ERR_BUSY, "BPS",
                      "cloud buffer too small: need " + std::to_string(count)
                      + " points, capacity " + std::to_string(out->capacity));
        return BPS_ERR_BUSY;
    }
    return BPS_OK;
}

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

bool readCalibrationCameraSerial(const QString& path, std::string& out)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    QXmlStreamReader xml(&file);
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QLatin1String("cameraSN")) {
            out = xml.readElementText().trimmed().toStdString();
            return !out.empty();
        }
    }
    return false;
}

/// 取出会话并把错误写入会话/全局缓冲
#define BPS_REQUIRE_SESSION(h, fn)                                             \
    BpsContext* ctx = bps::findSession(h);                                     \
    if (!ctx) {                                                                \
        bps::setError(h, BPS_ERR_INVALID_HANDLE, "BPS",                  \
            std::string(fn) + ": invalid or destroyed handle");             \
        return BPS_ERR_INVALID_HANDLE;                                       \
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
    c->callbacks.emitStatus(c->handle, BPS_EVENT_ERROR_RECON_ABORT,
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

#define BPS_API_TRY try {

#define BPS_API_CATCH_INT(h, operation)                                     \
    } catch (const std::exception& e) {                                      \
        bps::setError((h), BPS_ERR_INTERNAL, "BPS",                          \
            std::string(operation) + ": " + e.what());                      \
        return BPS_ERR_INTERNAL;                                            \
    } catch (...) {                                                          \
        bps::setError((h), BPS_ERR_INTERNAL, "BPS",                          \
            std::string(operation) + ": unknown C++ exception");           \
        return BPS_ERR_INTERNAL;                                            \
    }

#define BPS_API_CATCH_HANDLE(h, operation)                                   \
    } catch (const std::exception& e) {                                      \
        bps::setError((h), BPS_ERR_INTERNAL, "BPS",                          \
            std::string(operation) + ": " + e.what());                      \
        return BPS_INVALID_HANDLE;                                          \
    } catch (...) {                                                          \
        bps::setError((h), BPS_ERR_INTERNAL, "BPS",                          \
            std::string(operation) + ": unknown C++ exception");           \
        return BPS_INVALID_HANDLE;                                          \
    }


// ─────────────────────────────────────────────
// 版本与错误
// ─────────────────────────────────────────────

int32_t bps_abi_version(void)
{
    return BPS_ABI_VERSION;
}

int bpsSdkVersion(char* buf, int bufSize)
{
    BPS_API_TRY
    if (!buf || bufSize <= 0) {
        return 0;
    }
    const std::string v(kSdkVersionString);
    copyToBuf(v, buf, bufSize);
    return static_cast<int>(v.size());

    BPS_API_CATCH_INT(BPS_INVALID_HANDLE, "bpsSdkVersion")
}

const char* bpsGetLastError(BpsHandle h)
{
    BPS_API_TRY
    return bps::getError(h);
    } catch (const std::exception& e) {
        bps::setError(h, BPS_ERR_INTERNAL, "BPS", std::string("bpsGetLastError: ") + e.what());
        return "bpsGetLastError: internal error";
    } catch (...) {
        bps::setError(h, BPS_ERR_INTERNAL, "BPS", "bpsGetLastError: unknown C++ exception");
        return "bpsGetLastError: internal error";
    }
}

int bpsGetLastErrorInfo(BpsHandle h, BpsErrorInfo* out)
{
    BPS_API_TRY
    if (!out) return BPS_ERR_INVALID_ARGUMENT;
    bps::getErrorInfo(h, out);
    return BPS_OK;

    BPS_API_CATCH_INT(h, "bpsGetLastErrorInfo")
}

int bpsSetLogCallback(BpsLogCallback cb, void* userData)
{
    BPS_API_TRY
    bps::setLogCallback(cb, userData);
    return BPS_OK;

    BPS_API_CATCH_INT(BPS_INVALID_HANDLE, "bpsSetLogCallback")
}

// ─────────────────────────────────────────────
// 设备
// ─────────────────────────────────────────────

int bpsEnumerateCameras(BpsDeviceInfo* out, int capacity, int* outCount)
{
    BPS_API_TRY
    if (outCount) {
        *outCount = 0;
    }
    const int found = CCM_Enumerate();
    if (found < 0) {
        bps::setError(BPS_INVALID_HANDLE, BPS_ERR_INTERNAL, "BPS", "bpsEnumerateCameras: CCM_Enumerate failed");
        return BPS_ERR_INTERNAL;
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

    BPS_API_CATCH_INT(BPS_INVALID_HANDLE, "bpsEnumerateCameras")
}

int bpsEnumerateProjectors(BpsProjectorInfo* out, int capacity, int* outCount)
{
    BPS_API_TRY
    std::lock_guard<std::mutex> lifecycleLock(g_deviceLifecycleMutex);
    if (outCount) {
        *outCount = 0;
    }
    if (bps::activeSessionCount() > 0) {
        bps::setError(BPS_INVALID_HANDLE, BPS_ERR_BUSY, "BPS",
                      "bpsEnumerateProjectors: close active sessions before USB enumeration");
        return BPS_ERR_BUSY;
    }
    if (PC_USB_Init() == 0) {
        bps::setError(BPS_INVALID_HANDLE, BPS_ERR_DEVICE, "BPS",
                      "bpsEnumerateProjectors: PC_USB_Init failed");
        return BPS_ERR_DEVICE;
    }
    const int found = PC_DetectProjectors();
    if (found < 0) {
        PC_USB_Exit();
        bps::setError(BPS_INVALID_HANDLE, BPS_ERR_DEVICE, "BPS",
                      "bpsEnumerateProjectors: PC_DetectProjectors failed");
        return BPS_ERR_DEVICE;
    }
    int written = 0;
    if (out && capacity > 0) {
        const int count = std::min(found, capacity);
        for (int i = 0; i < count; ++i) {
            char serial[BPS_MAX_SERIAL_LEN] = {0};
            if (PC_GetSerialAtIndex(i, serial, sizeof(serial)) <= 0) {
                continue;
            }
            BpsProjectorInfo& info = out[written];
            std::memset(&info, 0, sizeof(info));
            copyCStr(serial, info.serialNumber, sizeof(info.serialNumber));
            info.connected = 1;
            ++written;
        }
    }
    if (outCount) {
        *outCount = out && capacity > 0 ? written : found;
    }
    PC_USB_Exit();
    return found;

    BPS_API_CATCH_INT(BPS_INVALID_HANDLE, "bpsEnumerateProjectors")
}

BpsHandle bpsCreate(const BpsDeviceConfig* cfg)
{
    BPS_API_TRY
    std::lock_guard<std::mutex> lifecycleLock(g_deviceLifecycleMutex);
    if (!cfg) {
        bps::setError(BPS_INVALID_HANDLE, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsCreate: cfg is NULL");
        return BPS_INVALID_HANDLE;
    }
    if (cfg->cameraSerialNumber[0] == '\0') {
        bps::setError(BPS_INVALID_HANDLE, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsCreate: cameraSerialNumber is empty");
        return BPS_INVALID_HANDLE;
    }
    // projectorSerialNumber 允许为空：openDevices 会自动选择第一台投影仪，
    // 便于宿主先用最小配置打开设备、再通过 bpsGetProjectorSerial 枚举。

    constexpr uint32_t knownConfigFields = BPS_CONFIG_CAMERA_TRIGGER_SOURCE
        | BPS_CONFIG_CAMERA_TRIG_ACTIVATION | BPS_CONFIG_CAMERA_CAPTURE_MODE
        | BPS_CONFIG_PROJECTOR_TRIGGER_SOURCE | BPS_CONFIG_PROJECTOR_TRIG_ACTIVATION
        | BPS_CONFIG_LED_R | BPS_CONFIG_LED_G | BPS_CONFIG_LED_B | BPS_CONFIG_LED_BRIGHTNESS;
    if (cfg->validFields & ~knownConfigFields) {
        bps::setError(BPS_INVALID_HANDLE, BPS_ERR_INVALID_ARGUMENT, "BPS",
                      "bpsCreate: unknown validFields bits");
        return BPS_INVALID_HANDLE;
    }
    std::string configError;
    const int configRc = bps::contract::validateDeviceConfig(cfg, configError);
    if (configRc != BPS_OK) {
        bps::setError(BPS_INVALID_HANDLE, configRc, "BPS", "bpsCreate: " + configError);
        return BPS_INVALID_HANDLE;
    }
    if ((cfg->validFields & (BPS_CONFIG_LED_R | BPS_CONFIG_LED_G | BPS_CONFIG_LED_B))
        && (cfg->ledCurrentR < 0 || cfg->ledCurrentR > 255
            || cfg->ledCurrentG < 0 || cfg->ledCurrentG > 255
            || cfg->ledCurrentB < 0 || cfg->ledCurrentB > 255)) {
        bps::setError(BPS_INVALID_HANDLE, BPS_ERR_INVALID_ARGUMENT, "BPS",
                      "bpsCreate: LED current must be in 0..255");
        return BPS_INVALID_HANDLE;
    }
    auto ctx = std::make_unique<BpsContext>();
    ctx->reconParams = BpsReconParams{};   // 全 0 → toReconParams 走引擎默认

    std::string err;
    if (!ctx->orchestrator.openDevices(*cfg, err)) {
        bps::setError(BPS_INVALID_HANDLE, BPS_ERR_DEVICE, "BPS", "bpsCreate: " + err);
        return BPS_INVALID_HANDLE;
    }

    BpsDeviceSnapshot& snapshot = ctx->deviceSnapshot;
    snapshot.structSize = sizeof(snapshot);
    snapshot.camera = ctx->orchestrator.cameraInfo();
    snapshot.cameraWidth = snapshot.camera.width;
    snapshot.cameraHeight = snapshot.camera.height;
    ctx->orchestrator.getResolution(&snapshot.cameraWidth, &snapshot.cameraHeight);
    snapshot.camera.width = snapshot.cameraWidth;
    snapshot.camera.height = snapshot.cameraHeight;
    snapshot.cameraTriggerSource = ctx->orchestrator.cameraTriggerSource();
    snapshot.cameraTriggerActivation = ctx->orchestrator.cameraTriggerActivation();
    snapshot.projectorTriggerSource = ctx->orchestrator.projectorTriggerSource();
    snapshot.projectorTriggerActivation = ctx->orchestrator.projectorTriggerActivation();
    const std::string& projectorSerial = ctx->orchestrator.configuredProjectorSerial();
    copyCStr(projectorSerial.c_str(), snapshot.projector.serialNumber,
             sizeof(snapshot.projector.serialNumber));
    snapshot.projector.connected = ctx->orchestrator.isProjectorReady() ? 1 : 0;
    unsigned int app = 0, api = 0, sw = 0, seq = 0;
    if (PC_GetFirmwareVersion(projectorSerial.c_str(), &app, &api, &sw, &seq) == 0) {
        // 每个版本值按 bits 31:24=major / 23:16=minor / 15:0=patch 编码
        std::snprintf(snapshot.projector.firmwareVersion,
                      sizeof(snapshot.projector.firmwareVersion),
                      "app=%u.%u.%u api=%u.%u.%u swcfg=%u.%u.%u seqcfg=%u.%u.%u",
                      (app >> 24) & 0xFF, (app >> 16) & 0xFF, app & 0xFFFF,
                      (api >> 24) & 0xFF, (api >> 16) & 0xFF, api & 0xFFFF,
                      (sw >> 24) & 0xFF, (sw >> 16) & 0xFF, sw & 0xFFFF,
                      (seq >> 24) & 0xFF, (seq >> 16) & 0xFF, seq & 0xFFFF);
    }

    BpsCameraParams& camera = ctx->cameraParams;
    camera.structSize = sizeof(camera);
    camera.capabilities = BPS_CAMERA_CAP_HW_READBACK;
    camera.validFields = BPS_CAMERA_FIELD_EXPOSURE | BPS_CAMERA_FIELD_GAIN
        | BPS_CAMERA_FIELD_TRIGGER_SOURCE | BPS_CAMERA_FIELD_TRIGGER_ACTIVATION
        | BPS_CAMERA_FIELD_CAPTURE_MODE | BPS_CAMERA_FIELD_RESOLUTION;
    camera.triggerSource = snapshot.cameraTriggerSource;
    camera.triggerActivation = snapshot.cameraTriggerActivation;
    camera.captureMode = ctx->orchestrator.cameraCaptureMode();
    camera.width = snapshot.cameraWidth;
    camera.height = snapshot.cameraHeight;
    ctx->orchestrator.getCameraParams(&camera.exposureUs, &camera.gainDb);

    BpsProjectorParams& projector = ctx->projectorParams;
    projector.structSize = sizeof(projector);
    projector.capabilities = BPS_PROJECTOR_CAP_HW_READBACK;
    projector.validFields = BPS_PROJECTOR_FIELD_LED_R | BPS_PROJECTOR_FIELD_LED_G
        | BPS_PROJECTOR_FIELD_LED_B | BPS_PROJECTOR_FIELD_BRIGHTNESS
        | BPS_PROJECTOR_FIELD_PATTERN | BPS_PROJECTOR_FIELD_EXPOSURE
        | BPS_PROJECTOR_FIELD_TRIGGER_SOURCE;
    projector.patternIndex = ctx->orchestrator.projectorPattern();
    projector.exposureUs = ctx->orchestrator.projectorExposure();
    projector.framePeriodUs = ctx->orchestrator.projectorFramePeriod();
    projector.triggerSource = ctx->orchestrator.projectorTriggerSource();
    projector.triggerActivation = ctx->orchestrator.projectorTriggerActivation();
    projector.ledBrightnessPercent = cfg->ledBrightnessPercent;
    ctx->orchestrator.getProjectorLed(&projector.ledCurrent[0], &projector.ledCurrent[1],
                                      &projector.ledCurrent[2]);

    const BpsHandle h = bps::registerSession(std::move(ctx));
    BpsContext* c = bps::findSession(h);
    if (c) {
        c->callbacks.emitStatus(h, BPS_STATUS_DEVICE_INFO, "devices opened");
    }
    qDebug() << "[BPSSDK] session created, handle=" << static_cast<unsigned long long>(h);
    return h;

    BPS_API_CATCH_HANDLE(BPS_INVALID_HANDLE, "bpsCreate")
}

void bpsDestroy(BpsHandle h)
{
    BPS_API_TRY
    std::lock_guard<std::mutex> lifecycleLock(g_deviceLifecycleMutex);
    std::unique_ptr<BpsContext> ctx = bps::takeSession(h);
    if (!ctx) {
        return;
    }
    std::lock_guard<std::mutex> captureLock(ctx->captureMutex);

    // 预览会占用相机流，必须先停预览再停投影仪/管线
    ctx->cancelRequested.store(true);
    ctx->cloudCv.notify_all();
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
    } catch (const std::exception& e) {
        bps::setError(h, BPS_ERR_INTERNAL, "BPS", std::string("bpsDestroy: ") + e.what());
    } catch (...) {
        bps::setError(h, BPS_ERR_INTERNAL, "BPS", "bpsDestroy: unknown C++ exception");
    }
}

int bpsIsCameraOpen(BpsHandle h)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsIsCameraOpen")
    return ctx->orchestrator.isCameraOpen() ? 1 : 0;

    BPS_API_CATCH_INT(h, "bpsIsCameraOpen")
}

int bpsIsProjectorReady(BpsHandle h)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsIsProjectorReady")
    return ctx->orchestrator.isProjectorReady() ? 1 : 0;

    BPS_API_CATCH_INT(h, "bpsIsProjectorReady")
}

int bpsGetDeviceInfo(BpsHandle h, BpsDeviceSnapshot* out)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsGetDeviceInfo")
    if (!out || out->structSize != sizeof(BpsDeviceSnapshot)) {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsGetDeviceInfo: invalid output/size");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    std::lock_guard<std::mutex> lock(ctx->snapshotMutex);
    *out = ctx->deviceSnapshot;
    return BPS_OK;

    BPS_API_CATCH_INT(h, "bpsGetDeviceInfo")
}

int bpsCheckEventLoop(void)
{
    BPS_API_TRY
    QCoreApplication* app = QCoreApplication::instance();
    if (!app) return 0;
    return QThread::currentThread() == app->thread() ? 1 : 0;

    BPS_API_CATCH_INT(BPS_INVALID_HANDLE, "bpsCheckEventLoop")
}

int bpsInitializeEventLoop(void)
{
    try {
        QCoreApplication* app = QCoreApplication::instance();
        if (!app) {
            static int argc = 1;
            static char name[] = "SGRTSdk";
            static char* argv[] = {name, nullptr};
            static QCoreApplication ownedApp(argc, argv);
            app = &ownedApp;
        }
        return QThread::currentThread() == app->thread() ? BPS_OK : BPS_ERR_BUSY;
    } catch (...) {
        return BPS_ERR_INTERNAL;
    }
}

int bpsPumpEventLoop(void)
{
    BPS_API_TRY
    QCoreApplication* app = QCoreApplication::instance();
    if (!app || QThread::currentThread() != app->thread()) return BPS_ERR_BUSY;
    QCoreApplication::processEvents();
    return BPS_OK;

    BPS_API_CATCH_INT(BPS_INVALID_HANDLE, "bpsPumpEventLoop")
}

int bpsGetHealthStatus(BpsHandle h, BpsHealthStatus* out)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsGetHealthStatus")
    if (!out || out->structSize != sizeof(BpsHealthStatus)) {
        return BPS_ERR_INVALID_ARGUMENT;
    }
    out->deviceOpen = ctx->orchestrator.isCameraOpen() ? 1 : 0;
    out->projectorReady = ctx->orchestrator.isProjectorReady() ? 1 : 0;
    out->eventLoopOk = bpsCheckEventLoop();
    out->calibrationLoaded = ctx->calibSet ? 1 : 0;
    out->reconRunning = ctx->running.load() ? 1 : 0;
    out->previewing = ctx->previewing ? 1 : 0;
    out->projectorState = bpsGetProjectorStateV2(h);
    if (!out->deviceOpen) copyCStr("camera not open", out->message, sizeof(out->message));
    else if (!out->projectorReady) copyCStr("projector not ready", out->message, sizeof(out->message));
    else if (!out->eventLoopOk) copyCStr("Qt event loop unavailable on calling thread", out->message, sizeof(out->message));
    else copyCStr("ok", out->message, sizeof(out->message));
    return BPS_OK;

    BPS_API_CATCH_INT(h, "bpsGetHealthStatus")
}

int bpsGetTriggerSource(BpsHandle h, char* buf, int bufSize)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsGetTriggerSource")
    const std::string& src = ctx->orchestrator.triggerSource();
    copyToBuf(src, buf, bufSize);
    return static_cast<int>(src.size());

    BPS_API_CATCH_INT(h, "bpsGetTriggerSource")
}

// ─────────────────────────────────────────────
// 重建
// ─────────────────────────────────────────────

int bpsLoadCalibration(BpsHandle h, const char* xmlPath, double scale)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsLoadCalibration")
    if (!xmlPath || xmlPath[0] == '\0') {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsLoadCalibration: xmlPath is empty");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if (ctx->running.load()) {
        bps::setError(h, BPS_ERR_BUSY, "BPS", "bpsLoadCalibration: cannot change calibration while running");
        return BPS_ERR_BUSY;
    }
    const double normalizedScale = (scale > 0.0) ? scale : 1.0;
    const QFileInfo calibInfo(QString::fromUtf8(xmlPath));
    std::string serial;
    const bool serialKnown = readCalibrationCameraSerial(calibInfo.filePath(), serial);
    {
        std::lock_guard<std::mutex> lock(ctx->snapshotMutex);
        const char* cameraSerial = ctx->deviceSnapshot.camera.serialNumber;
        if (serialKnown && cameraSerial[0] != '\0' && serial != cameraSerial) {
            bps::setError(h, BPS_ERR_CALIBRATION, "BPS",
                          "bpsLoadCalibration: camera SN mismatch (calibration=" + serial
                          + ", device=" + cameraSerial + ")");
            return BPS_ERR_CALIBRATION;
        }
    }
    ctx->calibPath  = xmlPath;
    ctx->calibScale = normalizedScale;
    ctx->calibSet   = true;
    {
        std::lock_guard<std::mutex> lock(ctx->snapshotMutex);
        copyCStr(xmlPath, ctx->deviceSnapshot.calibrationPath,
                 sizeof(ctx->deviceSnapshot.calibrationPath));
        ctx->deviceSnapshot.calibrationMtimeMs = calibInfo.exists()
            ? calibInfo.lastModified().toMSecsSinceEpoch() : 0;
        ctx->deviceSnapshot.capabilities &= ~BPS_DEVICE_CAP_CALIBRATION_SN;
        ctx->deviceSnapshot.calibrationSerialNumber[0] = '\0';
        if (serialKnown) {
            copyCStr(serial.c_str(), ctx->deviceSnapshot.calibrationSerialNumber,
                     sizeof(ctx->deviceSnapshot.calibrationSerialNumber));
            ctx->deviceSnapshot.capabilities |= BPS_DEVICE_CAP_CALIBRATION_SN;
        }
    }
    return BPS_OK;   // 实际加载在 bpsStartRecon（需要管线实例）

    BPS_API_CATCH_INT(h, "bpsLoadCalibration")
}

int bpsSetReconParams(BpsHandle h, const BpsReconParams* params)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsSetReconParams")
    if (ctx->running.load()) {
        bps::setError(h, BPS_ERR_BUSY, "BPS", "bpsSetReconParams: cannot change params while running");
        return BPS_ERR_BUSY;
    }
    if (!params) {
        ctx->reconParams    = BpsReconParams{};
        ctx->reconParamsSet = false;
        return 0;
    }
    ctx->reconParams    = *params;
    ctx->reconParamsSet = true;
    return 0;

    BPS_API_CATCH_INT(h, "bpsSetReconParams")
}

int bpsStartRecon(BpsHandle h, int mode)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsStartRecon")

    // 新一次重建：清空上一轮的连续错误状态，避免 3005 跨会话残留
    resetErrorState(ctx);

    if (mode != BPS_MODE_ONESHOT && mode != BPS_MODE_ONLINE
        && mode != BPS_MODE_ONESHOT_SKIP_FIRST) {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsStartRecon: invalid mode (0=OneShot, 1=Online, 2=OneShotSkipFirst)");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if (ctx->pipeline) {
        bps::setError(h, BPS_ERR_BUSY, "BPS", "bpsStartRecon: reconstruction already configured/running");
        return BPS_ERR_BUSY;
    }
    if (ctx->running.load()) {
        bps::setError(h, BPS_ERR_BUSY, "BPS", "bpsStartRecon: already running");
        return BPS_ERR_BUSY;
    }
    if (!ctx->orchestrator.isCameraOpen()) {
        bps::setError(h, BPS_ERR_DEVICE, "BPS", "bpsStartRecon: camera is not open");
        return BPS_ERR_DEVICE;
    }
    if (!ctx->calibSet) {
        bps::setError(h, BPS_ERR_CALIBRATION, "BPS", "bpsStartRecon: calibration not set (call bpsLoadCalibration first)");
        return BPS_ERR_CALIBRATION;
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
                bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsStartRecon: framesPerBatch must be 6 for heterodyne (3+3)");
                return BPS_ERR_INVALID_ARGUMENT;
            }
        } else {
            const int gc = (ctx->reconParams.nGrayCode > 0) ? ctx->reconParams.nGrayCode : 5;
            const int ps = (ctx->reconParams.nPhaseShift > 0) ? ctx->reconParams.nPhaseShift : 4;
            if (fpb != gc + ps) {
                bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsStartRecon: framesPerBatch (" + std::to_string(fpb)
                               + ") != nGrayCode+nPhaseShift (" + std::to_string(gc + ps) + ")");
                return BPS_ERR_INVALID_ARGUMENT;
            }
        }
    }

    const bool oneshot = (mode != BPS_MODE_ONLINE);

    // ── 组装 sink 与 source ──
    // resultReporter / issueReporter 把空云、取帧停滞、采集中断统一交给
    // noteError 处理（限流 + 计数 + 3005 判定），成功一帧则 noteFrameSuccess 复位。
    BpsContext* c = ctx;
    const uint64_t observerGeneration = c->generation.fetch_add(1) + 1;
    const uint64_t observerRequest = c->pendingRequest.load();
    ctx->sink.reset(new BpsCloudSink(&ctx->callbacks, h,
                                     ctx->reconParams.cloudOutputDecimate,
                                     &ctx->running,
                                     &ctx->stats,
                                     oneshot,
                                     [c](bool ok, int code, const char* msg) {
                                         if (ok) { noteFrameSuccess(c); }
                                         else    { noteError(c, code, msg); }
                                     },
                                     nullptr,
                                     [c, observerGeneration, observerRequest](const float* xyz, int count, double fps) {
                                         std::lock_guard<std::mutex> lock(c->cloudMutex);
                                         const uint64_t pending = c->pendingRequest.load();
                                         const bool currentGeneration = c->generation.load() == observerGeneration;
                                         const bool currentRequest = observerRequest == 0
                                             || (pending != 0 && pending == observerRequest);
                                         if (!currentGeneration || !currentRequest) return;
                                         if (count > 0 && xyz) {
                                             if (observerRequest != 0) {
                                                 const long long startedMs = c->pendingStartedMs.load();
                                                 if (startedMs > 0) {
                                                     c->stats.lastCloudLatencyMs.store(
                                                         static_cast<double>(nowMs() - startedMs));
                                                 }
                                             }
                                             c->latestCloud.assign(xyz, xyz + static_cast<size_t>(count) * 3);
                                             c->latestCloudFps = fps;
                                             c->latestCloudSequence = c->stats.batches.load();
                                         } else if (pending != 0) {
                                             c->captureState.store(3);
                                         }
                                         c->cloudCv.notify_all();
                                     }));
    ctx->source.reset(new BpsCameraBatchSource(ctx->orchestrator.camera(),
                                              ctx->orchestrator.framesPerBatch(),
                                              ctx->orchestrator.triggerSource(),
                                              &ctx->paused,
                                              (mode == BPS_MODE_ONESHOT_SKIP_FIRST),
                                              [c](int code, const char* msg) {
                                                  noteError(c, code, msg);
                                              },
                                              nullptr,
                                              ctx->orchestrator.cameraTriggerActivation(),
                                              ctx->orchestrator.cameraCaptureMode()));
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
                         bps::setError(c->handle, BPS_ERR_RECON, "BPS", msg.toStdString());
                     },
                     Qt::DirectConnection);

    // ── 参数先落到引擎，再加载标定（解码器在 loadCalibration 内按当前参数创建）──
    pipe->engine()->setReconParams(toReconParams(ctx->reconParams));
    if (!pipe->loadCalibration(QString::fromStdString(ctx->calibPath), ctx->calibScale)) {
        bps::setError(h, BPS_ERR_CALIBRATION, "BPS", "bpsStartRecon: loadCalibration failed: " + ctx->calibPath);
        ctx->sourceRaw = nullptr;
        ctx->pipeline.reset();
        return BPS_ERR_CALIBRATION;
    }

    // ── 先置运行标志（OneShot 可能在 start 后极快完成并清零该标志）──
    ctx->paused.store(false);
    ctx->running.store(true);

    // ── 启动管线：内部先 source->start() 武装相机（不变式 1）──
    if (!pipe->start()) {
        ctx->running.store(false);
        bps::setError(h, BPS_ERR_DEVICE, "BPS", "bpsStartRecon: pipeline start failed (camera arm failed)");
        ctx->sourceRaw = nullptr;
        ctx->pipeline.reset();
        return BPS_ERR_DEVICE;
    }

    // ── 再启动投影仪（相机必须先于投影仪就绪，否则丢首帧触发）──
    std::string perr;
    if (!ctx->orchestrator.startProjector(perr)) {
        pipe->stop();
        ctx->running.store(false);
        ctx->sourceRaw = nullptr;
        ctx->pipeline.reset();
        bps::setError(h, BPS_ERR_DEVICE, "BPS", "bpsStartRecon: " + perr);
        noteError(ctx, BPS_EVENT_ERROR_PROJECTOR, perr.c_str());
        return BPS_ERR_DEVICE;
    }

    ctx->mode = mode;
    const char* startedMsg = (mode == BPS_MODE_ONLINE)
                                 ? "online recon started"
                                 : (mode == BPS_MODE_ONESHOT_SKIP_FIRST
                                        ? "oneshot(skip first) recon started"
                                        : "oneshot recon started");
    ctx->callbacks.emitStatus(h, BPS_STATUS_RECON_STARTED, startedMsg);
    bps::logMessage(2, "BPS", h, ctx->pendingRequest.load(), observerGeneration,
                    "bpsStartRecon", 0, BPS_OK, startedMsg);
    return 0;

    BPS_API_CATCH_INT(h, "bpsStartRecon")
}

int bpsStopRecon(BpsHandle h)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsStopRecon")

    // 先逻辑失效，再等待在途结果安全退出；不改变 sink 的异步 1006/D6 契约。
    ctx->generation.fetch_add(1);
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

    BPS_API_CATCH_INT(h, "bpsStopRecon")
}

int bpsIsReconRunning(BpsHandle h)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsIsReconRunning")
    if (!ctx->pipeline) {
        return 0;
    }
    return ctx->pipeline->isRunning() ? 1 : 0;

    BPS_API_CATCH_INT(h, "bpsIsReconRunning")
}

// ─────────────────────────────────────────────
// 同步采集
// ─────────────────────────────────────────────

int bpsCaptureOneShot(BpsHandle h, int mode, int timeoutMs, BpsCloudBuffer* out)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsCaptureOneShot")
    if (!out || !validStructSize(out, sizeof(BpsCloudBuffer)) || !out->xyz || out->capacity <= 0) {
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if (mode != BPS_MODE_ONESHOT && mode != BPS_MODE_ONESHOT_SKIP_FIRST) {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsCaptureOneShot: invalid mode");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    std::lock_guard<std::mutex> captureLock(ctx->captureMutex);
    const auto requestStarted = std::chrono::steady_clock::now();
    const uint64_t request = bps::contract::claimRequestId(ctx->requestId, ctx->pendingRequest);
    if (request == 0) {
        bps::setError(h, BPS_ERR_BUSY, "BPS", "bpsCaptureOneShot: another request is pending");
        return BPS_ERR_BUSY;
    }
    ctx->pendingStartedMs.store(nowMs());
    const int waitMs = timeoutMs > 0 ? timeoutMs : 15000;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(waitMs);
    ctx->cancelRequested.store(false);
    out->count = 0;
    int rc = BPS_ERR_RECON;
    bool cloudCopyFailed = false;
    const int maxAttempts = mode == BPS_MODE_ONESHOT_SKIP_FIRST ? 2 : 1;
    for (int attempt = 0; attempt < maxAttempts; ++attempt) {
        cloudCopyFailed = false;
        if (ctx->cancelRequested.load()) {
            rc = BPS_ERR_CANCELLED;
            break;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            rc = BPS_ERR_TIMEOUT;
            break;
        }
        ctx->captureState.store(1);
        long long baseSequence = 0;
        {
            std::lock_guard<std::mutex> lock(ctx->cloudMutex);
            baseSequence = ctx->latestCloudSequence;
        }
        rc = bpsStartRecon(h, attempt == 0 ? mode : BPS_MODE_ONESHOT);
        if (rc == BPS_OK) {
            std::unique_lock<std::mutex> lock(ctx->cloudMutex);
            if (!ctx->cloudCv.wait_until(lock, deadline, [&] {
                    return ctx->cancelRequested.load() || ctx->latestCloudSequence > baseSequence
                        || ctx->captureState.load() == 3;
                })) {
                rc = BPS_ERR_TIMEOUT;
            } else if (ctx->cancelRequested.load()) {
                rc = BPS_ERR_CANCELLED;
            } else if (ctx->latestCloudSequence <= baseSequence) {
                rc = BPS_ERR_RECON;
            }
        }
        const int stopRc = bpsStopRecon(h);
        if (rc == BPS_OK && stopRc != BPS_OK) rc = stopRc;
        if (rc == BPS_OK) {
            rc = copyCloud(ctx, out);
            if (rc == BPS_OK) break;
            cloudCopyFailed = true;
        }
        const bool retryable = mode == BPS_MODE_ONESHOT_SKIP_FIRST && attempt == 0
            && (rc == BPS_ERR_RECON || rc == BPS_ERR_DEVICE);
        if (!retryable || std::chrono::steady_clock::now() >= deadline) break;
    }
    ctx->captureState.store(rc == BPS_OK ? 2 : (rc == BPS_ERR_TIMEOUT ? 4 : (rc == BPS_ERR_CANCELLED ? 5 : 3)));
    const long long elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - requestStarted).count();
    ctx->stats.lastCaptureMs.store(static_cast<double>(elapsedMs));
    ctx->pendingStartedMs.store(0);
    ctx->pendingRequest.store(0);
    bps::logMessage(rc == BPS_OK ? 2 : 4, "BPS", h, request,
                    ctx->generation.load(), "bpsCaptureOneShot", elapsedMs,
                    rc, rc == BPS_OK ? "capture succeeded" : "capture failed");
    if (rc != BPS_OK && !cloudCopyFailed) bps::setError(h, rc, "BPS", "bpsCaptureOneShot failed");
    return rc;

    BPS_API_CATCH_INT(h, "bpsCaptureOneShot")
}

int bpsWaitCloud(BpsHandle h, int timeoutMs, BpsCloudBuffer* out)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsWaitCloud")
    std::lock_guard<std::mutex> captureLock(ctx->captureMutex);
    if (!out || !validStructSize(out, sizeof(BpsCloudBuffer)) || !out->xyz || out->capacity <= 0) {
        return BPS_ERR_INVALID_ARGUMENT;
    }
    const int waitMs = timeoutMs > 0 ? timeoutMs : 5000;
    long long baseSequence = 0;
    {
        std::lock_guard<std::mutex> lock(ctx->cloudMutex);
        baseSequence = ctx->latestCloudSequence;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(waitMs);
    std::unique_lock<std::mutex> lock(ctx->cloudMutex);
    if (!ctx->cloudCv.wait_until(lock, deadline, [&] {
            return ctx->cancelRequested.load() || ctx->latestCloudSequence > baseSequence
                || ctx->captureState.load() == 3;
        })) {
        bps::setError(h, BPS_ERR_TIMEOUT, "BPS", "bpsWaitCloud: timeout");
        return BPS_ERR_TIMEOUT;
    }
    if (ctx->cancelRequested.exchange(false)) {
        bps::setError(h, BPS_ERR_CANCELLED, "BPS", "bpsWaitCloud: cancelled");
        return BPS_ERR_CANCELLED;
    }
    if (ctx->latestCloudSequence <= baseSequence) {
        bps::setError(h, BPS_ERR_RECON, "BPS", "bpsWaitCloud: reconstruction finished without cloud");
        return BPS_ERR_RECON;
    }
    lock.unlock();
    return copyCloud(ctx, out);

    BPS_API_CATCH_INT(h, "bpsWaitCloud")
}

int bpsGetCloud(BpsHandle h, BpsCloudBuffer* out)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsGetCloud")
    std::lock_guard<std::mutex> captureLock(ctx->captureMutex);
    return copyCloud(ctx, out);

    BPS_API_CATCH_INT(h, "bpsGetCloud")
}

int bpsCancelPending(BpsHandle h)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsCancelPending")
    ctx->cancelRequested.store(true);
    ctx->captureState.store(5);
    ctx->cloudCv.notify_all();
    bps::logMessage(2, "BPS", h, ctx->pendingRequest.load(), ctx->generation.load(),
                    "bpsCancelPending", 0, BPS_OK, "pending request cancelled");
    return BPS_OK;

    BPS_API_CATCH_INT(h, "bpsCancelPending")
}

// ─────────────────────────────────────────────
// 回调
// ─────────────────────────────────────────────

int bpsRegisterCloudCallback(BpsHandle h, BpsCloudCallback cb, void* userData)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsRegisterCloudCallback")
    const int id = ctx->callbacks.addCloud(cb, userData);
    if (id < 0) {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsRegisterCloudCallback: cb is NULL");
    }
    return id;

    BPS_API_CATCH_INT(h, "bpsRegisterCloudCallback")
}

int bpsUnregisterCloudCallback(BpsHandle h, int subscriptionId)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsUnregisterCloudCallback")
    if (!ctx->callbacks.removeCloud(subscriptionId)) {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsUnregisterCloudCallback: subscription id not found");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    return 0;

    BPS_API_CATCH_INT(h, "bpsUnregisterCloudCallback")
}

int bpsRegisterStatusCallback(BpsHandle h, BpsStatusCallback cb, void* userData)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsRegisterStatusCallback")
    const int id = ctx->callbacks.addStatus(cb, userData);
    if (id < 0) {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsRegisterStatusCallback: cb is NULL");
    }
    return id;

    BPS_API_CATCH_INT(h, "bpsRegisterStatusCallback")
}

int bpsUnregisterStatusCallback(BpsHandle h, int subscriptionId)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsUnregisterStatusCallback")
    if (!ctx->callbacks.removeStatus(subscriptionId)) {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsUnregisterStatusCallback: subscription id not found");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    return 0;

    BPS_API_CATCH_INT(h, "bpsUnregisterStatusCallback")
}

// ─────────────────────────────────────────────
// 投影仪 / 相机运行时参数
// ─────────────────────────────────────────────

int bpsGetProjectorCount(BpsHandle h)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsGetProjectorCount")
    return ctx->orchestrator.projectorCount();

    BPS_API_CATCH_INT(h, "bpsGetProjectorCount")
}

int bpsGetProjectorSerial(BpsHandle h, int index, BpsProjectorInfo* out)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsGetProjectorSerial")
    if (!out) {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsGetProjectorSerial: out is NULL");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    std::string sn;
    if (!ctx->orchestrator.projectorSerial(index, sn)) {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsGetProjectorSerial: index out of range");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    std::memset(out, 0, sizeof(*out));
    copyToBuf(sn, out->serialNumber, static_cast<int>(sizeof(out->serialNumber)));
    out->connected = 1;
    return 0;

    BPS_API_CATCH_INT(h, "bpsGetProjectorSerial")
}

int bpsSetCameraParamsV2(BpsHandle h, const BpsCameraParams* params)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsSetCameraParamsV2")
    std::string validation;
    const int validationRc = bps::contract::validateCameraParams(
        params, !(ctx->running.load() || ctx->pipeline), validation);
    if (validationRc != BPS_OK) {
        bps::setError(h, validationRc, "BPS", "bpsSetCameraParamsV2: " + validation);
        return validationRc;
    }
    const uint32_t immediate = bps::contract::kCameraImmediateFields;
    BpsCameraParams next = ctx->cameraParams;
    next.validFields = params->validFields;
    next.appliedFields = 0;
    std::string err;
    auto fail = [&](const char* text) {
        bps::setError(h, BPS_ERR_DEVICE, "BPS", text);
        return BPS_ERR_DEVICE;
    };
    if (params->validFields & immediate) {
        if (!ctx->orchestrator.setCameraParams(params->exposureUs, params->gainDb, err)) {
            return fail(("bpsSetCameraParamsV2: " + err).c_str());
        }
        next.appliedFields |= params->validFields & immediate;
    }
    if (params->validFields & (BPS_CAMERA_FIELD_TRIGGER_SOURCE
        | BPS_CAMERA_FIELD_TRIGGER_ACTIVATION | BPS_CAMERA_FIELD_CAPTURE_MODE)) {
        const int source = (params->validFields & BPS_CAMERA_FIELD_TRIGGER_SOURCE)
            ? params->triggerSource : next.triggerSource;
        const int activation = (params->validFields & BPS_CAMERA_FIELD_TRIGGER_ACTIVATION)
            ? params->triggerActivation : next.triggerActivation;
        const int mode = (params->validFields & BPS_CAMERA_FIELD_CAPTURE_MODE)
            ? params->captureMode : next.captureMode;
        if (!ctx->orchestrator.setCameraTrigger(source, activation, mode, err)) {
            return fail(("bpsSetCameraParamsV2: " + err).c_str());
        }
        next.appliedFields |= params->validFields & (BPS_CAMERA_FIELD_TRIGGER_SOURCE
            | BPS_CAMERA_FIELD_TRIGGER_ACTIVATION | BPS_CAMERA_FIELD_CAPTURE_MODE);
    }
    if (params->validFields & BPS_CAMERA_FIELD_RESOLUTION) {
        int width = 0, height = 0;
        if (!ctx->orchestrator.getResolution(&width, &height)) {
            bps::setError(h, BPS_ERR_DEVICE, "BPS", "bpsSetCameraParamsV2: resolution query failed");
            return BPS_ERR_DEVICE;
        }
        if (width != params->width || height != params->height) {
            bps::setError(h, BPS_ERR_UNSUPPORTED, "BPS", "bpsSetCameraParamsV2: resolution change is not exposed");
            return BPS_ERR_UNSUPPORTED;
        }
        next.appliedFields |= BPS_CAMERA_FIELD_RESOLUTION;
    }
    if (next.appliedFields & BPS_CAMERA_FIELD_EXPOSURE) next.exposureUs = params->exposureUs;
    if (next.appliedFields & BPS_CAMERA_FIELD_GAIN) next.gainDb = params->gainDb;
    if (next.appliedFields & BPS_CAMERA_FIELD_TRIGGER_SOURCE) next.triggerSource = params->triggerSource;
    if (next.appliedFields & BPS_CAMERA_FIELD_TRIGGER_ACTIVATION) next.triggerActivation = params->triggerActivation;
    if (next.appliedFields & BPS_CAMERA_FIELD_CAPTURE_MODE) next.captureMode = params->captureMode;
    if (next.appliedFields & BPS_CAMERA_FIELD_RESOLUTION) {
        next.width = params->width;
        next.height = params->height;
    }
    next.capabilities = ctx->cameraParams.capabilities;
    ctx->cameraParams = next;
    {
        std::lock_guard<std::mutex> lock(ctx->snapshotMutex);
        ctx->deviceSnapshot.cameraTriggerSource = next.triggerSource;
        ctx->deviceSnapshot.cameraTriggerActivation = next.triggerActivation;
        ctx->deviceSnapshot.cameraWidth = next.width;
        ctx->deviceSnapshot.cameraHeight = next.height;
    }
    bps::logMessage(2, "BPS", h, 0, ctx->generation.load(),
                    "bpsSetCameraParamsV2", 0, BPS_OK, "camera parameters applied");
    return BPS_OK;

    BPS_API_CATCH_INT(h, "bpsSetCameraParamsV2")
}

int bpsGetCameraParamsV2(BpsHandle h, BpsCameraParams* params)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsGetCameraParamsV2")
    if (!validStructSize(params, sizeof(BpsCameraParams))) {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsGetCameraParamsV2: invalid params/structSize");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    BpsCameraParams result = ctx->cameraParams;
    if (result.validFields & (BPS_CAMERA_FIELD_EXPOSURE | BPS_CAMERA_FIELD_GAIN)) {
        ctx->orchestrator.getCameraParams(&result.exposureUs, &result.gainDb);
    }
    int width = 0, height = 0;
    if (ctx->orchestrator.getResolution(&width, &height)) {
        result.width = width;
        result.height = height;
    }
    result.structSize = sizeof(result);
    *params = result;
    return BPS_OK;

    BPS_API_CATCH_INT(h, "bpsGetCameraParamsV2")
}

int bpsSetProjectorParamsV2(BpsHandle h, const BpsProjectorParams* params)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsSetProjectorParamsV2")
    std::string validation;
    const int validationRc = bps::contract::validateProjectorParams(
        params, !(ctx->running.load() || ctx->pipeline), validation);
    if (validationRc != BPS_OK) {
        bps::setError(h, validationRc, "BPS", "bpsSetProjectorParamsV2: " + validation);
        return validationRc;
    }
    const uint32_t immediate = bps::contract::kProjectorImmediateFields;
    BpsProjectorParams next = ctx->projectorParams;
    next.validFields = params->validFields;
    next.appliedFields = 0;
    std::string err;
    if (params->validFields & immediate) {
        int r = (params->validFields & BPS_PROJECTOR_FIELD_LED_R) ? params->ledCurrent[0] : next.ledCurrent[0];
        int g = (params->validFields & BPS_PROJECTOR_FIELD_LED_G) ? params->ledCurrent[1] : next.ledCurrent[1];
        int b = (params->validFields & BPS_PROJECTOR_FIELD_LED_B) ? params->ledCurrent[2] : next.ledCurrent[2];
        if (!ctx->orchestrator.setProjectorLed(r, g, b, err)) {
            bps::setError(h, BPS_ERR_DEVICE, "BPS", err);
            return BPS_ERR_DEVICE;
        }
        next.appliedFields |= params->validFields & (BPS_PROJECTOR_FIELD_LED_R | BPS_PROJECTOR_FIELD_LED_G | BPS_PROJECTOR_FIELD_LED_B);
        if (params->validFields & BPS_PROJECTOR_FIELD_BRIGHTNESS) {
            if (!ctx->orchestrator.setProjectorBrightness(params->ledBrightnessPercent, err)) {
                bps::setError(h, BPS_ERR_DEVICE, "BPS", err);
                return BPS_ERR_DEVICE;
            }
            next.appliedFields |= BPS_PROJECTOR_FIELD_BRIGHTNESS;
        }
    }
    const uint32_t runtimeMask = BPS_PROJECTOR_FIELD_PATTERN | BPS_PROJECTOR_FIELD_EXPOSURE
        | BPS_PROJECTOR_FIELD_TRIGGER_SOURCE | BPS_PROJECTOR_FIELD_TRIGGER_ACTIVATION;
    if (params->validFields & runtimeMask) {
        const int exposure = (params->validFields & BPS_PROJECTOR_FIELD_EXPOSURE)
            ? params->exposureUs : next.exposureUs;
        const int source = (params->validFields & BPS_PROJECTOR_FIELD_TRIGGER_SOURCE)
            ? params->triggerSource : next.triggerSource;
        const int activation = (params->validFields & BPS_PROJECTOR_FIELD_TRIGGER_ACTIVATION)
            ? params->triggerActivation : next.triggerActivation;
        ctx->orchestrator.setProjectorRuntime(
            (params->validFields & BPS_PROJECTOR_FIELD_PATTERN) ? params->patternIndex : next.patternIndex,
            exposure, exposure, source, activation);
        next.appliedFields |= params->validFields & runtimeMask;
    }
    for (int i = 0; i < 3; ++i) {
        if (next.appliedFields & (BPS_PROJECTOR_FIELD_LED_R << i)) next.ledCurrent[i] = params->ledCurrent[i];
    }
    if (next.appliedFields & BPS_PROJECTOR_FIELD_BRIGHTNESS) next.ledBrightnessPercent = params->ledBrightnessPercent;
    if (next.appliedFields & BPS_PROJECTOR_FIELD_PATTERN) next.patternIndex = params->patternIndex;
    if (next.appliedFields & BPS_PROJECTOR_FIELD_EXPOSURE) {
        next.exposureUs = params->exposureUs;
        next.framePeriodUs = next.exposureUs;
    }
    if (next.appliedFields & BPS_PROJECTOR_FIELD_TRIGGER_SOURCE) next.triggerSource = params->triggerSource;
    if (next.appliedFields & BPS_PROJECTOR_FIELD_TRIGGER_ACTIVATION) next.triggerActivation = params->triggerActivation;
    next.capabilities = ctx->projectorParams.capabilities;
    ctx->projectorParams = next;
    {
        std::lock_guard<std::mutex> lock(ctx->snapshotMutex);
        ctx->deviceSnapshot.projectorTriggerSource = next.triggerSource;
        ctx->deviceSnapshot.projectorTriggerActivation = next.triggerActivation;
    }
    bps::logMessage(2, "BPS", h, 0, ctx->generation.load(),
                    "bpsSetProjectorParamsV2", 0, BPS_OK, "projector parameters applied");
    return BPS_OK;

    BPS_API_CATCH_INT(h, "bpsSetProjectorParamsV2")
}

int bpsGetProjectorParamsV2(BpsHandle h, BpsProjectorParams* params)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsGetProjectorParamsV2")
    if (!validStructSize(params, sizeof(BpsProjectorParams))) {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsGetProjectorParamsV2: invalid params/structSize");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    BpsProjectorParams result = ctx->projectorParams;
    ctx->orchestrator.getProjectorLed(&result.ledCurrent[0], &result.ledCurrent[1], &result.ledCurrent[2]);
    result.playbackState = bpsGetProjectorStateV2(h);
    result.structSize = sizeof(result);
    *params = result;
    return BPS_OK;

    BPS_API_CATCH_INT(h, "bpsGetProjectorParamsV2")
}

int bpsGetProjectorStateV2(BpsHandle h)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsGetProjectorStateV2")
    const int raw = ctx->orchestrator.patternDisplayState();
    if (raw < 0) return BPS_PROJECTOR_STATE_QUERY_FAILED;
    return raw == 2 ? BPS_PROJECTOR_STATE_PLAYING : BPS_PROJECTOR_STATE_STOPPED;

    BPS_API_CATCH_INT(h, "bpsGetProjectorStateV2")
}

int bpsSetCameraParams(BpsHandle h, float exposureUs, float gainDb)
{
    BPS_API_TRY
    BpsCameraParams params{};
    params.structSize = sizeof(params);
    params.validFields = 0;
    if (exposureUs > 0.0f) params.validFields |= BPS_CAMERA_FIELD_EXPOSURE;
    if (gainDb > 0.0f) params.validFields |= BPS_CAMERA_FIELD_GAIN;
    params.exposureUs = exposureUs;
    params.gainDb = gainDb;
    return bpsSetCameraParamsV2(h, &params);

    BPS_API_CATCH_INT(h, "bpsSetCameraParams")
}

int bpsGetCameraParams(BpsHandle h, float* exposureUs, float* gainDb)
{
    BPS_API_TRY
    BpsCameraParams params{};
    params.structSize = sizeof(params);
    const int rc = bpsGetCameraParamsV2(h, &params);
    if (rc == BPS_OK) {
        if (exposureUs) *exposureUs = params.exposureUs;
        if (gainDb) *gainDb = params.gainDb;
    }
    return rc;

    BPS_API_CATCH_INT(h, "bpsGetCameraParams")
}

int bpsGetCameraResolution(BpsHandle h, int* width, int* height)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsGetCameraResolution")
    if (!ctx->orchestrator.getResolution(width, height)) {
        bps::setError(h, BPS_ERR_DEVICE, "BPS", "bpsGetCameraResolution: query failed");
        return BPS_ERR_DEVICE;
    }
    return 0;

    BPS_API_CATCH_INT(h, "bpsGetCameraResolution")
}

int bpsSetProjectorParams(BpsHandle h, int ledCurrent, int projTag,
                          int exposureUs, int trigger)
{
    BPS_API_TRY
    BpsProjectorParams params{};
    params.structSize = sizeof(params);
    if (ledCurrent > 0) {
        params.validFields |= BPS_PROJECTOR_FIELD_LED_R | BPS_PROJECTOR_FIELD_LED_G | BPS_PROJECTOR_FIELD_LED_B;
        params.ledCurrent[0] = params.ledCurrent[1] = params.ledCurrent[2] = ledCurrent;
    }
    if (projTag > 0) params.validFields |= BPS_PROJECTOR_FIELD_PATTERN;
    if (exposureUs > 0) params.validFields |= BPS_PROJECTOR_FIELD_EXPOSURE;
    if (trigger >= 0) params.validFields |= BPS_PROJECTOR_FIELD_TRIGGER_SOURCE;
    params.patternIndex = projTag;
    params.exposureUs = exposureUs;
    params.triggerSource = trigger == 0 ? BPS_PROJECTOR_TRIGGER_INTERNAL : BPS_PROJECTOR_TRIGGER_EXTERNAL;
    params.triggerActivation = trigger == 2 ? BPS_TRIG_ACTIVATION_FALLING : BPS_TRIG_ACTIVATION_RISING;
    return bpsSetProjectorParamsV2(h, &params);

    BPS_API_CATCH_INT(h, "bpsSetProjectorParams")
}

int bpsGetProjectorState(BpsHandle h)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsGetProjectorState")
    return ctx->orchestrator.patternDisplayState();

    BPS_API_CATCH_INT(h, "bpsGetProjectorState")
}

// ─────────────────────────────────────────────
// 批次 / 暂停 / 恢复
// ─────────────────────────────────────────────

int bpsSetFramesPerBatch(BpsHandle h, int framesPerBatch)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsSetFramesPerBatch")
    if (framesPerBatch <= 0) {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsSetFramesPerBatch: framesPerBatch must be > 0");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if (ctx->running.load() || ctx->pipeline) {
        bps::setError(h, BPS_ERR_BUSY, "BPS", "bpsSetFramesPerBatch: cannot change while running");
        return BPS_ERR_BUSY;
    }
    ctx->orchestrator.setFramesPerBatch(framesPerBatch);
    return 0;

    BPS_API_CATCH_INT(h, "bpsSetFramesPerBatch")
}

int bpsPauseRecon(BpsHandle h)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsPauseRecon")
    if (ctx->mode != BPS_MODE_ONLINE) {
        bps::setError(h, BPS_ERR_BUSY, "BPS", "bpsPauseRecon: only ONLINE mode can be paused");
        return BPS_ERR_BUSY;
    }
    if (!ctx->pipeline || !ctx->running.load()) {
        bps::setError(h, BPS_ERR_BUSY, "BPS", "bpsPauseRecon: not running");
        return BPS_ERR_BUSY;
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

    BPS_API_CATCH_INT(h, "bpsPauseRecon")
}

int bpsResumeRecon(BpsHandle h)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsResumeRecon")
    if (!ctx->paused.load()) {
        return 0;
    }
    if (!ctx->pipeline) {
        bps::setError(h, BPS_ERR_BUSY, "BPS", "bpsResumeRecon: no pipeline");
        return BPS_ERR_BUSY;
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
        bps::setError(h, BPS_ERR_RECON, "BPS", "bpsResumeRecon: restart failed: " + std::string(bps::getError(h)));
        return BPS_ERR_RECON;
    }
    ctx->callbacks.emitStatus(h, BPS_STATUS_RECON_RESUMED,
                              "recon resumed (pipeline restarted)");
    return 0;

    BPS_API_CATCH_INT(h, "bpsResumeRecon")
}

int bpsIsReconPaused(BpsHandle h)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsIsReconPaused")
    return ctx->paused.load() ? 1 : 0;

    BPS_API_CATCH_INT(h, "bpsIsReconPaused")
}

// ─────────────────────────────────────────────
// 预览
// ─────────────────────────────────────────────

int bpsRegisterFrameCallback(BpsHandle h, BpsFrameCallback cb, void* userData)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsRegisterFrameCallback")
    const int id = ctx->callbacks.addFrame(cb, userData);
    if (id < 0) {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsRegisterFrameCallback: cb is NULL");
    }
    return id;

    BPS_API_CATCH_INT(h, "bpsRegisterFrameCallback")
}

int bpsUnregisterFrameCallback(BpsHandle h, int subscriptionId)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsUnregisterFrameCallback")
    if (!ctx->callbacks.removeFrame(subscriptionId)) {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsUnregisterFrameCallback: subscription id not found");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    return 0;

    BPS_API_CATCH_INT(h, "bpsUnregisterFrameCallback")
}

int bpsStartPreview(BpsHandle h)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsStartPreview")
    if (ctx->running.load() || ctx->pipeline) {
        bps::setError(h, BPS_ERR_BUSY, "BPS", "bpsStartPreview: reconstruction is active");
        return BPS_ERR_BUSY;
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
        bps::setError(h, BPS_ERR_DEVICE, "BPS", "bpsStartPreview: " + err);
        return BPS_ERR_DEVICE;
    }
    ctx->previewing = true;
    return 0;

    BPS_API_CATCH_INT(h, "bpsStartPreview")
}

int bpsStopPreview(BpsHandle h)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsStopPreview")
    if (!ctx->previewing) {
        return 0;
    }
    ctx->orchestrator.stopPreview();
    ctx->previewing = false;
    return 0;

    BPS_API_CATCH_INT(h, "bpsStopPreview")
}

int bpsIsPreviewing(BpsHandle h)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsIsPreviewing")
    return ctx->previewing ? 1 : 0;

    BPS_API_CATCH_INT(h, "bpsIsPreviewing")
}

// ─────────────────────────────────────────────
// 统计
// ─────────────────────────────────────────────

int bpsGetStats(BpsHandle h, double* fps, int* pointCount,
                long long* batches, long long* droppedBatches)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsGetStats")
    if (fps) { *fps = ctx->stats.fps.load(); }
    if (pointCount) { *pointCount = ctx->stats.pointCount.load(); }
    if (batches) { *batches = ctx->stats.batches.load(); }
    if (droppedBatches) {
        *droppedBatches = ctx->sourceRaw ? ctx->sourceRaw->discardCount() : 0;
    }
    return 0;

    BPS_API_CATCH_INT(h, "bpsGetStats")
}

int bpsGetStatsV2(BpsHandle h, BpsStatsSnapshot* out)
{
    BPS_API_TRY
    BPS_REQUIRE_SESSION(h, "bpsGetStatsV2")
    if (!out || out->structSize != sizeof(BpsStatsSnapshot)) {
        bps::setError(h, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsGetStatsV2: invalid output/size");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    out->fps = ctx->stats.fps.load();
    out->pointCount = ctx->stats.pointCount.load();
    out->projectorState = bpsGetProjectorStateV2(h);
    out->reconRunning = ctx->running.load() ? 1 : 0;
    out->previewing = ctx->previewing ? 1 : 0;
    out->batches = ctx->stats.batches.load();
    out->droppedBatches = ctx->sourceRaw ? ctx->sourceRaw->discardCount() : 0;
    {
        std::lock_guard<std::mutex> lock(ctx->cloudMutex);
        out->latestSequence = ctx->latestCloudSequence;
    }
    out->lastBatchIntervalMs = ctx->stats.lastBatchIntervalMs.load();
    out->lastCloudLatencyMs = ctx->stats.lastCloudLatencyMs.load();
    out->lastCaptureMs = ctx->stats.lastCaptureMs.load();
    return BPS_OK;

    BPS_API_CATCH_INT(h, "bpsGetStatsV2")
}

} // extern "C"
