using System;
using System.Runtime.InteropServices;
using System.Text;

namespace SgrtSdk.Bps
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate void BpsCloudCallback(ulong h, IntPtr xyz, int count, double fps, IntPtr userData);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate void BpsStatusCallback(ulong h, int code, IntPtr msg, IntPtr userData);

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
