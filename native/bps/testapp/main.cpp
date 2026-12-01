// ============================================================
// BpsSdkTestApp — BPSSDK 控制台验证程序（无 GUI）
//
// P1 验收路径：
//   枚举相机 → bpsCreate → bpsLoadCalibration → bpsStartRecon(OneShot)
//   → 收敛点云回调 → bpsStopRecon → bpsDestroy
//
// 默认 **不进入 Qt 事件循环**（不调用 app.exec()），以实证点云回调
// 确实由处理线程直接送达、无需队列信号；--with-event-loop 则在轮询中
// 穿插 processEvents()，对比另一种宿主形态。
//
// 设备依赖实测，需接上相机与投影仪。输出全部为英文，避免控制台编码问题。
// ============================================================

#include "bps_c_api.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

std::atomic<int>    g_cloudCount{0};
std::atomic<int>    g_lastPointCount{0};
std::atomic<int>    g_statusCount{0};
std::atomic<double> g_lastFps{0.0};

std::atomic<long long> g_firstCloudMs{0};
std::atomic<long long> g_prevCloudMs{0};
std::atomic<long long> g_lastCloudMs{0};
std::atomic<double>    g_gapMinMs{1e18};
std::atomic<double>    g_gapMaxMs{0.0};
std::atomic<double>    g_bboxCostMs{0.0};
std::atomic<int>       g_minPoints{0};
std::atomic<int>       g_maxPoints{0};

long long steadyMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

void onCloud(BpsHandle h, const float* xyz, int count, double fps, void* /*userData*/)
{
    const long long now = steadyMs();
    const int n = g_cloudCount.fetch_add(1) + 1;
    g_lastPointCount.store(count);
    g_lastFps.store(fps);

    if (n == 1) {
        g_firstCloudMs.store(now);
        g_minPoints.store(count);
        g_maxPoints.store(count);
    } else {
        const double gap = static_cast<double>(now - g_prevCloudMs.load());
        if (gap < g_gapMinMs.load()) g_gapMinMs.store(gap);
        if (gap > g_gapMaxMs.load()) g_gapMaxMs.store(gap);
        if (count < g_minPoints.load()) g_minPoints.store(count);
        if (count > g_maxPoints.load()) g_maxPoints.store(count);
    }
    g_prevCloudMs.store(now);
    g_lastCloudMs.store(now);

    // 包围盒：验证数值不是垃圾；与 Mono-BPS UI 路径比对时看这三组数
    const long long bboxStart = steadyMs();
    float minX = 1e30f, minY = 1e30f, minZ = 1e30f;
    float maxX = -1e30f, maxY = -1e30f, maxZ = -1e30f;
    for (int i = 0; i < count; ++i) {
        const float x = xyz[i * 3 + 0];
        const float y = xyz[i * 3 + 1];
        const float z = xyz[i * 3 + 2];
        if (x < minX) minX = x;
        if (x > maxX) maxX = x;
        if (y < minY) minY = y;
        if (y > maxY) maxY = y;
        if (z < minZ) minZ = z;
        if (z > maxZ) maxZ = z;
    }
    g_bboxCostMs.store(static_cast<double>(steadyMs() - bboxStart));
    std::printf("[cloud#%d] handle=%llu count=%d fps=%.2f t=%lldms "
                "bbox X[%.1f,%.1f] Y[%.1f,%.1f] Z[%.1f,%.1f]\n",
                n, static_cast<unsigned long long>(h), count, fps, now,
                minX, maxX, minY, maxY, minZ, maxZ);
    std::fflush(stdout);
}

void onStatus(BpsHandle /*h*/, int code, const char* msg, void* /*userData*/)
{
    g_statusCount.fetch_add(1);
    std::printf("[status] code=%d msg=%s\n", code, msg ? msg : "");
    std::fflush(stdout);
}

