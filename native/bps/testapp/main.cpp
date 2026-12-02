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

// 1.1.0 四子命令：预览帧 / 状态分段计数
std::atomic<int>       g_frameCount{0};        // BpsFrameCallback 次数
std::atomic<double>    g_frameFps{0.0};        // 预览帧回调携带的 fps
std::atomic<int>       g_errorStatusCount{0};  // code >= BPS_ERR_DEVICE(3001)
std::atomic<int>       g_warnStatusCount{0};   // 2001..2999
std::atomic<int>       g_oneshotDoneCount{0};  // code == BPS_STATUS_ONESHOT_DONE(1006)

void resetCounters()
{
    g_cloudCount.store(0);
    g_lastPointCount.store(0);
    g_statusCount.store(0);
    g_lastFps.store(0.0);
    g_firstCloudMs.store(0);
    g_prevCloudMs.store(0);
    g_lastCloudMs.store(0);
    g_gapMinMs.store(1e18);
    g_gapMaxMs.store(0.0);
    g_bboxCostMs.store(0.0);
    g_minPoints.store(0);
    g_maxPoints.store(0);
    g_frameCount.store(0);
    g_frameFps.store(0.0);
    g_errorStatusCount.store(0);
    g_warnStatusCount.store(0);
    g_oneshotDoneCount.store(0);
}

// 仅当 token 是纯正整数时才把它当作 --preview 的可选秒数，
// 这样 "--preview --stats" 不会把 "--stats" 误吞成位置/数值参数。
bool isPositiveIntArg(const char* s)
{
    if (s == nullptr || *s == '\0') return false;
    for (const char* p = s; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') return false;
    }
    return std::atoi(s) > 0;
}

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
    // 分段计数：>=3001 为错误，2001..2999 为警告，供 --pause 判定错误码是否刷屏
    if (code >= BPS_ERR_DEVICE) {
        g_errorStatusCount.fetch_add(1);
    } else if (code >= BPS_WARN_BATCH_DROPPED) {
        g_warnStatusCount.fetch_add(1);
    }
    if (code == BPS_STATUS_ONESHOT_DONE) {
        g_oneshotDoneCount.fetch_add(1);   // --oneshot 等的状态 1006
    }
    std::printf("[status] code=%d msg=%s\n", code, msg ? msg : "");
    std::fflush(stdout);
}

// 预览帧回调：只累计帧数与帧率，不触碰 data（回调返回即失效）
void onFrame(BpsHandle /*h*/, const unsigned char* /*data*/, int /*width*/,
             int /*height*/, int /*step*/, int /*pixelFormat*/, double fps,
             void* /*userData*/)
{
    g_frameCount.fetch_add(1);
    g_frameFps.store(fps);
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
        "  --with-event-loop : legacy flag; processEvents() is always active in poll loops\n"
        "  --stress N        : only open/close devices N times (no recon), then exit\n"
        "  --online SEC      : continuous recon (BPS_MODE_ONLINE) for SEC seconds, then stop\n"
        "  --preview [SEC]   : bpsStartPreview for SEC seconds (default 5), require fps>0\n"
        "  --pause           : ONLINE 3s -> bpsPauseRecon 5s -> bpsResumeRecon -> 3s report\n"
        "  --oneshot         : BPS_MODE_ONESHOT -> wait 1006 -> verify -> bpsStopRecon -> preview\n"
        "  --stats           : periodically print bpsGetStats fps/pointCount/batches + projector state\n"
        "  --qt-only         : create QCoreApplication then exit (diagnostic)\n"
        "  --leak-app        : leak QCoreApplication so DLL statics die first (diagnostic)\n"
        "\n"
        "  --preview/--pause/--oneshot/--stats may be combined; each runs with a\n"
        "  fresh session. Without hardware args they are skipped (no device needed).\n",
        exe, exe);
}

// ── 1.1.0 四子命令实现（S1 / issue #1）──
// 每个子命令用 fresh session；返回 0=PASS，非 0=FAIL。无硬件参数时由 runBody
// 走 SKIP 分支，只验证参数解析，不打开设备。

struct SubCommands
{
    bool preview = false;
    int  previewSec = 5;
    bool pause = false;
    bool oneshot = false;
    bool stats = false;

    bool any() const { return preview || pause || oneshot || stats; }
    bool runsScenario() const { return preview || pause || oneshot; }
};

