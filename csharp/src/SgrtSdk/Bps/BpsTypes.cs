using System.Runtime.InteropServices;

namespace SgrtSdk.Bps
{
    /// <summary>相机厂商。</summary>
    public enum BpsVendor
    {
        Unknown = 0,
        Imv = 1,
        Hikvision = 2
    }

    /// <summary>相机接口类型。</summary>
    public enum BpsInterfaceType
    {
        Unknown = 0,
        GigE = 1,
        Usb3 = 2
    }

    /// <summary>重建方法。</summary>
    public enum BpsReconMethod
    {
        GrayCodePhaseShift = 0,
        MultiFreqHeterodyne = 1
    }

    /// <summary>重建计算设备。</summary>
    public enum BpsComputeDevice
    {
        Cpu = 0,
        Cuda = 1
    }

    /// <summary>重建模式（与 bps_config.h 的 BPS_MODE_* 同值）。</summary>
    public enum BpsReconMode
    {
        OneShot = 0,
        Online = 1,

        /// <summary>单次重建但丢弃首批（外差法启动瞬态）；1.1.0 新增封装。</summary>
        OneShotSkipFirst = 2
    }

    /// <summary>状态/错误回调的 code 分段（与 include/sgrt/bps/bps_config.h 同值）。</summary>
    public static class BpsStatusCodes
    {
        public const int ReconStarted = 1001;
        public const int ReconStopped = 1002;
        public const int DeviceInfo = 1003;
        public const int ReconPaused = 1004;
        public const int ReconResumed = 1005;
        public const int OneShotDone = 1006;

        public const int WarnBatchDropped = 2001;
        public const int WarnEmptyCloud = 2002;

        public const int ErrDevice = 3001;
        public const int ErrRecon = 3002;
        public const int ErrProjector = 3003;
        public const int ErrCamera = 3004;
        public const int ErrReconAbort = 3005;
    }

    /// <summary>相机设备信息（只读枚举结果）。</summary>
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
    public struct BpsDeviceInfo
    {
        public int vendor;

        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)]
        public string vendorName;

        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)]
        public string serialNumber;

        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)]
        public string modelName;

        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 48)]
        public string ipAddress;

        public int interfaceType;

        public BpsVendor Vendor => (BpsVendor)vendor;
        public BpsInterfaceType InterfaceType => (BpsInterfaceType)interfaceType;
    }

    /// <summary>
    /// 打开设备所需的配置。序列号必填，不允许用枚举索引代替。
    /// </summary>
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
    public struct BpsDeviceConfig
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)]
        public string cameraSerialNumber;

        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)]
        public string projectorSerialNumber;

        /// <summary>"Line0" / "Line1"；留空则由设备能力反推。</summary>
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 16)]
        public string hwTriggerSource;

        /// <summary>每批帧数；&lt;=0 取默认 9（GC + PS）。</summary>
        public int framesPerBatch;

        public int projectorPatternIndex;

        /// <summary>0=内触发, 1=外触发上升沿, 2=外触发下降沿。</summary>
        public int projectorTrigger;

        /// <summary>投影仪曝光 = FramePeriod（微秒）。</summary>
        public int exposureUs;

        /// <summary>&lt;=0 表示不设置。</summary>
        public float cameraExposureUs;

        /// <summary>&lt;=0 表示不设置。</summary>
        public float cameraGain;

        /// <summary>LED 电流寄存器值；&lt;=0 表示不设置。</summary>
        public int ledCurrent;

        /// <summary>构造一份只填必填项的配置。</summary>
        public static BpsDeviceConfig Create(string cameraSerialNumber, string projectorSerialNumber)
        {
            return new BpsDeviceConfig
            {
                cameraSerialNumber = cameraSerialNumber,
                projectorSerialNumber = projectorSerialNumber,
                hwTriggerSource = string.Empty
            };
        }
    }

    /// <summary>重建参数；字段 &lt;=0 表示沿用引擎默认值。</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct BpsReconParams
    {
        public int method;
        public int device;
        public int nGrayCode;
        public int nPhaseShift;
        public int projFrequency;
        public int lowFrequency;
        public double modulationThreshold;
        public double minDepth;
        public double maxDepth;

        /// <summary>&lt;=1 输出全量；&gt;1 时每 N 点取 1 点回调。</summary>
        public int cloudOutputDecimate;
    }

    /// <summary>一帧重建点云。数组为紧凑 xyz 三元组（mm），已在回调内拷贝。</summary>
    public sealed class BpsCloudEventArgs
    {
        internal BpsCloudEventArgs(float[] points, double fps)
        {
            Points = points;
            Fps = fps;
        }

        /// <summary>紧凑 xyz 三元组：x0,y0,z0,x1,y1,z1,...（单位 mm）。</summary>
        public float[] Points { get; }

        /// <summary>点数 = <see cref="Points"/>.Length / 3。</summary>
        public int Count => Points.Length / 3;

        /// <summary>当前重建帧率（滚动统计）。</summary>
        public double Fps { get; }
    }

    /// <summary>设备/重建状态回调。</summary>
    public sealed class BpsStatusEventArgs
    {
        internal BpsStatusEventArgs(int code, string message)
        {
            Code = code;
            Message = message;
        }

        public int Code { get; }
        public string Message { get; }

        public bool IsWarning => Code >= 2000 && Code < 3000;
        public bool IsError => Code >= 3000;
    }

    /// <summary>投影仪播放状态（bpsGetProjectorState 返回值）。</summary>
    public enum BpsProjectorState
    {
        Stop = 0,
        Pause = 1,
        Run = 2
    }

    /// <summary>预览帧像素格式（与 bps_c_api.h 的 BPS_PIXEL_* 同值）。</summary>
    public static class BpsPixelFormats
    {
        public const int Mono8 = 1;
        public const int Bgr8 = 2;
    }

    /// <summary>最近一次统计快照（bpsGetStats 输出）。</summary>
    public sealed class BpsStats
    {
        internal BpsStats(double fps, int pointCount, long batches, long droppedBatches)
        {
            Fps = fps;
            PointCount = pointCount;
            Batches = batches;
            DroppedBatches = droppedBatches;
        }

        /// <summary>当前重建帧率。</summary>
        public double Fps { get; }

        /// <summary>最近一帧点数。</summary>
        public int PointCount { get; }

        /// <summary>累计处理批次数。</summary>
        public long Batches { get; }

        /// <summary>批次源丢弃的半批次数（不含管线内部队列满丢批）。</summary>
        public long DroppedBatches { get; }
    }

    /// <summary>一帧预览图像；Data 已在回调内拷贝，可安全跨线程保留。</summary>
    public sealed class BpsFrameEventArgs
    {
        internal BpsFrameEventArgs(byte[] data, int width, int height,
                                   int step, int pixelFormat, double fps)
        {
            Data = data;
            Width = width;
            Height = height;
            Step = step;
            PixelFormat = pixelFormat;
            Fps = fps;
        }

        /// <summary>图像数据（已拷贝）；每行字节数见 <see cref="Step"/>。</summary>
        public byte[] Data { get; }

        public int Width { get; }
        public int Height { get; }

        /// <summary>每行字节数。</summary>
        public int Step { get; }

        /// <summary><see cref="BpsPixelFormats"/> 中的 Mono8 / Bgr8。</summary>
        public int PixelFormat { get; }

        /// <summary>当前预览帧率。</summary>
        public double Fps { get; }
    }
}
