using System;
using System.Threading;
using System.Threading.Tasks;
using SgrtSdk.Bps;

namespace SgrtSdk.WpfDemo
{
    internal enum MockScenario
    {
        Normal,
        Sparse,
        Disconnect,
        EmptyCloud
    }

    internal sealed class MockFrame
    {
        internal MockFrame(byte[] data, int width, int height, int step, int pixelFormat, double fps)
        {
            Data = data;
            Width = width;
            Height = height;
            Step = step;
            PixelFormat = pixelFormat;
            Fps = fps;
        }

        internal byte[] Data { get; }
        internal int Width { get; }
        internal int Height { get; }
        internal int Step { get; }
        internal int PixelFormat { get; }
        internal double Fps { get; }
    }

    internal sealed class MockBpsSource : IDisposable
    {
        private BpsSession? _session;
        private MockScenario _scenario;
        private CancellationTokenSource? _captureCts;
        private bool _disposed;

        internal event Action<MockFrame>? FrameReceived;
        internal event Action<float[], double, long>? CloudReceived;
        internal event Action<int, string>? StatusReceived;

        internal MockScenario Scenario => _scenario;
        internal bool IsConnected => _session is not null;
        internal bool IsRunning => _session?.IsReconRunning == true;
        internal bool IsPreviewing => _session?.IsPreviewing == true;
        internal bool IsPaused => _session?.IsReconPaused == true;
        internal string SerialNumber => "MOCK-" + _scenario.ToString().ToUpperInvariant();
        internal string ModelName => "SGRT Native Mock";

        internal void Connect(MockScenario scenario)
        {
            Disconnect();
            _scenario = scenario;
            string serial = scenario switch
            {
                MockScenario.Sparse => "MOCK-DELAY",
                MockScenario.Disconnect => "MOCK-DISCONNECT",
                MockScenario.EmptyCloud => "MOCK-1006-EMPTY",
                _ => "MOCK-NORMAL"
            };
            _session = new BpsSession(BpsDeviceConfig.Create(serial, "MOCK-PROJECTOR"));
            _session.LoadCalibration("mock://calibration");
            _session.CloudReceived += OnCloud;
            _session.FrameReceived += OnFrame;
            _session.StatusReceived += OnStatus;
            StatusReceived?.Invoke(BpsStatusCodes.DeviceInfo,
                $"Native mock connected: {serial}; public BPS API, simulated data only");
        }

        internal void StartOnline()
        {
            RequireSession().StartOnline();
            StatusReceived?.Invoke(BpsStatusCodes.ReconStarted, "Mock ONLINE started");
        }

        internal void StartOneShot()
        {
            BpsSession session = RequireSession();
            _captureCts?.Cancel();
            _captureCts?.Dispose();
            _captureCts = new CancellationTokenSource();
            CancellationToken token = _captureCts.Token;
            _ = Task.Run(async () =>
            {
                try
                {
                    BpsCloudEventArgs cloud = await Task.Run(
                        () => session.CaptureOneShot((int)BpsReconMode.OneShotSkipFirst, 15000), token);
                    if (!token.IsCancellationRequested) CloudReceived?.Invoke(cloud.Points, cloud.Fps, cloud.Sequence);
                }
                catch (OperationCanceledException) { }
                catch (Exception e)
                {
                    StatusReceived?.Invoke(BpsStatusCodes.ErrRecon, "Mock OneShot failed: " + e.Message);
                }
            });
            StatusReceived?.Invoke(BpsStatusCodes.ReconStarted, "Mock OneShot started");
        }

        internal void StartPreview() => RequireSession().StartPreview();
        internal void Pause() => RequireSession().Pause();
        internal void Resume() => RequireSession().Resume();

        internal void CancelPending()
        {
            _captureCts?.Cancel();
            try { RequireSession().CancelPending(); } catch (InvalidOperationException) { }
            StatusReceived?.Invoke(0, "Mock pending capture cancelled");
        }

        internal void Stop()
        {
            if (_session is null) return;
            if (_session.IsPreviewing) _session.StopPreview();
            if (_session.IsReconRunning) _session.Stop();
            StatusReceived?.Invoke(BpsStatusCodes.ReconStopped, "Mock stopped");
        }

        internal void Disconnect()
        {
            _captureCts?.Cancel();
            _captureCts?.Dispose();
            _captureCts = null;
            BpsSession? session = _session;
            _session = null;
            if (session is null) return;
            session.CloudReceived -= OnCloud;
            session.FrameReceived -= OnFrame;
            session.StatusReceived -= OnStatus;
            try
            {
                if (session.IsPreviewing) session.StopPreview();
                if (session.IsReconRunning) session.Stop();
            }
            finally { session.Dispose(); }
        }

        public void Dispose()
        {
            if (_disposed) return;
            _disposed = true;
            Disconnect();
        }

        private BpsSession RequireSession() => _session ?? throw new InvalidOperationException("Mock is not connected.");

        private void OnCloud(object? sender, BpsCloudEventArgs e)
        {
            if (ReferenceEquals(sender, _session)) CloudReceived?.Invoke(e.Points, e.Fps, e.Sequence);
        }

        private void OnFrame(object? sender, BpsFrameEventArgs e)
        {
            if (ReferenceEquals(sender, _session))
                FrameReceived?.Invoke(new MockFrame(e.Data, e.Width, e.Height, e.Step, e.PixelFormat, e.Fps));
        }

        private void OnStatus(object? sender, BpsStatusEventArgs e)
        {
            if (ReferenceEquals(sender, _session)) StatusReceived?.Invoke(e.Code, e.Message);
        }
    }
}
