using System;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace SgrtSdk.Bps
{
    /// <summary>
    /// 一个 BPS 设备会话（相机 + 投影仪 + 重建管线）。
    ///
    /// 线程模型：<see cref="CloudReceived"/> / <see cref="StatusReceived"/> /
    /// <see cref="FrameReceived"/> 在原生处理线程上触发，不是 UI 线程；
    /// WPF 请用 SgrtSdk.Wpf 的 Dispatcher 扩展转发。
    /// 回调内禁止调用 Dispose、<see cref="Stop"/> 或任何 bps* 函数。
    ///
    /// 同一会话的所有方法非线程安全，调用方需串行化。
    /// </summary>
    public sealed class BpsSession : SafeHandleZeroOrMinusOneIsInvalid
    {
        private readonly BpsCloudCallback _cloudCallback;
        private readonly BpsStatusCallback _statusCallback;
        private readonly BpsFrameCallback _frameCallback;
        private int _cloudSubscription;
        private int _statusSubscription;
        private int _frameSubscription;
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
            // 初始化统一校验两个原生 DLL 的 ABI；SgrtVersion.RequireAll 已封装，不重复比对抛错
            SgrtVersion.RequireAll();

            _cloudCallback = OnCloud;
            _statusCallback = OnStatus;
            _frameCallback = OnFrame;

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
            int frameSub = BpsNative.bpsRegisterFrameCallback(raw, _frameCallback, IntPtr.Zero);
            if (cloudSub < 0 || statusSub < 0 || frameSub < 0)
            {
                Dispose();
                throw new SgrtSdkException(
                    "BPS", -1, "callback registration failed");
            }
            _cloudSubscription = cloudSub;
            _statusSubscription = statusSub;
            _frameSubscription = frameSub;
            _eventsHooked = true;
        }

        /// <summary>点云回调。事件参数中的点云已拷贝，可安全跨线程保留。</summary>
        public event EventHandler<BpsCloudEventArgs>? CloudReceived;

        /// <summary>状态/警告/错误回调。</summary>
        public event EventHandler<BpsStatusEventArgs>? StatusReceived;

        /// <summary>预览帧回调。事件参数中的图像已拷贝，可安全跨线程保留。</summary>
        public event EventHandler<BpsFrameEventArgs>? FrameReceived;

        public bool IsCameraOpen => !IsInvalid && BpsNative.bpsIsCameraOpen(RawHandle) > 0;

        public bool IsProjectorReady => !IsInvalid && BpsNative.bpsIsProjectorReady(RawHandle) > 0;

        public bool IsReconRunning => !IsInvalid && BpsNative.bpsIsReconRunning(RawHandle) > 0;

        public bool IsReconPaused => !IsInvalid && BpsNative.bpsIsReconPaused(RawHandle) > 0;

        public bool IsPreviewing => !IsInvalid && BpsNative.bpsIsPreviewing(RawHandle) > 0;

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

        /// <summary>会话内已探测到的投影仪数量。</summary>
        public int GetProjectorCount()
        {
            int n = BpsNative.bpsGetProjectorCount(RawHandle);
            Check(n, "bpsGetProjectorCount");
            return n;
        }

        /// <summary>取第 index 个投影仪信息（index 从 0 开始）。</summary>
        public BpsProjectorInfo GetProjectorSerial(int index)
        {
            if (index < 0) throw new ArgumentOutOfRangeException(nameof(index));
            Check(BpsNative.bpsGetProjectorSerial(RawHandle, index, out BpsProjectorInfo info),
                  "bpsGetProjectorSerial");
            return info;
        }

        /// <summary>运行时设置相机曝光/增益（每项 &lt;=0 表示保持当前值）。</summary>
        public void SetCameraParams(float exposureUs, float gainDb)
        {
            Check(BpsNative.bpsSetCameraParams(RawHandle, exposureUs, gainDb), "bpsSetCameraParams");
        }

        /// <summary>读取相机当前曝光/增益。</summary>
        public void GetCameraParams(out float exposureUs, out float gainDb)
        {
            Check(BpsNative.bpsGetCameraParams(RawHandle, out exposureUs, out gainDb),
                  "bpsGetCameraParams");
        }

        /// <summary>读取相机分辨率。</summary>
        public void GetCameraResolution(out int width, out int height)
        {
            Check(BpsNative.bpsGetCameraResolution(RawHandle, out width, out height),
                  "bpsGetCameraResolution");
        }

        /// <summary>设置投影仪运行参数（各项 &lt;=0 表示保持当前值）。</summary>
        public void SetProjectorParams(int ledCurrent, int projTag, int exposureUs, int trigger)
        {
            Check(BpsNative.bpsSetProjectorParams(
                      RawHandle, ledCurrent, projTag, exposureUs, trigger),
                  "bpsSetProjectorParams");
        }

        /// <summary>取投影仪播放状态。</summary>
        public BpsProjectorState GetProjectorState()
        {
            int state = BpsNative.bpsGetProjectorState(RawHandle);
            Check(state, "bpsGetProjectorState");
            return (BpsProjectorState)state;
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

        /// <summary>设置每批帧数（GC+PS=9 / 外差=6）；必须在启动重建前调用。</summary>
        public void SetFramesPerBatch(int framesPerBatch)
        {
            Check(BpsNative.bpsSetFramesPerBatch(RawHandle, framesPerBatch), "bpsSetFramesPerBatch");
        }

        /// <summary>启动单次重建（先武装相机，再启动投影仪）。</summary>
        public void StartOneShot() => Start(BpsReconMode.OneShot);

        /// <summary>启动连续重建。</summary>
        public void StartOnline() => Start(BpsReconMode.Online);

        /// <summary>
        /// 单次重建但丢弃首批（外差法启动瞬态）。若原生返回失败，宿主应退化为
        /// 两次 <see cref="StartOneShot"/> 取云（首帧丢弃、第二次取用）。
        /// </summary>
        public void StartOneShotSkipFirst() => Start(BpsReconMode.OneShotSkipFirst);

        /// <summary>停止重建（先停投影仪，再停管线）。</summary>
        public void Stop()
        {
            Check(BpsNative.bpsStopRecon(RawHandle), "bpsStopRecon");
        }

        /// <summary>暂停重建：只停投影仪并丢弃半批，保留管线与标定；仅在线模式有效。</summary>
        public void Pause()
        {
            Check(BpsNative.bpsPauseRecon(RawHandle), "bpsPauseRecon");
        }

        /// <summary>恢复重建：重启管线并重新加载标定。</summary>
        public void Resume()
        {
            Check(BpsNative.bpsResumeRecon(RawHandle), "bpsResumeRecon");
        }

        /// <summary>启动连续预览（与重建互斥，重建中原生返回 -2）。</summary>
        public void StartPreview()
        {
            Check(BpsNative.bpsStartPreview(RawHandle), "bpsStartPreview");
        }

        /// <summary>停止预览。</summary>
        public void StopPreview()
        {
            Check(BpsNative.bpsStopPreview(RawHandle), "bpsStopPreview");
        }

        /// <summary>读取最近统计。</summary>
        public BpsStats GetStats()
        {
            Check(BpsNative.bpsGetStats(RawHandle, out double fps, out int pointCount,
                                        out long batches, out long droppedBatches),
                  "bpsGetStats");
            return new BpsStats(fps, pointCount, batches, droppedBatches);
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

        private void OnFrame(ulong h, IntPtr data, int width, int height, int step,
                             int pixelFormat, double fps, IntPtr userData)
        {
            // 原生回调里不能抛异常，尺寸异常时直接丢弃该帧
            if (width <= 0 || height <= 0 || step < width || data == IntPtr.Zero)
            {
                return;
            }
            long size = (long)step * height;
            if (size <= 0 || size > int.MaxValue)
            {
                return;
            }
            var bytes = new byte[(int)size];
            Marshal.Copy(data, bytes, 0, bytes.Length);
            FrameReceived?.Invoke(this,
                new BpsFrameEventArgs(bytes, width, height, step, pixelFormat, fps));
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
                if (_frameSubscription > 0)
                {
                    BpsNative.bpsUnregisterFrameCallback(h, _frameSubscription);
                }
            }
            BpsNative.bpsDestroy(h);
            return true;
        }
    }
}