void printUsage(const char* exe)
{
    std::printf(
        "BPSSDK testapp (console, no GUI)\n"
        "Usage:\n"
        "  %s                                    enumerate cameras only\n"
        "  %s <camSN> <projSN> <calibXml> [projTag] [trigger] [exposeUs] [frames]\n"
        "       [--with-event-loop] [--stress N] [--online SEC]\n"
        "\n"
        "  defaults: projTag=4 (GC+4PS)  trigger=0 (internal)  exposeUs=100000  frames=9\n"
        "  --with-event-loop : call processEvents() inside the poll loop\n"
        "  --stress N        : only open/close devices N times (no recon), then exit\n"
        "  --online SEC      : continuous recon (BPS_MODE_ONLINE) for SEC seconds, then stop\n"
        "  --qt-only         : create QCoreApplication then exit (diagnostic)\n"
        "  --leak-app        : leak QCoreApplication so DLL statics die first (diagnostic)\n",
        exe, exe);
}

} // namespace

static int runBody(int argc, char** argv)
{
    std::printf("[step] QCoreApplication ok\n");

    char version[32] = {0};
    bpsSdkVersion(version, sizeof(version));
    std::printf("BPSSDK version %s\n", version);

    bool withEventLoop = false;
    bool qtOnly        = false;
    int  stressCount   = 0;
    int  onlineSeconds = 0;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--with-event-loop") == 0) {
            withEventLoop = true;
        } else if (std::strcmp(argv[i], "--leak-app") == 0) {
            /* 由 main 处理，这里只是跳过，避免被当成位置参数 */
        } else if (std::strcmp(argv[i], "--qt-only") == 0) {
            qtOnly = true;
        } else if (std::strcmp(argv[i], "--stress") == 0 && i + 1 < argc) {
            stressCount = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--online") == 0 && i + 1 < argc) {
            onlineSeconds = std::atoi(argv[++i]);
        } else {
            args.push_back(argv[i]);
        }
    }

    // ── 诊断模式：只创建 QCoreApplication 后立刻返回，用于二分退出期崩溃 ──
    if (qtOnly) {
        std::printf("[qt-only] returning without any bps* call\n");
        return 0;
    }

    // ── 无参数：仅枚举相机 ──
    if (args.empty()) {
        printUsage(argv[0]);
        std::printf("[step] calling bpsEnumerateCameras...\n");
        BpsDeviceInfo infos[16];
        int written = 0;
        const int found = bpsEnumerateCameras(infos, 16, &written);
        std::printf("[step] bpsEnumerateCameras returned\n");
        std::printf("bpsEnumerateCameras: found=%d written=%d\n", found, written);
        for (int i = 0; i < written; ++i) {
            std::printf("  [%d] vendor=%d SN=%s model=%s ifType=%d ip=%s\n",
                        i, infos[i].vendor, infos[i].serialNumber,
                        infos[i].modelName, infos[i].interfaceType, infos[i].ipAddress);
        }
        return (found < 0) ? 2 : 0;
    }

    if (args.size() < 3) {
        printUsage(argv[0]);
        return 1;
    }

    BpsDeviceConfig cfg;
    std::memset(&cfg, 0, sizeof(cfg));
    std::snprintf(cfg.cameraSerialNumber,    sizeof(cfg.cameraSerialNumber),    "%s", args[0].c_str());
    std::snprintf(cfg.projectorSerialNumber, sizeof(cfg.projectorSerialNumber), "%s", args[1].c_str());
    cfg.projectorPatternIndex = (args.size() > 3) ? std::atoi(args[3].c_str()) : 4;
    cfg.projectorTrigger      = (args.size() > 4) ? std::atoi(args[4].c_str()) : 0;
    cfg.exposureUs            = (args.size() > 5) ? std::atoi(args[5].c_str()) : 100000;
    cfg.framesPerBatch        = (args.size() > 6) ? std::atoi(args[6].c_str()) : 9;

    const std::string calibXml = args[2];

    std::printf("config: camSN=%s projSN=%s projTag=%d trigger=%d expose=%dus frames=%d\n",
                cfg.cameraSerialNumber, cfg.projectorSerialNumber, cfg.projectorPatternIndex,
                cfg.projectorTrigger, cfg.exposureUs, cfg.framesPerBatch);
    std::printf("calib : %s\n", calibXml.c_str());

    // ── 仅做开/关设备压力测试（P1 验收：20 次不泄漏句柄、不残留 HID）──
    if (stressCount > 0) {
        int failures = 0;
        for (int i = 0; i < stressCount; ++i) {
            BpsHandle h = bpsCreate(&cfg);
            if (h == BPS_INVALID_HANDLE) {
                std::printf("stress[%d] bpsCreate FAILED: %s\n", i, bpsGetLastError(BPS_INVALID_HANDLE));
                ++failures;
                continue;
            }
            bpsDestroy(h);
            std::printf("stress[%d] ok\n", i);
            std::fflush(stdout);
        }
        std::printf("stress done: %d iterations, %d failures\n", stressCount, failures);
        return failures == 0 ? 0 : 6;
    }

    // ── 完整 OneShot 链路 ──
    BpsHandle h = bpsCreate(&cfg);
    if (h == BPS_INVALID_HANDLE) {
        std::printf("FATAL bpsCreate failed: %s\n", bpsGetLastError(BPS_INVALID_HANDLE));
        return 3;
    }
    std::printf("bpsCreate ok, handle=%llu\n", static_cast<unsigned long long>(h));

    if (bpsLoadCalibration(h, calibXml.c_str(), 1.0) != 0) {
        std::printf("FATAL bpsLoadCalibration failed: %s\n", bpsGetLastError(h));
        bpsDestroy(h);
        return 4;
    }

    char trigger[32] = {0};
    bpsGetTriggerSource(h, trigger, sizeof(trigger));
    std::printf("resolved trigger source: '%s'\n", trigger);

    bpsRegisterStatusCallback(h, onStatus, nullptr);
    const int cloudSub = bpsRegisterCloudCallback(h, onCloud, nullptr);
    std::printf("cloud subscription id = %d\n", cloudSub);
    if (cloudSub <= 0) {
        std::printf("FATAL bpsRegisterCloudCallback failed\n");
        bpsDestroy(h);
        return 4;
    }

    // 全 0 参数 → 走引擎默认（GC+PS / 5+4 / 16 周期 / 阈值 70）
    BpsReconParams rp;
    std::memset(&rp, 0, sizeof(rp));
    bpsSetReconParams(h, &rp);

    const int mode = (onlineSeconds > 0) ? BPS_MODE_ONLINE : BPS_MODE_ONESHOT;
    const long long startMs = steadyMs();
    if (bpsStartRecon(h, mode) != 0) {
        std::printf("FATAL bpsStartRecon failed: %s\n", bpsGetLastError(h));
        bpsDestroy(h);
        return 5;
    }
    std::printf("bpsStartRecon(%s) ok; waiting for point cloud...\n",
                (mode == BPS_MODE_ONLINE) ? "Online" : "OneShot");
    std::fflush(stdout);

    // ── 轮询等待：OneShot 收云后静默 3s 或 20s 上限；Online 跑满指定秒数 ──
    QElapsedTimer total;
    QElapsedTimer sinceLast;
    total.start();
    sinceLast.start();
    int lastSeen = 0;
    bool selfStopped = false;
    const int budgetMs = (onlineSeconds > 0) ? onlineSeconds * 1000 : 20000;
    while (total.elapsed() < budgetMs) {
        if (withEventLoop) {
            QCoreApplication::processEvents();
        }
        QThread::msleep(50);

        const int seen = g_cloudCount.load();
        if (seen != lastSeen) {
            lastSeen = seen;
            sinceLast.restart();
        }
        if (onlineSeconds > 0) {
            if (bpsIsReconRunning(h) == 0) {
                selfStopped = true;
                std::printf("[warn] pipeline stopped by itself at %lld ms\n",
                            static_cast<long long>(total.elapsed()));
                break;
            }
            continue;
        }
        if (seen >= 1 && sinceLast.elapsed() > 3000) {
            break;
        }
        if (seen >= 1 && bpsIsReconRunning(h) == 0) {
            break;
        }
    }

    const long long runMs = static_cast<long long>(total.elapsed());
    bpsStopRecon(h);
    bpsDestroy(h);

    const int clouds = g_cloudCount.load();
    std::printf("\n===== summary =====\n");
    std::printf("mode              : %s\n", (mode == BPS_MODE_ONLINE) ? "Online" : "OneShot");
    std::printf("run duration      : %lld ms\n", runMs);
    std::printf("cloud callbacks   : %d\n", clouds);
    std::printf("status callbacks  : %d\n", g_statusCount.load());
    std::printf("last point count  : %d\n", g_lastPointCount.load());
    std::printf("point count range : [%d, %d]\n", g_minPoints.load(), g_maxPoints.load());
    std::printf("last fps (SDK)    : %.2f\n", g_lastFps.load());
    if (clouds >= 1) {
        std::printf("start->first cloud: %lld ms\n", g_firstCloudMs.load() - startMs);
    }
    if (clouds >= 2) {
        const double spanMs = static_cast<double>(g_lastCloudMs.load() - g_firstCloudMs.load());
        std::printf("measured fps      : %.3f  (%d intervals over %.0f ms)\n",
                    (clouds - 1) * 1000.0 / spanMs, clouds - 1, spanMs);
        std::printf("cloud gap min/max : %.1f / %.1f ms\n",
                    g_gapMinMs.load(), g_gapMaxMs.load());
    }
    std::printf("bbox cost in cb   : %.1f ms (last callback)\n", g_bboxCostMs.load());
    std::printf("self stopped      : %s\n", selfStopped ? "yes" : "no");
    std::printf("event loop        : %s\n", withEventLoop ? "processEvents in loop" : "none");
    std::printf("===================\n");

    return (clouds > 0) ? 0 : 7;
}

