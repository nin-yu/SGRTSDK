// SgrtSdk.Smoke —— 统一托管层冒烟：无硬件、无 UI。
//
// 覆盖：
//   1) 三个 ABI：sgrt 1 / bps 1 / reg 2
//   2) 结构体 layout 与原生头一致
//   3) BPS 相机枚举在无设备时不崩溃
//   4) Registration 两份相同点云得到单位变换且收敛
//   5) 原生错误被映射为带模块名的 SgrtSdkException
//
// 运行前把原生 DLL 及第三方运行库加入 PATH，例如：
//   set PATH=D:\qt\code\SGRTSdk\out\SGRTSdk\bin\core;D://qt//code//SGRTSdk//out//SGRTSdk//bin//driver;%PATH%

using System;
using System.Runtime.InteropServices;
using SgrtSdk;
using SgrtSdk.Bps;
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
    }

    private static void CheckAbi()
    {
        Console.WriteLine("\n[abi]");
        // 1.1.0: sgrt 1 / bps 1 / reg 2 (reg bumped after algorithm enum fix)
        var what = $"ABI sgrt={SgrtVersion.AbiVersion} " +
                   $"bps={SgrtVersion.BpsAbiVersion} reg={SgrtVersion.RegAbiVersion}";
        try
        {
            SgrtVersion.RequireAll();
            Check(what, true);
        }
        catch (Exception e)
        {
            Check(what, false, e.Message);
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
