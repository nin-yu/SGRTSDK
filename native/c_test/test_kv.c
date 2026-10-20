/**
 * @file test_kv.c
 * @brief KvProcessing.dll 的**纯 C** 冒烟测试。
 *
 * 依据：docs/sdk_integration_plan.md §9.3-1
 *   「一个纯 C 的测试程序（不用 C++ 编译器扩展）能完整跑通
 *     create → configure → process ×N → get/destroy」
 *
 * 本文件刻意保持 C（.c 扩展名 → MSVC 以 C 编译），不使用 C++ 特性，
 * 以证明导出的 ABI 可被 C 与 C# (P/Invoke) 直接消费。
 *
 * 构造确定性合成帧：亮圆斑（模拟 kV 标记球）在暗背景上做纵向正弦漂移。
 * 只断言「API 契约」（返回值/错误码），检测质量另由 kv_regress 做逐帧等价比对。
 */

#include "kv_api.h"

#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#define IMG_W 640
#define IMG_H 480

/* 生成一帧 16UC1 灰度图：亮圆斑 + 固定暗背景（确定值，无随机） */
static unsigned short* make_frame(int cx, int cy, int r)
{
    unsigned short* buf = (unsigned short*)malloc(sizeof(unsigned short) * IMG_W * IMG_H);
    int x, y;
    if (!buf) return NULL;
    for (y = 0; y < IMG_H; ++y) {
        for (x = 0; x < IMG_W; ++x) {
            int dx = x - cx;
            int dy = y - cy;
            int inside = (dx * dx + dy * dy) <= (r * r);
            /* 窗宽窗位 (800/500) 映射区间约 [550,1050]：2000 饱和到白、200 压到黑 */
            buf[y * IMG_W + x] = (unsigned short)(inside ? 2000 : 200);
        }
    }
    return buf;
}

static int g_fail = 0;
static void expect_status(const char* what, int got, int want)
{
    if (got != want) {
        printf("  FAIL %-28s got=%d want=%d\n", what, got, want);
        g_fail = 1;
    } else {
        printf("  ok   %-28s = %d\n", what, got);
    }
}

int main(void)
{
    void* h = NULL;
    KvConfig cfg;
    KvDetectResult res;
    int i;
    int tracking_frames = 0;

    printf("=== KvProcessing.dll pure-C ABI test ===\n");
    printf("kv_abi_version() = %d (expect %d)\n", kv_abi_version(), TT_KV_ABI_VERSION);

    /* layout 交叉校验：C 侧 sizeof 必须与 C# 侧 Marshal.SizeOf 一致（见 SGRTSdk/csharp） */
    printf("sizeof(KvConfig)=%d B (expect 72), sizeof(KvDetectResult)=%d B (expect 64)\n\n",
           (int)sizeof(KvConfig), (int)sizeof(KvDetectResult));
    if (sizeof(KvConfig) != 72 || sizeof(KvDetectResult) != 64) {
        printf("FAIL: struct layout mismatch\n");
        return 1;
    }

    /* ── 生命周期：create / config_default / configure ── */
    h = kv_create();
    if (!h) { printf("FAIL: kv_create returned NULL\n"); return 1; }

    expect_status("kv_config_default", kv_config_default(&cfg), TT_OK);
    printf("  default cfg: WL=%d WW=%d downscale=%.2f markerDia=%.1fmm houghR=[%d,%d]\n\n",
           cfg.windowLevel, cfg.windowWidth, cfg.downscale,
           cfg.markerDiameterMm, cfg.houghMinRadius, cfg.houghMaxRadius);

    expect_status("kv_configure", kv_configure(h, &cfg), TT_OK);
    printf("\n");

    /* ── 错误路径（在正常帧之前做，避免污染状态）── */
    expect_status("process(NULL,...)", 
                  kv_process(NULL, NULL, 0, 0, 0, 0, 0, &res), TT_ERR_INVALID_HANDLE);
    expect_status("configure(NULL,...)", kv_configure(NULL, &cfg), TT_ERR_INVALID_HANDLE);
    expect_status("configure(h,NULL)",  kv_configure(h, NULL),      TT_ERR_INVALID_ARG);
    expect_status("process(h,NULL data)",
                  kv_process(h, NULL, IMG_W, IMG_H, 0, KV_PIX_GRAY16, 0, &res), TT_ERR_INVALID_ARG);
    expect_status("process(h,bad fmt)",
                  kv_process(h, (const unsigned char*)"\0", IMG_W, IMG_H, 0, 99, 0, &res),
                  TT_ERR_UNSUPPORTED_FORMAT);
    expect_status("process(h,zero w)",
                  kv_process(h, (const unsigned char*)"\0", 0, IMG_H, 0, KV_PIX_GRAY16, 0, &res),
                  TT_ERR_INVALID_ARG);

    /* 未配置实例应报 NOT_CONFIGURED */
    {
        void* h2 = kv_create();
        expect_status("process(unconfigured)",
                      kv_process(h2, (const unsigned char*)"\0", IMG_W, IMG_H, 0,
                                 KV_PIX_GRAY16, 0, &res), TT_ERR_NOT_CONFIGURED);
        kv_destroy(h2);
    }

    /* ── 正常帧序列：纵向正弦漂移 ── */
    printf("\n--- 40 frames (vertical sinusoid drift) ---\n");
    for (i = 0; i < 40; ++i) {
        int cy = IMG_H / 2 + (int)(30.0 * sin(i * 0.25));
        unsigned short* f = make_frame(IMG_W / 2, cy, 32);
        int st;
        if (!f) { printf("FAIL: malloc\n"); g_fail = 1; break; }

        st = kv_process(h, (const unsigned char*)f, IMG_W, IMG_H,
                        IMG_W * 2, KV_PIX_GRAY16, (long long)i * 250, &res);
        free(f);

        if (st != TT_OK) { printf("  FAIL: process frame %d -> %d\n", i, st); g_fail = 1; break; }
        if (res.state == KV_STATE_TRACKING) ++tracking_frames;

        if (i % 10 == 0 || i == 39) {
            printf("  frame %2d: valid=%d state=%d center=(%.1f,%.1f) r=%d "
                   "mm/px=%.4f disp=%+.3fmm conf=%.3f toFull=%.1f frame=%d\n",
                   i, res.valid, res.state, res.centerX, res.centerY, res.radius,
                   res.mmPerPixel, res.displacementMm, res.confidence,
                   res.toFullScale, res.frame);
        }
    }
    printf("  tracking frames: %d / 40\n", tracking_frames);

    /* ── reset 后可重复使用 ── */
    kv_reset(h);
    {
        unsigned short* f = make_frame(IMG_W / 2, IMG_H / 2, 32);
        int st = kv_process(h, (const unsigned char*)f, IMG_W, IMG_H,
                            IMG_W * 2, KV_PIX_GRAY16, 0, &res);
        free(f);
        expect_status("process after reset", st, TT_OK);
        printf("  after reset: state=%d (expect re-lock)\n", res.state);
    }

    kv_destroy(h);
    kv_destroy(NULL);   /* 传 NULL 应安全 */

    printf("\n%s\n", g_fail ? "FAIL" : "PASS: pure-C ABI OK");
    return g_fail ? 1 : 0;
}
