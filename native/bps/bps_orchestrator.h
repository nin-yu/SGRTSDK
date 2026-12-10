#pragma once

#include "bps_config.h"
#include "bps_preview.h"
#include "CameraControlAPI.h"   // CC_SessionHandle / CC_INVALID_SESSION

#include <functional>
#include <string>

/// 设备编排器（无 UI 依赖版）
///
/// 对应 SLCalibration 侧 DeviceOrchestrator 的 SDK 版本。区别在于参数来源：
/// UI 版经 SingleCameraControlWidget / SingleProjectorControlWidget 读写，
/// 本类全部来自 BpsDeviceConfig，故不持有任何 QWidget。
///
/// 职责边界：
///   - 相机：枚举 → 按 SN 打开 → 曝光/增益 → 解析硬件触发源
///   - 投影仪：USB init → detect → init → SendAndPlay / Pause
/// 不做：采集流的启停与触发切换（由 BpsCameraBatchSource 统一管理）
class BpsOrchestrator
{
public:
    BpsOrchestrator() = default;
    ~BpsOrchestrator();

    /// 打开相机与投影仪；失败时 err 给出原因，且已打开的部分会被回滚
    bool openDevices(const BpsDeviceConfig& cfg, std::string& err);

    /// 关闭投影仪 → USB 退出 → 相机关流并关闭
    void closeDevices();

    bool isCameraOpen() const;
    bool isProjectorReady() const;

    CC_SessionHandle camera() const { return m_camera; }
    const std::string& triggerSource() const { return m_triggerSource; }
    int framesPerBatch() const { return m_framesPerBatch; }
    void setFramesPerBatch(int n) { m_framesPerBatch = (n > 0) ? n : 9; }

    /// 投影仪枚举（bpsCreate 内 detect 的结果缓存）
    int projectorCount() const { return m_projectorCount; }
    std::string configuredProjectorSerial() const { return m_cfg.projectorSerialNumber; }
    bool projectorSerial(int index, std::string& out) const;

    /// 运行时相机参数（采集运行中也可调用；<=0 表示不设置）
    bool setCameraParams(float exposureUs, float gainDb, std::string& err);
    bool setCameraTrigger(int source, int activation, int captureMode, std::string& err);
    bool getCameraParams(float* exposureUs, float* gainDb) const;
    bool getResolution(int* width, int* height) const;
    const BpsDeviceInfo& cameraInfo() const { return m_cameraInfo; }
    int cameraTriggerSource() const { return m_cameraTriggerSource; }
    int cameraTriggerActivation() const { return m_cameraTriggerActivation; }
    int cameraCaptureMode() const { return m_cameraCaptureMode; }
    void setCameraCaptureMode(int mode) { m_cameraCaptureMode = mode; }

    bool setProjectorLed(int r, int g, int b, std::string& err);
    bool setProjectorBrightness(int percent, std::string& err);
    bool getProjectorLed(int* r, int* g, int* b) const;
    void setProjectorRuntime(int pattern, int exposure, int framePeriod,
                             int triggerSource, int triggerActivation);
    int projectorPattern() const { return m_projectorPattern; }
    int projectorExposure() const { return m_projectorExposure; }
    int projectorFramePeriod() const { return m_projectorFramePeriod; }
    int projectorTriggerSource() const { return m_projectorTriggerSource; }
    int projectorTriggerActivation() const { return m_projectorTriggerActivation; }

    /// 运行时投影仪参数：未运行时全部写入 m_cfg（下次 start 生效）；
    /// 运行中仅 LED 立即下发
    /// @return LED 立即下发是否成功；false 时调用方发 BPS_ERR_PROJECTOR(3003)，
    ///         但不阻断播放（与 1.0.0 行为一致）
    bool setProjectorParams(int ledCurrent, int projTag, int exposureUs, int trigger);

    /// 启动投影仪播放（trigger=0 内触发主设备 / 1、2 外触发从设备）
    /// @return false 时 err 给出 PC_SendAndPlay / PC_SetLedCurrents 的失败原因，
    ///         调用方据此发 BPS_ERR_PROJECTOR(3003)
    bool startProjector(std::string& err);
    void stopProjector();

    /// 连续预览（与硬件触发重建互斥；实现已抽到 BpsPreviewController）
    using FrameSink = BpsPreviewController::FrameSink;
    bool startPreview(FrameSink sink, std::string& err);
    void stopPreview();
    bool isPreviewing() const { return m_preview.isPreviewing(); }

    /// 播放状态：0=Stop, 1=Pause, 2=Run；<0 查询失败
    int patternDisplayState() const;

private:
    void rollback();

    BpsDeviceConfig  m_cfg{};
    CC_SessionHandle m_camera = CC_INVALID_SESSION;
    bool             m_usbInited = false;
    bool             m_projectorInited = false;
    std::string      m_triggerSource;
    int              m_framesPerBatch = 9;
    int              m_projectorCount = 0;
    BpsDeviceInfo    m_cameraInfo{};
    int              m_cameraTriggerSource = BPS_TRIG_SOURCE_UNKNOWN;
    int              m_cameraTriggerActivation = BPS_TRIG_ACTIVATION_FALLING;
    int              m_cameraCaptureMode = BPS_CAPTURE_MODE_HARDWARE;
    int              m_projectorPattern = 0;
    int              m_projectorExposure = 0;
    int              m_projectorFramePeriod = 0;
    int              m_projectorTriggerSource = BPS_PROJECTOR_TRIGGER_INTERNAL;
    int              m_projectorTriggerActivation = BPS_TRIG_ACTIVATION_UNKNOWN;

    /// 预览状态与帧回调全部由控制器持有（S1 抽取，行为不变）
    BpsPreviewController m_preview;
};
