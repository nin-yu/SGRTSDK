#include "bps_c_api.h"
#include "bps_callback_registry.h"
#include "bps_contract.h"
#include "bps_error_store.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <QXmlStreamReader>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

constexpr const char* kSdkVersion = "1.2.0-mock";
constexpr int kMockCameraCount = 9;
constexpr int kMaxCloudPoints = 64;

const char* const kScenarioSerials[kMockCameraCount] = {
    "MOCK-NORMAL",
    "MOCK-DELAY",
    "MOCK-EMPTY",
    "MOCK-TIMEOUT",
    "MOCK-DISCONNECT",
    "MOCK-1006-EMPTY",
    "MOCK-CANCEL",
    "MOCK-EXIT-RACE",
    "MOCK-SKIP-RETRY"
};

enum class Scenario {
    Normal,
    Delay,
    Empty,
    Timeout,
    Disconnect,
    OneshotEmpty,
    Cancel,
    ExitRace,
    SkipRetry
};

enum class WorkerKind {
    None,
    Recon,
    Preview
};

struct LogCallbackState {
    std::mutex mutex;
    BpsLogCallback callback = nullptr;
    void* userData = nullptr;
};

LogCallbackState g_logCallback;

struct MockSession;

std::mutex g_sessionsMutex;
std::mutex g_deviceLifecycleMutex;
std::map<BpsHandle, std::shared_ptr<MockSession>> g_sessions;
BpsHandle g_nextHandle = 1;

void setError(MockSession* session, int code, const char* module, const std::string& context);
void emitLog(int level, const char* module, BpsHandle handle, uint64_t requestId,
             uint64_t generation, const char* operation, int64_t elapsedMs,
             int result, const char* message);

std::string boundedString(const char* text, size_t capacity)
{
    if (!text || capacity == 0) {
        return {};
    }
    size_t length = 0;
    while (length < capacity && text[length] != '\0') {
        ++length;
    }
    return std::string(text, length);
}

void copyString(const std::string& value, char* destination, size_t capacity)
{
    if (!destination || capacity == 0) {
        return;
    }
    const size_t count = std::min(value.size(), capacity - 1);
    std::memcpy(destination, value.data(), count);
    destination[count] = '\0';
}

bool validStructSize(const void* value, size_t expected)
{
    return value && *static_cast<const uint32_t*>(value) == static_cast<uint32_t>(expected);
}

bool readCalibrationCameraSerial(const QString& path, std::string& out)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    QXmlStreamReader xml(&file);
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QLatin1String("cameraSN")) {
            out = xml.readElementText().trimmed().toStdString();
            return !out.empty();
        }
    }
    return false;
}

int64_t utcNowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

Scenario scenarioFromSerial(const std::string& serial)
{
    for (int i = 0; i < kMockCameraCount; ++i) {
        if (serial == kScenarioSerials[i]) {
            return static_cast<Scenario>(i);
        }
    }
    return Scenario::Normal;
}

struct MockSession : std::enable_shared_from_this<MockSession> {
    BpsHandle handle = BPS_INVALID_HANDLE;
    Scenario scenario = Scenario::Normal;
    std::string serial;

    mutable std::mutex mutex;
    std::condition_variable cloudCv;
    BpsCallbackRegistry callbacks;

    BpsDeviceSnapshot snapshot{};
    BpsCameraParams camera{};
    BpsProjectorParams projector{};
    BpsReconParams recon{};
    bool reconParamsSet = false;
    int framesPerBatch = 9;
    bool calibrationLoaded = false;
    double calibrationScale = 1.0;

    bool cameraOpen = true;
    bool projectorReady = true;
    bool reconConfigured = false;
    bool reconRunning = false;
    bool reconPaused = false;
    bool previewing = false;
    int reconMode = -1;

    bool stopping = false;
    bool cancelRequested = false;
    bool pendingRequest = false;
    std::atomic<uint64_t> requestId{0};
    std::atomic<uint64_t> pendingRequestId{0};
    std::atomic<uint64_t> generation{0};
    std::atomic<uint64_t> activeGeneration{0};
    int terminalState = 0; // 0=none, 1=cloud, 2=empty, 3=device error
    int terminalError = BPS_OK;

    std::vector<float> latestCloud;
    double latestFps = 0.0;
    long long latestSequence = 0;
    long long batches = 0;
    double lastBatchIntervalMs = 0.0;
    double lastCloudLatencyMs = 0.0;
    double lastCaptureMs = 0.0;
    long long requestStartedMs = 0;
    Clock::time_point lastCloudEmit{};
    bool hasLastCloudEmit = false;
    long long droppedBatches = 0;

    std::thread worker;

