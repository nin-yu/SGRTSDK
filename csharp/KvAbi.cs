// KvProcessing.dll 的托管 ABI 绑定。
//
// 由 KvSample（控制台示例）与 WpfProcessor（WPF 类库）共同编译，
// 避免 KvConfig / KvDetectResult 在 C# 侧出现两份定义。
//
// 结构布局必须与 sdk/kv_processing/kv_api.h 的 #pragma pack(push,8) 一致：
//   KvConfig = 72 B, KvDetectResult = 64 B（两个工程都会断言）

using System;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace TrioTrack.Kv
{
    public enum KvPixelFormat
    {
        Gray8  = 0,
        Gray16 = 1,   // kV 首选
        Bgr8   = 2,
        Bgra8  = 3
    }

    public enum KvState
    {
        Idle     = 0,  // 尚未锁定（无模板）
        Tracking = 1,  // 本帧有效
        Lost     = 2   // 本帧失败；center 仍是上次位置
    }

    public enum KvStatus
    {
        Ok                 =  0,
        InvalidHandle      = -1,
        InvalidArg         = -2,
        NotConfigured      = -3,
        UnsupportedFormat  = -4,
        Internal           = -5,
        InsufficientData   = -6
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public struct KvConfig
    {
        public int    windowLevel;
        public int    windowWidth;
        public double downscale;
        public double houghDp;
        public double houghMinDist;
        public double houghParam1;
        public double houghParam2;
        public int    houghMinRadius;
        public int    houghMaxRadius;
        public double templateMatchThreshold;
        public double markerDiameterMm;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public struct KvDetectResult
    {
        public int    valid;
        public int    state;         // KvState
        public float  centerX;       // 降采样图坐标
        public float  centerY;
        public int    radius;        // 首帧霍夫半径（降采样 px）
        public double mmPerPixel;
        public double displacementMm; // 相对 reset 后首帧的纵向位移
        public double confidence;
        public double toFullScale;   // 降采样 → 原图：full = downscaled * toFullScale
        public int    frame;         // 2 = 降采样坐标系
        public int    reserved;

        public readonly bool  IsTracking => state == (int)KvState.Tracking;
        public readonly float FullX      => centerX * (float)toFullScale;
        public readonly float FullY      => centerY * (float)toFullScale;
    }

    public sealed class KvSdkException : Exception
    {
        public KvStatus Status { get; }

        public KvSdkException(KvStatus status, string message) : base(message)
        {
            Status = status;
        }
    }

    internal static class KvNative
    {
        private const string Dll = "KvProcessing.dll";

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int kv_abi_version();

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern IntPtr kv_create();

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int kv_config_default(ref KvConfig cfg);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int kv_configure(IntPtr h, ref KvConfig cfg);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int kv_configure(SafeKvHandle h, ref KvConfig cfg);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void kv_reset(IntPtr h);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void kv_reset(SafeKvHandle h);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int kv_process(IntPtr h, [In] byte[] data,
                                              int width, int height, int stride,
                                              int pixelFormat, long timestampMs,
                                              ref KvDetectResult outRes);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int kv_process(SafeKvHandle h, IntPtr data,
                                              int width, int height, int stride,
                                              int pixelFormat, long timestampMs,
                                              ref KvDetectResult outRes);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void kv_destroy(IntPtr h);

        internal static KvConfig DefaultConfig()
        {
            var cfg = new KvConfig();
            Check(kv_config_default(ref cfg), "kv_config_default");
            return cfg;
        }

        internal static void Check(int status, string what)
        {
            if (status != 0)
                throw new KvSdkException((KvStatus)status, $"{what} failed: {status}");
        }
    }

    internal sealed class SafeKvHandle : SafeHandleZeroOrMinusOneIsInvalid
    {
        public SafeKvHandle() : base(true)
        {
            SetHandle(KvNative.kv_create());
        }

        protected override bool ReleaseHandle()
        {
            KvNative.kv_destroy(handle);
            return true;
        }
    }
}
