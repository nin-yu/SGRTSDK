/**
 * @file kv_regress.cpp
 * @brief 逐帧等价性回归：KvProcessing.dll 的 C 接口 vs 进程内直接调用 KvCircleDetector。
 *
 * 依据：docs/sdk_integration_plan.md §9.3-4
 *   「相同输入下，SDK 输出与 Trio-Track 内现有实现的输出**逐帧一致**」
 *
 * 做法：同一批**确定性合成帧**（无随机、可复现）分别喂给两条路径，
 *       逐字段比对，容差 0（同一份算法搬位置，理论上不应有任何数值差异）。
 *       跑两轮：
 *         轮1 紧凑跨距(stride=0)
 *         轮2 带 padding 跨距（行尾多 16 像素）——两轮都必须与同一份参考输出一致，
 *              以此证明外壳对 stride 的处理确实读到正确像素，而非碰巧对齐。
 *
 * 为什么用合成帧而不是真实 kV 数据集：
 *   真实数据在 E:/dataset 下的 .dcm 序列需 DICOM 解码，而 DICOM 解析按
 *   sdk_integration_plan.md §1.1 明确不进本仓。合成帧可复现、可构造边界用例
 *   （丢帧段、跨距 padding），且足以证明「外壳不改变数值」这一回归目标。
 *   真实数据的端到端验证走既有场景回放链（platform_scenario_contract.md）。
 *
 * 反退化保护：若参考实现一帧都没锁定（例如合成参数与霍夫参数不匹配），
 *   则夹具无效 → 报 FIXTURE INVALID 并失败，避免「全零 == 全零」的假通过。
 */

#include "kv_api.h"
#include "kv_circle_detector.h"

#include <cstdio>
#include <cstdint>
#include <cmath>
#include <vector>
#include <cstring>

static const int IMG_W = 640;
static const int IMG_H = 480;

struct FrameSpec { int cx; int cy; int r; bool blank; };

struct RefResult {
    int    valid;
    int    state;
    float  centerX, centerY;
    int    radius;
    double mmPerPixel;
    double displacementMm;
    double confidence;
};

static std::vector<uint16_t> makeFull(const FrameSpec& s)
{
    std::vector<uint16_t> buf(static_cast<size_t>(IMG_W) * IMG_H);
    for (int y = 0; y < IMG_H; ++y) {
        for (int x = 0; x < IMG_W; ++x) {
            uint16_t v = 200;                                   // 背景
            if (!s.blank) {
                const int dx = x - s.cx, dy = y - s.cy;
                if (dx * dx + dy * dy <= s.r * s.r) v = 2000;   // 亮圆斑（模拟标记球）
            }
            buf[static_cast<size_t>(y) * IMG_W + x] = v;
        }
    }
    return buf;
}