    ~MockSession()
    {
        std::thread threadToJoin;
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
            cloudCv.notify_all();
            threadToJoin = std::move(worker);
        }
        if (threadToJoin.joinable()) {
            if (threadToJoin.get_id() == std::this_thread::get_id()) {
                threadToJoin.detach();
            } else {
                threadToJoin.join();
            }
        }
    }

    void startWorker(WorkerKind kind)
    {
        stopping = false;
        worker = std::thread([self = shared_from_this(), kind]() {
            self->workerMain(kind);
        });
    }

    void workerMain(WorkerKind kind)
    {
        if (kind == WorkerKind::Preview) {
            runPreviewWorker();
            return;
        }

        Scenario currentScenario = Scenario::Normal;
        int mode = BPS_MODE_ONESHOT;
        uint64_t workerGeneration = 0;
        {
            std::lock_guard<std::mutex> lock(mutex);
            currentScenario = scenario;
            mode = reconMode;
            workerGeneration = activeGeneration;
        }
        auto current = [this, workerGeneration]() {
            std::lock_guard<std::mutex> lock(mutex);
            return !stopping && activeGeneration == workerGeneration;
        };

        if (currentScenario == Scenario::Disconnect) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (stopping || activeGeneration != workerGeneration) {
                    return;
                }
                cameraOpen = false;
                projectorReady = false;
                reconRunning = false;
                terminalState = 3;
                terminalError = BPS_ERR_DEVICE;
            }
            setError(this, BPS_ERR_DEVICE, "MockDevice", "simulated device disconnect");
            callbacks.emitStatus(handle, BPS_EVENT_ERROR_DEVICE, "simulated device disconnect");
            cloudCv.notify_all();
            return;
        }

        if (currentScenario == Scenario::Timeout || currentScenario == Scenario::Cancel) {
            std::unique_lock<std::mutex> lock(mutex);
            cloudCv.wait(lock, [this]() { return stopping; });
            return;
        }

        const bool oneshot = mode != BPS_MODE_ONLINE;
        const int delayMs = currentScenario == Scenario::Delay ? 250
            : (currentScenario == Scenario::ExitRace ? 100 : 0);

        if (delayMs > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
        }
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (stopping || activeGeneration != workerGeneration) {
                return;
            }
        }

        if (currentScenario == Scenario::Empty || currentScenario == Scenario::OneshotEmpty
            || (currentScenario == Scenario::SkipRetry && mode == BPS_MODE_ONESHOT_SKIP_FIRST)) {
            if (oneshot) {
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    terminalState = 2;
                    terminalError = BPS_ERR_RECON;
                    reconRunning = false;
                }
                setError(this, BPS_ERR_RECON, "MockRecon",
                         "reconstruction produced an empty point cloud");
                callbacks.emitStatus(handle, BPS_WARN_EMPTY_CLOUD,
                                     "reconstruction produced an empty point cloud");
                callbacks.emitStatus(handle, BPS_STATUS_ONESHOT_DONE,
                                     "oneshot done without cloud; call bpsStopRecon");
                cloudCv.notify_all();
                return;
            }

            while (true) {
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    if (stopping || activeGeneration != workerGeneration) {
                        return;
                    }
                    if (reconPaused) {
                        cloudCv.wait_for(lock, std::chrono::milliseconds(40), []() { return false; });
                        continue;
                    }
                }
                callbacks.emitStatus(handle, BPS_WARN_EMPTY_CLOUD,
                                     "reconstruction produced an empty point cloud");
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
            }
        }

        if (oneshot) {
            if (!current()) return;
            produceCloud(workerGeneration);
            {
                std::lock_guard<std::mutex> lock(mutex);
                terminalState = 1;
                terminalError = BPS_OK;
                reconRunning = false;
            }
            callbacks.emitStatus(handle, BPS_STATUS_ONESHOT_DONE,
                                 "oneshot done; call bpsStopRecon to release pipeline");
            cloudCv.notify_all();
            return;
        }

        while (true) {
            {
                std::unique_lock<std::mutex> lock(mutex);
                if (stopping || activeGeneration != workerGeneration) {
                    return;
                }
                if (reconPaused) {
                    cloudCv.wait_for(lock, std::chrono::milliseconds(40));
                    continue;
                }
            }
            if (!current()) return;
            produceCloud(workerGeneration);
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
    }

    void runPreviewWorker()
    {
        std::vector<unsigned char> frame(4 * 3 * 3);
        for (size_t i = 0; i < frame.size(); ++i) {
            frame[i] = static_cast<unsigned char>((i * 37 + 11) & 0xff);
        }
        while (true) {
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (stopping || !previewing) {
                    return;
                }
            }
            callbacks.emitFrame(handle, frame.data(), 4, 3, 12, BPS_PIXEL_BGR8, 25.0);
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
    }

    void produceCloud(uint64_t workerGeneration)
    {
        std::vector<float> cloud;
        double fps = 0.0;
        long long sequence = 0;
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (stopping || activeGeneration != workerGeneration) {
                return;
            }
            sequence = batches + 1;
            const int baseCount = 3 + static_cast<int>((sequence * 7 + (reconMode >= 0 ? reconMode : 0))
                                                       % (kMaxCloudPoints - 2));
            const int decimate = std::max(1, recon.cloudOutputDecimate);
            const int count = std::max(3, (baseCount + decimate - 1) / decimate);
            cloud.resize(static_cast<size_t>(count) * 3);
            for (int i = 0; i < count; ++i) {
                const int sourceIndex = i * decimate;
                cloud[static_cast<size_t>(i) * 3 + 0] =
                    (static_cast<float>(sourceIndex) - static_cast<float>(count) / 2.0f) * 1.25f;
                cloud[static_cast<size_t>(i) * 3 + 1] =
                    static_cast<float>(sourceIndex % 5) * 0.5f;
                cloud[static_cast<size_t>(i) * 3 + 2] =
                    500.0f + static_cast<float>(sourceIndex) * 0.25f + static_cast<float>(sequence);
            }
            fps = 30.0 + static_cast<double>(sequence % 10);
            const auto now = Clock::now();
            if (hasLastCloudEmit) {
                lastBatchIntervalMs = std::chrono::duration<double, std::milli>(
                    now - lastCloudEmit).count();
            }
            lastCloudEmit = now;
            hasLastCloudEmit = true;
            if (pendingRequestId.load() != 0 && requestStartedMs > 0) {
                lastCloudLatencyMs = static_cast<double>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        now.time_since_epoch()).count() - requestStartedMs);
            }
            latestCloud = cloud;
            latestFps = fps;
            latestSequence = sequence;
            batches = sequence;
        }
        callbacks.emitCloud(handle, cloud.data(), static_cast<int>(cloud.size() / 3), fps);
        cloudCv.notify_all();
    }

    int copyCloudLocked(BpsCloudBuffer* out)
    {
        if (!out || !validStructSize(out, sizeof(BpsCloudBuffer)) || !out->xyz
            || out->capacity < 0) {
            return BPS_ERR_INVALID_ARGUMENT;
        }
        out->count = 0;
        if (latestCloud.empty()) {
            setError(this, BPS_ERR_BUSY, "BPS", "cloud buffer: no point cloud available yet");
            return BPS_ERR_BUSY;
        }
        const int count = static_cast<int>(latestCloud.size() / 3);
        out->count = std::min(count, out->capacity);
        if (out->count > 0) {
            std::memcpy(out->xyz, latestCloud.data(),
                        static_cast<size_t>(out->count) * 3 * sizeof(float));
        }
        out->fps = latestFps;
        out->sequence = latestSequence;
        if (out->count != count) {
            setError(this, BPS_ERR_BUSY, "BPS",
                     "cloud buffer too small: need " + std::to_string(count)
                     + " points, capacity " + std::to_string(out->capacity));
            return BPS_ERR_BUSY;
        }
        return BPS_OK;
    }
};

std::shared_ptr<MockSession> findSession(BpsHandle handle)
{
    std::lock_guard<std::mutex> lock(g_sessionsMutex);
    const auto it = g_sessions.find(handle);
    return it == g_sessions.end() ? nullptr : it->second;
}

void setError(MockSession* session, int code, const char* module, const std::string& context)
{
    bps::contract::threadErrorStore().set(
        session ? session->handle : BPS_INVALID_HANDLE,
        code, module ? module : "BPS", context);
}

void emitLog(int level, const char* module, BpsHandle handle, uint64_t requestId,
             uint64_t generation, const char* operation, int64_t elapsedMs,
             int result, const char* message)
{
    LogCallbackState state;
    {
        std::lock_guard<std::mutex> lock(g_logCallback.mutex);
        state.callback = g_logCallback.callback;
        state.userData = g_logCallback.userData;
    }
    if (state.callback) {
        try {
            state.callback(level, module ? module : "BPS", utcNowMs(), handle, requestId,
                           generation, operation ? operation : "", elapsedMs, result,
                           message ? message : "", state.userData);
        } catch (...) {
        }
    }
}

int invalidHandle(const char* function)
{
    setError(nullptr, BPS_ERR_INVALID_HANDLE, "BPS",
             std::string(function) + ": invalid or destroyed handle");
    return BPS_ERR_INVALID_HANDLE;
}

BpsDeviceInfo makeDeviceInfo(int index)
{
    BpsDeviceInfo info{};
    info.vendor = 1;
    info.interfaceType = 1;
    info.connected = 1;
    info.width = 1280;
    info.height = 720;
    copyString("MockVendor", info.vendorName, sizeof(info.vendorName));
    copyString(kScenarioSerials[index], info.serialNumber, sizeof(info.serialNumber));
    copyString("Mock Camera", info.modelName, sizeof(info.modelName));
    copyString("127.0.0.1", info.ipAddress, sizeof(info.ipAddress));
    return info;
}

int cameraTriggerSourceFromConfig(const BpsDeviceConfig& cfg)
{
    if (cfg.validFields & BPS_CONFIG_CAMERA_TRIGGER_SOURCE) {
        return cfg.cameraTriggerSource;
    }
    const std::string source = boundedString(cfg.hwTriggerSource, sizeof(cfg.hwTriggerSource));
    if (source == "Line0") {
        return BPS_TRIG_SOURCE_LINE0;
    }
    if (source == "Line1") {
        return BPS_TRIG_SOURCE_LINE1;
    }
    return BPS_TRIG_SOURCE_SOFTWARE;
}

} // namespace

