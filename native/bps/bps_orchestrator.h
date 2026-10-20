#pragma once

#include "bps_config.h"
#include "CameraControlAPI.h"   // CC_SessionHandle / CC_INVALID_SESSION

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

    /// 启动投影仪播放（trigger=0 内触发主设备 / 1、2 外触发从设备）
    bool startProjector(std::string& err);
    void stopProjector();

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
};
