// SgrtSdk.Smoke —— 统一托管层冒烟：无硬件、无 UI。
//
// 覆盖：
//   1) 三个 ABI：sgrt 1 / bps 2 / reg 2
//   2) 结构体 layout 与原生头一致
//   3) BPS 相机枚举在无设备时不崩溃
//   4) Registration 两份相同点云得到单位变换且收敛
//   5) 原生错误被映射为带模块名的 SgrtSdkException
//
// 运行前把原生 DLL 及第三方运行库加入 PATH，例如：
//   set PATH=D:\qt\code\SGRTSdk\out\SGRTSdk\bin\core;D://qt//code//SGRTSdk//out//SGRTSdk//bin//driver;%PATH%

using System;
using System.IO;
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
        CheckDynamicFreeAlgorithms();
        CheckRegistrationRoundTrip();
        CheckErrorMapping();

        Console.WriteLine(_fail == 0 ? "\nPASS: SgrtSdk unified smoke OK" : "\nFAIL");
        return _fail;
    }

    private static void CheckLayouts()
    {
        Console.WriteLine("[layout]");
        Check("BpsDeviceInfo 260B", Marshal.SizeOf<BpsDeviceInfo>() == 260,
              $"got {Marshal.SizeOf<BpsDeviceInfo>()}");
        Check("BpsDeviceConfig 212B", Marshal.SizeOf<BpsDeviceConfig>() == 212,
              $"got {Marshal.SizeOf<BpsDeviceConfig>()}");
        Check("BpsReconParams 56B", Marshal.SizeOf<BpsReconParams>() == 56,
              $"got {Marshal.SizeOf<BpsReconParams>()}");
        Check("BpsProjectorInfo 200B", Marshal.SizeOf<BpsProjectorInfo>() == 200,
              $"got {Marshal.SizeOf<BpsProjectorInfo>()}");
        Check("BpsCameraParams 96B", Marshal.SizeOf<BpsCameraParams>() == 96,
              $"got {Marshal.SizeOf<BpsCameraParams>()}");
        Check("BpsProjectorParams 56B", Marshal.SizeOf<BpsProjectorParams>() == 56,
              $"got {Marshal.SizeOf<BpsProjectorParams>()}");
        Check("BpsCloudBuffer 40B", Marshal.SizeOf<BpsCloudBuffer>() == 40,
              $"got {Marshal.SizeOf<BpsCloudBuffer>()}");
        Check("BpsErrorInfo 356B", Marshal.SizeOf<BpsErrorInfo>() == 356,
              $"got {Marshal.SizeOf<BpsErrorInfo>()}");
        Check("BpsHealthStatus 288B", Marshal.SizeOf<BpsHealthStatus>() == 288,
              $"got {Marshal.SizeOf<BpsHealthStatus>()}");
        Check("BpsStatsSnapshot 80B", Marshal.SizeOf<BpsStatsSnapshot>() == 80,
              $"got {Marshal.SizeOf<BpsStatsSnapshot>()}");
        Check("RegParamsC 36B", Marshal.SizeOf<RegParamsC>() == 36,
              $"got {Marshal.SizeOf<RegParamsC>()}");
    }

    private static void CheckAbi()
    {
        Console.WriteLine("\n[abi]");
        // 1.2.0: sgrt 1 / bps 2 / reg 2 (reg bumped after algorithm enum fix)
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

        try
        {
            BpsProjectorInfo[] projectors = BpsSession.EnumerateProjectors();
            Console.WriteLine($"  projectors: {projectors.Length}");
            foreach (BpsProjectorInfo projector in projectors)
            {
                Console.WriteLine($"    SN={projector.serialNumber} model={projector.modelName} " +
                                  $"connected={projector.connected}");
            }
            Check("投影仪枚举不崩溃", true);
        }
        catch (SgrtSdkException e)
        {
            Check("投影仪枚举不崩溃", false, $"{e.Module} {e.NativeCode}: {e.NativeMessage}");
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

    private static void CheckDynamicFreeAlgorithms()
    {
        Console.WriteLine("\n[registration-dynamic-free]");
        float[] cloud = PlaneCloud(60, 60, 1.0f);
        var algorithms = new[]
        {
            RegAlgorithm.PointToPointIcp,
            RegAlgorithm.PointToPlaneIcp,
            RegAlgorithm.Gicp,
            RegAlgorithm.Ndt
        };
        foreach (RegAlgorithm algorithm in algorithms)
        {
            try
            {
                using var reg = new RegistrationEngine();
                reg.LoadTargetCloudFromBuffer(cloud);
                reg.LoadSourceCloudFromBuffer(cloud);
                reg.SetParams(new RegParamsC
                {
                    mode = (int)RegMode.DynamicFree,
                    algorithm = (int)algorithm,
                    maximumIterations = 100,
                    maxCorrespondenceDistance = 10.0f,
                    transformationEpsilon = 1e-9f,
                    euclideanFitnessEpsilon = 1e-9f,
                    leafSize = 2.0f,
                    ndtResolution = 10.0f,
                    ndtStepSize = 0.1f
                });
                RegResult result = reg.Register();
                float[] aligned = reg.GetAlignedPoints();
                Check($"DynamicFree algorithm {(int)algorithm}",
                      result.Converged && aligned.Length > 0 && aligned.Length % 3 == 0
                      && IsFinite(result.Transform16),
                      $"converged={result.Converged} fitness={result.Fitness:E3} points={aligned.Length / 3}");
            }
            catch (Exception e)
            {
                Check($"DynamicFree algorithm {(int)algorithm}", false, e.Message);
            }
        }
    }

    private static void CheckRegistrationRoundTrip()
    {
        Console.WriteLine("\n[registration-round-trip]");
        string path = Path.Combine(AppContext.BaseDirectory, "registration-round-trip.pcd");
        float[] cloud = PlaneCloud(20, 20, 5.0f);
        try
        {
            using (var writer = new RegistrationEngine())
            {
                writer.LoadTargetCloudFromBuffer(cloud);
                writer.LoadSourceCloudFromBuffer(cloud);
                writer.SetParams(new RegParamsC
                {
                    mode = (int)RegMode.StaticFine,
                    algorithm = (int)RegAlgorithm.PointToPointIcp,
                    maximumIterations = 100,
                    maxCorrespondenceDistance = 10.0f,
                    transformationEpsilon = 1e-9f,
                    euclideanFitnessEpsilon = 1e-9f
                });
                writer.Register();
                writer.SaveAlignedCloud(path);
            }

            using var reader = new RegistrationEngine();
            reader.LoadTargetCloudFromBuffer(cloud);
            reader.LoadSourceCloud(path);
            reader.SetParams(new RegParamsC
            {
                mode = (int)RegMode.StaticFine,
                algorithm = (int)RegAlgorithm.PointToPointIcp,
                maximumIterations = 100,
                maxCorrespondenceDistance = 10.0f,
                transformationEpsilon = 1e-9f,
                euclideanFitnessEpsilon = 1e-9f
            });
            RegResult result = reader.Register();
            float[] aligned = reader.GetAlignedPoints();
            Check("PCD 存盘回读", File.Exists(path) && aligned.Length == cloud.Length,
                  $"converged={result.Converged} points={aligned.Length / 3}");
        }
        catch (Exception e)
        {
            Check("PCD 存盘回读", false, e.Message);
        }
        finally
        {
            if (File.Exists(path)) File.Delete(path);
        }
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

    private static bool IsFinite(float[] values)
    {
        foreach (float value in values)
        {
            if (!float.IsFinite(value)) return false;
        }
        return true;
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