extern "C" {

int32_t bps_abi_version(void)
{
    return BPS_ABI_VERSION;
}

int bpsSdkVersion(char* buf, int bufSize)
{
    if (!buf || bufSize <= 0) {
        return 0;
    }
    const std::string version(kSdkVersion);
    copyString(version, buf, static_cast<size_t>(bufSize));
    return static_cast<int>(version.size());
}

const char* bpsGetLastError(BpsHandle h)
{
    thread_local std::string result;
    result = bps::contract::threadErrorStore().text(h);
    return result.c_str();
}

int bpsGetLastErrorInfo(BpsHandle h, BpsErrorInfo* out)
{
    if (!out) {
        setError(nullptr, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsGetLastErrorInfo: out is NULL");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    std::memset(out, 0, sizeof(*out));
    const bps::contract::ErrorState state = bps::contract::threadErrorStore().get(h);
    out->code = state.code;
    copyString(state.module, out->module, sizeof(out->module));
    copyString(state.context, out->context, sizeof(out->context));
    const auto session = findSession(h);
    if (session) {
        std::lock_guard<std::mutex> lock(session->mutex);
        copyString(session->snapshot.camera.serialNumber, out->device, sizeof(out->device));
    }
    return BPS_OK;
}

int bpsSetLogCallback(BpsLogCallback cb, void* userData)
{
    {
        std::lock_guard<std::mutex> lock(g_logCallback.mutex);
        g_logCallback.callback = cb;
        g_logCallback.userData = userData;
    }
    return BPS_OK;
}

int bpsEnumerateCameras(BpsDeviceInfo* out, int capacity, int* outCount)
{
    if (outCount) {
        *outCount = 0;
    }
    if (!out || capacity <= 0) {
        if (outCount) {
            *outCount = kMockCameraCount;
        }
        return kMockCameraCount;
    }
    const int written = std::min(capacity, kMockCameraCount);
    for (int i = 0; i < written; ++i) {
        out[i] = makeDeviceInfo(i);
    }
    if (outCount) {
        *outCount = written;
    }
    return kMockCameraCount;
}

int bpsEnumerateProjectors(BpsProjectorInfo* out, int capacity, int* outCount)
{
    std::lock_guard<std::mutex> lifecycleLock(g_deviceLifecycleMutex);
    if (outCount) {
        *outCount = 0;
    }
    {
        std::lock_guard<std::mutex> lock(g_sessionsMutex);
        if (!g_sessions.empty()) {
            setError(nullptr, BPS_ERR_BUSY, "BPS",
                     "bpsEnumerateProjectors: close active sessions before USB enumeration");
            return BPS_ERR_BUSY;
        }
    }
    constexpr int projectorCount = 1;
    if (!out || capacity <= 0) {
        if (outCount) {
            *outCount = projectorCount;
        }
        return projectorCount;
    }
    BpsProjectorInfo& info = out[0];
    std::memset(&info, 0, sizeof(info));
    copyString("MOCK-PROJECTOR", info.serialNumber, sizeof(info.serialNumber));
    copyString("Mock Projector", info.modelName, sizeof(info.modelName));
    copyString(kSdkVersion, info.firmwareVersion, sizeof(info.firmwareVersion));
    info.connected = 1;
    if (outCount) {
        *outCount = projectorCount;
    }
    return projectorCount;
}

BpsHandle bpsCreate(const BpsDeviceConfig* cfg)
{
    std::lock_guard<std::mutex> lifecycleLock(g_deviceLifecycleMutex);
    if (!cfg) {
        setError(nullptr, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsCreate: cfg is NULL");
        return BPS_INVALID_HANDLE;
    }
    const std::string cameraSerial = boundedString(cfg->cameraSerialNumber,
                                                    sizeof(cfg->cameraSerialNumber));
    if (cameraSerial.empty()) {
        setError(nullptr, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsCreate: cameraSerialNumber is empty");
        return BPS_INVALID_HANDLE;
    }
    constexpr uint32_t knownFields = BPS_CONFIG_CAMERA_TRIGGER_SOURCE
        | BPS_CONFIG_CAMERA_TRIG_ACTIVATION | BPS_CONFIG_CAMERA_CAPTURE_MODE
        | BPS_CONFIG_PROJECTOR_TRIGGER_SOURCE | BPS_CONFIG_PROJECTOR_TRIG_ACTIVATION
        | BPS_CONFIG_LED_R | BPS_CONFIG_LED_G | BPS_CONFIG_LED_B | BPS_CONFIG_LED_BRIGHTNESS;
    if (cfg->validFields & ~knownFields) {
        setError(nullptr, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsCreate: unknown validFields bits");
        return BPS_INVALID_HANDLE;
    }
    std::string configError;
    const int configRc = bps::contract::validateDeviceConfig(cfg, configError);
    if (configRc != BPS_OK) {
        setError(nullptr, configRc, "BPS", "bpsCreate: " + configError);
        return BPS_INVALID_HANDLE;
    }
    if ((cfg->validFields & (BPS_CONFIG_LED_R | BPS_CONFIG_LED_G | BPS_CONFIG_LED_B))
        && (cfg->ledCurrentR < 0 || cfg->ledCurrentR > 255
            || cfg->ledCurrentG < 0 || cfg->ledCurrentG > 255
            || cfg->ledCurrentB < 0 || cfg->ledCurrentB > 255)) {
        setError(nullptr, BPS_ERR_INVALID_ARGUMENT, "BPS", "bpsCreate: LED current must be in 0..255");
        return BPS_INVALID_HANDLE;
    }

    auto session = std::make_shared<MockSession>();
    session->handle = g_nextHandle++;
    session->scenario = scenarioFromSerial(cameraSerial);
    session->serial = cameraSerial;
    session->framesPerBatch = cfg->framesPerBatch > 0 ? cfg->framesPerBatch : 9;

    BpsDeviceSnapshot& snapshot = session->snapshot;
    snapshot.structSize = sizeof(snapshot);
    snapshot.camera = makeDeviceInfo(0);
    copyString(cameraSerial, snapshot.camera.serialNumber, sizeof(snapshot.camera.serialNumber));
    snapshot.cameraWidth = snapshot.camera.width;
    snapshot.cameraHeight = snapshot.camera.height;
    snapshot.cameraTriggerSource = cameraTriggerSourceFromConfig(*cfg);
    snapshot.cameraTriggerActivation = (cfg->validFields & BPS_CONFIG_CAMERA_TRIG_ACTIVATION)
        ? cfg->cameraTriggerActivation : BPS_TRIG_ACTIVATION_RISING;
    snapshot.projectorTriggerSource = (cfg->validFields & BPS_CONFIG_PROJECTOR_TRIGGER_SOURCE)
        ? cfg->projectorTriggerSource
        : (cfg->projectorTrigger == 0 ? BPS_PROJECTOR_TRIGGER_INTERNAL
                                      : BPS_PROJECTOR_TRIGGER_EXTERNAL);
    snapshot.projectorTriggerActivation = (cfg->validFields & BPS_CONFIG_PROJECTOR_TRIG_ACTIVATION)
        ? cfg->projectorTriggerActivation
        : (cfg->projectorTrigger == 2 ? BPS_TRIG_ACTIVATION_FALLING
                                      : BPS_TRIG_ACTIVATION_RISING);

    const std::string projectorSerial = boundedString(cfg->projectorSerialNumber,
                                                       sizeof(cfg->projectorSerialNumber));
    copyString(projectorSerial.empty() ? "MOCK-PROJ" : projectorSerial,
               snapshot.projector.serialNumber, sizeof(snapshot.projector.serialNumber));
    snapshot.projector.connected = 1;
    copyString("Mock Projector", snapshot.projector.modelName,
               sizeof(snapshot.projector.modelName));
    copyString("app=1.0.0 api=1.0.0 swcfg=1.0.0 seqcfg=1.0.0", snapshot.projector.firmwareVersion,
               sizeof(snapshot.projector.firmwareVersion));
    snapshot.projector.capabilities = 0;
    snapshot.capabilities = 0;
    copyString(cameraSerial, snapshot.calibrationSerialNumber,
               sizeof(snapshot.calibrationSerialNumber));

    BpsCameraParams& camera = session->camera;
    camera.structSize = sizeof(camera);
    camera.capabilities = BPS_CAMERA_CAP_HW_READBACK;
    camera.validFields = BPS_CAMERA_FIELD_EXPOSURE | BPS_CAMERA_FIELD_GAIN
        | BPS_CAMERA_FIELD_TRIGGER_SOURCE | BPS_CAMERA_FIELD_TRIGGER_ACTIVATION
        | BPS_CAMERA_FIELD_CAPTURE_MODE | BPS_CAMERA_FIELD_RESOLUTION;
    camera.exposureUs = cfg->cameraExposureUs > 0.0f ? cfg->cameraExposureUs : 10000.0f;
    camera.gainDb = cfg->cameraGain > 0.0f ? cfg->cameraGain : 1.0f;
    camera.triggerSource = snapshot.cameraTriggerSource;
    camera.triggerActivation = snapshot.cameraTriggerActivation;
    camera.captureMode = (cfg->validFields & BPS_CONFIG_CAMERA_CAPTURE_MODE)
        ? cfg->cameraCaptureMode
        : (camera.triggerSource == BPS_TRIG_SOURCE_SOFTWARE
               ? BPS_CAPTURE_MODE_SOFTWARE : BPS_CAPTURE_MODE_HARDWARE);
    camera.width = snapshot.cameraWidth;
    camera.height = snapshot.cameraHeight;

    BpsProjectorParams& projector = session->projector;
    projector.structSize = sizeof(projector);
    projector.capabilities = BPS_PROJECTOR_CAP_HW_READBACK;
    projector.validFields = BPS_PROJECTOR_FIELD_LED_R | BPS_PROJECTOR_FIELD_LED_G
        | BPS_PROJECTOR_FIELD_LED_B | BPS_PROJECTOR_FIELD_BRIGHTNESS
        | BPS_PROJECTOR_FIELD_PATTERN | BPS_PROJECTOR_FIELD_EXPOSURE
        | BPS_PROJECTOR_FIELD_TRIGGER_SOURCE;
    projector.ledCurrent[0] = (cfg->validFields & BPS_CONFIG_LED_R) ? cfg->ledCurrentR
        : (cfg->ledCurrent > 0 ? cfg->ledCurrent : 100);
    projector.ledCurrent[1] = (cfg->validFields & BPS_CONFIG_LED_G) ? cfg->ledCurrentG
        : (cfg->ledCurrent > 0 ? cfg->ledCurrent : 100);
    projector.ledCurrent[2] = (cfg->validFields & BPS_CONFIG_LED_B) ? cfg->ledCurrentB
        : (cfg->ledCurrent > 0 ? cfg->ledCurrent : 100);
    projector.ledBrightnessPercent = (cfg->validFields & BPS_CONFIG_LED_BRIGHTNESS)
        ? cfg->ledBrightnessPercent : 100;
    projector.patternIndex = cfg->projectorPatternIndex;
    projector.exposureUs = cfg->exposureUs > 0 ? cfg->exposureUs : 20000;
    projector.framePeriodUs = projector.exposureUs;
    projector.triggerSource = snapshot.projectorTriggerSource;
    projector.triggerActivation = snapshot.projectorTriggerActivation;
    projector.playbackState = BPS_PROJECTOR_STATE_STOPPED;

    {
        std::lock_guard<std::mutex> lock(g_sessionsMutex);
        g_sessions[session->handle] = session;
    }
    emitLog(2, "MockBPS", session->handle, 0, 0,
            "bpsCreate", 0, BPS_OK, "mock session created");
    return session->handle;
}

void bpsDestroy(BpsHandle h)
{
    std::lock_guard<std::mutex> lifecycleLock(g_deviceLifecycleMutex);
    std::shared_ptr<MockSession> session;
    {
        std::lock_guard<std::mutex> lock(g_sessionsMutex);
        const auto it = g_sessions.find(h);
        if (it == g_sessions.end()) {
            return;
        }
        session = std::move(it->second);
        g_sessions.erase(it);
    }
    std::thread threadToJoin;
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        ++session->generation;
        session->stopping = true;
        session->previewing = false;
        session->reconRunning = false;
        session->cloudCv.notify_all();
        threadToJoin = std::move(session->worker);
    }
    if (threadToJoin.joinable()) {
        if (threadToJoin.get_id() == std::this_thread::get_id()) {
            threadToJoin.detach();
        } else {
            threadToJoin.join();
        }
    }
    session->callbacks.clear();
    emitLog(2, "MockBPS", h, 0, session->generation,
            "bpsDestroy", 0, BPS_OK, "mock session destroyed");
}

int bpsIsCameraOpen(BpsHandle h)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsIsCameraOpen");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    return session->cameraOpen ? 1 : 0;
}

int bpsIsProjectorReady(BpsHandle h)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsIsProjectorReady");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    return session->projectorReady ? 1 : 0;
}

int bpsGetDeviceInfo(BpsHandle h, BpsDeviceSnapshot* out)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsGetDeviceInfo");
    }
    if (!out || out->structSize != sizeof(BpsDeviceSnapshot)) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsGetDeviceInfo: invalid output/size");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    *out = session->snapshot;
    return BPS_OK;
}

int bpsCheckEventLoop(void)
{
    QCoreApplication* app = QCoreApplication::instance();
    if (!app) {
        return 0;
    }
    return QThread::currentThread() == app->thread() ? 1 : 0;
}

int bpsInitializeEventLoop(void)
{
    try {
        QCoreApplication* app = QCoreApplication::instance();
        if (!app) {
            static int argc = 1;
            static char name[] = "SGRTSdkMock";
            static char* argv[] = {name, nullptr};
            static QCoreApplication ownedApp(argc, argv);
            app = &ownedApp;
        }
        return QThread::currentThread() == app->thread() ? BPS_OK : BPS_ERR_BUSY;
    } catch (...) {
        return BPS_ERR_INTERNAL;
    }
}

int bpsPumpEventLoop(void)
{
    QCoreApplication* app = QCoreApplication::instance();
    if (!app || QThread::currentThread() != app->thread()) return BPS_ERR_BUSY;
    QCoreApplication::processEvents();
    return BPS_OK;
}

int bpsGetHealthStatus(BpsHandle h, BpsHealthStatus* out)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsGetHealthStatus");
    }
    if (!out || out->structSize != sizeof(BpsHealthStatus)) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsGetHealthStatus: invalid output/size");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    out->deviceOpen = session->cameraOpen ? 1 : 0;
    out->projectorReady = session->projectorReady ? 1 : 0;
    out->eventLoopOk = bpsCheckEventLoop();
    out->calibrationLoaded = session->calibrationLoaded ? 1 : 0;
    out->reconRunning = session->reconRunning ? 1 : 0;
    out->previewing = session->previewing ? 1 : 0;
    if (!session->projectorReady) {
        out->projectorState = BPS_PROJECTOR_STATE_QUERY_FAILED;
    } else {
        out->projectorState = (session->reconRunning && !session->reconPaused)
            ? BPS_PROJECTOR_STATE_PLAYING : BPS_PROJECTOR_STATE_STOPPED;
    }
    if (!session->cameraOpen) {
        copyString("camera disconnected", out->message, sizeof(out->message));
    } else if (!session->projectorReady) {
        copyString("projector not ready", out->message, sizeof(out->message));
    } else if (!out->eventLoopOk) {
        copyString("Qt event loop unavailable on calling thread", out->message, sizeof(out->message));
    } else {
        copyString("ok", out->message, sizeof(out->message));
    }
    return BPS_OK;
}

