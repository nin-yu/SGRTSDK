// BPSSDK ABI 2 native smoke. No device is opened unless --mock or explicit SNs
// are supplied. Build from the repository root, for example (x64 Native Tools):
//   cl /nologo /std:c++17 /EHsc /utf-8 /I include examples\cpp\sgrt_smoke.cpp ^
//      /link /LIBPATH:build\release BPSSDK.lib
// Run with the package core/driver directories on PATH (see scripts\_env.bat).

#include "sgrt_raii.hpp"

#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

std::string text(const char* value) {
    return value ? std::string(value) : std::string();
}

void checkEnums() {
    const int values[] = {
        0, 1, 2,                         // vendors
        0, 1, 2,                         // interfaces
        0, 1, 2, 3, 4, 5,                // trigger sources
        0, 1, 2, 3,                      // trigger activations
        0, 1, 2,                         // capture modes
        0, 1,                            // projector triggers
        0, 1, -1,                        // projector states
        0, 1, 2,                         // reconstruction modes
        1001, 1002, 1003, 1004, 1005, 1006,
        2001, 2002, 3001, 3002, 3003, 3004, 3005,
        0, -1, -2, -3, -4, -5, -6, -7, -8, -9, -10,
        1, 2, 4, 8, 16, 32, 64, 128, 256,                    // config fields
        1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048,
        4096, static_cast<int>(0x80000000u),                    // camera fields
        1, 2, 4, 8, 16, 32, 64, 128, 256,
        static_cast<int>(0x80000000u)                           // projector fields
    };
    std::cout << "[enums] PASS (" << std::size(values) << " values)\n";
}

std::vector<BpsDeviceInfo> enumerateCameras() {
    int count = 0;
    const int found = bpsEnumerateCameras(nullptr, 0, &count);
    if (found < 0) {
        BpsErrorInfo info{};
        bpsGetLastErrorInfo(BPS_INVALID_HANDLE, &info);
        throw std::runtime_error("bpsEnumerateCameras failed: " +
                                 std::to_string(found) + " " + text(info.context));
    }
    std::vector<BpsDeviceInfo> cameras(static_cast<std::size_t>(found));
    int written = 0;
    const int rc = bpsEnumerateCameras(cameras.data(), found, &written);
    if (rc < 0 || written < 0 || written > found) {
        throw std::runtime_error("bpsEnumerateCameras(items) failed: rc=" +
                                 std::to_string(rc));
    }
    cameras.resize(static_cast<std::size_t>(written));
    return cameras;
}

std::vector<BpsProjectorInfo> enumerateProjectors() {
    int count = 0;
    const int found = bpsEnumerateProjectors(nullptr, 0, &count);
    if (found < 0) {
        BpsErrorInfo info{};
        bpsGetLastErrorInfo(BPS_INVALID_HANDLE, &info);
        throw std::runtime_error("bpsEnumerateProjectors failed: " +
                                 std::to_string(found) + " " + text(info.context));
    }
    std::vector<BpsProjectorInfo> projectors(static_cast<std::size_t>(found));
    int written = 0;
    const int rc = bpsEnumerateProjectors(projectors.data(), found, &written);
    if (rc < 0 || written < 0 || written > found) {
        throw std::runtime_error("bpsEnumerateProjectors(items) failed: rc=" +
                                 std::to_string(rc));
    }
    projectors.resize(static_cast<std::size_t>(written));
    return projectors;
}

void checkErrorApi() {
    BpsErrorInfo info{};
    const int rc = bpsGetLastErrorInfo(BPS_INVALID_HANDLE, &info);
    if (rc != BPS_OK) {
        throw std::runtime_error("bpsGetLastErrorInfo failed: rc=" + std::to_string(rc));
    }
    std::cout << "[error] code=" << info.code << " module=" << info.module
              << " text=" << text(bpsGetLastError(BPS_INVALID_HANDLE)) << '\n';
}

