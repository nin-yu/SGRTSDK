using System;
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

        public int connected;
        public int width;
        public int height;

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

        public uint validFields;
        public int cameraTriggerSource;
        public int cameraTriggerActivation;
        public int cameraCaptureMode;
        public int projectorTriggerSource;
        public int projectorTriggerActivation;
        public int ledCurrentR;
        public int ledCurrentG;
        public int ledCurrentB;
        public int ledBrightnessPercent;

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

    /// <summary>一条结构化 SDK 日志。</summary>
    public sealed class BpsLogEventArgs : EventArgs
    {
        internal BpsLogEventArgs(int level, string module, long timestampMs, ulong handle,
                                 ulong requestId, ulong generation, string operation,
                                 long elapsedMs, int result, string message)
        {
            Level = level;
            Module = module;
            TimestampMs = timestampMs;
            Handle = handle;
            RequestId = requestId;
            Generation = generation;
            Operation = operation;
            ElapsedMs = elapsedMs;
            Result = result;
            Message = message;
        }

        public int Level { get; }
        public string Module { get; }
        public long TimestampMs { get; }
        public ulong Handle { get; }
        public ulong RequestId { get; }
        /// <summary>采集/重建代次；0 表示会话创建等非代次日志。</summary>
        public ulong Generation { get; }
        /// <summary>稳定操作名，例如 bpsCaptureOneShot。</summary>
        public string Operation { get; }
        public long ElapsedMs { get; }
        /// <summary>BPS_OK 或负错误码。</summary>
        public int Result { get; }
        public string Message { get; }
    }

    /// <summary>一帧重建点云。数组为紧凑 xyz 三元组（mm），已在回调内拷贝。</summary>
    public sealed class BpsCloudEventArgs
    {
        internal BpsCloudEventArgs(float[] points, double fps, long sequence = 0)
        {
            Points = points;
            Fps = fps;
            Sequence = sequence;
        }

        /// <summary>紧凑 xyz 三元组：x0,y0,z0,x1,y1,z1,...（单位 mm）。</summary>
        public float[] Points { get; }

        /// <summary>点数 = <see cref="Points"/>.Length / 3。</summary>
        public int Count => Points.Length / 3;

        /// <summary>当前重建帧率（滚动统计）。</summary>
        public double Fps { get; }
        public long Sequence { get; }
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
        QueryFailed = -1,
        Stop = 0,
        Playing = 1,
        Run = 2
    }

    public enum BpsTriggerSource
    {
        Unknown = 0,
        Software = 1,
        Line0 = 2,
        Line1 = 3,
        Line2 = 4,
        Line3 = 5
    }

    public enum BpsTriggerActivation
    {
        Unknown = 0,
        Rising = 1,
        Falling = 2,
        Both = 3
    }

    public enum BpsCaptureMode
    {
        Continuous = 0,
        Software = 1,
        Hardware = 2
    }

    public enum BpsProjectorTrigger
    {
        Internal = 0,
        External = 1
    }

    public static class BpsConfigFields
    {
        public const uint CameraTriggerSource = 1u << 0;
        public const uint CameraTriggerActivation = 1u << 1;
        public const uint CameraCaptureMode = 1u << 2;
        public const uint ProjectorTriggerSource = 1u << 3;
        public const uint ProjectorTriggerActivation = 1u << 4;
        public const uint LedR = 1u << 5;
        public const uint LedG = 1u << 6;
        public const uint LedB = 1u << 7;
        public const uint LedBrightness = 1u << 8;
    }

    public static class BpsCameraFields
    {
        public const uint Exposure = 1u << 0;
        public const uint Gain = 1u << 1;
        public const uint TriggerSource = 1u << 2;
        public const uint TriggerActivation = 1u << 3;
        public const uint CaptureMode = 1u << 4;
        public const uint Resolution = 1u << 5;
        public const uint PixelFormat = 1u << 6;
        public const uint FrameRate = 1u << 7;
        public const uint Roi = 1u << 8;
        public const uint Binning = 1u << 9;
        public const uint TriggerDelay = 1u << 10;
        public const uint PacketSize = 1u << 11;
        public const uint FrameTimeout = 1u << 12;
        public const uint HardwareReadback = 1u << 31;
    }

    public static class BpsProjectorFields
    {
        public const uint LedR = 1u << 0;
        public const uint LedG = 1u << 1;
        public const uint LedB = 1u << 2;
        public const uint Brightness = 1u << 3;
        public const uint Pattern = 1u << 4;
        public const uint Exposure = 1u << 5;
        public const uint FramePeriod = 1u << 6;
        public const uint TriggerSource = 1u << 7;
        public const uint TriggerActivation = 1u << 8;
        public const uint HardwareReadback = 1u << 31;
    }

    public static class BpsErrors
    {
        public const int InvalidArgument = -1;
        public const int InvalidHandle = -2;
        public const int Unsupported = -3;
        public const int Busy = -4;
        public const int Timeout = -5;
        public const int Cancelled = -6;
        public const int Device = -7;
        public const int Recon = -8;
        public const int Calibration = -9;
        public const int Internal = -10;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct BpsCameraParams
    {
        public uint structSize;
        public uint validFields;
        public uint appliedFields;
        public uint capabilities;
        public float exposureUs;
        public float gainDb;
        public int triggerSource;
        public int triggerActivation;
        public int captureMode;
        public int width;
        public int height;
        public int pixelFormat;
        public double frameRate;
        public int roiX;
        public int roiY;
        public int roiWidth;
        public int roiHeight;
        public int binning;
        public double triggerDelayUs;
        public int packetSize;
        public int frameTimeoutMs;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct BpsProjectorParams
    {
        public uint structSize;
        public uint validFields;
        public uint appliedFields;
        public uint capabilities;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public int[] ledCurrent;
        public int ledBrightnessPercent;
        public int patternIndex;
        public int exposureUs;
        public int framePeriodUs;
        public int triggerSource;
        public int triggerActivation;
        public int playbackState;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
    public struct BpsDeviceSnapshot
    {
        public uint structSize;
        public BpsDeviceInfo camera;
        public BpsProjectorInfo projector;
        public int cameraWidth;
        public int cameraHeight;
        public int cameraTriggerSource;
        public int cameraTriggerActivation;
        public int projectorTriggerSource;
        public int projectorTriggerActivation;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 512)] public string calibrationPath;
        public long calibrationMtimeMs;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string calibrationSerialNumber;
        public uint capabilities;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct BpsCloudBuffer
    {
        public uint structSize;
        public IntPtr xyz;
        public int capacity;
        public int count;
        public double fps;
        public long sequence;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
    public struct BpsErrorInfo
    {
        public int code;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string module;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string context;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string device;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
    public struct BpsHealthStatus
    {
        public uint structSize;
        public int deviceOpen;
        public int projectorReady;
        public int eventLoopOk;
        public int calibrationLoaded;
        public int reconRunning;
        public int previewing;
        public int projectorState;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string message;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct BpsStatsSnapshot
    {
        public uint structSize;
        public double fps;
        public int pointCount;
        public int projectorState;
        public int reconRunning;
        public int previewing;
        public long batches;
        public long droppedBatches;
        public long latestSequence;
        public double lastBatchIntervalMs;
        public double lastCloudLatencyMs;
        public double lastCaptureMs;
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