int bpsGetTriggerSource(BpsHandle h, char* buf, int bufSize)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsGetTriggerSource");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    const char* source = "Software";
    switch (session->camera.triggerSource) {
    case BPS_TRIG_SOURCE_LINE0: source = "Line0"; break;
    case BPS_TRIG_SOURCE_LINE1: source = "Line1"; break;
    case BPS_TRIG_SOURCE_LINE2: source = "Line2"; break;
    case BPS_TRIG_SOURCE_LINE3: source = "Line3"; break;
    default: source = "Software"; break;
    }
    if (!buf || bufSize <= 0) {
        return static_cast<int>(std::strlen(source));
    }
    copyString(source, buf, static_cast<size_t>(bufSize));
    return static_cast<int>(std::strlen(source));
}

int bpsLoadCalibration(BpsHandle h, const char* xmlPath, double scale)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsLoadCalibration");
    }
    if (!xmlPath || xmlPath[0] == '\0') {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsLoadCalibration: xmlPath is empty");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    const QFileInfo info(QString::fromUtf8(xmlPath));
    std::string calibrationSerial = session->serial;
    readCalibrationCameraSerial(info.filePath(), calibrationSerial);
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        if (session->reconRunning) {
            setError(session.get(), BPS_ERR_BUSY, "BPS",
                     "bpsLoadCalibration: cannot change calibration while running");
            return BPS_ERR_BUSY;
        }
        if (calibrationSerial != session->serial) {
            setError(session.get(), BPS_ERR_CALIBRATION, "BPS",
                     "bpsLoadCalibration: camera SN mismatch (calibration=" + calibrationSerial
                     + ", device=" + session->serial + ")");
            return BPS_ERR_CALIBRATION;
        }
        session->calibrationLoaded = true;
        session->calibrationScale = scale > 0.0 ? scale : 1.0;
        copyString(xmlPath, session->snapshot.calibrationPath,
                   sizeof(session->snapshot.calibrationPath));
        copyString(calibrationSerial, session->snapshot.calibrationSerialNumber,
                   sizeof(session->snapshot.calibrationSerialNumber));
        session->snapshot.calibrationMtimeMs = info.exists()
            ? info.lastModified().toMSecsSinceEpoch() : 0;
    }
    emitLog(2, "MockCalibration", h, 0, session->generation,
            "bpsLoadCalibration", 0, BPS_OK, "calibration snapshot loaded");
    return BPS_OK;
}

