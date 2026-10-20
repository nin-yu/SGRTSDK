/**
 * @file kv_api.cpp
 * @brief KvProcessing.dll 的 C 外壳实现。
 *
 * 设计要点：
 *  - 不透明句柄 KvHandle 内部持有一个 KvCircleDetector 实例；C++ 类型不出现在导出面
 *  - 帧零拷贝：用 cv::Mat(rows, cols, type, data, step) 在调用方 buffer 上包一层视图，
 *    DLL 不接管所有权、不保存指针（对齐 sdk_integration_plan.md §3.2）
 *  - 每个导出函数 try/catch 包裹，任何异常转 TT_ERR_INTERNAL（§7 强制要求）
 *  - 不读 ConfigManager 或任何进程单例；配置只经 kv_configure() 注入（§3.3）
 */

#define TT_SDK_EXPORTS

#include "kv_api.h"
#include "kv_circle_detector.h"

#include <opencv2/core.hpp>

namespace {

/// 不透明句柄：C++ 实现细节全部藏在这里
struct KvHandle
{
    KvCircleDetector det;
    KvConfig         cfg {};
    bool             configured = false;
};

/// 算法状态 → C 枚举
int32_t toKvState(KvCircleDetector::State s)
{
    switch (s) {
    case KvCircleDetector::State::Idle:     return KV_STATE_IDLE;
    case KvCircleDetector::State::Tracking: return KV_STATE_TRACKING;
    case KvCircleDetector::State::Lost:     return KV_STATE_LOST;
    }
    return KV_STATE_IDLE;
}

/// C 像素格式 → OpenCV 类型
bool toCvType(int32_t pixelFormat, int &cvType)
{
    switch (pixelFormat) {
    case KV_PIX_GRAY8:  cvType = CV_8UC1;  return true;
    case KV_PIX_GRAY16: cvType = CV_16UC1; return true;
    case KV_PIX_BGR8:   cvType = CV_8UC3;  return true;
    case KV_PIX_BGRA8:  cvType = CV_8UC4;  return true;
    default:                                  return false;
    }
}

void clearResult(KvDetectResult *out)
{
    if (!out) return;
    out->valid          = 0;
    out->state          = KV_STATE_IDLE;
    out->centerX        = 0.0f;
    out->centerY        = 0.0f;
    out->radius         = 0;
    out->mmPerPixel     = 0.0;
    out->displacementMm = 0.0;
    out->confidence     = 0.0;
    out->toFullScale    = 1.0;
    out->frame          = KV_FRAME_DOWNSCALED;
    out->reserved       = 0;
}

} // namespace

