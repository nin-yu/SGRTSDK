using System;
using System.Runtime.InteropServices;
using System.Text;

namespace SgrtSdk.Bps
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate void BpsCloudCallback(ulong h, IntPtr xyz, int count, double fps, IntPtr userData);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate void BpsStatusCallback(ulong h, int code, IntPtr msg, IntPtr userData);

    /// <summary>预览帧回调；data 指向的图像缓冲在回调返回后失效。</summary>
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate void BpsFrameCallback(
        ulong h, IntPtr data, int width, int height, int step,
        int pixelFormat, double fps, IntPtr userData);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate void BpsLogCallback(
        int level, IntPtr module, long timestampMs, ulong h, ulong requestId,
        ulong generation, IntPtr operation, long elapsedMs, int result,
        IntPtr message, IntPtr userData);

    /// <summary>投影仪设备信息（bpsGetProjectorSerial 输出；字段顺序与 bps_config.h 一致）。</summary>
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
    public struct BpsProjectorInfo
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)]
        public string serialNumber;

        public int connected;

        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)]
        public string modelName;

        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)]
        public string firmwareVersion;

        public uint capabilities;

        /// <summary>是否已连接。</summary>
        public bool IsConnected => connected != 0;
    }

    /// <summary>BPSSDK.dll 的原始 P/Invoke 声明。</summary>
    internal static class BpsNative
    {
        private const string Dll = "BPSSDK.dll";

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bps_abi_version();

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsSdkVersion([Out] byte[] buf, int bufSize);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern IntPtr bpsGetLastError(ulong h);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsEnumerateCameras(
            [Out] BpsDeviceInfo[]? outInfos, int capacity, out int outCount);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsEnumerateProjectors(
            [Out] BpsProjectorInfo[]? outInfos, int capacity, out int outCount);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern ulong bpsCreate(ref BpsDeviceConfig cfg);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void bpsDestroy(ulong h);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsIsCameraOpen(ulong h);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsIsProjectorReady(ulong h);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsGetTriggerSource(ulong h, [Out] byte[] buf, int bufSize);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsLoadCalibration(
            ulong h, [MarshalAs(UnmanagedType.LPUTF8Str)] string xmlPath, double scale);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsSetReconParams(ulong h, ref BpsReconParams p);

        [DllImport(Dll, EntryPoint = "bpsSetReconParams", CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsSetReconParamsReset(ulong h, IntPtr p);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsStartRecon(ulong h, int mode);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsStopRecon(ulong h);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsIsReconRunning(ulong h);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsRegisterCloudCallback(
            ulong h, BpsCloudCallback cb, IntPtr userData);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsUnregisterCloudCallback(ulong h, int subscriptionId);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsRegisterStatusCallback(
            ulong h, BpsStatusCallback cb, IntPtr userData);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsUnregisterStatusCallback(ulong h, int subscriptionId);

        // 投影仪 / 相机运行时参数
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsGetProjectorCount(ulong h);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsGetProjectorSerial(
            ulong h, int index, out BpsProjectorInfo info);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsSetCameraParams(
            ulong h, float exposureUs, float gainDb);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsGetCameraParams(
            ulong h, out float exposureUs, out float gainDb);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsGetCameraResolution(
            ulong h, out int width, out int height);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsSetProjectorParams(
            ulong h, int ledCurrent, int projTag, int exposureUs, int trigger);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsGetProjectorState(ulong h);

        // 重建运行时控制
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsSetFramesPerBatch(ulong h, int framesPerBatch);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsPauseRecon(ulong h);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsResumeRecon(ulong h);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsIsReconPaused(ulong h);

        // 预览帧回调（与重建互斥）
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsRegisterFrameCallback(
            ulong h, BpsFrameCallback cb, IntPtr userData);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsUnregisterFrameCallback(ulong h, int subscriptionId);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsStartPreview(ulong h);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsStopPreview(ulong h);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsIsPreviewing(ulong h);

        // 统计
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsGetStats(
            ulong h, out double fps, out int pointCount,
            out long batches, out long droppedBatches);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsGetStatsV2(ulong h, ref BpsStatsSnapshot stats);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsGetLastErrorInfo(ulong h, out BpsErrorInfo info);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsSetLogCallback(BpsLogCallback cb, IntPtr userData);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsGetDeviceInfo(ulong h, out BpsDeviceSnapshot snapshot);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsCheckEventLoop();

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsInitializeEventLoop();

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsPumpEventLoop();

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsGetHealthStatus(ulong h, out BpsHealthStatus status);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsSetCameraParamsV2(ulong h, ref BpsCameraParams parameters);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsGetCameraParamsV2(ulong h, ref BpsCameraParams parameters);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsSetProjectorParamsV2(ulong h, ref BpsProjectorParams parameters);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsGetProjectorParamsV2(ulong h, ref BpsProjectorParams parameters);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsGetProjectorStateV2(ulong h);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsCaptureOneShot(
            ulong h, int mode, int timeoutMs, ref BpsCloudBuffer cloud);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsWaitCloud(ulong h, int timeoutMs, ref BpsCloudBuffer cloud);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsGetCloud(ulong h, ref BpsCloudBuffer cloud);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int bpsCancelPending(ulong h);

        internal static string Utf8(IntPtr p)
        {
            return p == IntPtr.Zero ? string.Empty : (Marshal.PtrToStringUTF8(p) ?? string.Empty);
        }

        internal static string FixedBufferToString(byte[] buf, int written)
        {
            if (written <= 0)
            {
                return string.Empty;
            }
            int n = Math.Min(written, buf.Length);
            return Encoding.UTF8.GetString(buf, 0, n);
        }
    }
}