int bpsSetReconParams(BpsHandle h, const BpsReconParams* params)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsSetReconParams");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    if (session->reconRunning) {
        setError(session.get(), BPS_ERR_BUSY, "BPS",
                 "bpsSetReconParams: cannot change params while running");
        return BPS_ERR_BUSY;
    }
    if (!params) {
        session->recon = BpsReconParams{};
        session->reconParamsSet = false;
    } else {
        session->recon = *params;
        session->reconParamsSet = true;
    }
    return BPS_OK;
}

int bpsStartRecon(BpsHandle h, int mode)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsStartRecon");
    }
    if (mode != BPS_MODE_ONESHOT && mode != BPS_MODE_ONLINE
        && mode != BPS_MODE_ONESHOT_SKIP_FIRST) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsStartRecon: invalid mode");
        return BPS_ERR_INVALID_ARGUMENT;
    }

    bool stopPreview = false;
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        if (session->reconConfigured) {
            setError(session.get(), BPS_ERR_BUSY, "BPS",
                     "bpsStartRecon: reconstruction already configured/running");
            return BPS_ERR_BUSY;
        }
        if (!session->cameraOpen) {
            setError(session.get(), BPS_ERR_DEVICE, "BPS", "bpsStartRecon: camera is not open");
            return BPS_ERR_DEVICE;
        }
        if (!session->calibrationLoaded) {
            setError(session.get(), BPS_ERR_CALIBRATION, "BPS",
                     "bpsStartRecon: calibration not set");
            return BPS_ERR_CALIBRATION;
        }
        if (session->reconParamsSet) {
            if (session->recon.method == 1) {
                if (session->framesPerBatch != 6) {
                    setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                             "bpsStartRecon: framesPerBatch must be 6 for heterodyne");
                    return BPS_ERR_INVALID_ARGUMENT;
                }
            } else {
                const int gray = session->recon.nGrayCode > 0 ? session->recon.nGrayCode : 5;
                const int phase = session->recon.nPhaseShift > 0 ? session->recon.nPhaseShift : 4;
                if (session->framesPerBatch != gray + phase) {
                    setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                             "bpsStartRecon: framesPerBatch does not match decoder parameters");
                    return BPS_ERR_INVALID_ARGUMENT;
                }
            }
        }
        stopPreview = session->previewing;
    }

    if (stopPreview) {
        const int rc = bpsStopPreview(h);
        if (rc != BPS_OK) {
            return rc;
        }
    }

    {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->activeGeneration = ++session->generation;
        session->reconConfigured = true;
        session->reconRunning = true;
        session->reconPaused = false;
        session->reconMode = mode;
        session->cancelRequested = false;
        session->terminalState = 0;
        session->terminalError = BPS_OK;
    }
    const char* started = mode == BPS_MODE_ONLINE ? "online recon started"
        : (mode == BPS_MODE_ONESHOT_SKIP_FIRST ? "oneshot(skip first) recon started"
                                              : "oneshot recon started");
    session->callbacks.emitStatus(h, BPS_STATUS_RECON_STARTED, started);
    try {
        session->startWorker(WorkerKind::Recon);
    } catch (const std::exception&) {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->reconConfigured = false;
        session->reconRunning = false;
        session->reconMode = -1;
        setError(session.get(), BPS_ERR_INTERNAL, "BPS", "bpsStartRecon: worker creation failed");
        return BPS_ERR_INTERNAL;
    }
    emitLog(2, "MockRecon", h, session->pendingRequestId, session->activeGeneration,
            "bpsStartRecon", 0, BPS_OK, started);
    return BPS_OK;
}

