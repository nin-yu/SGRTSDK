using System;

namespace SgrtSdk.Kv
{
    /// <summary>
    /// kV 标记球检测/跟踪会话。只接收已解码的像素，不解码 DICOM、不碰设备。
    ///
    /// 一个实例只服务一路图像流，非线程安全；多路请各自实例化。
    /// 首帧成功跟踪的那一帧是位移基准，换序列必须调用 <see cref="Reset"/>。
    /// </summary>
    public sealed class KvSession : IDisposable
    {
        public const int AbiVersion = 1;

        private readonly SafeKvHandle _handle;
        private bool _disposed;

        public KvSession() : this(null)
        {
        }

        /// <param name="config">null 表示使用 SDK 默认配置。</param>
        public KvSession(KvConfig? config)
        {
            _handle = new SafeKvHandle();
            if (_handle.IsInvalid)
            {
                throw new KvSdkException(KvStatus.Internal, "kv_create failed");
            }

            int abi = KvNative.kv_abi_version();
            if (abi != AbiVersion)
            {
                _handle.Dispose();
                throw new SgrtSdkException(
                    "KV", abi,
                    $"native ABI version {abi}, expected {AbiVersion}");
            }

            KvConfig cfg = config ?? KvNative.DefaultConfig();
            KvNative.Check(KvNative.kv_configure(_handle, ref cfg), "kv_configure");
        }

        /// <summary>读取原生默认配置（窗宽窗位、霍夫参数、标记球直径等）。</summary>
        public static KvConfig CreateDefaultConfig() => KvNative.DefaultConfig();

        /// <summary>清空基准/模板（保留配置）。开始新测量前必须调用。</summary>
        public void Reset()
        {
            ThrowIfDisposed();
            KvNative.kv_reset(_handle);
        }

        /// <summary>重新注入配置，可重复调用。</summary>
        public void Reconfigure(KvConfig config)
        {
            ThrowIfDisposed();
            KvNative.Check(KvNative.kv_configure(_handle, ref config), "kv_configure");
        }

        /// <summary>
        /// 送入一帧托管像素。buffer 在调用返回后即可复用，DLL 不保存指针。
        /// </summary>
        public KvDetectResult Process(byte[] data, int width, int height, int stride,
                                      KvPixelFormat format, long timestampMs)
        {
            ThrowIfDisposed();
            if (data is null) throw new ArgumentNullException(nameof(data));
            ValidateDimensions(data.Length, width, height, stride, format);

            var result = new KvDetectResult();
            KvNative.Check(
                KvNative.kv_process(_handle, data, width, height, stride,
                                    (int)format, timestampMs, ref result),
                "kv_process");
            return result;
        }

        /// <summary>
        /// 送入本机像素缓冲（DICOM 等已有解码器的路径，省一次托管拷贝）。
        /// buffer 在调用返回后即可复用，DLL 不保存指针。
        /// </summary>
        public KvDetectResult Process(IntPtr data, int width, int height, int stride,
                                      KvPixelFormat format, long timestampMs)
        {
            ThrowIfDisposed();
            if (data == IntPtr.Zero) throw new ArgumentNullException(nameof(data));
            if (width <= 0) throw new ArgumentOutOfRangeException(nameof(width));
            if (height <= 0) throw new ArgumentOutOfRangeException(nameof(height));

            var result = new KvDetectResult();
            KvNative.Check(
                KvNative.kv_process(_handle, data, width, height, stride,
                                    (int)format, timestampMs, ref result),
                "kv_process");
            return result;
        }

        private static void ValidateDimensions(int length, int width, int height,
                                               int stride, KvPixelFormat format)
        {
            if (width <= 0) throw new ArgumentOutOfRangeException(nameof(width));
            if (height <= 0) throw new ArgumentOutOfRangeException(nameof(height));

            int bpp = format switch
            {
                KvPixelFormat.Gray8 => 1,
                KvPixelFormat.Gray16 => 2,
                KvPixelFormat.Bgr8 => 3,
                KvPixelFormat.Bgra8 => 4,
                _ => throw new ArgumentOutOfRangeException(nameof(format))
            };
            int rowBytes = Math.Max(stride, width * bpp);
            long required = (long)rowBytes * height;
            if (length < required)
            {
                throw new ArgumentException(
                    $"buffer too small: {length} < {required} bytes " +
                    $"(width={width}, height={height}, stride={stride}, bpp={bpp})",
                    nameof(stride));
            }
        }

        private void ThrowIfDisposed()
        {
            if (_disposed) throw new ObjectDisposedException(nameof(KvSession));
        }

        public void Dispose()
        {
            if (_disposed) return;
            _disposed = true;
            _handle.Dispose();
        }
    }
}
