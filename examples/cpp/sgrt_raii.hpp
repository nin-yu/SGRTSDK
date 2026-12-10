#pragma once

// Header-only RAII ownership for BPSSDK ABI 2. Link against BPSSDK.lib and
// include <sgrt/bps/bps_c_api.h>. No Qt or C++ runtime objects cross the ABI.

#include <sgrt/bps/bps_c_api.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace sgrt::raii {

static_assert(BPS_INVALID_HANDLE == 0);

class BpsHandle {
public:
    using NativeHandle = ::BpsHandle;
    static constexpr NativeHandle kInvalidHandle = static_cast<NativeHandle>(0);
    using CloudFn = std::function<void(NativeHandle, const float*, int, double)>;
    using StatusFn = std::function<void(NativeHandle, int, const char*)>;

    BpsHandle() = default;
    ~BpsHandle() { Dispose(); }
    BpsHandle(const BpsHandle&) = delete;
    BpsHandle& operator=(const BpsHandle&) = delete;
    BpsHandle(BpsHandle&& other) noexcept
        : handle_(std::exchange(other.handle_, kInvalidHandle)) {}
    BpsHandle& operator=(BpsHandle&& other) noexcept {
        if (this != &other) {
            Dispose();
            handle_ = std::exchange(other.handle_, kInvalidHandle);
        }
        return *this;
    }

    static BpsHandle Create(const ::BpsDeviceConfig& config) {
        BpsHandle result;
        result.handle_ = bpsCreate(&config);
        if (!result.handle_) {
            const char* message = bpsGetLastError(kInvalidHandle);
            throw std::runtime_error(std::string("bpsCreate failed: ") +
                                     (message ? message : "unknown error"));
        }
        return result;
    }

    void Dispose() noexcept {
        // Callback trampolines store `this`; unregister before destroying them
        // or the native session. Registrations cannot outlive their owner.
        callbacks_.clear();
        if (handle_ != kInvalidHandle) {
            bpsDestroy(handle_);
            handle_ = kInvalidHandle;
        }
    }

    NativeHandle get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_ != kInvalidHandle; }

    void RegisterCloud(const CloudFn& fn) {
        if (!fn) throw std::invalid_argument("cloud callback is empty");
        add(std::make_unique<CallbackRegistration<CloudFn, ::BpsCloudCallback>>(
            *this, fn,
            bpsRegisterCloudCallback,
            bpsUnregisterCloudCallback));
    }

    void RegisterStatus(const StatusFn& fn) {
        if (!fn) throw std::invalid_argument("status callback is empty");
        add(std::make_unique<CallbackRegistration<StatusFn, ::BpsStatusCallback>>(
            *this, fn,
            bpsRegisterStatusCallback,
            bpsUnregisterStatusCallback));
    }

private:
    class CallbackBase {
    public:
        virtual ~CallbackBase() = default;
    };

    template <typename Fn, typename NativeCallback>
    class CallbackRegistration final : public CallbackBase {
    public:
        using Register = int (*)(NativeHandle, NativeCallback, void*);
        using Unregister = int (*)(NativeHandle, int);

        CallbackRegistration(BpsHandle& owner, Fn fn, Register reg, Unregister unreg)
            : owner_(owner), fn_(std::move(fn)), unregister_(unreg) {
            const int rc = reg(owner_.handle_, &CallbackRegistration::trampoline, this);
            if (rc < BPS_OK) {
                throw std::runtime_error(owner_.error("register callback") +
                                         " native rc=" + std::to_string(rc));
            }
            subscriptionId_ = rc;
        }

        ~CallbackRegistration() override {
            unregister_(owner_.handle_, subscriptionId_);
        }

    private:
        static void trampoline(NativeHandle handle, const float* xyz, int count,
                               double fps, void* user) {
            try {
                static_cast<CallbackRegistration*>(user)->fn_(handle, xyz, count, fps);
            } catch (...) {
                // User exceptions must not escape into SDK worker threads.
            }
        }

        static void trampoline(NativeHandle handle, int code, const char* message,
                               void* user) {
            try {
                static_cast<CallbackRegistration*>(user)->fn_(handle, code, message);
            } catch (...) {
                // User exceptions must not escape into SDK worker threads.
            }
        }

        BpsHandle& owner_;
        Fn fn_;
        Unregister unregister_;
        int subscriptionId_ = -1;
    };

    void add(std::unique_ptr<CallbackBase> registration) {
        // Roll back on allocation failure so no native callback can point at a
        // destroyed registration. The new callback is unregistered first.
        callbacks_.push_back(std::move(registration));
    }

    std::string error(const char* operation) const {
        BpsErrorInfo info{};
        bpsGetLastErrorInfo(handle_, &info);
        const char* message = bpsGetLastError(handle_);
        return std::string(operation) + ": code=" + std::to_string(info.code) +
               " module=" + info.module + " text=" + (message ? message : "");
    }

    NativeHandle handle_ = kInvalidHandle;
    std::vector<std::unique_ptr<CallbackBase>> callbacks_;
};

// Compile-time checks against the authoritative public headers. These also
// guard the ctypes smoke's expected MSVC x64 layout.
static_assert(sizeof(::BpsDeviceInfo) == 260);
static_assert(offsetof(::BpsDeviceInfo, serialNumber) == 68);
static_assert(offsetof(::BpsDeviceInfo, interfaceType) == 244);
static_assert(sizeof(::BpsDeviceConfig) == 212);
static_assert(offsetof(::BpsDeviceConfig, validFields) == 172);
static_assert(sizeof(::BpsReconParams) == 56);
static_assert(sizeof(::BpsProjectorInfo) == 200);
static_assert(sizeof(::BpsCameraParams) == 96);
static_assert(offsetof(::BpsCameraParams, frameRate) == 48);
static_assert(sizeof(::BpsProjectorParams) == 56);
static_assert(sizeof(::BpsDeviceSnapshot) == 1080);
static_assert(offsetof(::BpsDeviceSnapshot, calibrationPath) == 488);
static_assert(offsetof(::BpsDeviceSnapshot, calibrationMtimeMs) == 1000);
static_assert(sizeof(::BpsCloudBuffer) == 40);
static_assert(sizeof(::BpsErrorInfo) == 356);
static_assert(offsetof(::BpsErrorInfo, device) == 292);
static_assert(sizeof(::BpsHealthStatus) == 288);
static_assert(sizeof(::BpsStatsSnapshot) == 80);
static_assert(offsetof(::BpsStatsSnapshot, batches) == 32);
static_assert(BPS_ABI_VERSION == 2);

} // namespace sgrt::raii
