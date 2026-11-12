using System;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace SgrtSdk.Kv
{
    /// <summary>KV 模块异常，保留原生状态码。</summary>
    public sealed class KvSdkException : SgrtSdkException
    {
        public KvSdkException(KvStatus status, string message)
            : base("KV", (int)status, message, message)
        {
        }

        public KvStatus Status => (KvStatus)NativeCode;
    }

    /// <summary>KvProcessing.dll 的原始 P/Invoke 声明。</summary>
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
        internal static extern int kv_process(IntPtr h, IntPtr data,
                                              int width, int height, int stride,
                                              int pixelFormat, long timestampMs,
                                              ref KvDetectResult outRes);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        internal static extern int kv_process(SafeKvHandle h, [In] byte[] data,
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
            {
                throw new KvSdkException((KvStatus)status, $"{what} failed: {status}");
            }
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