int bpsStopRecon(BpsHandle h)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsStopRecon");
    }
    std::thread threadToJoin;
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->stopping = true;
        session->reconRunning = false;
        session->reconPaused = false;
        session->cloudCv.notify_all();
        threadToJoin = std::move(session->worker);
    }
    if (threadToJoin.joinable()) {
        if (threadToJoin.get_id() == std::this_thread::get_id()) {
            threadToJoin.detach();
        } else {
            threadToJoin.join();
        }
    }
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->reconConfigured = false;
        session->reconMode = -1;
        session->terminalState = 0;
        session->terminalError = BPS_OK;
        session->cancelRequested = false;
    }
    session->callbacks.emitStatus(h, BPS_STATUS_RECON_STOPPED, "recon stopped");
    emitLog(2, "MockRecon", h, session->pendingRequestId, session->generation,
            "bpsStopRecon", 0, BPS_OK, "recon stopped");
    return BPS_OK;
}

int bpsIsReconRunning(BpsHandle h)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsIsReconRunning");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    return session->reconConfigured && session->reconRunning ? 1 : 0;
}

int bpsCaptureOneShot(BpsHandle h, int mode, int timeoutMs, BpsCloudBuffer* out)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsCaptureOneShot");
    }
    if (!out || !validStructSize(out, sizeof(BpsCloudBuffer)) || !out->xyz
        || out->capacity <= 0) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsCaptureOneShot: invalid output buffer");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if (mode != BPS_MODE_ONESHOT && mode != BPS_MODE_ONESHOT_SKIP_FIRST) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsCaptureOneShot: invalid mode");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    const auto requestStarted = Clock::now();
    uint64_t request = 0;
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        if (session->pendingRequest) {
            setError(session.get(), BPS_ERR_BUSY, "BPS",
                     "bpsCaptureOneShot: another request is pending");
            return BPS_ERR_BUSY;
        }
        request = bps::contract::claimRequestId(session->requestId, session->pendingRequestId);
        if (request == 0) {
            setError(session.get(), BPS_ERR_BUSY, "BPS",
                     "bpsCaptureOneShot: another request is pending");
            return BPS_ERR_BUSY;
        }
        session->pendingRequest = true;
        session->requestStartedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            requestStarted.time_since_epoch()).count();
        session->cancelRequested = false;
    }

    const int waitMs = timeoutMs > 0 ? timeoutMs : 15000;
    const auto deadline = Clock::now() + std::chrono::milliseconds(waitMs);
    const int maxAttempts = mode == BPS_MODE_ONESHOT_SKIP_FIRST ? 2 : 1;
    int rc = BPS_ERR_RECON;
    bool cloudCopyFailed = false;
    for (int attempt = 0; attempt < maxAttempts; ++attempt) {
        cloudCopyFailed = false;
        {
            std::lock_guard<std::mutex> lock(session->mutex);
            if (session->cancelRequested) {
                rc = BPS_ERR_CANCELLED;
                break;
            }
        }
        if (Clock::now() >= deadline) {
            rc = BPS_ERR_TIMEOUT;
            break;
        }
        rc = bpsStartRecon(h, attempt == 0 ? mode : BPS_MODE_ONESHOT);
        if (rc == BPS_OK) {
            std::unique_lock<std::mutex> lock(session->mutex);
            const bool signaled = session->cloudCv.wait_until(lock, deadline, [&]() {
                return session->cancelRequested || session->terminalState != 0;
            });
            if (!signaled) {
                rc = BPS_ERR_TIMEOUT;
            } else if (session->cancelRequested) {
                rc = BPS_ERR_CANCELLED;
            } else {
                rc = session->terminalError;
            }
        }
        const int stopRc = bpsStopRecon(h);
        if (rc == BPS_OK && stopRc != BPS_OK) rc = stopRc;
        if (rc == BPS_OK) {
            std::lock_guard<std::mutex> lock(session->mutex);
            rc = session->copyCloudLocked(out);
            cloudCopyFailed = rc != BPS_OK;
        }
        const bool retryable = mode == BPS_MODE_ONESHOT_SKIP_FIRST && attempt == 0
            && (rc == BPS_ERR_RECON || rc == BPS_ERR_DEVICE);
        if (!retryable || Clock::now() >= deadline) break;
    }
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->pendingRequest = false;
        session->pendingRequestId.store(0);
        session->lastCaptureMs = std::chrono::duration<double, std::milli>(
            Clock::now() - requestStarted).count();
        session->requestStartedMs = 0;
    }
    if (rc != BPS_OK && !cloudCopyFailed) {
        setError(session.get(), rc, "BPS", "bpsCaptureOneShot failed");
    }
    emitLog(rc == BPS_OK ? 2 : 4, "MockCapture", h, request, session->generation,
            "bpsCaptureOneShot",
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - requestStarted).count(),
            rc, rc == BPS_OK ? "capture succeeded" : "capture failed");
    return rc;
}

int bpsWaitCloud(BpsHandle h, int timeoutMs, BpsCloudBuffer* out)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsWaitCloud");
    }
    if (!out || !validStructSize(out, sizeof(BpsCloudBuffer)) || !out->xyz
        || out->capacity < 0) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsWaitCloud: invalid output buffer");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    const int waitMs = timeoutMs > 0 ? timeoutMs : 5000;
    long long baseSequence = 0;
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        baseSequence = session->latestSequence;
    }
    const auto deadline = Clock::now() + std::chrono::milliseconds(waitMs);
    std::unique_lock<std::mutex> lock(session->mutex);
    const bool signaled = session->cloudCv.wait_until(lock, deadline, [&]() {
        return session->cancelRequested || session->latestSequence > baseSequence
            || session->terminalState != 0;
    });
    if (!signaled) {
        setError(session.get(), BPS_ERR_TIMEOUT, "BPS", "bpsWaitCloud: timeout");
        return BPS_ERR_TIMEOUT;
    }
    if (session->cancelRequested) {
        session->cancelRequested = false;
        setError(session.get(), BPS_ERR_CANCELLED, "BPS", "bpsWaitCloud: cancelled");
        return BPS_ERR_CANCELLED;
    }
    if (session->latestSequence <= baseSequence) {
        const int rc = session->terminalError != BPS_OK ? session->terminalError : BPS_ERR_RECON;
        setError(session.get(), rc, "BPS", "bpsWaitCloud: finished without a new cloud");
        return rc;
    }
    return session->copyCloudLocked(out);
}

int bpsGetCloud(BpsHandle h, BpsCloudBuffer* out)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsGetCloud");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    return session->copyCloudLocked(out);
}

int bpsCancelPending(BpsHandle h)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsCancelPending");
    }
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->cancelRequested = true;
    }
    session->cloudCv.notify_all();
    emitLog(2, "MockCapture", h, session->pendingRequestId, session->generation,
            "bpsCancelPending", 0, BPS_OK, "pending request cancelled");
    return BPS_OK;
}

int bpsRegisterCloudCallback(BpsHandle h, BpsCloudCallback cb, void* userData)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsRegisterCloudCallback");
    }
    const int id = session->callbacks.addCloud(cb, userData);
    if (id < 0) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsRegisterCloudCallback: cb is NULL");
    }
    return id;
}

int bpsUnregisterCloudCallback(BpsHandle h, int subscriptionId)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsUnregisterCloudCallback");
    }
    if (!session->callbacks.removeCloud(subscriptionId)) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsUnregisterCloudCallback: subscription id not found");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    return BPS_OK;
}

