#include "bps_orchestrator.h"

#include "ProjectorControlAPI.h"

#include <QDebug>

#include <cstring>

BpsOrchestrator::~BpsOrchestrator()
{
    closeDevices();
}

bool BpsOrchestrator::isCameraOpen() const
{
    return m_camera != CC_INVALID_SESSION && CCS_IsOpen(m_camera) == 1;
}

bool BpsOrchestrator::isProjectorReady() const
{
    return m_projectorInited;
}

bool BpsOrchestrator::openDevices(const BpsDeviceConfig& cfg, std::string& err)
{
    m_cfg = cfg;
    m_framesPerBatch = (cfg.framesPerBatch > 0) ? cfg.framesPerBatch : 9;

    // ── 1) 相机：枚举 → 按 SN 打开 ──
    const int found = CCM_Enumerate();
    if (found < 1) {
        err = "no camera found (CCM_Enumerate returned 0)";
        return false;
    }

    m_camera = CCS_Open(cfg.cameraSerialNumber);
    if (m_camera == CC_INVALID_SESSION) {
        char detail[256] = {0};
        CCM_GetLastError(detail, sizeof(detail));
        err = std::string("CCS_Open failed for camera SN '") + cfg.cameraSerialNumber
              + "'" + (detail[0] ? std::string(" (") + detail + ")" : std::string());
        return false;
    }
    qDebug() << "[BPSSDK] camera opened, trigger resolution pending, SN:" << cfg.cameraSerialNumber;

    // ── 2) 相机参数（<=0 表示不设置，保留相机当前值）──
    if (cfg.cameraExposureUs > 0.0f) {
        if (CCS_SetExposure(m_camera, cfg.cameraExposureUs) != 1) {
            qWarning() << "[BPSSDK] CCS_SetExposure failed:" << cfg.cameraExposureUs;
        }
    }
    if (cfg.cameraGain > 0.0f) {
        if (CCS_SetGain(m_camera, cfg.cameraGain) != 1) {
            qWarning() << "[BPSSDK] CCS_SetGain failed:" << cfg.cameraGain;
        }
    }

    // ── 3) 触发源：配置优先，否则由 Capability 反推（SW→Line0 / CDM→Line1）──
    if (cfg.hwTriggerSource[0] != '\0') {
        m_triggerSource = cfg.hwTriggerSource;
    } else {
        char buf[32] = {0};
        if (CCS_DefaultHardwareTriggerSource(m_camera, buf, sizeof(buf)) > 0) {
            m_triggerSource = buf;
        } else {
            err = "cannot resolve hardware trigger source "
                  "(config empty and capability query failed)";
            rollback();
            return false;
        }
    }
    qDebug() << "[BPSSDK] hardware trigger source:" << m_triggerSource.c_str();

    // ── 4) 投影仪：USB init → detect → init ──
    if (PC_USB_Init() == 0) {
        err = "PC_USB_Init failed";
        rollback();
        return false;
    }
    m_usbInited = true;

    const int projectorCount = PC_DetectProjectors();
    if (projectorCount < 1) {
        err = "no projector detected (PC_DetectProjectors returned 0)";
        rollback();
        return false;
    }
    m_projectorCount = projectorCount;

    // 未指定投影仪时自动选第一台（宿主可随后用 bpsGetProjectorSerial 枚举）
    if (m_cfg.projectorSerialNumber[0] == '\0') {
        char sn[BPS_MAX_SERIAL_LEN] = {0};
        if (PC_GetSerialAtIndex(0, sn, sizeof(sn)) <= 0) {
            err = "projector serial is empty and auto-select failed";
            rollback();
            return false;
        }
        std::strncpy(m_cfg.projectorSerialNumber, sn,
                     sizeof(m_cfg.projectorSerialNumber) - 1);
        m_cfg.projectorSerialNumber[sizeof(m_cfg.projectorSerialNumber) - 1] = '\0';
        qDebug() << "[BPSSDK] projector auto-selected:" << m_cfg.projectorSerialNumber;
    }

    if (PC_InitProjector(cfg.projectorSerialNumber) == 0) {
        err = std::string("PC_InitProjector failed for projector SN '")
              + cfg.projectorSerialNumber + "'";
        rollback();
        return false;
    }
    m_projectorInited = true;

    // 预览控制器需要相机句柄；放在 openDevices 成功后，避免 closeDevices 后悬空
    m_preview.setCamera(m_camera);

    qDebug() << "[BPSSDK] devices ready; projectors detected:" << projectorCount;
    return true;
}

void BpsOrchestrator::rollback()
{
    if (m_projectorInited) {
        PC_CloseProjector(m_cfg.projectorSerialNumber);
        m_projectorInited = false;
    }
    if (m_usbInited) {
        PC_USB_Exit();
        m_usbInited = false;
    }
    if (m_camera != CC_INVALID_SESSION) {
        CCS_Close(m_camera);
        m_camera = CC_INVALID_SESSION;
    }
}

