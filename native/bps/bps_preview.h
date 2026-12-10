#pragma once

#include "CameraControlAPI.h"   // CC_SessionHandle / CC_INVALID_SESSION

#include <cstdint>
#include <functional>
#include <string>

/// 连续预览控制器（S1：从 BpsOrchestrator 抽出，行为保持不变）
///
/// 职责边界：只管相机 Continuous 采集 + 帧回调转发；不碰投影仪、不碰重建管线。
/// 与硬件触发重建互斥由调用方（BpsOrchestrator / bps_c_api.cpp）保证：
/// bpsStartRecon 会自动 stopPreview，重建中 bpsStartPreview 返回 -2。
///
/// 生命周期：BpsOrchestrator 持有一个实例，openDevices 成功后用 setCamera()
/// 同步句柄，closeDevices 前 stop() + setCamera(CC_INVALID_SESSION)。
class BpsPreviewController
{
public:
    using FrameSink = std::function<void(const unsigned char*, int, int, int, float)>;

    BpsPreviewController() = default;
    ~BpsPreviewController();

    BpsPreviewController(const BpsPreviewController&) = delete;
    BpsPreviewController& operator=(const BpsPreviewController&) = delete;

    /// 同步相机句柄；句柄变化且当前正在预览时先停流
    void setCamera(CC_SessionHandle camera);

    /// 启动连续预览（内部先停流 50ms 清缓存）；已在预览时只替换 sink
    bool start(FrameSink sink, std::string& err);

    /// 停止预览并清缓存（幂等）
    void stop();

    bool isPreviewing() const { return m_previewing; }

private:
    static void frameThunk(CC_SessionHandle h, const unsigned char* data,
                           int width, int height, int step, float fps, void* userData);

    CC_SessionHandle m_camera = CC_INVALID_SESSION;
    bool             m_previewing = false;
    std::uint64_t    m_callbackId = 0;
};
