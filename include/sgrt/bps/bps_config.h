#pragma once

// ============================================================
// BPSSDK 配置结构体 —— 纯 POD，C 与 C++ 均可包含
//
// 设计约束：本文件不得包含 Qt / OpenCV / PCL 任何头文件。
// 跨边界字段一律使用定长 char 数组（不用 char**），
// 与 CameraControlDLL 的 CC_DeviceInfo 保持同一范式。
// ============================================================

#include <stdint.h>

#define BPS_MAX_SERIAL_LEN 64
#define BPS_MAX_NAME_LEN   64
#define BPS_MAX_TRIG_LEN   16
#define BPS_MAX_PATH_LEN   512

/// 相机设备信息（枚举结果；ABI 2 追加连接与分辨率快照）
typedef struct BpsDeviceInfo {
    int  vendor;                          ///< 0=Unknown, 1=IMV, 2=Hikvision
    char vendorName[BPS_MAX_NAME_LEN];
    char serialNumber[BPS_MAX_SERIAL_LEN];
    char modelName[BPS_MAX_NAME_LEN];
    char ipAddress[48];
    int  interfaceType;                   ///< 0=Unknown, 1=GigE, 2=USB3
    int  connected;                       ///< 1=已连接
    int  width;                           ///< 当前分辨率；未知为 0
    int  height;
} BpsDeviceInfo;

/// 设备配置（bpsCreate 入参；旧字段保持顺序，ABI 2 字段仅在 validFields 指定时生效）
typedef struct BpsDeviceConfig {
    char  cameraSerialNumber[BPS_MAX_SERIAL_LEN];     ///< 必填，禁止用索引号
    char  projectorSerialNumber[BPS_MAX_SERIAL_LEN];  ///< 必填
    char  hwTriggerSource[BPS_MAX_TRIG_LEN];          ///< "Line0"/"Line1"；留空则由 Capability 反推
    int   framesPerBatch;                             ///< 每批帧数；<=0 取默认 9（GC+PS）
    int   projectorPatternIndex;                      ///< projTag，见 dlp4500 规则 §9
    int   projectorTrigger;                           ///< 旧语义：0=内触发 1=外触发上升沿 2=外触发下降沿
    int   exposureUs;                                 ///< 投影仪曝光 = FramePeriod（μs）
    float cameraExposureUs;                           ///< <=0 表示不设置
    float cameraGain;                                 ///< <=0 表示不设置
    int   ledCurrent;                                 ///< 旧字段：1-255 按 R/G/B 同值设置，<=0 不设置
    uint32_t validFields;                             ///< BPS_CONFIG_FIELD_*；0=仅使用旧字段
    int cameraTriggerSource;                          ///< BPS_TRIG_SOURCE_*
    int cameraTriggerActivation;                      ///< BPS_TRIG_ACTIVATION_*
    int cameraCaptureMode;                            ///< BPS_CAPTURE_MODE_*
    int projectorTriggerSource;                       ///< BPS_PROJECTOR_TRIGGER_*
    int projectorTriggerActivation;                   ///< BPS_TRIG_ACTIVATION_*
    int ledCurrentR;                                  ///< 0-255 寄存器值
    int ledCurrentG;
    int ledCurrentB;
    int ledBrightnessPercent;                         ///< 0-100；仅在指定时生效
} BpsDeviceConfig;

#define BPS_CONFIG_CAMERA_TRIGGER_SOURCE (1u << 0)
#define BPS_CONFIG_CAMERA_TRIG_ACTIVATION (1u << 1)
#define BPS_CONFIG_CAMERA_CAPTURE_MODE (1u << 2)
#define BPS_CONFIG_PROJECTOR_TRIGGER_SOURCE (1u << 3)
#define BPS_CONFIG_PROJECTOR_TRIG_ACTIVATION (1u << 4)
#define BPS_CONFIG_LED_R (1u << 5)
#define BPS_CONFIG_LED_G (1u << 6)
#define BPS_CONFIG_LED_B (1u << 7)
#define BPS_CONFIG_LED_BRIGHTNESS (1u << 8)

/// 重建参数（bpsSetReconParams 入参；字段语义同 ReconDLL 的 ReconParamsC）
typedef struct BpsReconParams {
    int    method;                ///< 0=GrayCode+PhaseShift, 1=MultiFreqHeterodyne；<0 用引擎默认
    int    device;                ///< 0=CPU, 1=GPU(CUDA)
    int    nGrayCode;             ///< 格雷码位数；<=0 用默认 5
    int    nPhaseShift;           ///< 相移步数；<=0 用默认 4
    int    projFrequency;         ///< 投影仪频率；<=0 用默认 16
    int    lowFrequency;          ///< 外差低频条纹数；<=0 用默认 1
    double modulationThreshold;   ///< <=0 用默认 70.0
    double minDepth;              ///< mm；<=0 用默认 200
    double maxDepth;              ///< mm；<=0 用默认 2000
    int    cloudOutputDecimate;   ///< <=1 输出全量；>1 时每 N 点取 1 点后回调
} BpsReconParams;