void BpsOrchestrator::closeDevices()
{
    // 预览占用相机流，必须先停；随后同步失效句柄，防止控制器持有已关闭的会话
    m_preview.stop();

    if (m_projectorInited) {
        stopProjector();
        PC_CloseProjector(m_cfg.projectorSerialNumber);
        m_projectorInited = false;
    }
    if (m_usbInited) {
        PC_USB_Exit();
        m_usbInited = false;
    }
    if (m_camera != CC_INVALID_SESSION) {
        CCS_StopCapture(m_camera);
        CCS_Close(m_camera);
        m_camera = CC_INVALID_SESSION;
    }
    m_preview.setCamera(CC_INVALID_SESSION);
}

bool BpsOrchestrator::projectorSerial(int index, std::string& out) const
{
    if (!m_usbInited || index < 0 || index >= m_projectorCount) {
        return false;
    }
    char buf[BPS_MAX_SERIAL_LEN] = {0};
    if (PC_GetSerialAtIndex(index, buf, sizeof(buf)) <= 0) {
        return false;
    }
    out = buf;
    return true;
}

bool BpsOrchestrator::setCameraParams(float exposureUs, float gainDb, std::string& err)
{
    if (m_camera == CC_INVALID_SESSION) {
        err = "camera not open";
        return false;
    }
    if (exposureUs > 0.0f) {
        if (CCS_SetExposure(m_camera, exposureUs) != 1) {
            err = "CCS_SetExposure failed";
            return false;
        }
        m_cfg.cameraExposureUs = exposureUs;
    }
    if (gainDb > 0.0f) {
        if (CCS_SetGain(m_camera, gainDb) != 1) {
            err = "CCS_SetGain failed";
            return false;
        }
        m_cfg.cameraGain = gainDb;
    }
    return true;
}

bool BpsOrchestrator::getCameraParams(float* exposureUs, float* gainDb) const
{
    if (m_camera == CC_INVALID_SESSION) {
        return false;
    }
    if (exposureUs) {
        CCS_GetExposure(m_camera, exposureUs);
    }
    if (gainDb) {
        CCS_GetGain(m_camera, gainDb);
    }
    return true;
}

bool BpsOrchestrator::getResolution(int* width, int* height) const
{
    if (m_camera == CC_INVALID_SESSION) {
        return false;
    }
    return CCS_GetResolution(m_camera, width, height) == 1;
}

bool BpsOrchestrator::setProjectorParams(int ledCurrent, int projTag,
                                         int exposureUs, int trigger)
{
    bool ledOk = true;
    if (ledCurrent > 0) {
        m_cfg.ledCurrent = ledCurrent;
    }
    if (projTag > 0) {
        m_cfg.projectorPatternIndex = projTag;
    }
    if (exposureUs > 0) {
        m_cfg.exposureUs = exposureUs;
    }
    if (trigger >= 0) {
        m_cfg.projectorTrigger = trigger;
    }

    // 运行中只有 LED 可以立即下发（不打断当前播放）；图案/曝光/触发下次 start 生效
    if (m_projectorInited && ledCurrent > 0) {
        const unsigned char led =
            static_cast<unsigned char>(ledCurrent > 255 ? 255 : ledCurrent);
        if (!PC_SetLedCurrents(m_cfg.projectorSerialNumber, led, led, led)) {
            qWarning() << "[BPSSDK] PC_SetLedCurrents failed:" << ledCurrent;
            ledOk = false;
        }
    }
    return ledOk;
}

bool BpsOrchestrator::startPreview(FrameSink sink, std::string& err)
{
    // 实现已抽到 BpsPreviewController；这里只做转发，保持 C ABI 行为不变
    return m_preview.start(std::move(sink), err);
}

void BpsOrchestrator::stopPreview()
{
    m_preview.stop();
}

bool BpsOrchestrator::startProjector(std::string& err)
{
    if (!m_projectorInited) {
        err = "projector not initialized";
        return false;
    }

    // LED 电流必须在播放前设置；<=0 表示保留投影仪当前值
    if (m_cfg.ledCurrent > 0) {
        const unsigned char led =
            static_cast<unsigned char>(m_cfg.ledCurrent > 255 ? 255 : m_cfg.ledCurrent);
        if (PC_SetLedCurrents(m_cfg.projectorSerialNumber, led, led, led) == 0) {
            qWarning() << "[BPSSDK] PC_SetLedCurrents failed:" << m_cfg.ledCurrent;
        }
    }

    if (PC_SendAndPlay(m_cfg.projectorSerialNumber,
                       m_cfg.projectorTrigger,
                       m_cfg.projectorPatternIndex,
                       m_cfg.exposureUs) == 0) {
        err = std::string("PC_SendAndPlay failed (trigger=")
              + std::to_string(m_cfg.projectorTrigger)
              + ", projTag=" + std::to_string(m_cfg.projectorPatternIndex)
              + ", expose=" + std::to_string(m_cfg.exposureUs) + ")";
        return false;
    }
    return true;
}

void BpsOrchestrator::stopProjector()
{
    if (!m_projectorInited) {
        return;
    }
    // Pause（而非 Stop）：保留序列位置，便于恢复；Mono-BPS 侧同此语义
    PC_PauseProjector(m_cfg.projectorSerialNumber);
}

int BpsOrchestrator::patternDisplayState() const
{
    if (!m_projectorInited) {
        return -1;
    }
    return PC_GetPatternDisplayState(m_cfg.projectorSerialNumber);
}