BpsHandle createTestSession(const BpsDeviceConfig& cfg, const std::string& calibXml)
{
    resetCounters();
    BpsHandle h = bpsCreate(&cfg);
    if (h == BPS_INVALID_HANDLE) {
        std::printf("[FAIL] bpsCreate: %s\n", bpsGetLastError(BPS_INVALID_HANDLE));
        return BPS_INVALID_HANDLE;
    }
    if (bpsLoadCalibration(h, calibXml.c_str(), 1.0) != 0) {
        std::printf("[FAIL] bpsLoadCalibration: %s\n", bpsGetLastError(h));
        bpsDestroy(h);
        return BPS_INVALID_HANDLE;
    }
    BpsReconParams rp;
    std::memset(&rp, 0, sizeof(rp));   // 全 0 → 引擎默认（GC+PS / 5+4）
    bpsSetReconParams(h, &rp);
    bpsRegisterStatusCallback(h, onStatus, nullptr);
    bpsRegisterCloudCallback(h, onCloud, nullptr);
    bpsRegisterFrameCallback(h, onFrame, nullptr);
    return h;
}

void printStats(BpsHandle h, const char* tag)
{
    double fps = 0.0;
    int points = 0;
    long long batches = 0, dropped = 0;
    if (bpsGetStats(h, &fps, &points, &batches, &dropped) == 0) {
        std::printf("[stats] %-8s fps=%.2f points=%d batches=%lld dropped=%lld projState=%d\n",
                    tag, fps, points, batches, dropped, bpsGetProjectorState(h));
    }
}

// CameraControlDLL 的帧回调、重建管线信号都以 qApp 为 receiver 走
// Qt::QueuedConnection。注销连接不会移除已经排在事件队列里的 QMetaCallEvent，
// 若会话已销毁，下一个 fresh session 的 processEvents() 会把残留事件派发到
// 已释放对象（0xC0000005）。必须在会话对象仍存活时主动排空。
void drainPendingEvents()
{
    for (int i = 0; i < 12; ++i) {
        QCoreApplication::processEvents();
        QThread::msleep(20);
    }
}

template <typename StopWhen>
void pollLoop(BpsHandle h, int durationMs, bool withStats, StopWhen stopWhen)
{
    QElapsedTimer t;
    t.start();
    long long lastStats = 0;
    while (t.elapsed() < durationMs) {
        // CameraControlDLL 的帧回调与重建管线信号用 Qt::QueuedConnection 投递到
        // qApp。本控制台程序没有 exec() 事件循环，必须主动派发，否则帧/点云
        // 回调永不触发（表现为「0 帧 / 0 点云」的假失败）。Qt GUI 宿主
        // （如 Trio-Track）自带事件循环，不受影响。
        QCoreApplication::processEvents();
        QThread::msleep(50);
        const long long now = t.elapsed();
        if (withStats && now - lastStats >= 1000) {
            lastStats = now;
            printStats(h, "poll");
        }
        if (stopWhen()) {
            break;
        }
    }
}

int finishSub(const char* name, BpsHandle h, int rc)
{
    bpsStopRecon(h);      // 幂等；未启动过也无副作用
    bpsDestroy(h);
    std::printf("[%s] --%s\n", rc == 0 ? "PASS" : "FAIL", name);
    std::fflush(stdout);
    return rc;
}

int runPreviewSub(const BpsDeviceConfig& cfg, const std::string& calibXml,
                  int seconds, bool withStats)
{
    std::printf("\n===== subcommand --preview (%ds) =====\n", seconds);
    BpsHandle h = createTestSession(cfg, calibXml);
    if (h == BPS_INVALID_HANDLE) return 1;

    int rc = 0;
    if (bpsStartPreview(h) != 0) {
        std::printf("[FAIL] bpsStartPreview: %s\n", bpsGetLastError(h));
        rc = 1;
    } else {
        pollLoop(h, seconds * 1000, withStats, [] { return false; });
        const int frames = g_frameCount.load();
        const double fps = g_frameFps.load();
        std::printf("[preview] frames=%d fps=%.2f isPreviewing=%d (expect 1)\n",
                    frames, fps, bpsIsPreviewing(h));
        if (frames <= 0 || fps <= 0.0 || bpsIsPreviewing(h) != 1) {
            std::printf("[FAIL] preview produced no frames / wrong state\n");
            rc = 1;
        }
        bpsStopPreview(h);
        // 注销帧回调后立刻排空残留 queued 事件（此时控制器仍存活，派发是安全的）
        drainPendingEvents();
        if (bpsIsPreviewing(h) != 0) {
            std::printf("[FAIL] bpsIsPreviewing after stop != 0\n");
            rc = 1;
        }
    }

    // 门禁：重建中 bpsStartPreview 必须返回 -2（预览与硬触发重建互斥）
    if (rc == 0) {
        if (bpsStartRecon(h, BPS_MODE_ONLINE) == 0) {
            // 让 ONLINE worker 稳定进入循环，避免 pipeline->stop() 与线程启动竞态
            pollLoop(h, 600, false, [] { return false; });
            const int prc = bpsStartPreview(h);
            std::printf("[preview] bpsStartPreview during recon rc=%d (expect -2)\n", prc);
            if (prc != -2) {
                std::printf("[FAIL] preview/recon mutual exclusion broken\n");
                rc = 1;
            }
            bpsStopRecon(h);
            drainPendingEvents();
        } else {
            std::printf("[FAIL] cannot start ONLINE recon for mutual-exclusion check: %s\n",
                        bpsGetLastError(h));
            rc = 1;
        }
    }
    return finishSub("preview", h, rc);
}