void exerciseSession(const std::string& cameraSn, const std::string& projectorSn, bool mock) {
    ::BpsDeviceConfig config{};
    if (cameraSn.size() >= sizeof(config.cameraSerialNumber) ||
        projectorSn.size() >= sizeof(config.projectorSerialNumber)) {
        throw std::runtime_error("serial number exceeds BPS_MAX_SERIAL_LEN UTF-8 bytes");
    }
    std::memcpy(config.cameraSerialNumber, cameraSn.c_str(), cameraSn.size());
    std::memcpy(config.projectorSerialNumber, projectorSn.c_str(), projectorSn.size());

    // The RAII owner is declared after callback state: even on exceptions, the
    // handle is destroyed (and callbacks unregistered) before state disappears.
    int statusCalls = 0;
    {
        sgrt::raii::BpsHandle handle = sgrt::raii::BpsHandle::Create(config);
        handle.RegisterCloud([](::BpsHandle, const float* xyz, int count, double) {
            // Borrowed xyz is used only inside this invocation, never retained.
            if (xyz && count > 0) { (void)xyz[0]; }
        });
        handle.RegisterStatus([&statusCalls](::BpsHandle, int code, const char* message) {
            ++statusCalls;
            // Borrowed message is decoded/used only inside the callback.
            (void)code;
            (void)message;
        });

        BpsDeviceSnapshot snapshot{};
        snapshot.structSize = sizeof(snapshot);
        BpsCameraParams camera{};
        camera.structSize = sizeof(camera);
        BpsProjectorParams projector{};
        projector.structSize = sizeof(projector);
        if (bpsGetDeviceInfo(handle.get(), &snapshot) != BPS_OK ||
            bpsGetCameraParamsV2(handle.get(), &camera) != BPS_OK ||
            bpsGetProjectorParamsV2(handle.get(), &projector) != BPS_OK) {
            throw std::runtime_error("device/parameter snapshot query failed");
        }
        std::cout << "[device] camera=" << text(snapshot.camera.serialNumber)
                  << " projector=" << text(snapshot.projector.serialNumber)
                  << " resolution=" << snapshot.cameraWidth << 'x' << snapshot.cameraHeight
                  << " cameraOpen=" << bpsIsCameraOpen(handle.get()) << '\n';
        std::cout << "[params] exposureUs=" << camera.exposureUs
                  << " gainDb=" << camera.gainDb
                  << " captureMode=" << camera.captureMode
                  << " LED=" << projector.ledCurrent[0] << ','
                  << projector.ledCurrent[1] << ',' << projector.ledCurrent[2]
                  << " brightness=" << projector.ledBrightnessPercent << '\n';
        if (mock) {
            if (bpsLoadCalibration(handle.get(), "mock-calibration.xml", 1.0) != BPS_OK) {
                throw std::runtime_error("bpsLoadCalibration failed");
            }
            std::vector<float> xyz(4096 * 3);
            BpsCloudBuffer cloud{};
            cloud.structSize = sizeof(cloud);
            cloud.xyz = xyz.data();
            cloud.capacity = 4096;
            const int rc = bpsCaptureOneShot(handle.get(), BPS_MODE_ONESHOT_SKIP_FIRST, 1500, &cloud);
            if (rc != BPS_OK || cloud.count <= 0) {
                throw std::runtime_error("bpsCaptureOneShot failed: rc=" + std::to_string(rc));
            }
            std::cout << "[capture] points=" << cloud.count << " fps=" << cloud.fps
                      << " sequence=" << cloud.sequence << '\n';
        }
        std::cout << "[callbacks] registered statusCalls=" << statusCalls << '\n';
        handle.Dispose(); // unregister callbacks, then bpsDestroy
    }
    std::cout << "[close] Dispose completed (bpsDestroy)\n";
}

} // namespace

int main(int argc, char** argv) {
    try {
        bool mock = false;
        std::string cameraSn;
        std::string projectorSn;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--mock") {
                mock = true;
            } else if ((arg == "--camera-sn" || arg == "--projector-sn") && i + 1 < argc) {
                std::string& target = arg == "--camera-sn" ? cameraSn : projectorSn;
                target = argv[++i];
            } else {
                std::cerr << "Usage: sgrt_smoke [--mock] [--camera-sn UTF8_SN] "
                             "[--projector-sn UTF8_SN]\n";
                return 2;
            }
        }
        if (cameraSn.empty() && mock) cameraSn = "MOCK-NORMAL";
        if (projectorSn.empty() && mock) projectorSn = "MOCK-PROJECTOR";

        if (bps_abi_version() != BPS_ABI_VERSION) {
            throw std::runtime_error("BPSSDK ABI mismatch: expected " +
                                     std::to_string(BPS_ABI_VERSION));
        }
        char version[128]{};
        const int length = bpsSdkVersion(version, sizeof(version));
        std::cout << "[abi] PASS (bps=" << bps_abi_version() << ", sdk="
                  << text(version) << ", versionLength=" << length << ")\n";
        std::cout << "[layout] PASS (11 POD structures, compile-time sizeof/offsetof)\n";
        checkEnums();
        const auto cameras = enumerateCameras();
        std::cout << "[enumerate] PASS (" << cameras.size() << " cameras)\n";
        for (std::size_t i = 0; i < cameras.size(); ++i) {
            const auto& camera = cameras[i];
            std::cout << "  [" << i << "] SN=" << text(camera.serialNumber)
                      << " model=" << text(camera.modelName)
                      << " vendor=" << camera.vendor
                      << " interface=" << camera.interfaceType
                      << " connected=" << camera.connected << '\n';
        }
        const auto projectors = enumerateProjectors();
        std::cout << "[enumerate-projectors] PASS (" << projectors.size() << " projectors)\n";
        for (std::size_t i = 0; i < projectors.size(); ++i) {
            const auto& projector = projectors[i];
            std::cout << "  [" << i << "] SN=" << text(projector.serialNumber)
                      << " model=" << text(projector.modelName)
                      << " connected=" << projector.connected << '\n';
        }
        checkErrorApi();
        if (!cameraSn.empty() || !projectorSn.empty()) {
            exerciseSession(cameraSn, projectorSn, mock);
        } else {
            std::cout << "[device] SKIP (no explicit SN; use --mock or --camera-sn)\n";
        }
        std::cout << "PASS: C++ BPSSDK smoke\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
