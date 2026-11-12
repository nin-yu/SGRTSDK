using System;
using System.Runtime.InteropServices;

namespace SgrtSdk.Registration
{
    /// <summary>RegistrationDLL.dll 的原始 P/Invoke 声明。</summary>
    internal static class RegNative
    {
        private const string Dll = "RegistrationDLL.dll";

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int reg_abi_version();

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int regCreate(out IntPtr handle);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void regDestroy(IntPtr handle);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int regLoadSourceCloud(
            IntPtr handle, [MarshalAs(UnmanagedType.LPUTF8Str)] string pcdFilePath);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int regLoadTargetCloud(
            IntPtr handle, [MarshalAs(UnmanagedType.LPUTF8Str)] string pcdFilePath);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int regLoadSourceCloudFromBuffer(
            IntPtr handle, [In] float[] xyz, int count);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int regLoadTargetCloudFromBuffer(
            IntPtr handle, [In] float[] xyz, int count);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void regSetParams(IntPtr handle, ref RegParamsC parameters);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int regSetInitialGuess(IntPtr handle, [In] float[] transform16);

        [DllImport(Dll, EntryPoint = "regSetInitialGuess", CallingConvention = CallingConvention.Cdecl)]
        internal static extern int regClearInitialGuess(IntPtr handle, IntPtr transform16);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int regSetSurfacePoints(IntPtr handle, [In] float[] xyz, int count);

        [DllImport(Dll, EntryPoint = "regSetSurfacePoints", CallingConvention = CallingConvention.Cdecl)]
        internal static extern int regClearSurfacePoints(IntPtr handle, IntPtr xyz, int count);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int regSetRoi(
            IntPtr handle, [In] float[] minXyz, [In] float[] maxXyz);

        [DllImport(Dll, EntryPoint = "regSetRoi", CallingConvention = CallingConvention.Cdecl)]
        internal static extern int regClearRoi(IntPtr handle, IntPtr minXyz, IntPtr maxXyz);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int regRegister(
            IntPtr handle,
            [Out] float[] transform,
            out double fitnessScore,
            out int converged,
            out double elapsedMs);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int regGetAlignedPoints(
            IntPtr handle, out IntPtr outPoints, out int outCount);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int regSaveAlignedCloud(
            IntPtr handle, [MarshalAs(UnmanagedType.LPUTF8Str)] string pcdFilePath);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void regClear(IntPtr handle);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern IntPtr regGetLastError(IntPtr handle);

        internal static string LastError(IntPtr handle)
        {
            return Bps.BpsNative.Utf8(regGetLastError(handle));
        }
    }
}
