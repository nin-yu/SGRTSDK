#pragma once

// ============================================================
// BPSSDK 配置结构体 —— 纯 POD，C 与 C++ 均可包含
//
// 设计约束：本文件不得包含 Qt / OpenCV / PCL 任何头文件。
// 跨边界字段一律使用定长 char 数组（不用 char**），
// 与 CameraControlDLL 的 CC_DeviceInfo 保持同一范式。
// ============================================================

#define BPS_MAX_SERIAL_LEN 64
#define BPS_MAX_NAME_LEN   64
#define BPS_MAX_TRIG_LEN   16

/// 相机设备信息（枚举结果）
typedef struct BpsDeviceInfo {
    int  vendor;                          ///< 0=Unknown, 1=IMV, 2=Hikvision
    char vendorName[BPS_MAX_NAME_LEN];
    char serialNumber[BPS_MAX_SERIAL_LEN];
    char modelName[BPS_MAX_NAME_LEN];
    char ipAddress[48];
    int  interfaceType;                   ///< 0=Unknown, 1=GigE, 2=USB3
} BpsDeviceInfo;

/// 设备配置（bpsCreate 入参）
typedef struct BpsDeviceConfig {
    char  cameraSerialNumber[BPS_MAX_SERIAL_LEN];     ///< 必填，禁止用索引号
    char  projectorSerialNumber[BPS_MAX_SERIAL_LEN];  ///< 必填
    char  hwTriggerSource[BPS_MAX_TRIG_LEN];          ///< "Line0"/"Line1"；留空则由 Capability 反推
    int   framesPerBatch;                             ///< 每批帧数；<=0 取默认 9（GC+PS）
    int   projectorPatternIndex;                      ///< projTag，见 dlp4500 规则 §9
    int   projectorTrigger;                           ///< 0=内触发(主设备) 1=外触发上升沿 2=外触发下降沿
    int   exposureUs;                                 ///< 投影仪曝光 = FramePeriod（μs）
    float cameraExposureUs;                           ///< <=0 表示不设置
    float cameraGain;                                 ///< <=0 表示不设置
    int   ledCurrent;                                 ///< 投影仪 LED 电流寄存器值；1-255 按 R/G/B 同值设置，<=0 不设置
} BpsDeviceConfig;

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

/// 投影仪设备信息（bpsGetProjectorSerial 的查询结果载体）
typedef struct BpsProjectorInfo {
    char serialNumber[BPS_MAX_SERIAL_LEN];  ///< 投影仪 tag / 序列号
    int  connected;                         ///< 1=已连接
} BpsProjectorInfo;

/// 重建模式（bpsStartRecon 的 mode 参数）
#define BPS_MODE_ONESHOT 0
#define BPS_MODE_ONLINE  1
/// 单次重建，但丢弃首批（外差法启动瞬态）；行为与 TwoShot 的第二次一致
#define BPS_MODE_ONESHOT_SKIP_FIRST 2

// ============================================================
// 状态回调 code 分段（正值；错误码见 bps_c_api.h 负数段）
// ============================================================
#define BPS_STATUS_RECON_STARTED   1001
#define BPS_STATUS_RECON_STOPPED   1002
#define BPS_STATUS_DEVICE_INFO     1003
#define BPS_STATUS_RECON_PAUSED    1004  ///< bpsPauseRecon 成功（管线保留、标定未重载）
#define BPS_STATUS_RECON_RESUMED   1005  ///< bpsResumeRecon 成功
#define BPS_STATUS_ONESHOT_DONE    1006  ///< OneShot 已产出点云；宿主应调用 bpsStopRecon 释放管线

#define BPS_WARN_BATCH_DROPPED     2001  ///< 有界队列满，丢弃最旧批次（1Hz 限流）
#define BPS_WARN_EMPTY_CLOUD       2002  ///< 重建结果为空点云

#define BPS_ERR_DEVICE             3001  ///< 设备打开/通信失败
#define BPS_ERR_RECON              3002  ///< 重建过程异常
#define BPS_ERR_PROJECTOR          3003  ///< 投影仪启停/播放状态异常
#define BPS_ERR_CAMERA             3004  ///< 相机采集中断
#define BPS_ERR_RECON_ABORT        3005  ///< 连续错误达阈值，宿主应停止重建
