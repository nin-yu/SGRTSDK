/**
 * @file kv_api.h
 * @brief KvProcessing.dll —— kV 标记球检测/跟踪 SDK 的 C 导出面。
 *
 * 依据：docs/sdk_integration_plan.md §4（导出面）+ docs/perception_layer_rewrite_plan.md §7 (P2)
 *
 * 现状来源：engine/perception/kv_circle_detector.{h,cpp}
 *   —— 已是近乎理想的可 SDK 化单元（无 Qt 依赖、仅 opencv_core/imgproc、
 *      参数已全部外部化为 KvCircleDetector::Params、自带 reset()）。
 *   —— 本文件与 kv_api.cpp 只给它套一层 C 外壳，算法源**直接引用、不复制、不修改**。
 *
 * 不负责的事（sdk_integration_plan.md §1.1）：
 *   - 不接收 TCP / 不开端口 / 不解码 DICOM / 不碰设备 / 不碰界面
 *   - 帧 buffer 由**调用方分配并拥有**，DLL 只读、绝不保存指针
 */
#ifndef TT_KV_API_H
#define TT_KV_API_H

#include "common/triotrack_sdk_common.h"

#pragma pack(push, 8)

/* ──────────────────────────── 配置（POD） ────────────────────────────
 * 取代 ConfigManager 单例：配置只由调用方经 kv_configure() 注入。
 * 默认值见 kv_config_default()，语义与 KvCircleDetector::Params 一一对应。
 */
typedef struct KvConfig {
    int32_t windowLevel;            /* 窗位（默认 800） */
    int32_t windowWidth;            /* 窗宽（默认 500） */
    double  downscale;              /* 降采样比（默认 0.25；1.0 = 不降采样） */
    double  houghDp;                /* 霍夫累加器分辨率倒数 */
    double  houghMinDist;           /* 圆心最小间距（px） */
    double  houghParam1;            /* Canny 高阈值 */
    double  houghParam2;            /* 圆心累加器阈值 */
    int32_t houghMinRadius;         /* 最小半径（px） */
    int32_t houghMaxRadius;         /* 最大半径（px） */
    double  templateMatchThreshold; /* 低于此值判为丢失（默认 0.9） */
    double  markerDiameterMm;       /* 标记球物理直径（mm，默认 12.0） */
} KvConfig;

/* ──────────────────────────── 帧格式 ──────────────────────────── */
typedef enum KvPixelFormat {
    KV_PIX_GRAY8  = 0,
    KV_PIX_GRAY16 = 1,   /* kV 原始图首选格式 */
    KV_PIX_BGR8   = 2,
    KV_PIX_BGRA8  = 3
} KvPixelFormat;

/* ──────────────────────────── 检测状态 ──────────────────────────── */
typedef enum KvState {
    KV_STATE_IDLE     = 0,   /* 尚未定位到标记球（无模板） */
    KV_STATE_TRACKING = 1,   /* 本帧定位/跟踪成功 */
    KV_STATE_LOST     = 2    /* 本帧未找到（保留上次位置，不更新） */
} KvState;

/* ──────────────────────────── 坐标系 ────────────────────────────
 * 与 perception_layer_rewrite_plan.md §4 的 TtCoordFrame 保持同值，
 * 便于将来并入统一契约时无需换算。center/radius 均为**降采样后**图像坐标。
 */
typedef enum KvCoordFrame {
    KV_FRAME_DOWNSCALED = 2
} KvCoordFrame;

/* ──────────────────────────── 单帧检测结果 ────────────────────────────
 * 注意：centerX/centerY/radius 是**降采样图坐标**；要在原图上叠加绘制，
 *       请乘 toFullScale。
 */
typedef struct KvDetectResult {
    int32_t valid;          /* 0/1 —— 本帧是否得到有效标记位置（不用 bool，见 §3.1） */
    int32_t state;          /* KvState */
    float   centerX;        /* 标记中心 X（降采样图坐标） */
    float   centerY;        /* 标记中心 Y（降采样图坐标） */
    int32_t radius;         /* 首帧霍夫圆半径（px，降采样图坐标） */
    double  mmPerPixel;     /* 像素分辨率（mm/px，降采样图坐标） */
    double  displacementMm; /* 相对首帧基准的纵向位移（mm，向下为正） */
    double  confidence;     /* 模板匹配最大相关值（首帧记 1.0） */

    /* ── 契约前置字段：现在就填充，避免日后补统一契约时加字段破坏 ABI ──
     * 依据 perception_layer_rewrite_plan.md §4 与 sdk_integration_plan.md D2。
     */
    double  toFullScale;    /* 降采样坐标 → 原图坐标的换算系数 = 1/downscale */
    int32_t frame;          /* KvCoordFrame */
    int32_t reserved;       /* 显式填充，保持 layout 稳定；恒为 0 */
} KvDetectResult;

#pragma pack(pop)

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief ABI 版本。结构体 layout 变化时会递增；调用方初始化时应比对。
 */
TT_SDK_API int32_t TT_SDK_CALL kv_abi_version(void);

/**
 * @brief 创建实例。不读任何进程全局状态。
 * @return 不透明句柄；失败返回 NULL
 */
TT_SDK_API void* TT_SDK_CALL kv_create(void);

/**
 * @brief 填充一组默认配置（与算法侧默认值同源，避免调用方手填漏项）。
 * @param out 输出配置
 * @return TtStatus
 */
TT_SDK_API int32_t TT_SDK_CALL kv_config_default(KvConfig* out);

/**
 * @brief 注入配置。可重复调用（换场景时无需重建实例）。
 */
TT_SDK_API int32_t TT_SDK_CALL kv_configure(void* h, const KvConfig* cfg);

/**
 * @brief 清空基准/模板，回到 IDLE（保配置）。重新开检测或换场景时调用。
 */
TT_SDK_API void TT_SDK_CALL kv_reset(void* h);

/**
 * @brief 处理一帧。
 *
 * @param data        帧数据首地址，**由调用方分配并拥有**；DLL 只读、不保存指针
 * @param width       宽（像素）
 * @param height      高（像素）
 * @param stride      行字节跨度；传 0 表示紧凑排列（= width × 每像素字节数）
 * @param pixelFormat KvPixelFormat
 * @param timestampMs 调用方统一时基（毫秒）。DLL **不使用**该值做业务判断，
 *                    仅保留入参位置以免日后改签名；详见 sdk_integration_plan.md §3.2
 * @param out         输出结果，由调用方分配
 * @return TtStatus
 */
TT_SDK_API int32_t TT_SDK_CALL kv_process(void* h,
                                         const uint8_t* data,
                                         int32_t width, int32_t height,
                                         int32_t stride, int32_t pixelFormat,
                                         int64_t timestampMs,
                                         KvDetectResult* out);

/**
 * @brief 销毁实例。传 NULL 安全。
 */
TT_SDK_API void TT_SDK_CALL kv_destroy(void* h);

#ifdef __cplusplus
}
#endif

#endif /* TT_KV_API_H */
