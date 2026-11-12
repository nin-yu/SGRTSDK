// SgrtSdk.KvSample —— KvProcessing.dll 的托管层示例与冒烟验证。
// 运行前把原生 DLL 目录加入 PATH（或把 exe 拷到该目录），宿主必须是 x64。

using System;
using System.Runtime.InteropServices;
using SgrtSdk;
using SgrtSdk.Kv;

internal static class Program
{
    private const int ImgW = 640;
    private const int ImgH = 480;

    private static int _fail;

    private static void Check(string what, bool ok, string detail = "")
    {
        if (ok) Console.WriteLine($"  ok   {what} {detail}");
        else { Console.WriteLine($"  FAIL {what} {detail}"); _fail = 1; }
    }

    private static byte[] MakeFrame(int cx, int cy, int r)
    {
        var px = new ushort[ImgW * ImgH];
        for (int y = 0; y < ImgH; ++y)
        {
            for (int x = 0; x < ImgW; ++x)
            {
                int dx = x - cx, dy = y - cy;
                px[y * ImgW + x] = (ushort)(dx * dx + dy * dy <= r * r ? 2000 : 200);
            }
        }
        var bytes = new byte[px.Length * sizeof(ushort)];
        Buffer.BlockCopy(px, 0, bytes, 0, bytes.Length);
        return bytes;
    }

    private static int Main()
    {
        Console.WriteLine("=== SgrtSdk.KvSample ===\n");

        int cfgSize = Marshal.SizeOf<KvConfig>();
        int resSize = Marshal.SizeOf<KvDetectResult>();
        Check("KvConfig layout (72B)", cfgSize == 72, $"got {cfgSize}");
        Check("KvDetectResult layout (64B)", resSize == 64, $"got {resSize}");

        SgrtVersion.RequireAll();
        Console.WriteLine($"SGRTSdk {SgrtVersion.Current}, ABI {SgrtVersion.AbiVersion}");

        using var kv = new KvSession();
        KvConfig cfg = KvSession.CreateDefaultConfig();
        Check("cfg 回读一致",
              cfg.windowLevel == 800 && cfg.windowWidth == 500 &&
              Math.Abs(cfg.downscale - 0.25) < 1e-12 &&
              Math.Abs(cfg.markerDiameterMm - 12.0) < 1e-12);

        int tracking = 0;
        int stride = ImgW * 2;
        for (int i = 0; i < 40; ++i)
        {
            int cy = ImgH / 2 + (int)(30.0 * Math.Sin(i * 0.25));
            KvDetectResult res = kv.Process(MakeFrame(ImgW / 2, cy, 32),
                                            ImgW, ImgH, stride,
                                            KvPixelFormat.Gray16, i * 250L);
            if (res.IsTracking) ++tracking;
        }
        Console.WriteLine($"  tracking frames: {tracking} / 40");
        Check("检测确实锁定（非退化）", tracking > 0, $"tracking={tracking}");

        Check("buffer 过小被拒绝", Throws<ArgumentException>(
            () => kv.Process(new byte[16], ImgW, ImgH, stride, KvPixelFormat.Gray16, 0)));
        Check("未知像素格式被拒绝", Throws<ArgumentOutOfRangeException>(
            () => kv.Process(MakeFrame(10, 10, 5), ImgW, ImgH, stride, (KvPixelFormat)99, 0)));

        kv.Dispose();
        Check("Dispose 后被拒绝", Throws<ObjectDisposedException>(
            () => kv.Process(MakeFrame(10, 10, 5), ImgW, ImgH, stride, KvPixelFormat.Gray16, 0)));

        Console.WriteLine(_fail == 0 ? "\nPASS: SgrtSdk.KvSample OK" : "\nFAIL");
        return _fail;
    }

    private static bool Throws<T>(Action action) where T : Exception
    {
        try { action(); return false; }
        catch (T) { return true; }
    }
}
