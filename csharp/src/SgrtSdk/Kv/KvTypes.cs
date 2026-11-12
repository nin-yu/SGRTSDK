using System.Runtime.InteropServices;

namespace SgrtSdk.Kv
{
    /// <summary>输入像素格式（与 kv_api.h 的 KvPixelFormat 同值）。</summary>
    public enum KvPixelFormat
    {
        Gray8 = 0,

        /// <summary>kV 原始图首选格式。</summary>
        Gray16 = 1,

        Bgr8 = 2,
        Bgra8 = 3
    }

    /// <summary>跟踪状态。</summary>
    public enum KvState
    {
        /// <summary>尚未锁定（无模板）。</summary>
        Idle = 0,

        /// <summary>本帧有效。</summary>
        Tracking = 1,

        /// <summary>本帧失败；center 仍是上次位置。</summary>
        Lost = 2
    }

    /// <summary>KV 模块的原生状态码（语义仅对本模块有效）。</summary>
    public enum KvStatus
    {
        Ok = 0,
        InvalidHandle = -1,
        InvalidArg = -2,
        NotConfigured = -3,
        UnsupportedFormat = -4,
        Internal = -5,
        InsufficientData = -6
    }

    /// <summary>
    /// 检测配置。layout 必须与 kv_api.h 的 #pragma pack(8) 一致（72 B）。
    /// 推荐先 <see cref="KvSession.CreateDefaultConfig"/> 再改需要的字段。
    /// </summary>
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public struct KvConfig
    {
        public int windowLevel;
        public int windowWidth;
        public double downscale;
        public double houghDp;
        public double houghMinDist;
        public double houghParam1;
        public double houghParam2;
        public int houghMinRadius;
        public int houghMaxRadius;
        public double templateMatchThreshold;
        public double markerDiameterMm;
    }

    /// <summary>
    /// 单帧检测结果。centerX/centerY/radius 是降采样图坐标；
    /// 原图坐标用 <see cref="FullX"/> / <see cref="FullY"/>。layout 为 64 B。
    /// </summary>
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    public struct KvDetectResult
    {
        public int valid;
        public int state;
        public float centerX;
        public float centerY;
        public int radius;
        public double mmPerPixel;

        /// <summary>相对 reset 后首帧的纵向位移（mm，向下为正）。</summary>
        public double displacementMm;

        public double confidence;

        /// <summary>降采样 → 原图：full = downscaled * toFullScale。</summary>
        public double toFullScale;

        /// <summary>坐标系标记，2 = 降采样。</summary>
        public int frame;

        public int reserved;

        public bool IsTracking => state == (int)KvState.Tracking;

        public float FullX => centerX * (float)toFullScale;

        public float FullY => centerY * (float)toFullScale;
    }
}
