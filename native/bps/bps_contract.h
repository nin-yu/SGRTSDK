#pragma once

#include "bps_config.h"

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

namespace bps::contract {

constexpr uint32_t kCameraImmediateFields = BPS_CAMERA_FIELD_EXPOSURE | BPS_CAMERA_FIELD_GAIN;
constexpr uint32_t kCameraSupportedFields = kCameraImmediateFields
    | BPS_CAMERA_FIELD_TRIGGER_SOURCE | BPS_CAMERA_FIELD_TRIGGER_ACTIVATION
    | BPS_CAMERA_FIELD_CAPTURE_MODE | BPS_CAMERA_FIELD_RESOLUTION;

constexpr uint32_t kProjectorImmediateFields = BPS_PROJECTOR_FIELD_LED_R | BPS_PROJECTOR_FIELD_LED_G
    | BPS_PROJECTOR_FIELD_LED_B | BPS_PROJECTOR_FIELD_BRIGHTNESS;
constexpr uint32_t kProjectorSupportedFields = kProjectorImmediateFields
    | BPS_PROJECTOR_FIELD_PATTERN | BPS_PROJECTOR_FIELD_EXPOSURE
    | BPS_PROJECTOR_FIELD_TRIGGER_SOURCE | BPS_PROJECTOR_FIELD_TRIGGER_ACTIVATION;

inline bool validStructSize(const void* value, size_t expected)
{
    return value && *static_cast<const uint32_t*>(value) == static_cast<uint32_t>(expected);
}

/// 占用一个新的非零请求 ID；已有 pending 请求时返回 0。
inline uint64_t claimRequestId(std::atomic<uint64_t>& requestId,
                               std::atomic<uint64_t>& pendingRequest)
{
    uint64_t expected = 0;
    const uint64_t request = requestId.fetch_add(1) + 1;
    return pendingRequest.compare_exchange_strong(expected, request) ? request : 0;
}

inline int validateCameraParams(const BpsCameraParams* params, bool stopped, std::string& message)
{
    if (!validStructSize(params, sizeof(BpsCameraParams))) {
        message = "invalid params/structSize";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if (params->validFields & ~kCameraSupportedFields) {
        message = "unsupported field mask";
        return BPS_ERR_UNSUPPORTED;
    }
    if (!stopped && (params->validFields & ~kCameraImmediateFields)) {
        message = "trigger/mode/resolution change requires stopped state";
        return BPS_ERR_BUSY;
    }
    if ((params->validFields & BPS_CAMERA_FIELD_EXPOSURE)
        && (!std::isfinite(params->exposureUs) || params->exposureUs <= 0.0f)) {
        message = "exposure must be > 0";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if ((params->validFields & BPS_CAMERA_FIELD_GAIN)
        && (!std::isfinite(params->gainDb) || params->gainDb <= 0.0f)) {
        message = "gain must be > 0";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if ((params->validFields & BPS_CAMERA_FIELD_TRIGGER_SOURCE)
        && (params->triggerSource < BPS_TRIG_SOURCE_SOFTWARE
            || params->triggerSource > BPS_TRIG_SOURCE_LINE3)) {
        message = "invalid trigger source";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if ((params->validFields & BPS_CAMERA_FIELD_TRIGGER_ACTIVATION)
        && (params->triggerActivation < BPS_TRIG_ACTIVATION_RISING
            || params->triggerActivation > BPS_TRIG_ACTIVATION_BOTH)) {
        message = "invalid trigger activation";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if ((params->validFields & BPS_CAMERA_FIELD_TRIGGER_ACTIVATION)
        && params->triggerActivation == BPS_TRIG_ACTIVATION_BOTH) {
        message = "both-edge activation is not exposed";
        return BPS_ERR_UNSUPPORTED;
    }
    if ((params->validFields & BPS_CAMERA_FIELD_CAPTURE_MODE)
        && (params->captureMode < BPS_CAPTURE_MODE_CONTINUOUS
            || params->captureMode > BPS_CAPTURE_MODE_HARDWARE)) {
        message = "invalid capture mode";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if ((params->validFields & BPS_CAMERA_FIELD_RESOLUTION)
        && (params->width <= 0 || params->height <= 0)) {
        message = "invalid resolution";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    return BPS_OK;
}

inline int validateProjectorParams(const BpsProjectorParams* params, bool stopped,
                                   std::string& message)
{
    if (!validStructSize(params, sizeof(BpsProjectorParams))) {
        message = "invalid params/structSize";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if (params->validFields & ~kProjectorSupportedFields) {
        message = "unsupported field mask";
        return BPS_ERR_UNSUPPORTED;
    }
    if (!stopped && (params->validFields & ~kProjectorImmediateFields)) {
        message = "pattern/trigger change requires stopped state";
        return BPS_ERR_BUSY;
    }
    if ((params->validFields & BPS_PROJECTOR_FIELD_BRIGHTNESS)
        && (params->ledBrightnessPercent < 0 || params->ledBrightnessPercent > 100)) {
        message = "brightness must be in 0..100";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    for (int i = 0; i < 3; ++i) {
        if ((params->validFields & (BPS_PROJECTOR_FIELD_LED_R << i))
            && (params->ledCurrent[i] < 0 || params->ledCurrent[i] > 255)) {
            message = "LED current must be in 0..255";
            return BPS_ERR_INVALID_ARGUMENT;
        }
    }
    if ((params->validFields & BPS_PROJECTOR_FIELD_PATTERN) && params->patternIndex < 0) {
        message = "pattern index must be >= 0";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if ((params->validFields & BPS_PROJECTOR_FIELD_EXPOSURE) && params->exposureUs <= 0) {
        message = "exposure must be > 0";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if (params->validFields & (BPS_PROJECTOR_FIELD_TRIGGER_SOURCE
        | BPS_PROJECTOR_FIELD_TRIGGER_ACTIVATION)) {
        const int source = params->triggerSource;
        const int activation = params->triggerActivation;
        if (source != BPS_PROJECTOR_TRIGGER_INTERNAL && source != BPS_PROJECTOR_TRIGGER_EXTERNAL) {
            message = "invalid trigger source";
            return BPS_ERR_INVALID_ARGUMENT;
        }
        if (activation != BPS_TRIG_ACTIVATION_RISING && activation != BPS_TRIG_ACTIVATION_FALLING
            && activation != BPS_TRIG_ACTIVATION_UNKNOWN) {
            message = "invalid trigger activation";
            return BPS_ERR_INVALID_ARGUMENT;
        }
    }
    return BPS_OK;
}

/// bpsCreate 入参校验：只检查 validFields 声明生效的字段，
/// 以及在未声明投影仪触发字段时仍会被解释的旧 projectorTrigger。
inline int validateDeviceConfig(const BpsDeviceConfig* cfg, std::string& message)
{
    if ((cfg->validFields & BPS_CONFIG_CAMERA_TRIGGER_SOURCE)
        && (cfg->cameraTriggerSource < BPS_TRIG_SOURCE_SOFTWARE
            || cfg->cameraTriggerSource > BPS_TRIG_SOURCE_LINE3)) {
        message = "invalid camera trigger source";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if (cfg->validFields & BPS_CONFIG_CAMERA_TRIG_ACTIVATION) {
        if (cfg->cameraTriggerActivation < BPS_TRIG_ACTIVATION_RISING
            || cfg->cameraTriggerActivation > BPS_TRIG_ACTIVATION_BOTH) {
            message = "invalid camera trigger activation";
            return BPS_ERR_INVALID_ARGUMENT;
        }
        if (cfg->cameraTriggerActivation == BPS_TRIG_ACTIVATION_BOTH) {
            message = "camera both-edge activation is not supported";
            return BPS_ERR_UNSUPPORTED;
        }
    }
    if ((cfg->validFields & BPS_CONFIG_CAMERA_CAPTURE_MODE)
        && (cfg->cameraCaptureMode < BPS_CAPTURE_MODE_CONTINUOUS
            || cfg->cameraCaptureMode > BPS_CAPTURE_MODE_HARDWARE)) {
        message = "invalid camera capture mode";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if ((cfg->validFields & BPS_CONFIG_PROJECTOR_TRIGGER_SOURCE)
        && cfg->projectorTriggerSource != BPS_PROJECTOR_TRIGGER_INTERNAL
        && cfg->projectorTriggerSource != BPS_PROJECTOR_TRIGGER_EXTERNAL) {
        message = "invalid projector trigger source";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if ((cfg->validFields & BPS_CONFIG_PROJECTOR_TRIG_ACTIVATION)
        && cfg->projectorTriggerActivation != BPS_TRIG_ACTIVATION_RISING
        && cfg->projectorTriggerActivation != BPS_TRIG_ACTIVATION_FALLING) {
        message = "invalid projector trigger activation";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if ((cfg->validFields & (BPS_CONFIG_PROJECTOR_TRIGGER_SOURCE
                             | BPS_CONFIG_PROJECTOR_TRIG_ACTIVATION)) == 0
        && (cfg->projectorTrigger < 0 || cfg->projectorTrigger > 2)) {
        message = "projectorTrigger must be 0 (internal), 1 (external rising) or 2 (external falling)";
        return BPS_ERR_INVALID_ARGUMENT;
    }
    return BPS_OK;
}

} // namespace bps::contract