int runPauseSub(const BpsDeviceConfig& cfg, const std::string& calibXml, bool withStats)
{
    std::printf("\n===== subcommand --pause =====\n");
    BpsHandle h = createTestSession(cfg, calibXml);
    if (h == BPS_INVALID_HANDLE) return 1;

    int rc = 0;
    if (bpsStartRecon(h, BPS_MODE_ONLINE) != 0) {
        std::printf("[FAIL] bpsStartRecon(Online): %s\n", bpsGetLastError(h));
        rc = 1;
    } else {
        pollLoop(h, 3000, withStats, [] { return false; });
        const int cloudsBefore = g_cloudCount.load();
        const int errorsBefore = g_errorStatusCount.load();
        std::printf("[pause] clouds before pause=%d\n", cloudsBefore);

        if (bpsPauseRecon(h) != 0 || bpsIsReconPaused(h) != 1) {
            std::printf("[FAIL] bpsPauseRecon / bpsIsReconPaused: %s\n", bpsGetLastError(h));
            rc = 1;
        } else {
            pollLoop(h, 5000, withStats, [] { return false; });
            const int errorsDuring = g_errorStatusCount.load() - errorsBefore;
            std::printf("[pause] 5s pause: errors=%d (expect 0) warns=%d clouds=%d\n",
                        errorsDuring, g_warnStatusCount.load(), g_cloudCount.load());
            if (errorsDuring != 0) {
                std::printf("[FAIL] 300x error codes emitted during pause (spam)\n");
                rc = 1;
            }
            if (bpsResumeRecon(h) != 0 || bpsIsReconPaused(h) != 0) {
                std::printf("[FAIL] bpsResumeRecon: %s\n", bpsGetLastError(h));
                rc = 1;
            } else {
                const int cloudsAtResume = g_cloudCount.load();
                // D4 口径：恢复后首帧应 <=2s；这里给 6s 观察窗口
                pollLoop(h, 6000, withStats, [] { return false; });
                const int cloudsAfter = g_cloudCount.load();
                std::printf("[pause] clouds at/after resume=%d/%d (before=%d)\n",
                            cloudsAtResume, cloudsAfter, cloudsBefore);
                if (cloudsAfter <= cloudsAtResume) {
                    std::printf("[FAIL] no new point cloud after resume\n");
                    rc = 1;
                }
            }
        }
    }
    return finishSub("pause", h, rc);
}

int runOneshotSub(const BpsDeviceConfig& cfg, const std::string& calibXml, bool withStats)
{
    std::printf("\n===== subcommand --oneshot =====\n");
    BpsHandle h = createTestSession(cfg, calibXml);
    if (h == BPS_INVALID_HANDLE) return 1;

    int rc = 0;
    const long long startMs = steadyMs();
    if (bpsStartRecon(h, BPS_MODE_ONESHOT) != 0) {
        std::printf("[FAIL] bpsStartRecon(OneShot): %s\n", bpsGetLastError(h));
        rc = 1;
    } else {
        // 等 1006，15s 上限（S6-H3 判据）
        pollLoop(h, 15000, withStats, [] { return g_oneshotDoneCount.load() >= 1; });
        const int done = g_oneshotDoneCount.load();
        const int clouds = g_cloudCount.load();
        std::printf("[oneshot] 1006=%d clouds=%d elapsed=%lldms\n",
                    done, clouds, steadyMs() - startMs);
        if (done < 1 || clouds < 1) {
            std::printf("[FAIL] OneShot did not emit 1006 / point cloud within 15s\n");
            rc = 1;
        }
        // D6：宿主收 1006 后调 bpsStopRecon（内部 Pause 投影仪），再校验结束态
        if (bpsStopRecon(h) != 0) {
            std::printf("[FAIL] bpsStopRecon after 1006\n");
            rc = 1;
        }
        const int proj = bpsGetProjectorState(h);
        // 厂商语义：PC_PauseProjector 下发 DLPC350_PatternDisplay(0)，
        // 因此结束态是 0=已停止播放（不常亮）；2=正在播放。原判据期望 1=Pause
        // 与 DLPC350 实际状态不符。实质判据：不在 Run(2)，且相机可立即回预览。
        std::printf("[oneshot] projectorState=%d (expect !=2, i.e. not playing)\n", proj);
        if (proj == 2 || proj < 0) {
            std::printf("[FAIL] projector still playing / state query failed after OneShot\n");
            rc = 1;
        }
        // 相机可立即回预览
        if (rc == 0) {
            const int framesBefore = g_frameCount.load();
            if (bpsStartPreview(h) != 0) {
                std::printf("[FAIL] bpsStartPreview after OneShot: %s\n", bpsGetLastError(h));
                rc = 1;
            } else {
                pollLoop(h, 2000, false, [] { return false; });
                const int frames = g_frameCount.load() - framesBefore;
                std::printf("[oneshot] frames after resume-to-preview=%d\n", frames);
                if (frames <= 0) {
                    std::printf("[FAIL] camera cannot return to preview after OneShot\n");
                    rc = 1;
                }
                bpsStopPreview(h);
            }
        }
    }
    return finishSub("oneshot", h, rc);
}

