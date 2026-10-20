// WPF 封装回归冒烟：验证 KvProcessor 的 BitmapSource 两条路径（不需要 UI/Dispatcher）
// 运行：cd sdk/csharp_samples/WpfSmoke && dotnet run -c Release
using System;
using System.Collections.Generic;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using TrioTrack.Kv;
using TrioTrack.Kv.Wpf;

internal static class Program
{
    private const int W = 256, H = 256;

    private static byte[] MakeGray16(int cx, int cy, int r)
    {
        var px = new ushort[W * H];
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
            {
                int dx = x - cx, dy = y - cy;
                px[y * W + x] = (ushort)((dx * dx + dy * dy <= r * r) ? 2000 : 200);
            }
        var bytes = new byte[px.Length * 2];
        Buffer.BlockCopy(px, 0, bytes, 0, bytes.Length);
        return bytes;
    }

    private static int Main()
    {
        using var kv = new KvProcessor();

        // 1) Gray16 直通
        int tracking = 0;
        for (int i = 0; i < 20; ++i)
        {
            int cy = H / 2 + (int)(20.0 * Math.Sin(i * 0.4));
            var bmp = BitmapSource.Create(W, H, 96, 96, PixelFormats.Gray16, null,
                                          MakeGray16(W / 2, cy, 24), W * 2);
            bmp.Freeze();
            if (kv.Process(bmp, i * 100L).IsTracking) ++tracking;
        }
        Console.WriteLine($"Gray16  : tracking={tracking}/20");
        if (tracking == 0) return 1;

        // 2) Indexed8（模拟 8-bit BMP 解码结果）→ 内部 FormatConvertedBitmap → Gray8
        kv.Reset();
        var palette = new BitmapPalette(new List<Color> { Colors.Black, Colors.White });
        var idx = new byte[W * H];
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
            {
                int dx = x - W / 2, dy = y - H / 2;
                idx[y * W + x] = (byte)((dx * dx + dy * dy <= 24 * 24) ? 1 : 0);
            }
        var bmp8 = BitmapSource.Create(W, H, 96, 96, PixelFormats.Indexed8, palette, idx, W);
        bmp8.Freeze();

        var r8 = kv.Process(bmp8, 0);
        Console.WriteLine($"Indexed8: state={r8.state} valid={r8.valid} " +
                          $"center=({r8.centerX:F1},{r8.centerY:F1}) r={r8.radius}");
        if (r8.state != (int)KvState.Tracking) return 2;

        Console.WriteLine("PASS: WPF wrapper OK");
        return 0;
    }
}
