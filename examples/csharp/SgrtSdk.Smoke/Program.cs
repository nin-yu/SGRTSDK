// SgrtSdk.Smoke —— 统一托管层冒烟：无硬件、无 UI。
//
// 覆盖：
//   1) 三个模块的 ABI 版本均为 1
//   2) 结构体 layout 与原生头一致
//   3) BPS 相机枚举在无设备时不崩溃
//   4) KV 合成 Gray16 圆点帧可锁定
//   5) Registration 两份相同点云得到单位变换且收敛
//   6) 原生错误被映射为带模块名的 SgrtSdkException
//
// 运行前把原生 DLL 及第三方运行库加入 PATH，例如：
//   set PATH=D:\qt\code\SGRTSdk\out\SGRTSdk\bin\x64;%PATH%

using System;
using System.Runtime.InteropServices;
using SgrtSdk;
using SgrtSdk.Bps;
using SgrtSdk.Kv;
using SgrtSdk.Registration;

internal static class Program
{
    private static int _fail;

    private static void Check(string what, bool ok, string detail = "")
    {
        if (ok) Console.WriteLine($"  ok   {what} {detail}");
        else { Console.WriteLine($"  FAIL {what} {detail}"); _fail = 1; }
    }

    private static int Main()
    {
        Console.WriteLine($"=== SgrtSdk.Smoke (SGRTSdk {SgrtVersion.Current}) ===\n");

        CheckLayouts();
        CheckAbi();
        CheckBpsEnumeration();
        CheckKvTracking();
        CheckRegistration();
        CheckErrorMapping();

        Console.WriteLine(_fail == 0 ? "\nPASS: SgrtSdk unified smoke OK" : "\nFAIL");
        return _fail;
    }

    private static void CheckLayouts()
    {
        Console.WriteLine("[layout]");
        Check("BpsDeviceInfo 248B", Marshal.SizeOf<BpsDeviceInfo>() == 248,
              $"got {Marshal.SizeOf<BpsDeviceInfo>()}");
        Check("BpsDeviceConfig 172B", Marshal.SizeOf<BpsDeviceConfig>() == 172,
              $"got {Marshal.SizeOf<BpsDeviceConfig>()}");
        Check("BpsReconParams 56B", Marshal.SizeOf<BpsReconParams>() == 56,
              $"got {Marshal.SizeOf<BpsReconParams>()}");
        Check("RegParamsC 36B", Marshal.SizeOf<RegParamsC>() == 36,
              $"got {Marshal.SizeOf<RegParamsC>()}");
        Check("KvConfig 72B", Marshal.SizeOf<KvConfig>() == 72,
              $"got {Marshal.SizeOf<KvConfig>()}");
        Check("KvDetectResult 64B", Marshal.SizeOf<KvDetectResult>() == 64,
              $"got {Marshal.SizeOf<KvDetectResult>()}");
    }

    private static void CheckAbi()
    {
        Console.WriteLine("\n[abi]");
        try
        {
            SgrtVersion.RequireAll();
            Check("BPS/Registration/KV ABI = 1", true);
        }
        catch (Exception e)
        {
            Check("BPS/Registration/KV ABI = 1", false, e.Message);
        }
    }

    private static void CheckBpsEnumeration()
    {
        Console.WriteLine("\n[bps]");
        try
        {
            BpsDeviceInfo[] cameras = BpsSession.EnumerateCameras();
            Console.WriteLine($"  cameras: {cameras.Length}");
            foreach (BpsDeviceInfo cam in cameras)
            {
                Console.WriteLine($"    SN={cam.serialNumber} model={cam.modelName} " +
                                  $"vendor={cam.Vendor} if={cam.InterfaceType}");
            }
            Check("枚举不崩溃", true);
        }
        catch (SgrtSdkException e)
        {
            Check("枚举不崩溃", false, $"{e.Module} {e.NativeCode}: {e.NativeMessage}");
        }
    }

    private static void CheckKvTracking()
    {
        Console.WriteLine("\n[kv]");
        const int w = 320, h = 240;
        using var kv = new KvSession();
        int tracking = 0;
        for (int i = 0; i < 20; ++i)
        {
            int cy = h / 2 + (int)(15.0 * Math.Sin(i * 0.3));
            byte[] frame = DotFrame(w, h, w / 2, cy, 18);
            KvDetectResult r = kv.Process(frame, w, h, w * 2, KvPixelFormat.Gray16, i * 200L);
            if (r.IsTracking) ++tracking;
        }
        Check("合成帧锁定", tracking > 0, $"tracking={tracking}/20");
    }

    private static void CheckRegistration()
    {
        Console.WriteLine("\n[registration]");
        float[] cloud = PlaneCloud(20, 20, 5.0f);

        using var reg = new RegistrationEngine();
        reg.LoadTargetCloudFromBuffer(cloud);
        reg.LoadSourceCloudFromBuffer(cloud);
        reg.SetParams(new RegParamsC
        {
            mode = (int)RegMode.StaticFine,
            algorithm = (int)RegAlgorithm.PointToPointIcp,
            maximumIterations = 100,
            maxCorrespondenceDistance = 10.0f,
            transformationEpsilon = 1e-9f,
            euclideanFitnessEpsilon = 1e-9f
        });

        RegResult result = reg.Register();
        Console.WriteLine($"  converged={result.Converged} fitness={result.Fitness:E3} " +
                          $"elapsed={result.ElapsedMs:F1}ms");
        Check("收敛", result.Converged);
        Check("单位变换", IsIdentity(result.Transform16, 1e-3f));
        Check("对齐点数一致", reg.GetAlignedPoints().Length == cloud.Length);
    }

    private static void CheckErrorMapping()
    {
        Console.WriteLine("\n[errors]");
        try
        {
            using var reg = new RegistrationEngine();
            reg.Register();
            Check("无点云配准应抛 SgrtSdkException", false);
        }
        catch (SgrtSdkException e)
        {
            Console.WriteLine($"  {e.Module} native={e.NativeCode}: {e.NativeMessage}");
            Check("无点云配准应抛 SgrtSdkException",
                  e.Module == "Registration" && e.NativeCode < 0);
        }
    }

    private static byte[] DotFrame(int w, int h, int cx, int cy, int radius)
    {
        var px = new ushort[w * h];
        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
            {
                int dx = x - cx, dy = y - cy;
                px[y * w + x] = (ushort)(dx * dx + dy * dy <= radius * radius ? 2000 : 200);
            }
        }
        var bytes = new byte[px.Length * sizeof(ushort)];
        Buffer.BlockCopy(px, 0, bytes, 0, bytes.Length);
        return bytes;
    }

    private static float[] PlaneCloud(int nx, int ny, float step)
    {
        var pts = new float[nx * ny * 3];
        int i = 0;
        for (int y = 0; y < ny; ++y)
        {
            for (int x = 0; x < nx; ++x)
            {
                pts[i++] = x * step;
                pts[i++] = y * step;
                pts[i++] = 0.0f;
            }
        }
        return pts;
    }

    private static bool IsIdentity(float[] t, float tol)
    {
        for (int i = 0; i < 16; ++i)
        {
            float expected = (i % 5 == 0) ? 1.0f : 0.0f;
            if (Math.Abs(t[i] - expected) > tol) return false;
        }
        return true;
    }
}