int runStatsSub(const BpsDeviceConfig& cfg, const std::string& calibXml)
{
    std::printf("\n===== subcommand --stats =====\n");
    BpsHandle h = createTestSession(cfg, calibXml);
    if (h == BPS_INVALID_HANDLE) return 1;

    int rc = 0;
    if (bpsStartRecon(h, BPS_MODE_ONLINE) != 0) {
        std::printf("[FAIL] bpsStartRecon(Online): %s\n", bpsGetLastError(h));
        rc = 1;
    } else {
        printStats(h, "t0");
        pollLoop(h, 5000, true, [] { return false; });
        double fps = 0.0;
        int points = 0;
        long long batches = 0, dropped = 0;
        bpsGetStats(h, &fps, &points, &batches, &dropped);
        printStats(h, "final");
        std::printf("[stats] batches=%lld points=%d dropped=%lld\n", batches, points, dropped);
        if (batches <= 0) {
            std::printf("[FAIL] bpsGetStats.batches did not increase\n");
            rc = 1;
        }
    }
    return finishSub("stats", h, rc);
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
    SubCommands subs;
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
        } else if (std::strcmp(argv[i], "--preview") == 0) {
            subs.preview = true;
            if (i + 1 < argc && isPositiveIntArg(argv[i + 1])) {
                subs.previewSec = std::atoi(argv[++i]);
            }
        } else if (std::strcmp(argv[i], "--pause") == 0) {
            subs.pause = true;
        } else if (std::strcmp(argv[i], "--oneshot") == 0) {
            subs.oneshot = true;
        } else if (std::strcmp(argv[i], "--stats") == 0) {
            subs.stats = true;
        } else {
            args.push_back(argv[i]);
        }
    }

    // ── 诊断模式：只创建 QCoreApplication 后立刻返回，用于二分退出期崩溃 ──
    if (qtOnly) {
        std::printf("[qt-only] returning without any bps* call\n");
        return 0;
    }

    // ── 无参数且无子命令：仅枚举相机 ──
    if (args.empty() && !subs.any()) {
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
        if (subs.any()) {
            // 无硬件参数时子命令只做参数解析门禁：明确 SKIP，不打开设备。
            // 这样 verify_native.bat 在未接设备的机器上也能验证四子命令接入。
            std::printf("[SKIP] subcommands requested but no hardware args "
                        "(need <camSN> <projSN> <calibXml>)\n");
            std::printf("       preview=%d(%ds) pause=%d oneshot=%d stats=%d\n",
                        subs.preview ? 1 : 0, subs.previewSec,
                        subs.pause ? 1 : 0, subs.oneshot ? 1 : 0, subs.stats ? 1 : 0);
            std::printf("[PASS] subcommand parse OK (device scenarios skipped)\n");
            return 0;
        }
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

    // ── 1.1.0 四子命令：各自 fresh session，任一失败即非 0 退出 ──
    if (subs.any()) {
        int rc = 0;
        if (subs.preview) {
            rc |= runPreviewSub(cfg, calibXml, subs.previewSec, subs.stats);
        }
        if (subs.pause) {
            rc |= runPauseSub(cfg, calibXml, subs.stats);
        }
        if (subs.oneshot) {
            rc |= runOneshotSub(cfg, calibXml, subs.stats);
        }
        if (subs.stats && !subs.runsScenario()) {
            rc |= runStatsSub(cfg, calibXml);
        }
        std::printf("\n===== subcommands summary: %s =====\n", rc == 0 ? "PASS" : "FAIL");
        std::fflush(stdout);
        return rc == 0 ? 0 : 8;
    }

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
        // 同上：QueuedConnection 信号必须靠 processEvents() 派发，默认无条件开启；
        // --with-event-loop 保留为兼容标记（summary 中仍会打印）。
        QCoreApplication::processEvents();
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
