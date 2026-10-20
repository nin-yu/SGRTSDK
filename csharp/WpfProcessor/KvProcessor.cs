// WPF 专用封装：BitmapSource / 原始像素 → KvProcessing.dll
//
// 用法：
//   using var kv = new KvProcessor();                 // 默认 WL=800 / WW=500
//   kv.Reset();                                       // 每次开始新测量前
//   var r = kv.Process(writeableBitmap, tsMs);        // 每帧
//   if (r.IsTracking) DrawCross(r.FullX, r.FullY);    // 原图坐标
//
// 约束：
//   - 一个实例只服务一路图像流，非线程安全；多路请各自 new
//   - 首帧成功跟踪的那一帧 = 位移基准，换序列必须 Reset()
//   - SDK 不返回图像，只返回坐标；叠加绘制由 WPF 侧完成
//   - 宿主进程必须是 x64（KvProcessing.dll 仅 x64）
//   - KvProcessing.dll 需与宿主 exe 同目录

using System;
using System.Runtime.InteropServices;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace TrioTrack.Kv.Wpf
{
    public sealed class KvProcessor : IDisposable
    {
        public const int AbiVersion = 1;

        private readonly SafeKvHandle _handle;
        private byte[] _buffer = Array.Empty<byte>();
        private bool   _disposed;

        public KvProcessor() : this(null) { }

        /// <param name="config">null 表示使用 SDK 默认配置</param>
        public KvProcessor(KvConfig? config)
        {
            _handle = new SafeKvHandle();
            if (_handle.IsInvalid)
                throw new InvalidOperationException("kv_create failed");

            int abi = KvNative.kv_abi_version();
            if (abi != AbiVersion)
            {
                _handle.Dispose();
                throw new InvalidOperationException(
                    $"KvProcessing.dll ABI mismatch: dll={abi}, expected={AbiVersion}");
            }

            var cfg = config ?? KvNative.DefaultConfig();
            KvNative.Check(KvNative.kv_configure(_handle, ref cfg), "kv_configure");
        }

        public static KvConfig CreateDefaultConfig() => KvNative.DefaultConfig();

        /// <summary>清空基准/模板（保配置）。开始新测量前必须调用。</summary>
        public void Reset()
        {
            ThrowIfDisposed();
            KvNative.kv_reset(_handle);
        }

        /// <summary>重新注入配置，可重复调用（换场景时无需重建实例）。</summary>
        public void Reconfigure(KvConfig config)
        {
            ThrowIfDisposed();
            KvNative.Check(KvNative.kv_configure(_handle, ref config), "kv_configure");
        }

        /// <summary>
        /// 送入一帧已解码的位图。内部完成格式归一 + stride 计算 + 零拷贝传参。
        /// </summary>
        public KvDetectResult Process(BitmapSource frame, long timestampMs)
        {
            ThrowIfDisposed();
            if (frame == null) throw new ArgumentNullException(nameof(frame));

            BitmapSource src = Normalize(frame, out KvPixelFormat fmt);
            int width  = src.PixelWidth;
            int height = src.PixelHeight;
            int stride = (width * src.Format.BitsPerPixel + 7) / 8;
            int bytes  = stride * height;

            EnsureBuffer(bytes);
            src.CopyPixels(_buffer, stride, 0);

            return ProcessPinned(width, height, stride, fmt, timestampMs);
        }

        /// <summary>
        /// 直接送入原始像素（推荐给 DICOM 等已有解码器的路径，省一次托管拷贝）。
        /// buffer 在调用返回后即可复用，DLL 不保存指针。
        /// </summary>
        public KvDetectResult Process(IntPtr data, int width, int height, int stride,
                                      KvPixelFormat fmt, long timestampMs)
        {
            ThrowIfDisposed();
            if (data == IntPtr.Zero) throw new ArgumentNullException(nameof(data));
            if (width <= 0)  throw new ArgumentOutOfRangeException(nameof(width));
            if (height <= 0) throw new ArgumentOutOfRangeException(nameof(height));

            var result = new KvDetectResult();
            KvNative.Check(
                KvNative.kv_process(_handle, data, width, height, stride, (int)fmt, timestampMs, ref result),
                "kv_process");
            return result;
        }

        /// <summary>
        /// 把 WPF 位图归一到 SDK 支持的四种格式之一。
        /// Indexed8（8-bit BMP 解码结果）会转 Gray8；其余按位深归一。
        /// </summary>
        private static BitmapSource Normalize(BitmapSource src, out KvPixelFormat fmt)
        {
            PixelFormat f = src.Format;

            if (f == PixelFormats.Gray16) { fmt = KvPixelFormat.Gray16; return src; }
            if (f == PixelFormats.Gray8)  { fmt = KvPixelFormat.Gray8;  return src; }
            if (f == PixelFormats.Bgra32) { fmt = KvPixelFormat.Bgra8;  return src; }
            if (f == PixelFormats.Bgr24)  { fmt = KvPixelFormat.Bgr8;   return src; }

            if (f == PixelFormats.Gray32Float)
                throw new NotSupportedException(
                    "Gray32Float 不受支持：请先显式转换为 Gray16（SDK 无浮点输入路径）");

            PixelFormat dst;
            switch (f.BitsPerPixel)
            {
                case 16: dst = PixelFormats.Gray16; fmt = KvPixelFormat.Gray16; break;
                case 24: dst = PixelFormats.Bgr24;  fmt = KvPixelFormat.Bgr8;   break;
                case 32: dst = PixelFormats.Bgra32; fmt = KvPixelFormat.Bgra8;  break;
                case 48: dst = PixelFormats.Gray16; fmt = KvPixelFormat.Gray16; break;
                default: dst = PixelFormats.Gray8;  fmt = KvPixelFormat.Gray8;  break; // 1/4/8-bit 索引色
            }

            var converted = new FormatConvertedBitmap(src, dst, null, 0);
            if (converted.CanFreeze) converted.Freeze();
            return converted;
        }

        private KvDetectResult ProcessPinned(int width, int height, int stride,
                                             KvPixelFormat fmt, long timestampMs)
        {
            GCHandle pin = GCHandle.Alloc(_buffer, GCHandleType.Pinned);
            try
            {
                return Process(pin.AddrOfPinnedObject(), width, height, stride, fmt, timestampMs);
            }
            finally
            {
                pin.Free();
            }
        }

        private void EnsureBuffer(int bytes)
        {
            if (_buffer.Length < bytes) _buffer = new byte[bytes];
        }

        private void ThrowIfDisposed()
        {
            if (_disposed) throw new ObjectDisposedException(nameof(KvProcessor));
        }

        public void Dispose()
        {
            if (_disposed) return;
            _disposed = true;

            _handle.Dispose();
        }
    }
}
