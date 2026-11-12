using System;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace SgrtSdk.Bps
{
    /// <summary>
    /// 一个 BPS 设备会话（相机 + 投影仪 + 重建管线）。
    ///
    /// 线程模型：<see cref="CloudReceived"/> / <see cref="StatusReceived"/> 在原生
    /// 处理线程上触发，不是 UI 线程；WPF 请用 SgrtSdk.Wpf 的 Dispatcher 扩展转发。
    /// 回调内禁止调用 Dispose、<see cref="Stop"/> 或任何 bps* 函数。
    ///
    /// 同一会话的所有方法非线程安全，调用方需串行化。
    /// </summary>
    public sealed class BpsSession : SafeHandleZeroOrMinusOneIsInvalid
    {
        private readonly BpsCloudCallback _cloudCallback;
        private readonly BpsStatusCallback _statusCallback;
        private int _cloudSubscription;
        private int _statusSubscription;
        private bool _eventsHooked;

        /// <summary>枚举相机，不打开设备。无相机时返回空数组。</summary>
        public static BpsDeviceInfo[] EnumerateCameras()
        {
            int total = BpsNative.bpsEnumerateCameras(null, 0, out int count);
            if (total < 0)
            {
                throw new SgrtSdkException(
                    "BPS", total, BpsNative.Utf8(BpsNative.bpsGetLastError(0)));
            }
            if (count <= 0)
            {
                return Array.Empty<BpsDeviceInfo>();
            }

            var infos = new BpsDeviceInfo[count];
            int rc = BpsNative.bpsEnumerateCameras(infos, infos.Length, out int written);
            if (rc < 0)
            {
                throw new SgrtSdkException(
                    "BPS", rc, BpsNative.Utf8(BpsNative.bpsGetLastError(0)));
            }
            if (written < infos.Length)
            {
                Array.Resize(ref infos, Math.Max(written, 0));
            }
            return infos;
        }

        /// <summary>打开设备并初始化投影仪。失败时抛 <see cref="SgrtSdkException"/>。</summary>
        public BpsSession(BpsDeviceConfig config) : base(true)
        {
            _cloudCallback = OnCloud;
            _statusCallback = OnStatus;

            BpsDeviceConfig cfg = config;
            cfg.cameraSerialNumber ??= string.Empty;
            cfg.projectorSerialNumber ??= string.Empty;
            cfg.hwTriggerSource ??= string.Empty;

            ulong raw = BpsNative.bpsCreate(ref cfg);
            SetHandle((IntPtr)(long)raw);
            if (IsInvalid)
            {
                throw new SgrtSdkException(
                    "BPS", -1, BpsNative.Utf8(BpsNative.bpsGetLastError(0)));
            }

            int cloudSub = BpsNative.bpsRegisterCloudCallback(raw, _cloudCallback, IntPtr.Zero);
            int statusSub = BpsNative.bpsRegisterStatusCallback(raw, _statusCallback, IntPtr.Zero);
            if (cloudSub < 0 || statusSub < 0)
            {
                Dispose();
                throw new SgrtSdkException(
                    "BPS", -1, "callback registration failed");
            }
            _cloudSubscription = cloudSub;
            _statusSubscription = statusSub;
            _eventsHooked = true;
        }

        /// <summary>点云回调。事件参数中的点云已拷贝，可安全跨线程保留。</summary>
        public event EventHandler<BpsCloudEventArgs>? CloudReceived;

        /// <summary>状态/警告/错误回调。</summary>
        public event EventHandler<BpsStatusEventArgs>? StatusReceived;

        public bool IsCameraOpen => !IsInvalid && BpsNative.bpsIsCameraOpen(RawHandle) > 0;

        public bool IsProjectorReady => !IsInvalid && BpsNative.bpsIsProjectorReady(RawHandle) > 0;

        public bool IsReconRunning => !IsInvalid && BpsNative.bpsIsReconRunning(RawHandle) > 0;

        public string SdkVersion
        {
            get
            {
                var buf = new byte[64];
                int n = BpsNative.bpsSdkVersion(buf, buf.Length);
                return BpsNative.FixedBufferToString(buf, n);
            }
        }

        public string GetTriggerSource()
        {
            var buf = new byte[32];
            int n = BpsNative.bpsGetTriggerSource(RawHandle, buf, buf.Length);
            return BpsNative.FixedBufferToString(buf, n);
        }

        /// <summary>记录标定 XML 路径；真正加载发生在 <see cref="StartOneShot"/> / <see cref="StartOnline"/>。</summary>
        public void LoadCalibration(string xmlPath, double scale = 1.0)
        {
            if (xmlPath is null) throw new ArgumentNullException(nameof(xmlPath));
            Check(BpsNative.bpsLoadCalibration(RawHandle, xmlPath, scale), "bpsLoadCalibration");
        }

        /// <summary>记录重建参数；必须在启动前调用。</summary>
        public void SetReconParams(BpsReconParams parameters)
        {
            Check(BpsNative.bpsSetReconParams(RawHandle, ref parameters), "bpsSetReconParams");
        }

        /// <summary>恢复引擎默认重建参数。</summary>
        public void ResetReconParams()
        {
            Check(BpsNative.bpsSetReconParamsReset(RawHandle, IntPtr.Zero), "bpsSetReconParams(NULL)");
        }

        /// <summary>启动单次重建（先武装相机，再启动投影仪）。</summary>
        public void StartOneShot() => Start(BpsReconMode.OneShot);

        /// <summary>启动连续重建。</summary>
        public void StartOnline() => Start(BpsReconMode.Online);

        /// <summary>停止重建（先停投影仪，再停管线）。</summary>
        public void Stop()
        {
            Check(BpsNative.bpsStopRecon(RawHandle), "bpsStopRecon");
        }

        /// <summary>最近一次错误描述。</summary>
        public string GetLastError() => BpsNative.Utf8(BpsNative.bpsGetLastError(RawHandle));

        private void Start(BpsReconMode mode)
        {
            Check(BpsNative.bpsStartRecon(RawHandle, (int)mode), "bpsStartRecon");
        }

        private void Check(int status, string what)
        {
            if (status < 0)
            {
                throw new SgrtSdkException("BPS", status, $"{what}: {GetLastError()}");
            }
        }

        private ulong RawHandle => (ulong)(long)handle;

        private void OnCloud(ulong h, IntPtr xyz, int count, double fps, IntPtr userData)
        {
            if (count <= 0 || xyz == IntPtr.Zero)
            {
                return;
            }
            var points = new float[count * 3];
            Marshal.Copy(xyz, points, 0, points.Length);
            CloudReceived?.Invoke(this, new BpsCloudEventArgs(points, fps));
        }

        private void OnStatus(ulong h, int code, IntPtr msg, IntPtr userData)
        {
            StatusReceived?.Invoke(this, new BpsStatusEventArgs(code, BpsNative.Utf8(msg)));
        }

        protected override bool ReleaseHandle()
        {
            ulong h = (ulong)(long)handle;
            if (_eventsHooked)
            {
                _eventsHooked = false;
                if (_cloudSubscription > 0)
                {
                    BpsNative.bpsUnregisterCloudCallback(h, _cloudSubscription);
                }
                if (_statusSubscription > 0)
                {
                    BpsNative.bpsUnregisterStatusCallback(h, _statusSubscription);
                }
            }
            BpsNative.bpsDestroy(h);
            return true;
        }
    }
}