int main()
{
    /* 关掉 stdout 缓冲：重定向到文件时若中途崩溃，已打印的进度才不会丢 */
    setvbuf(stdout, nullptr, _IONBF, 0);

    printf("=== kv_regress: KvProcessing.dll vs in-process KvCircleDetector ===\n\n");

    if (kv_abi_version() != TT_KV_ABI_VERSION) {
        printf("FAIL: abi version mismatch (%d != %d)\n", kv_abi_version(), TT_KV_ABI_VERSION);
        return 1;
    }

    // ── 确定性帧序列：40 帧纵向正弦漂移 + 20 帧空白（逼出 LOST）──
    std::vector<FrameSpec> specs;
    for (int i = 0; i < 40; ++i)
        specs.push_back({ IMG_W / 2, IMG_H / 2 + static_cast<int>(30.0 * std::sin(i * 0.25)), 32, false });
    for (int i = 0; i < 20; ++i)
        specs.push_back({ IMG_W / 2, IMG_H / 2, 32, true });

    std::vector<std::vector<uint16_t>> frames;
    frames.reserve(specs.size());
    for (const auto& s : specs) frames.push_back(makeFull(s));

    // ── 路径 A：进程内参考实现（同一份 kv_circle_detector.cpp 编进本 exe）──
    KvCircleDetector ref;
    const KvCircleDetector::Params refParams;   // 默认参数
    ref.setParams(refParams);
    ref.reset();

    std::vector<RefResult> refOut;
    refOut.reserve(frames.size());
    for (const auto& f : frames) {
        cv::Mat m(IMG_H, IMG_W, CV_16UC1, const_cast<uint16_t*>(f.data()),
                  static_cast<size_t>(IMG_W) * sizeof(uint16_t));
        const auto r = ref.process(m);
        refOut.push_back({ r.valid ? 1 : 0,
                           static_cast<int>(r.state),
                           r.center.x, r.center.y, r.radius,
                           r.mmPerPixel, r.displacementMm, r.confidence });
    }

    int refTracking = 0;
    for (const auto& r : refOut) if (r.state == 1) ++refTracking;

    // ── 路径 B：DLL C 接口 ──
    void* h = kv_create();
    if (!h) { printf("FAIL: kv_create\n"); return 1; }

    KvConfig cfg;
    if (kv_config_default(&cfg) != TT_OK) { printf("FAIL: kv_config_default\n"); return 1; }

    // 前置校验：默认配置必须与参考实现的默认参数一致，否则两条路径本就不同源
    {
        int bad = 0;
        if (cfg.windowLevel != refParams.windowLevel) ++bad;
        if (cfg.windowWidth != refParams.windowWidth) ++bad;
        if (cfg.downscale              != refParams.downscale) ++bad;
        if (cfg.houghDp                != refParams.houghDp) ++bad;
        if (cfg.houghMinDist           != refParams.houghMinDist) ++bad;
        if (cfg.houghParam1            != refParams.houghParam1) ++bad;
        if (cfg.houghParam2            != refParams.houghParam2) ++bad;
        if (cfg.houghMinRadius != refParams.houghMinRadius) ++bad;
        if (cfg.houghMaxRadius != refParams.houghMaxRadius) ++bad;
        if (cfg.templateMatchThreshold != refParams.templateMatchThreshold) ++bad;
        if (cfg.markerDiameterMm       != refParams.markerDiameterMm) ++bad;
        if (bad) {
            printf("FAIL: kv_config_default 与算法侧默认参数不一致（%d 处）\n", bad);
            kv_destroy(h);
            return 1;
        }
        printf("config_default 与算法侧默认参数一致 ✓\n");
    }

    if (kv_configure(h, &cfg) != TT_OK) { printf("FAIL: kv_configure\n"); kv_destroy(h); return 1; }

    // ── 两轮：紧凑跨距 / 带 padding 跨距，均与同一份参考输出逐字段比对 ──
    int totalMismatch = 0;
    int dllTracking[2] = { 0, 0 };

    for (int round = 0; round < 2; ++round) {
        const bool  padded = (round == 1);
        const int   stride = padded ? (IMG_W + 16) * 2 : 0;   // 0 = 紧凑
        const size_t rowBytes = static_cast<size_t>(IMG_W) * sizeof(uint16_t);

        kv_reset(h);
        printf("\n--- round %d: stride=%s ---\n", round + 1,
               padded ? "padded(+16px/row)" : "compact");

        int roundMismatch = 0;
        for (size_t i = 0; i < frames.size(); ++i) {
            std::vector<uint8_t> rowBuf;
            const uint8_t* ptr;

            if (padded) {
                rowBuf.assign(static_cast<size_t>(stride) * IMG_H, 0);
                // 注意：必须以字节为单位前进。frames[i].data() 是 uint16_t*，
                // 直接 +y*rowBytes 会按"元素"前进（=2×字节），越界读。
                const uint8_t* src = reinterpret_cast<const uint8_t*>(frames[i].data());
                for (int y = 0; y < IMG_H; ++y)
                    std::memcpy(rowBuf.data() + static_cast<size_t>(y) * stride,
                                src + static_cast<size_t>(y) * rowBytes,
                                rowBytes);
                ptr = rowBuf.data();
            } else {
                ptr = reinterpret_cast<const uint8_t*>(frames[i].data());
            }

            KvDetectResult out;
            const int st = kv_process(h, ptr, IMG_W, IMG_H, stride, KV_PIX_GRAY16,
                                      static_cast<int64_t>(i) * 250, &out);
            if (st != TT_OK) {
                printf("  FAIL frame %zu: status=%d\n", i, st);
                kv_destroy(h);
                return 1;
            }
            if (out.state == KV_STATE_TRACKING) ++dllTracking[round];

            const RefResult& a = refOut[i];
            const bool same = (a.valid == out.valid)
                           && (a.state == out.state)
                           && (a.centerX == out.centerX) && (a.centerY == out.centerY)
                           && (a.radius == out.radius)
                           && (a.mmPerPixel == out.mmPerPixel)
                           && (a.displacementMm == out.displacementMm)
                           && (a.confidence == out.confidence);
            if (!same) {
                ++roundMismatch;
                ++totalMismatch;
                if (totalMismatch <= 5) {
                    printf("  MISMATCH frame %2zu:\n", i);
                    printf("    ref: valid=%d state=%d c=(%.4f,%.4f) r=%d mm/px=%.6f disp=%.6f conf=%.6f\n",
                           a.valid, a.state, a.centerX, a.centerY, a.radius,
                           a.mmPerPixel, a.displacementMm, a.confidence);
                    printf("    dll: valid=%d state=%d c=(%.4f,%.4f) r=%d mm/px=%.6f disp=%.6f conf=%.6f\n",
                           out.valid, out.state, out.centerX, out.centerY, out.radius,
                           out.mmPerPixel, out.displacementMm, out.confidence);
                }
            }
        }
        printf("  compared %zu frames, mismatches=%d, dll-tracking=%d\n",
               frames.size(), roundMismatch, dllTracking[round]);
    }

    kv_destroy(h);

    // ── 反退化保护 ──
    printf("\nreference tracking frames: %d / %zu\n", refTracking, frames.size());
    if (refTracking == 0) {
        printf("\nFIXTURE INVALID: 参考实现一帧未锁定 —— 合成帧参数与霍夫参数不匹配，\n"
               "本次比对不能作为等价性证据（请调整合成帧的球半径/亮度或霍夫参数）。\n");
        return 2;
    }

    if (totalMismatch == 0) {
        printf("\nPASS: %zu 帧 × 2 轮 逐字段一致（容差 0）\n", frames.size());
        return 0;
    }
    printf("\nFAIL: %d 处不一致\n", totalMismatch);
    return 1;
}