extern "C" {

int32_t TT_SDK_CALL kv_abi_version(void)
{
    return TT_KV_ABI_VERSION;
}

void* TT_SDK_CALL kv_create(void)
{
    try {
        return new KvHandle();
    } catch (...) {
        return nullptr;
    }
}

int32_t TT_SDK_CALL kv_config_default(KvConfig* out)
{
    if (!out) return TT_ERR_INVALID_ARG;
    try {
        // 取算法侧默认值，保证与进程内实现同源（避免两处默认值漂移）
        const KvCircleDetector::Params d;
        out->windowLevel            = d.windowLevel;
        out->windowWidth            = d.windowWidth;
        out->downscale              = d.downscale;
        out->houghDp                = d.houghDp;
        out->houghMinDist           = d.houghMinDist;
        out->houghParam1            = d.houghParam1;
        out->houghParam2            = d.houghParam2;
        out->houghMinRadius         = d.houghMinRadius;
        out->houghMaxRadius         = d.houghMaxRadius;
        out->templateMatchThreshold = d.templateMatchThreshold;
        out->markerDiameterMm       = d.markerDiameterMm;
        return TT_OK;
    } catch (...) {
        return TT_ERR_INTERNAL;
    }
}

int32_t TT_SDK_CALL kv_configure(void* h, const KvConfig* cfg)
{
    if (!h)   return TT_ERR_INVALID_HANDLE;
    if (!cfg) return TT_ERR_INVALID_ARG;

    auto* k = static_cast<KvHandle*>(h);
    try {
        // 明显非法的参数在下发前拦掉（downscale 为 0/负会让降采样除零）
        if (cfg->downscale <= 0.0)          return TT_ERR_INVALID_ARG;
        if (cfg->windowWidth <= 0)          return TT_ERR_INVALID_ARG;
        if (cfg->houghMaxRadius < cfg->houghMinRadius) return TT_ERR_INVALID_ARG;

        KvCircleDetector::Params p;
        p.windowLevel            = cfg->windowLevel;
        p.windowWidth            = cfg->windowWidth;
        p.downscale              = cfg->downscale;
        p.houghDp                = cfg->houghDp;
        p.houghMinDist           = cfg->houghMinDist;
        p.houghParam1            = cfg->houghParam1;
        p.houghParam2            = cfg->houghParam2;
        p.houghMinRadius         = cfg->houghMinRadius;
        p.houghMaxRadius         = cfg->houghMaxRadius;
        p.templateMatchThreshold = cfg->templateMatchThreshold;
        p.markerDiameterMm       = cfg->markerDiameterMm;

        k->det.setParams(p);
        k->cfg        = *cfg;
        k->configured = true;
        return TT_OK;
    } catch (...) {
        return TT_ERR_INTERNAL;
    }
}

void TT_SDK_CALL kv_reset(void* h)
{
    if (!h) return;
    try {
        static_cast<KvHandle*>(h)->det.reset();
    } catch (...) {
        // reset 失败无补救手段，静默（状态仍可用）
    }
}

int32_t TT_SDK_CALL kv_process(void* h,
                               const uint8_t* data,
                               int32_t width, int32_t height,
                               int32_t stride, int32_t pixelFormat,
                               int64_t timestampMs,
                               KvDetectResult* out)
{
    (void)timestampMs;   // 入参保留以固定签名；DLL 不据此做业务判断（§3.2）

    if (!h)      return TT_ERR_INVALID_HANDLE;
    if (!data)   return TT_ERR_INVALID_ARG;
    if (!out)    return TT_ERR_INVALID_ARG;
    if (width <= 0 || height <= 0) return TT_ERR_INVALID_ARG;

    auto* k = static_cast<KvHandle*>(h);
    if (!k->configured) return TT_ERR_NOT_CONFIGURED;

    int cvType = 0;
    if (!toCvType(pixelFormat, cvType)) return TT_ERR_UNSUPPORTED_FORMAT;

    const int elemSize = static_cast<int>(CV_ELEM_SIZE(cvType));
    if (stride <= 0) stride = width * elemSize;          // 0 = 紧凑排列
    if (stride < width * elemSize) return TT_ERR_INVALID_ARG;  // 跨距小于一行，非法

    try {
        clearResult(out);

        // 零拷贝视图：不接管所有权、不保存指针，process() 内部只读该帧
        const cv::Mat frame(height, width, cvType,
                            const_cast<uint8_t*>(data),
                            static_cast<size_t>(stride));

        const KvCircleDetector::Result r = k->det.process(frame);

        out->valid          = r.valid ? 1 : 0;
        out->state          = toKvState(r.state);
        out->centerX        = r.center.x;
        out->centerY        = r.center.y;
        out->radius         = r.radius;
        out->mmPerPixel     = r.mmPerPixel;
        out->displacementMm = r.displacementMm;
        out->confidence     = r.confidence;
        out->toFullScale    = 1.0 / k->cfg.downscale;
        out->frame          = KV_FRAME_DOWNSCALED;
        out->reserved       = 0;
        return TT_OK;
    } catch (...) {
        clearResult(out);
        return TT_ERR_INTERNAL;
    }
}

void TT_SDK_CALL kv_destroy(void* h)
{
    if (!h) return;
    try {
        delete static_cast<KvHandle*>(h);
    } catch (...) {
        // 析构异常无处上报，吞掉（不得跨 C 边界抛出）
    }
}

} // extern "C"
