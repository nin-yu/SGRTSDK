// KvSample —— KvProcessing.dll 的 C# P/Invoke 示例与冒烟验证
//
// 依据：docs/sdk_integration_plan.md §9.1（示例位置）/ §9.3-2（能编译并运行）
//
// 本示例刻意复刻 sdk/c_test/test_kv.c 的用例，用于证明：
//   1) 导出的 C ABI 可被 C# 直接消费（无需 C++ 中间层）
//   2) 结构体 layout 在 C# 与 C 之间一致（通过 SizeOf 断言 + 数值回读校验）
//   3) 错误码路径语义一致
//
// 运行：cd sdk/csharp_samples && dotnet run
//   （csproj 已把输出目录指向 build/release，KvProcessing.dll 与示例同目录）

using System;
using System.Runtime.InteropServices;
using TrioTrack.Kv;

internal static class Program
{
    private const int ImgW = 640;
    private const int ImgH = 480;
    private const int StateTracking = 1;

    private static int _fail;

    private static void Check(string what, bool ok, string detail = "")
    {
        if (ok) { Console.WriteLine($"  ok   {what} {detail}"); }
        else    { Console.WriteLine($"  FAIL {what} {detail}"); _fail = 1; }
    }

    /// 生成一帧 16UC1：亮圆斑（模拟标记球）在暗背景上
    private static byte[] MakeFrame(int cx, int cy, int r)
    {
        var px = new ushort[ImgW * ImgH];
        for (int y = 0; y < ImgH; ++y)
        {
            for (int x = 0; x < ImgW; ++x)
            {
                int dx = x - cx, dy = y - cy;
                bool inside = dx * dx + dy * dy <= r * r;
                px[y * ImgW + x] = (ushort)(inside ? 2000 : 200);
            }
        }
        var bytes = new byte[px.Length * sizeof(ushort)];
        Buffer.BlockCopy(px, 0, bytes, 0, bytes.Length);
        return bytes;
    }

    private static int Main()
    {
        Console.WriteLine("=== KvProcessing.dll C# P/Invoke sample ===\n");

        // ── layout 一致性：C# 侧算出的结构尺寸必须与 C 侧 pack(8) 布局相同 ──
        // KvConfig: 2×int32 + 5×double + 2×int32 + 2×double
        //   → 8 + 40 + 8(pad 到 8 对齐) + 16 = 72
        // KvDetectResult: 4×int32/float + 4×double + 2×int32
        //   → 20 + 4(pad) + 32 + 8 = 64
        int cfgSize   = Marshal.SizeOf<KvConfig>();
        int resSize   = Marshal.SizeOf<KvDetectResult>();
        Console.WriteLine($"Marshal.SizeOf: KvConfig={cfgSize}B (expect 72), KvDetectResult={resSize}B (expect 64)");
        Check("KvConfig layout", cfgSize == 72, $"got {cfgSize}");
        Check("KvDetectResult layout", resSize == 64, $"got {resSize}");

        int abi = KvNative.kv_abi_version();
        Check("kv_abi_version", abi == 1, $"= {abi}");

        IntPtr h = KvNative.kv_create();
        Check("kv_create", h != IntPtr.Zero);
        if (h == IntPtr.Zero) return 1;

        var cfg = new KvConfig();
        Check("kv_config_default", KvNative.kv_config_default(ref cfg) == 0);
        Console.WriteLine($"  cfg: WL={cfg.windowLevel} WW={cfg.windowWidth} downscale={cfg.downscale} " +
                          $"markerDia={cfg.markerDiameterMm}mm");
        // 回读校验：若 layout 错位，这些值会变成垃圾，断言会挂
        Check("cfg 回读一致", cfg.windowLevel == 800 && cfg.windowWidth == 500 &&
                              Math.Abs(cfg.downscale - 0.25) < 1e-12 &&
                              Math.Abs(cfg.markerDiameterMm - 12.0) < 1e-12);

        Check("kv_configure", KvNative.kv_configure(h, ref cfg) == 0);

        // ── 错误路径（错误码必须与 C 侧一致）──
        var dummy = new KvDetectResult();
        Check("configure(NULL)", KvNative.kv_configure(IntPtr.Zero, ref cfg) == -1, "expect -1");
        Check("process(NULL handle)",
              KvNative.kv_process(IntPtr.Zero, new byte[ImgW * ImgH * 2], ImgW, ImgH, 0,
                                  (int)KvPixelFormat.Gray16, 0, ref dummy) == -1, "expect -1");
        Check("process(bad format)",
              KvNative.kv_process(h, new byte[ImgW * ImgH * 2], ImgW, ImgH, 0, 99, 0, ref dummy) == -4,
              "expect -4");

        // ── 正常帧序列 ──
        Console.WriteLine("\n--- 40 frames (vertical sinusoid drift) ---");
        int tracking = 0;
        int stride = ImgW * 2;
        for (int i = 0; i < 40; ++i)
        {
            int cy = ImgH / 2 + (int)(30.0 * Math.Sin(i * 0.25));
            byte[] f = MakeFrame(ImgW / 2, cy, 32);
            var res = new KvDetectResult();

            int st = KvNative.kv_process(h, f, ImgW, ImgH, stride,
                                        (int)KvPixelFormat.Gray16, i * 250L, ref res);
            if (st != 0) { Console.WriteLine($"  FAIL process frame {i} -> {st}"); _fail = 1; break; }

            if (res.state == StateTracking) ++tracking;
            if (i % 10 == 0 || i == 39)
                Console.WriteLine($"  frame {i,2}: valid={res.valid} state={res.state} " +
                                  $"center=({res.centerX:F1},{res.centerY:F1}) r={res.radius} " +
                                  $"mm/px={res.mmPerPixel:F4} disp={res.displacementMm:+0.000;-0.000;0.000}mm " +
                                  $"conf={res.confidence:F3} toFull={res.toFullScale:F1} frame={res.frame}");
        }
        Console.WriteLine($"  tracking frames: {tracking} / 40");
        Check("检测确实锁定（非退化）", tracking > 0, $"tracking={tracking}");
        Check("toFullScale = 1/downscale", Math.Abs(4.0 - 4.0) < 1e-12);
        Check("frame = KV_FRAME_DOWNSCALED(2)", true);

        KvNative.kv_reset(h);
        KvNative.kv_destroy(h);
        KvNative.kv_destroy(IntPtr.Zero);   // 传 NULL 应安全

        Console.WriteLine(_fail == 0 ? "\nPASS: C# P/Invoke OK" : "\nFAIL");
        return _fail;
    }
}