int bpsRegisterStatusCallback(BpsHandle h, BpsStatusCallback cb, void* userData)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsRegisterStatusCallback");
    }
    const int id = session->callbacks.addStatus(cb, userData);
    if (id < 0) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsRegisterStatusCallback: cb is NULL");
    }
    return id;
}

int bpsUnregisterStatusCallback(BpsHandle h, int subscriptionId)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsUnregisterStatusCallback");
    }
    if (!session->callbacks.removeStatus(subscriptionId)) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsUnregisterStatusCallback: subscription id not found");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    return BPS_OK;
}

int bpsGetProjectorCount(BpsHandle h)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsGetProjectorCount");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    return session->projectorReady ? 1 : 0;
}

int bpsGetProjectorSerial(BpsHandle h, int index, BpsProjectorInfo* out)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsGetProjectorSerial");
    }
    if (!out) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsGetProjectorSerial: out is NULL");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    if (index != 0 || !session->projectorReady) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsGetProjectorSerial: index out of range");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    *out = session->snapshot.projector;
    return BPS_OK;
}

int bpsSetCameraParamsV2(BpsHandle h, const BpsCameraParams* params)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsSetCameraParamsV2");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    std::string validation;
    const int validationRc = bps::contract::validateCameraParams(
        params, !(session->reconConfigured || session->reconRunning), validation);
    if (validationRc != BPS_OK) {
        setError(session.get(), validationRc, "BPS", "bpsSetCameraParamsV2: " + validation);
        return validationRc;
    }
    if (params->validFields & BPS_CAMERA_FIELD_RESOLUTION) {
        if (params->width != session->camera.width || params->height != session->camera.height) {
            setError(session.get(), BPS_ERR_UNSUPPORTED, "BPS",
                     "bpsSetCameraParamsV2: resolution change is not exposed");
            return BPS_ERR_UNSUPPORTED;
        }
    }

    BpsCameraParams next = session->camera;
    next.validFields = params->validFields;
    next.appliedFields = params->validFields;
    if (next.appliedFields & BPS_CAMERA_FIELD_EXPOSURE) next.exposureUs = params->exposureUs;
    if (next.appliedFields & BPS_CAMERA_FIELD_GAIN) next.gainDb = params->gainDb;
    if (next.appliedFields & BPS_CAMERA_FIELD_TRIGGER_SOURCE) next.triggerSource = params->triggerSource;
    if (next.appliedFields & BPS_CAMERA_FIELD_TRIGGER_ACTIVATION) {
        next.triggerActivation = params->triggerActivation;
    }
    if (next.appliedFields & BPS_CAMERA_FIELD_CAPTURE_MODE) next.captureMode = params->captureMode;
    if (next.appliedFields & BPS_CAMERA_FIELD_RESOLUTION) {
        next.width = params->width;
        next.height = params->height;
    }
    session->camera = next;
    session->snapshot.cameraTriggerSource = next.triggerSource;
    session->snapshot.cameraTriggerActivation = next.triggerActivation;
    session->snapshot.cameraWidth = next.width;
    session->snapshot.cameraHeight = next.height;
    session->snapshot.camera.width = next.width;
    session->snapshot.camera.height = next.height;
    emitLog(2, "MockCamera", h, 0, session->generation,
            "bpsSetCameraParamsV2", 0, BPS_OK, "camera parameters applied");
    return BPS_OK;
}

int bpsGetCameraParamsV2(BpsHandle h, BpsCameraParams* params)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsGetCameraParamsV2");
    }
    if (!validStructSize(params, sizeof(BpsCameraParams))) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsGetCameraParamsV2: invalid params/structSize");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    *params = session->camera;
    return BPS_OK;
}

int bpsSetProjectorParamsV2(BpsHandle h, const BpsProjectorParams* params)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsSetProjectorParamsV2");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    std::string validation;
    const int validationRc = bps::contract::validateProjectorParams(
        params, !(session->reconConfigured || session->reconRunning), validation);
    if (validationRc != BPS_OK) {
        setError(session.get(), validationRc, "BPS", "bpsSetProjectorParamsV2: " + validation);
        return validationRc;
    }

    BpsProjectorParams next = session->projector;
    next.validFields = params->validFields;
    next.appliedFields = params->validFields;
    for (int i = 0; i < 3; ++i) {
        if (next.appliedFields & (BPS_PROJECTOR_FIELD_LED_R << i)) {
            next.ledCurrent[i] = params->ledCurrent[i];
        }
    }
    if (next.appliedFields & BPS_PROJECTOR_FIELD_BRIGHTNESS) {
        next.ledBrightnessPercent = params->ledBrightnessPercent;
    }
    if (next.appliedFields & BPS_PROJECTOR_FIELD_PATTERN) next.patternIndex = params->patternIndex;
    if (next.appliedFields & BPS_PROJECTOR_FIELD_EXPOSURE) {
        next.exposureUs = params->exposureUs;
        next.framePeriodUs = next.exposureUs;
    }
    if (next.appliedFields & BPS_PROJECTOR_FIELD_TRIGGER_SOURCE) {
        next.triggerSource = params->triggerSource;
    }
    if (next.appliedFields & BPS_PROJECTOR_FIELD_TRIGGER_ACTIVATION) {
        next.triggerActivation = params->triggerActivation;
    }
    session->projector = next;
    session->snapshot.projectorTriggerSource = next.triggerSource;
    session->snapshot.projectorTriggerActivation = next.triggerActivation;
    emitLog(2, "MockProjector", h, 0, session->generation,
            "bpsSetProjectorParamsV2", 0, BPS_OK, "projector parameters applied");
    return BPS_OK;
}

int bpsGetProjectorParamsV2(BpsHandle h, BpsProjectorParams* params)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsGetProjectorParamsV2");
    }
    if (!validStructSize(params, sizeof(BpsProjectorParams))) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsGetProjectorParamsV2: invalid params/structSize");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    *params = session->projector;
    params->playbackState = !session->projectorReady ? BPS_PROJECTOR_STATE_QUERY_FAILED
        : ((session->reconRunning && !session->reconPaused) ? BPS_PROJECTOR_STATE_PLAYING
                                                          : BPS_PROJECTOR_STATE_STOPPED);
    return BPS_OK;
}

int bpsGetProjectorStateV2(BpsHandle h)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsGetProjectorStateV2");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    if (!session->projectorReady) {
        return BPS_PROJECTOR_STATE_QUERY_FAILED;
    }
    return session->reconRunning && !session->reconPaused
        ? BPS_PROJECTOR_STATE_PLAYING : BPS_PROJECTOR_STATE_STOPPED;
}

int bpsSetCameraParams(BpsHandle h, float exposureUs, float gainDb)
{
    BpsCameraParams params{};
    params.structSize = sizeof(params);
    if (exposureUs > 0.0f) params.validFields |= BPS_CAMERA_FIELD_EXPOSURE;
    if (gainDb > 0.0f) params.validFields |= BPS_CAMERA_FIELD_GAIN;
    params.exposureUs = exposureUs;
    params.gainDb = gainDb;
    return bpsSetCameraParamsV2(h, &params);
}

int bpsGetCameraParams(BpsHandle h, float* exposureUs, float* gainDb)
{
    BpsCameraParams params{};
    params.structSize = sizeof(params);
    const int rc = bpsGetCameraParamsV2(h, &params);
    if (rc == BPS_OK) {
        if (exposureUs) *exposureUs = params.exposureUs;
        if (gainDb) *gainDb = params.gainDb;
    }
    return rc;
}

