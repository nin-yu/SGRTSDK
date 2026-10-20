/**
 * @file kv_realdata.cpp
 * @brief 真实 kV DICOM 序列上的 SDK 行为与等价性测试。
 *
 * 与 kv_regress 的分工：
 *   kv_regress  用确定性合成帧证明「外壳不改变数值」（ABI / stride / 错误码）
 *   kv_realdata 用真实 kV 图证明「算法在真实数据上能用」，并在同一批真实帧上
 *               再比一次 DLL 与进程内实现，排除「合成帧恰好一致」的可能
 *
 * 输入：--dir 指向一批 .dcm（无 preamble 的 Implicit VR LE 亦可，
 *       解析复用 tools/image_sender/dicom_sender/dicom_reader.*）
 *
 * 输出：逐帧统计 +（可选）逐帧 CSV + 退出码
 *   0 = 通过（等价且至少锁定过）
 *   1 = 等价性不一致 / 处理失败
 *   2 = 参数或数据错误
 *   3 = 一帧都没锁定（夹具或参数无效，结论不可用）
 */

#include "kv_api.h"
#include "kv_circle_detector.h"
#include "dicom_reader.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QTextStream>

#include <opencv2/core.hpp>

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// ──────────────────────────── 参数 ────────────────────────────

struct Args
{
    QString dir;
    QString csv;
    int     limit      = 0;
    int     wl         = 0;
    int     ww         = 0;
    bool    wlSet      = false;
    bool    wwSet      = false;
    int     houghMin   = INT_MIN;
    int     houghMax   = INT_MIN;
    int     houghP1    = INT_MIN;
    int     houghP2    = INT_MIN;
    int     minDist    = INT_MIN;
    double  downscale  = -1.0;
};

static void usage(const char* exe)
{
    printf("usage: %s --dir <dicom_dir> [options]\n", exe);
    printf("  --limit N          只处理前 N 帧（0=全部）\n");
    printf("  --wl N             覆盖窗位（默认取 DICOM (0028,1050)）\n");
    printf("  --ww N             覆盖窗宽（默认取 DICOM (0028,1051)）\n");
    printf("  --downscale F      覆盖降采样比（默认 0.25）\n");
    printf("  --hough-min N      覆盖 houghMinRadius\n");
    printf("  --hough-max N      覆盖 houghMaxRadius\n");
    printf("  --hough-p1 N       覆盖 houghParam1（Canny 高阈值）\n");
    printf("  --hough-p2 N       覆盖 houghParam2（圆心累加器阈值）\n");
    printf("  --min-dist F       覆盖 houghMinDist\n");
    printf("  --csv PATH         输出逐帧 CSV\n");
}

static bool parseInt(const char* s, int& v)
{
    char* end = nullptr;
    long x = std::strtol(s, &end, 10);
    if (!end || *end != '\0' || x < INT_MIN || x > INT_MAX) return false;
    v = static_cast<int>(x);
    return true;
}

static bool parseArgs(int argc, char** argv, Args& a, int& code)
{
    code = 0;
    for (int i = 1; i < argc; ++i)
    {
        const std::string k = argv[i];
        auto needVal = [&](const char*& dst) -> bool {
            if (i + 1 >= argc) { fprintf(stderr, "missing value for %s\n", k.c_str()); return false; }
            dst = argv[++i];
            return true;
        };
        const char* v = nullptr;
        if (k == "-h" || k == "--help") { usage(argv[0]); code = 2; return false; }
        else if (k == "--dir")          { if (!needVal(v)) { code = 2; return false; } a.dir = QString::fromLocal8Bit(v); }
        else if (k == "--csv")          { if (!needVal(v)) { code = 2; return false; } a.csv = QString::fromLocal8Bit(v); }
        else if (k == "--limit")        { if (!needVal(v) || !parseInt(v, a.limit)) { code = 2; return false; } }
        else if (k == "--wl")           { if (!needVal(v) || !parseInt(v, a.wl))    { code = 2; return false; } a.wlSet = true; }
        else if (k == "--ww")           { if (!needVal(v) || !parseInt(v, a.ww))    { code = 2; return false; } a.wwSet = true; }
        else if (k == "--hough-min")    { if (!needVal(v) || !parseInt(v, a.houghMin)) { code = 2; return false; } }
        else if (k == "--hough-max")    { if (!needVal(v) || !parseInt(v, a.houghMax)) { code = 2; return false; } }
        else if (k == "--hough-p1")     { if (!needVal(v) || !parseInt(v, a.houghP1))  { code = 2; return false; } }
        else if (k == "--hough-p2")     { if (!needVal(v) || !parseInt(v, a.houghP2))  { code = 2; return false; } }
        else if (k == "--min-dist")     { if (!needVal(v) || !parseInt(v, a.minDist))  { code = 2; return false; } }
        else if (k == "--downscale")    { if (!needVal(v)) { code = 2; return false; } a.downscale = std::atof(v); }
        else { fprintf(stderr, "unknown arg: %s\n", k.c_str()); code = 2; return false; }
    }
    if (a.dir.isEmpty()) { fprintf(stderr, "--dir is required\n"); code = 2; return false; }
    return true;
}