// ============================================================
// 入口
//
// 关于 --leak-app（退出期诊断）：
// 实测发现：只要调用了 CCM_Enumerate（即进入 CameraControlDLL 并首次构造
// CameraManager::instance()），进程正常退出时必然 abort（0xC0000409）。
// 二分结论（退出码用 delayed expansion 读取，排除 %errorlevel% 读旧值）：
//   --qt-only（已调 bpsSdkVersion，已加载 CameraControlDLL.dll，但不构造
//             CameraManager）                                    → 0
//   调用 bpsEnumerateCameras                                    → abort
//   --leak-app（故意泄漏 QCoreApplication）                      → 仍 abort
//   --exit-now（std::_Exit 跳过静态析构）                        → 仍 abort（已移除）
//
// 三点推论：
//   1) 加载/分离 CameraControlDLL.dll 及其导入的 MVSDKmd/MvCameraControl 无害；
//      只有构造 CameraManager 才崩 → 缺陷在 CameraManager 的静态析构。
//   2) 不是宿主销毁顺序问题（泄漏 app 也崩）。
//   3) std::_Exit 无效：ExitProcess 仍会为每个已加载 DLL 调 DllMain(DLL_PROCESS_DETACH)，
//      DLL 内 CRT 的 atexit 处理器照常跑，故"跳过静态析构"在 DLL 形态下不成立。
//
// 根因（cdb 崩溃栈确证）：
//   ExitProcess → LdrShutdownProcess → CameraControlDLL 的 DllMain(DLL_PROCESS_DETACH)
//     → ucrtbase!execute_onexit_table → ~CameraManager（栈静态单例）
//       → ~HikvisionCameraFactory → MV_CC_Finalize()（MVS SDK）
//         → RaiseException(e06d7363) 异常自析构函数逃逸
//           → std::terminate → abort → __fastfail → 0xC0000409
// 即"在 DLL 分离期跑第三方 SDK 反初始化"。Mono-BPS 主 exe 走源码编入不受影响；
// DLL 形态消费方（CameraTestApp / triotrack）会拿到非零退出码。
// 修法见 BPSSDK 设计文档 §11.1 / 待决项 D7，未获确认前不改共享模块。
// ============================================================
int main(int argc, char** argv)
{
    // 无缓冲输出：崩溃时也能看到已执行的步骤（重定向到文件时默认全缓冲会丢日志）
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    bool leakApp = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--leak-app") == 0) {
            leakApp = true;
        }
    }

    if (leakApp) {
        new QCoreApplication(argc, argv);   // 故意泄漏
        return runBody(argc, argv);
    }

    QCoreApplication app(argc, argv);
    return runBody(argc, argv);
}