/// 投影仪设备信息（ABI 2 追加型号、固件与能力位）
typedef struct BpsProjectorInfo {
    char serialNumber[BPS_MAX_SERIAL_LEN];
    int  connected;
    char modelName[BPS_MAX_NAME_LEN];
    char firmwareVersion[BPS_MAX_NAME_LEN];
    uint32_t capabilities;
} BpsProjectorInfo;

#define BPS_TRIG_SOURCE_UNKNOWN 0
#define BPS_TRIG_SOURCE_SOFTWARE 1
#define BPS_TRIG_SOURCE_LINE0 2
#define BPS_TRIG_SOURCE_LINE1 3
#define BPS_TRIG_SOURCE_LINE2 4
#define BPS_TRIG_SOURCE_LINE3 5

#define BPS_TRIG_ACTIVATION_UNKNOWN 0
#define BPS_TRIG_ACTIVATION_RISING 1
#define BPS_TRIG_ACTIVATION_FALLING 2
#define BPS_TRIG_ACTIVATION_BOTH 3

#define BPS_CAPTURE_MODE_CONTINUOUS 0
#define BPS_CAPTURE_MODE_SOFTWARE 1
#define BPS_CAPTURE_MODE_HARDWARE 2

#define BPS_PROJECTOR_TRIGGER_INTERNAL 0
#define BPS_PROJECTOR_TRIGGER_EXTERNAL 1

#define BPS_PROJECTOR_STATE_STOPPED 0
#define BPS_PROJECTOR_STATE_PLAYING 1
#define BPS_PROJECTOR_STATE_QUERY_FAILED (-1)

#define BPS_CAMERA_FIELD_EXPOSURE (1u << 0)
#define BPS_CAMERA_FIELD_GAIN (1u << 1)
#define BPS_CAMERA_FIELD_TRIGGER_SOURCE (1u << 2)
#define BPS_CAMERA_FIELD_TRIGGER_ACTIVATION (1u << 3)
#define BPS_CAMERA_FIELD_CAPTURE_MODE (1u << 4)
#define BPS_CAMERA_FIELD_RESOLUTION (1u << 5)
#define BPS_CAMERA_FIELD_PIXEL_FORMAT (1u << 6)
#define BPS_CAMERA_FIELD_FRAME_RATE (1u << 7)
#define BPS_CAMERA_FIELD_ROI (1u << 8)
#define BPS_CAMERA_FIELD_BINNING (1u << 9)
#define BPS_CAMERA_FIELD_TRIGGER_DELAY (1u << 10)
#define BPS_CAMERA_FIELD_PACKET_SIZE (1u << 11)
#define BPS_CAMERA_FIELD_FRAME_TIMEOUT (1u << 12)
#define BPS_DEVICE_CAP_CALIBRATION_SN (1u << 0)
#define BPS_CAMERA_CAP_HW_READBACK (1u << 31)

/// 相机参数快照。validFields 指定写入字段；appliedFields 返回实际成功应用字段。
typedef struct BpsCameraParams {
    uint32_t structSize;
    uint32_t validFields;
    uint32_t appliedFields;
    uint32_t capabilities;
    float exposureUs;
    float gainDb;
    int triggerSource;
    int triggerActivation;
    int captureMode;
    int width;
    int height;
    int pixelFormat;
    double frameRate;
    int roiX;
    int roiY;
    int roiWidth;
    int roiHeight;
    int binning;
    double triggerDelayUs;
    int packetSize;
    int frameTimeoutMs;
} BpsCameraParams;

#define BPS_PROJECTOR_FIELD_LED_R (1u << 0)
#define BPS_PROJECTOR_FIELD_LED_G (1u << 1)
#define BPS_PROJECTOR_FIELD_LED_B (1u << 2)
#define BPS_PROJECTOR_FIELD_BRIGHTNESS (1u << 3)
#define BPS_PROJECTOR_FIELD_PATTERN (1u << 4)
#define BPS_PROJECTOR_FIELD_EXPOSURE (1u << 5)
#define BPS_PROJECTOR_FIELD_FRAME_PERIOD (1u << 6)
#define BPS_PROJECTOR_FIELD_TRIGGER_SOURCE (1u << 7)
#define BPS_PROJECTOR_FIELD_TRIGGER_ACTIVATION (1u << 8)
#define BPS_PROJECTOR_CAP_HW_READBACK (1u << 31)