// ──────────────────────────── 工具 ────────────────────────────

static void applyCfgToParams(const KvConfig& c, KvCircleDetector::Params& p)
{
    p.windowLevel           = c.windowLevel;
    p.windowWidth           = c.windowWidth;
    p.downscale             = c.downscale;
    p.houghDp               = c.houghDp;
    p.houghMinDist          = c.houghMinDist;
    p.houghParam1           = c.houghParam1;
    p.houghParam2           = c.houghParam2;
    p.houghMinRadius        = c.houghMinRadius;
    p.houghMaxRadius        = c.houghMaxRadius;
    p.templateMatchThreshold = c.templateMatchThreshold;
    p.markerDiameterMm      = c.markerDiameterMm;
}

static double median(std::vector<double> v)
{
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

static double percentile(std::vector<double> v, double q)
{
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    const size_t i = static_cast<size_t>(q * (v.size() - 1) + 0.5);
    return v[std::min(i, v.size() - 1)];
}

/// 以上升过零（相对均值）估周期，单位：帧。返回 false 表示样本不足。
static bool estimatePeriodFrames(const std::vector<double>& disp,
                                 const std::vector<char>& ok,
                                 double& periodFrames)
{
    std::vector<double> v;
    for (size_t i = 0; i < disp.size(); ++i) if (ok[i]) v.push_back(disp[i]);
    if (v.size() < 8) return false;

    double mean = 0.0;
    for (double x : v) mean += x;
    mean /= static_cast<double>(v.size());

    std::vector<double> crossings;
    bool   havePrev = false;
    double prev = 0.0;
    double prevIdx = 0.0;
    for (size_t i = 0; i < disp.size(); ++i)
    {
        if (!ok[i]) { havePrev = false; continue; }
        const double cur = disp[i] - mean;
        if (!havePrev) { prev = cur; prevIdx = static_cast<double>(i); havePrev = true; continue; }
        if (prev <= 0.0 && cur > 0.0)
            crossings.push_back(0.5 * (prevIdx + static_cast<double>(i)));
        prev = cur;
        prevIdx = static_cast<double>(i);
    }
    if (crossings.size() < 3) return false;

    std::vector<double> intervals;
    for (size_t k = 1; k < crossings.size(); ++k)
        intervals.push_back(crossings[k] - crossings[k - 1]);
    periodFrames = median(intervals);
    return periodFrames > 0.0;
}

// ──────────────────────────── 主流程 ────────────────────────────

int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);

    Args args;
    int  argCode = 0;
    if (!parseArgs(argc, argv, args, argCode)) return argCode;

    printf("=== kv_realdata: KvProcessing.dll on real kV DICOM ===\n\n");

    if (kv_abi_version() != TT_KV_ABI_VERSION)
    {
        printf("FAIL: abi version mismatch (%d != %d)\n", kv_abi_version(), TT_KV_ABI_VERSION);
        return 1;
    }

    QDir dir(args.dir);
    if (!dir.exists()) { fprintf(stderr, "dir not found: %s\n", args.dir.toLocal8Bit().constData()); return 2; }

    QStringList names = dir.entryList(QStringList() << "*.dcm" << "*.DCM", QDir::Files, QDir::Name);
    if (names.isEmpty()) { fprintf(stderr, "no .dcm in %s\n", args.dir.toLocal8Bit().constData()); return 2; }
    if (args.limit > 0 && names.size() > args.limit) names = names.mid(0, args.limit);
    printf("frames: %d  (%s)\n", static_cast<int>(names.size()), args.dir.toLocal8Bit().constData());

    void* h = kv_create();
    if (!h) { printf("FAIL: kv_create\n"); return 1; }

    KvConfig cfg;
    if (kv_config_default(&cfg) != TT_OK) { printf("FAIL: kv_config_default\n"); kv_destroy(h); return 1; }

    // ── 用第一帧的元数据确定配置 ──
    {
        DicomReader probe;
        if (!probe.loadFile(dir.filePath(names.first())))
        {
            fprintf(stderr, "FAIL: dicom load: %s\n", probe.errorString().toLocal8Bit().constData());
            kv_destroy(h); return 2;
        }
        const DicomMeta& m = probe.meta();
        printf("meta: %dx%d bits=%d spp=%d  DICOM window C/W=%.1f/%.1f\n",
               m.width, m.height, m.bitsAllocated, m.samplesPerPixel,
               m.windowCenter, m.windowWidth);

        if (args.wlSet)            cfg.windowLevel = args.wl;
        else if (m.windowCenter > 0) cfg.windowLevel = static_cast<int>(std::llround(m.windowCenter));

        if (args.wwSet)            cfg.windowWidth = args.ww;
        else if (m.windowWidth > 0)  cfg.windowWidth = static_cast<int>(std::llround(m.windowWidth));

        if (args.downscale > 0.0)  cfg.downscale = args.downscale;
        if (args.houghMin != INT_MIN) cfg.houghMinRadius = args.houghMin;
        if (args.houghMax != INT_MIN) cfg.houghMaxRadius = args.houghMax;
        if (args.houghP1  != INT_MIN) cfg.houghParam1    = args.houghP1;
        if (args.houghP2  != INT_MIN) cfg.houghParam2    = args.houghP2;
        if (args.minDist  != INT_MIN) cfg.houghMinDist   = args.minDist;
    }

    printf("cfg: windowLevel=%d windowWidth=%d downscale=%.3f houghR=[%d,%d] p1=%.0f p2=%.0f minDist=%.0f threshold=%.2f marker=%.1fmm\n",
           cfg.windowLevel, cfg.windowWidth, cfg.downscale,
           cfg.houghMinRadius, cfg.houghMaxRadius, cfg.houghParam1, cfg.houghParam2,
           cfg.houghMinDist, cfg.templateMatchThreshold, cfg.markerDiameterMm);

    if (kv_configure(h, &cfg) != TT_OK) { printf("FAIL: kv_configure\n"); kv_destroy(h); return 1; }

    KvCircleDetector ref;
    {
        KvCircleDetector::Params p;
        applyCfgToParams(cfg, p);
        ref.setParams(p);
        ref.reset();
    }

    // ── 逐帧处理 ──
    QFile csvFile;
    QTextStream csv;
    if (!args.csv.isEmpty())
    {
        csvFile.setFileName(args.csv);
        if (!csvFile.open(QIODevice::WriteOnly | QIODevice::Text))
        {
            fprintf(stderr, "FAIL: cannot open csv %s\n", args.csv.toLocal8Bit().constData());
            kv_destroy(h); return 2;
        }
        csv.setDevice(&csvFile);
        csv << "frame,ts_ms,state,valid,cx,cy,radius,mm_per_px,disp_mm,confidence,proc_ms\n";
    }

    int    frames = 0, tracking = 0, lost = 0, idle = 0;
    int    firstLock = -1;
    int    curLost = 0, maxLost = 0;
    int    radiusFirst = -1, radiusMin = INT_MAX, radiusMax = INT_MIN;
    double dispMin = 1e18, dispMax = -1e18;
    float  cyMin = 1e9f, cyMax = -1e9f;
    double confMin = 1e9;
    int    mismatches = 0;
    std::vector<double> procMs;
    std::vector<double> dispSeries;
    std::vector<char>   dispOk;
    std::vector<double> tsSeries;

    for (int i = 0; i < names.size(); ++i)
    {
        DicomReader rd;
        if (!rd.loadFile(dir.filePath(names[i])))
        {
            fprintf(stderr, "FAIL frame %d (%s): %s\n", i,
                    names[i].toLocal8Bit().constData(), rd.errorString().toLocal8Bit().constData());
            kv_destroy(h); return 2;
        }
        const DicomMeta& m = rd.meta();
        if (m.samplesPerPixel != 1 || (m.bitsAllocated != 8 && m.bitsAllocated != 16) || m.width <= 0 || m.height <= 0)
        {
            fprintf(stderr, "FAIL frame %d: unsupported pixel layout\n", i);
            kv_destroy(h); return 2;
        }

        const int    bytesPerPx = m.bitsAllocated / 8;
        const int    stride     = m.width * bytesPerPx;
        const size_t need       = static_cast<size_t>(stride) * m.height;
        if (static_cast<size_t>(rd.rawPixelData().size()) < need)
        {
            fprintf(stderr, "FAIL frame %d: pixel data short (%lld < %zu)\n",
                    i, static_cast<long long>(rd.rawPixelData().size()), need);
            kv_destroy(h); return 2;
        }

        const uint8_t* ptr = reinterpret_cast<const uint8_t*>(rd.rawPixelData().constData());
        const int      fmt = (m.bitsAllocated == 16) ? KV_PIX_GRAY16 : KV_PIX_GRAY8;
        const int64_t  ts  = (m.acquisitionTimeMs >= 0) ? m.acquisitionTimeMs
                                                        : static_cast<int64_t>(i) * 200;

        KvDetectResult out;
        const auto t0 = std::chrono::steady_clock::now();
        const int st = kv_process(h, ptr, m.width, m.height, stride, fmt, ts, &out);
        const auto t1 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

        if (st != TT_OK)
        {
            fprintf(stderr, "FAIL frame %d: kv_process status=%d\n", i, st);
            kv_destroy(h); return 1;
        }
        procMs.push_back(ms);

        // ── 同帧参考实现（复用同一份算法源）──
        cv::Mat frame(m.height, m.width,
                      (fmt == KV_PIX_GRAY16) ? CV_16UC1 : CV_8UC1,
                      const_cast<uint8_t*>(ptr), static_cast<size_t>(stride));
        const KvCircleDetector::Result r = ref.process(frame);

        const bool same = (static_cast<int>(r.valid ? 1 : 0) == out.valid)
                       && (static_cast<int>(r.state) == out.state)
                       && (r.center.x == out.centerX) && (r.center.y == out.centerY)
                       && (r.radius == out.radius)
                       && (r.mmPerPixel == out.mmPerPixel)
                       && (r.displacementMm == out.displacementMm)
                       && (r.confidence == out.confidence);
        if (!same)
        {
            ++mismatches;
            if (mismatches <= 5)
            {
                printf("  MISMATCH frame %d:\n", i);
                printf("    ref: valid=%d state=%d c=(%.4f,%.4f) r=%d mm/px=%.6f disp=%.6f conf=%.6f\n",
                       r.valid ? 1 : 0, static_cast<int>(r.state), r.center.x, r.center.y,
                       r.radius, r.mmPerPixel, r.displacementMm, r.confidence);
                printf("    dll: valid=%d state=%d c=(%.4f,%.4f) r=%d mm/px=%.6f disp=%.6f conf=%.6f\n",
                       out.valid, out.state, out.centerX, out.centerY, out.radius,
                       out.mmPerPixel, out.displacementMm, out.confidence);
            }
        }

        // ── 统计（以 DLL 输出为准）──
        ++frames;
        if (out.state == KV_STATE_TRACKING)
        {
            ++tracking;
            curLost = 0;
            if (firstLock < 0) { firstLock = i; radiusFirst = out.radius; }
            if (out.radius > 0)
            {
                radiusMin = std::min(radiusMin, out.radius);
                radiusMax = std::max(radiusMax, out.radius);
            }
            dispMin = std::min(dispMin, out.displacementMm);
            dispMax = std::max(dispMax, out.displacementMm);
            cyMin = std::min(cyMin, out.centerY);
            cyMax = std::max(cyMax, out.centerY);
            confMin = std::min(confMin, out.confidence);
            dispOk.push_back(1);
        }
        else
        {
            dispOk.push_back(0);
            if (out.state == KV_STATE_LOST) { ++lost; ++curLost; maxLost = std::max(maxLost, curLost); }
            else                            { ++idle; curLost = 0; }
        }
        dispSeries.push_back(out.displacementMm);
        tsSeries.push_back(static_cast<double>(ts));

        if (!args.csv.isEmpty())
        {
            csv << i << ',' << static_cast<long long>(ts) << ',' << out.state << ','
                << out.valid << ',' << out.centerX << ',' << out.centerY << ','
                << out.radius << ',' << out.mmPerPixel << ',' << out.displacementMm << ','
                << out.confidence << ',' << ms << '\n';
        }

        if (i % 50 == 0 || i + 1 == names.size())
            printf("  frame %4d: state=%d cx=%.1f cy=%.1f r=%d disp=%+.3fmm conf=%.3f\n",
                   i, out.state, out.centerX, out.centerY, out.radius,
                   out.displacementMm, out.confidence);
    }

    kv_destroy(h);
    if (!args.csv.isEmpty()) { csvFile.close(); printf("\ncsv: %s\n", args.csv.toLocal8Bit().constData()); }

    // ── 汇总 ──
    printf("\n--- summary ---\n");
    printf("frames=%d tracking=%d (%.1f%%) lost=%d idle=%d firstLock=%d maxLostStreak=%d\n",
           frames, tracking, frames ? 100.0 * tracking / frames : 0.0,
           lost, idle, firstLock, maxLost);
    if (tracking > 0)
    {
        printf("radius: first=%d min=%d max=%d  (configured houghMax=%d)\n",
               radiusFirst, radiusMin, radiusMax, cfg.houghMaxRadius);
        printf("centerY: [%.1f, %.1f]  range=%.1f px (downscaled)\n", cyMin, cyMax, cyMax - cyMin);
        printf("displacement: min=%+.3f max=%+.3f peak-to-peak=%.3f mm  minConf=%.3f\n",
               dispMin, dispMax, dispMax - dispMin, confMin);

        double periodFrames = 0.0;
        if (estimatePeriodFrames(dispSeries, dispOk, periodFrames))
            printf("period (frame-based): %.1f frames\n", periodFrames);

        // 时间戳可用于换算秒时再报周期
        std::vector<double> dts;
        for (size_t k = 1; k < tsSeries.size(); ++k)
        {
            const double dt = tsSeries[k] - tsSeries[k - 1];
            if (dt > 0.0) dts.push_back(dt);
        }
        const double dtMed = median(dts);
        if (dtMed > 0.5)
        {
            printf("timestamps: median dt=%.1f ms (fps~%.2f)", dtMed, 1000.0 / dtMed);
            if (periodFrames > 0.0)
                printf(", period~%.2f s", periodFrames * dtMed / 1000.0);
            printf("\n");
        }
        else
        {
            printf("timestamps: unavailable or too coarse to derive fps\n");
        }

        if (tracking * 2 < frames)
            printf("WARN: tracking rate below 50%% — check houghR range / window level-width\n");
    }
    printf("proc time: p50=%.2f ms p95=%.2f ms\n",
           percentile(procMs, 0.50), percentile(procMs, 0.95));

    printf("equivalence: mismatches=%d\n", mismatches);

    if (mismatches > 0) { printf("\nFAIL: DLL 与进程内实现不一致\n"); return 1; }
    if (tracking == 0)
    {
        printf("\nINCONCLUSIVE: 一帧未锁定 —— 夹具或参数无效，结论不可用\n"
               "（可尝试 --hough-max 20 / --wl/--ww 按 DICOM 窗值微调）\n");
        return 3;
    }
    printf("\nPASS: 真实数据 %d 帧逐帧一致，跟踪率 %.1f%%\n",
           frames, 100.0 * tracking / frames);
    return 0;
}