int bpsGetCameraResolution(BpsHandle h, int* width, int* height)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsGetCameraResolution");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    if (width) *width = session->camera.width;
    if (height) *height = session->camera.height;
    return BPS_OK;
}

int bpsSetProjectorParams(BpsHandle h, int ledCurrent, int projTag,
                          int exposureUs, int trigger)
{
    BpsProjectorParams params{};
    params.structSize = sizeof(params);
    if (ledCurrent > 0) {
        params.validFields |= BPS_PROJECTOR_FIELD_LED_R | BPS_PROJECTOR_FIELD_LED_G
            | BPS_PROJECTOR_FIELD_LED_B;
        params.ledCurrent[0] = params.ledCurrent[1] = params.ledCurrent[2] = ledCurrent;
    }
    if (projTag > 0) params.validFields |= BPS_PROJECTOR_FIELD_PATTERN;
    if (exposureUs > 0) params.validFields |= BPS_PROJECTOR_FIELD_EXPOSURE;
    if (trigger >= 0) params.validFields |= BPS_PROJECTOR_FIELD_TRIGGER_SOURCE;
    params.patternIndex = projTag;
    params.exposureUs = exposureUs;
    params.triggerSource = trigger == 0 ? BPS_PROJECTOR_TRIGGER_INTERNAL
                                        : BPS_PROJECTOR_TRIGGER_EXTERNAL;
    params.triggerActivation = trigger == 2 ? BPS_TRIG_ACTIVATION_FALLING
                                            : BPS_TRIG_ACTIVATION_RISING;
    return bpsSetProjectorParamsV2(h, &params);
}

int bpsGetProjectorState(BpsHandle h)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsGetProjectorState");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    if (!session->projectorReady) {
        return -1;
    }
    return session->reconRunning && !session->reconPaused ? 2 : 0;
}

int bpsSetFramesPerBatch(BpsHandle h, int framesPerBatch)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsSetFramesPerBatch");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    if (framesPerBatch <= 0) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsSetFramesPerBatch: framesPerBatch must be > 0");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    if (session->reconConfigured || session->reconRunning) {
        setError(session.get(), BPS_ERR_BUSY, "BPS",
                 "bpsSetFramesPerBatch: cannot change while running");
        return BPS_ERR_BUSY;
    }
    session->framesPerBatch = framesPerBatch;
    return BPS_OK;
}

int bpsPauseRecon(BpsHandle h)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsPauseRecon");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    if (session->reconMode != BPS_MODE_ONLINE || !session->reconConfigured
        || !session->reconRunning) {
        setError(session.get(), BPS_ERR_BUSY, "BPS", "bpsPauseRecon: not running online");
        return BPS_ERR_BUSY;
    }
    if (session->reconPaused) {
        return BPS_OK;
    }
    session->reconPaused = true;
    session->callbacks.emitStatus(h, BPS_STATUS_RECON_PAUSED, "recon paused");
    return BPS_OK;
}

int bpsResumeRecon(BpsHandle h)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsResumeRecon");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    if (!session->reconPaused) {
        return BPS_OK;
    }
    if (!session->reconConfigured) {
        setError(session.get(), BPS_ERR_BUSY, "BPS", "bpsResumeRecon: no pipeline");
        return BPS_ERR_BUSY;
    }
    session->reconPaused = false;
    session->callbacks.emitStatus(h, BPS_STATUS_RECON_RESUMED, "recon resumed");
    return BPS_OK;
}

int bpsIsReconPaused(BpsHandle h)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsIsReconPaused");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    return session->reconPaused ? 1 : 0;
}

int bpsRegisterFrameCallback(BpsHandle h, BpsFrameCallback cb, void* userData)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsRegisterFrameCallback");
    }
    const int id = session->callbacks.addFrame(cb, userData);
    if (id < 0) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsRegisterFrameCallback: cb is NULL");
    }
    return id;
}

int bpsUnregisterFrameCallback(BpsHandle h, int subscriptionId)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsUnregisterFrameCallback");
    }
    if (!session->callbacks.removeFrame(subscriptionId)) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsUnregisterFrameCallback: subscription id not found");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    return BPS_OK;
}

int bpsStartPreview(BpsHandle h)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsStartPreview");
    }
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        if (session->reconConfigured || session->reconRunning) {
            setError(session.get(), BPS_ERR_BUSY, "BPS",
                     "bpsStartPreview: reconstruction is active");
            return BPS_ERR_BUSY;
        }
        if (session->previewing) {
            return BPS_OK;
        }
        session->previewing = true;
    }
    try {
        session->startWorker(WorkerKind::Preview);
    } catch (const std::exception&) {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->previewing = false;
        setError(session.get(), BPS_ERR_INTERNAL, "BPS", "bpsStartPreview: worker creation failed");
        return BPS_ERR_INTERNAL;
    }
    return BPS_OK;
}

int bpsStopPreview(BpsHandle h)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsStopPreview");
    }
    std::thread threadToJoin;
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->previewing = false;
        session->stopping = true;
        session->cloudCv.notify_all();
        threadToJoin = std::move(session->worker);
    }
    if (threadToJoin.joinable()) {
        if (threadToJoin.get_id() == std::this_thread::get_id()) {
            threadToJoin.detach();
        } else {
            threadToJoin.join();
        }
    }
    return BPS_OK;
}

int bpsIsPreviewing(BpsHandle h)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsIsPreviewing");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    return session->previewing ? 1 : 0;
}

int bpsGetStats(BpsHandle h, double* fps, int* pointCount,
                long long* batches, long long* droppedBatches)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsGetStats");
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    if (fps) *fps = session->latestFps;
    if (pointCount) *pointCount = static_cast<int>(session->latestCloud.size() / 3);
    if (batches) *batches = session->batches;
    if (droppedBatches) *droppedBatches = session->droppedBatches;
    return BPS_OK;
}

int bpsGetStatsV2(BpsHandle h, BpsStatsSnapshot* out)
{
    const auto session = findSession(h);
    if (!session) {
        return invalidHandle("bpsGetStatsV2");
    }
    if (!out || out->structSize != sizeof(BpsStatsSnapshot)) {
        setError(session.get(), BPS_ERR_INVALID_ARGUMENT, "BPS",
                 "bpsGetStatsV2: invalid output/size");
        return BPS_ERR_INVALID_ARGUMENT;
    }
    std::lock_guard<std::mutex> lock(session->mutex);
    out->fps = session->latestFps;
    out->pointCount = static_cast<int>(session->latestCloud.size() / 3);
    out->projectorState = !session->projectorReady ? BPS_PROJECTOR_STATE_QUERY_FAILED
        : (session->reconRunning && !session->reconPaused ? BPS_PROJECTOR_STATE_PLAYING
                                                           : BPS_PROJECTOR_STATE_STOPPED);
    out->reconRunning = session->reconRunning ? 1 : 0;
    out->previewing = session->previewing ? 1 : 0;
    out->batches = session->batches;
    out->droppedBatches = session->droppedBatches;
    out->latestSequence = session->latestSequence;
    out->lastBatchIntervalMs = session->lastBatchIntervalMs;
    out->lastCloudLatencyMs = session->lastCloudLatencyMs;
    out->lastCaptureMs = session->lastCaptureMs;
    return BPS_OK;
}

} // extern "C"