/// 投影仪参数快照。未提供硬件 get 的字段返回最近成功应用值。
typedef struct BpsProjectorParams {
    uint32_t structSize;
    uint32_t validFields;
    uint32_t appliedFields;
    uint32_t capabilities;
    int ledCurrent[3];
    int ledBrightnessPercent;
    int patternIndex;
    int exposureUs;
    int framePeriodUs;
    int triggerSource;
    int triggerActivation;
    int playbackState;
} BpsProjectorParams;

/// 会话设备快照；bpsCreate 时缓存，不触发二次枚举。
typedef struct BpsDeviceSnapshot {
    uint32_t structSize;
    BpsDeviceInfo camera;
    BpsProjectorInfo projector;
    int cameraWidth;
    int cameraHeight;
    int cameraTriggerSource;
    int cameraTriggerActivation;
    int projectorTriggerSource;
    int projectorTriggerActivation;
    char calibrationPath[BPS_MAX_PATH_LEN];
    int64_t calibrationMtimeMs;
    char calibrationSerialNumber[BPS_MAX_SERIAL_LEN];
    uint32_t capabilities;
} BpsDeviceSnapshot;

/// 调用者持有的点云缓冲；SDK 只写入 capacity 范围内的 xyz。
typedef struct BpsCloudBuffer {
    uint32_t structSize;
    float* xyz;
    int capacity;
    int count;
    double fps;
    long long sequence;
} BpsCloudBuffer;

/// 最近一次错误。错误按“调用线程 + 会话句柄”隔离；device 为相机 SN。
typedef struct BpsErrorInfo {
    int32_t code;
    char module[32];
    char context[256];
    char device[BPS_MAX_SERIAL_LEN];
} BpsErrorInfo;

typedef struct BpsHealthStatus {
    uint32_t structSize;
    int deviceOpen;
    int projectorReady;
    int eventLoopOk;
    int calibrationLoaded;
    int reconRunning;
    int previewing;
    int projectorState;
    char message[256];
} BpsHealthStatus;

/// 统计快照；耗时单位为毫秒，计数为累计值。
typedef struct BpsStatsSnapshot {
    uint32_t structSize;
    double fps;
    int pointCount;
    int projectorState;
    int reconRunning;
    int previewing;
    long long batches;
    long long droppedBatches;
    long long latestSequence;
    double lastBatchIntervalMs;
    double lastCloudLatencyMs;
    double lastCaptureMs;
} BpsStatsSnapshot;

#define BPS_OK 0
#define BPS_ERR_INVALID_ARGUMENT (-1)
#define BPS_ERR_INVALID_HANDLE (-2)
#define BPS_ERR_UNSUPPORTED (-3)
#define BPS_ERR_BUSY (-4)
#define BPS_ERR_TIMEOUT (-5)
#define BPS_ERR_CANCELLED (-6)
#define BPS_ERR_DEVICE (-7)
#define BPS_ERR_RECON (-8)
#define BPS_ERR_CALIBRATION (-9)
#define BPS_ERR_INTERNAL (-10)

/// 重建模式（bpsStartRecon 的 mode 参数）
#define BPS_MODE_ONESHOT 0
#define BPS_MODE_ONLINE  1
/// 单次重建，但丢弃首批（外差法启动瞬态）；行为与 TwoShot 的第二次一致
#define BPS_MODE_ONESHOT_SKIP_FIRST 2

// ============================================================
// 状态回调 code 分段（正值；同步 API 负返回码见上方 BPS_ERR_*）
// ============================================================
#define BPS_STATUS_RECON_STARTED   1001
#define BPS_STATUS_RECON_STOPPED   1002
#define BPS_STATUS_DEVICE_INFO     1003
#define BPS_STATUS_RECON_PAUSED    1004
#define BPS_STATUS_RECON_RESUMED   1005
#define BPS_STATUS_ONESHOT_DONE    1006

#define BPS_WARN_BATCH_DROPPED     2001
#define BPS_WARN_EMPTY_CLOUD       2002

#define BPS_EVENT_ERROR_DEVICE       3001
#define BPS_EVENT_ERROR_RECON        3002
#define BPS_EVENT_ERROR_PROJECTOR    3003
#define BPS_EVENT_ERROR_CAMERA       3004
#define BPS_EVENT_ERROR_RECON_ABORT  3005
