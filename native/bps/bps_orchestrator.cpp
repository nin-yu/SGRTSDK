#include "bps_orchestrator.h"

#include "ProjectorControlAPI.h"

#include <QDebug>

#include <cstring>

namespace {
int triggerSourceEnum(const std::string& source)
{
    if (source == "Software") return BPS_TRIG_SOURCE_SOFTWARE;
    if (source == "Line0") return BPS_TRIG_SOURCE_LINE0;
    if (source == "Line1") return BPS_TRIG_SOURCE_LINE1;
    if (source == "Line2") return BPS_TRIG_SOURCE_LINE2;
    if (source == "Line3") return BPS_TRIG_SOURCE_LINE3;
    return BPS_TRIG_SOURCE_UNKNOWN;
}

const char* triggerSourceName(int source)
{
    switch (source) {
    case BPS_TRIG_SOURCE_SOFTWARE: return "Software";
    case BPS_TRIG_SOURCE_LINE0: return "Line0";
    case BPS_TRIG_SOURCE_LINE1: return "Line1";
    case BPS_TRIG_SOURCE_LINE2: return "Line2";
    case BPS_TRIG_SOURCE_LINE3: return "Line3";
    default: return "";
    }
}
}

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
    CC_DeviceInfo openedInfo{};
    if (CCS_GetDeviceInfo(m_camera, &openedInfo) == 1) {
        m_cameraInfo.vendor = openedInfo.vendor;
        m_cameraInfo.interfaceType = openedInfo.interfaceType;
        m_cameraInfo.connected = 1;
        std::strncpy(m_cameraInfo.vendorName, openedInfo.vendorName, sizeof(m_cameraInfo.vendorName)-1);
        std::strncpy(m_cameraInfo.serialNumber, openedInfo.serialNumber, sizeof(m_cameraInfo.serialNumber)-1);
        std::strncpy(m_cameraInfo.modelName, openedInfo.modelName, sizeof(m_cameraInfo.modelName)-1);
        std::strncpy(m_cameraInfo.ipAddress, openedInfo.ipAddress, sizeof(m_cameraInfo.ipAddress)-1);
    }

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
    } else if (cfg.validFields & BPS_CONFIG_CAMERA_TRIGGER_SOURCE) {
        m_triggerSource = triggerSourceName(cfg.cameraTriggerSource);
        if (m_triggerSource.empty()) {
            err = "invalid camera trigger source";
            rollback();
            return false;
        }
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
    m_cameraTriggerSource = triggerSourceEnum(m_triggerSource);
    m_cameraTriggerActivation = (cfg.validFields & BPS_CONFIG_CAMERA_TRIG_ACTIVATION)
        ? cfg.cameraTriggerActivation : BPS_TRIG_ACTIVATION_FALLING;
    // 未声明采集模式时按触发源推导；零值（连续模式）会被 BpsCameraBatchSource 拒绝。
    m_cameraCaptureMode = (cfg.validFields & BPS_CONFIG_CAMERA_CAPTURE_MODE)
        ? cfg.cameraCaptureMode
        : (m_cameraTriggerSource == BPS_TRIG_SOURCE_SOFTWARE
               ? BPS_CAPTURE_MODE_SOFTWARE : BPS_CAPTURE_MODE_HARDWARE);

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
    m_projectorPattern = cfg.projectorPatternIndex;
    m_projectorExposure = cfg.exposureUs;
    m_projectorFramePeriod = cfg.exposureUs;
    // 播放实际下发的是旧字段 projectorTrigger；把 validFields 声明的触发源/极性
    // 归一到同一处，避免「快照报外触发、实际按内触发播放」。
    setProjectorRuntime(m_projectorPattern, m_projectorExposure, m_projectorFramePeriod,
                        (cfg.validFields & BPS_CONFIG_PROJECTOR_TRIGGER_SOURCE)
                            ? cfg.projectorTriggerSource
                            : (cfg.projectorTrigger == 0 ? BPS_PROJECTOR_TRIGGER_INTERNAL
                                                         : BPS_PROJECTOR_TRIGGER_EXTERNAL),
                        (cfg.validFields & BPS_CONFIG_PROJECTOR_TRIG_ACTIVATION)
                            ? cfg.projectorTriggerActivation
                            : (cfg.projectorTrigger == 2 ? BPS_TRIG_ACTIVATION_FALLING
                                                         : BPS_TRIG_ACTIVATION_RISING));
    if (m_cfg.ledCurrent > 0) {
        m_cfg.ledCurrentR = m_cfg.ledCurrent;
        m_cfg.ledCurrentG = m_cfg.ledCurrent;
        m_cfg.ledCurrentB = m_cfg.ledCurrent;
    }
    if (cfg.validFields & BPS_CONFIG_LED_BRIGHTNESS) {
        if (!setProjectorBrightness(cfg.ledBrightnessPercent, err)) {
            rollback();
            return false;
        }
    }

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

bool BpsOrchestrator::setCameraTrigger(int source, int activation, int captureMode,
                                       std::string& err)
{
    if (m_camera == CC_INVALID_SESSION) {
        err = "camera not open";
        return false;
    }
    const char* sourceName = triggerSourceName(source);
    if (!sourceName[0]) {
        err = "invalid trigger source";
        return false;
    }
    if (activation != BPS_TRIG_ACTIVATION_RISING && activation != BPS_TRIG_ACTIVATION_FALLING) {
        err = "camera trigger both-edge activation is not supported";
        return false;
    }
    if (captureMode != BPS_CAPTURE_MODE_CONTINUOUS
        && captureMode != BPS_CAPTURE_MODE_SOFTWARE
        && captureMode != BPS_CAPTURE_MODE_HARDWARE) {
        err = "invalid capture mode";
        return false;
    }
    if (CCS_SetTriggerSource(m_camera, sourceName) != 1
        || CCS_SetTriggerActivation(m_camera, activation == BPS_TRIG_ACTIVATION_RISING) != 1) {
        err = "CCS trigger configuration failed";
        return false;
    }
    m_triggerSource = sourceName;
    m_cameraTriggerSource = source;
    m_cameraTriggerActivation = activation;
    m_cameraCaptureMode = captureMode;
    return true;
}

bool BpsOrchestrator::setProjectorLed(int r, int g, int b, std::string& err)
{
    if (!m_projectorInited) {
        err = "projector not initialized";
        return false;
    }
    if (r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255) {
        err = "LED current must be in 0..255";
        return false;
    }
    if (!PC_SetLedCurrents(m_cfg.projectorSerialNumber,
                           static_cast<unsigned char>(r),
                           static_cast<unsigned char>(g),
                           static_cast<unsigned char>(b))) {
        err = "PC_SetLedCurrents failed";
        return false;
    }
    m_cfg.ledCurrentR = r;
    m_cfg.ledCurrentG = g;
    m_cfg.ledCurrentB = b;
    return true;
}

bool BpsOrchestrator::setProjectorBrightness(int percent, std::string& err)
{
    if (!m_projectorInited) {
        err = "projector not initialized";
        return false;
    }
    if (percent < 0 || percent > 100) {
        err = "LED brightness must be in 0..100";
        return false;
    }
    if (!PC_SetLedBrightness(m_cfg.projectorSerialNumber, percent)) {
        err = "PC_SetLedBrightness failed";
        return false;
    }
    m_cfg.ledBrightnessPercent = percent;
    return true;
}

bool BpsOrchestrator::getProjectorLed(int* r, int* g, int* b) const
{
    if (!m_projectorInited) return false;
    unsigned char vr = 0, vg = 0, vb = 0;
    if (!PC_GetLedCurrents(m_cfg.projectorSerialNumber, &vr, &vg, &vb)) return false;
    if (r) *r = vr;
    if (g) *g = vg;
    if (b) *b = vb;
    return true;
}

void BpsOrchestrator::setProjectorRuntime(int pattern, int exposure, int framePeriod,
                                          int triggerSource, int triggerActivation)
{
    m_projectorPattern = pattern;
    m_projectorExposure = exposure;
    m_projectorFramePeriod = framePeriod;
    m_projectorTriggerSource = triggerSource;
    m_projectorTriggerActivation = triggerActivation;
    m_cfg.projectorPatternIndex = pattern;
    m_cfg.exposureUs = exposure;
    m_cfg.projectorTrigger = triggerSource == BPS_PROJECTOR_TRIGGER_EXTERNAL
        ? (triggerActivation == BPS_TRIG_ACTIVATION_FALLING ? 2 : 1) : 0;
}

bool BpsOrchestrator::setProjectorParams(int ledCurrent, int projTag,
                                         int exposureUs, int trigger)
{
    if (ledCurrent < 0 || ledCurrent > 255 || projTag < 0 || exposureUs < 0
        || trigger < 0 || trigger > 2) {
        return false;
    }
    if (ledCurrent > 0) {
        std::string err;
        if (!setProjectorLed(ledCurrent, ledCurrent, ledCurrent, err)) return false;
    }
    if (projTag > 0) m_projectorPattern = projTag;
    if (exposureUs > 0) {
        m_projectorExposure = exposureUs;
        m_projectorFramePeriod = exposureUs;
    }
    if (trigger >= 0) {
        m_projectorTriggerSource = trigger == 0 ? BPS_PROJECTOR_TRIGGER_INTERNAL
                                                : BPS_PROJECTOR_TRIGGER_EXTERNAL;
        m_projectorTriggerActivation = trigger == 2 ? BPS_TRIG_ACTIVATION_FALLING
                                                     : BPS_TRIG_ACTIVATION_RISING;
    }
    m_cfg.projectorPatternIndex = m_projectorPattern;
    m_cfg.exposureUs = m_projectorExposure;
    m_cfg.projectorTrigger = trigger;
    return true;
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

    if (m_cfg.ledCurrent > 0 || m_cfg.ledCurrentR > 0 || m_cfg.ledCurrentG > 0
        || m_cfg.ledCurrentB > 0) {
        const int r = m_cfg.ledCurrent > 0 ? m_cfg.ledCurrent : m_cfg.ledCurrentR;
        const int g = m_cfg.ledCurrent > 0 ? m_cfg.ledCurrent : m_cfg.ledCurrentG;
        const int b = m_cfg.ledCurrent > 0 ? m_cfg.ledCurrent : m_cfg.ledCurrentB;
        if (r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255) {
            err = "LED current must be in 0..255";
            return false;
        }
        if (!PC_SetLedCurrents(m_cfg.projectorSerialNumber,
                               static_cast<unsigned char>(r),
                               static_cast<unsigned char>(g),
                               static_cast<unsigned char>(b))) {
            err = "PC_SetLedCurrents failed";
            return false;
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
