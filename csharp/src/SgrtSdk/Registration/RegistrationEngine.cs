using System;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace SgrtSdk.Registration
{
    /// <summary>
    /// 点云配准引擎（ICP / GICP / NDT）。
    ///
    /// 在线追踪的典型用法：
    /// <code>
    /// using var reg = new RegistrationEngine();
    /// reg.LoadTargetCloudFromBuffer(baseXyz);
    /// reg.SetParams(new RegParamsC { mode = (int)RegMode.DynamicTrack });
    /// foreach (var frame in frames) {
    ///     reg.LoadSourceCloudFromBuffer(frame);
    ///     reg.SetInitialGuess(lastTransform);
    ///     var r = reg.Register();
    ///     lastTransform = r.Transform16;
    /// }
    /// </code>
    ///
    /// 单个实例非线程安全；<see cref="ReleaseHandle"/> 调用 regDestroy。
    /// </summary>
    public sealed class RegistrationEngine : SafeHandleZeroOrMinusOneIsInvalid
    {
        public const int AbiVersion = 2;

        public RegistrationEngine() : base(true)
        {
            int status = RegNative.regCreate(out IntPtr raw);
            SetHandle(raw);
            if (status != 0 || IsInvalid)
            {
                throw new SgrtSdkException(
                    "Registration", status, RegNative.LastError(IntPtr.Zero));
            }
        }

        /// <summary>从 PCD 文件加载源点云（将被变换对齐到目标）。</summary>
        public void LoadSourceCloud(string pcdFilePath)
        {
            if (pcdFilePath is null) throw new ArgumentNullException(nameof(pcdFilePath));
            Check(RegNative.regLoadSourceCloud(Handle, pcdFilePath), "regLoadSourceCloud");
        }

        /// <summary>从 PCD 文件加载目标/基准点云。</summary>
        public void LoadTargetCloud(string pcdFilePath)
        {
            if (pcdFilePath is null) throw new ArgumentNullException(nameof(pcdFilePath));
            Check(RegNative.regLoadTargetCloud(Handle, pcdFilePath), "regLoadTargetCloud");
        }

        /// <summary>从内存加载源点云；xyz 为紧凑三元组（mm），可直接接 BPS 回调输出。</summary>
        public void LoadSourceCloudFromBuffer(float[] xyz)
        {
            if (xyz is null) throw new ArgumentNullException(nameof(xyz));
            if (xyz.Length == 0 || xyz.Length % 3 != 0)
            {
                throw new ArgumentException("xyz length must be a positive multiple of 3", nameof(xyz));
            }
            Check(RegNative.regLoadSourceCloudFromBuffer(Handle, xyz, xyz.Length / 3),
                  "regLoadSourceCloudFromBuffer");
        }

        /// <summary>从内存加载目标/基准点云；布局同 <see cref="LoadSourceCloudFromBuffer"/>。</summary>
        public void LoadTargetCloudFromBuffer(float[] xyz)
        {
            if (xyz is null) throw new ArgumentNullException(nameof(xyz));
            if (xyz.Length == 0 || xyz.Length % 3 != 0)
            {
                throw new ArgumentException("xyz length must be a positive multiple of 3", nameof(xyz));
            }
            Check(RegNative.regLoadTargetCloudFromBuffer(Handle, xyz, xyz.Length / 3),
                  "regLoadTargetCloudFromBuffer");
        }

        /// <summary>设置配准参数。mode 取 0..4、algorithm 取 0..3，越界直接抛异常，不静默映射。</summary>
        public void SetParams(RegParamsC parameters)
        {
            RequireAlive();
            // mode 分支：1.1.0 新增 DynamicFree(4)，沿用 DynamicTrack 预设但按 algorithm 生效
            switch ((RegMode)parameters.mode)
            {
                case RegMode.StaticPipeline:
                case RegMode.StaticCoarse:
                case RegMode.StaticFine:
                case RegMode.DynamicTrack:
                case RegMode.DynamicFree:
                    break;
                default:
                    throw new ArgumentOutOfRangeException(
                        nameof(parameters), parameters.mode, "mode must be 0..4");
            }
            // algorithm 必须与 C 头 0..3 一致；越界不映射到任何合法值
            if (parameters.algorithm < (int)RegAlgorithm.PointToPointIcp ||
                parameters.algorithm > (int)RegAlgorithm.Ndt)
            {
                throw new ArgumentOutOfRangeException(
                    nameof(parameters), parameters.algorithm, "algorithm must be 0..3");
            }
            RegNative.regSetParams(Handle, ref parameters);
        }

        /// <summary>设置帧间热启动变换（行主序 4x4）。</summary>
        public void SetInitialGuess(float[] transform16)
        {
            if (transform16 is null) throw new ArgumentNullException(nameof(transform16));
            if (transform16.Length != 16)
            {
                throw new ArgumentException("transform16 must have 16 elements", nameof(transform16));
            }
            Check(RegNative.regSetInitialGuess(Handle, transform16), "regSetInitialGuess");
        }

        /// <summary>清除热启动变换，回到单位阵。</summary>
        public void ClearInitialGuess()
        {
            Check(RegNative.regClearInitialGuess(Handle, IntPtr.Zero), "regSetInitialGuess(NULL)");
        }

        /// <summary>限制参与配准的表面点；空数组表示清除。</summary>
        public void SetSurfacePoints(float[] xyz)
        {
            RequireAlive();
            if (xyz is null) throw new ArgumentNullException(nameof(xyz));
            if (xyz.Length == 0)
            {
                Check(RegNative.regClearSurfacePoints(Handle, IntPtr.Zero, 0),
                      "regSetSurfacePoints(clear)");
                return;
            }
            if (xyz.Length % 3 != 0)
            {
                throw new ArgumentException("xyz length must be a multiple of 3", nameof(xyz));
            }
            Check(RegNative.regSetSurfacePoints(Handle, xyz, xyz.Length / 3), "regSetSurfacePoints");
        }

        /// <summary>设置 ROI 包围盒（mm）；传 null 清除。</summary>
        public void SetRoi(float[]? minXyz, float[]? maxXyz)
        {
            RequireAlive();
            if (minXyz is null || maxXyz is null)
            {
                Check(RegNative.regClearRoi(Handle, IntPtr.Zero, IntPtr.Zero), "regSetRoi(NULL)");
                return;
            }
            if (minXyz.Length != 3 || maxXyz.Length != 3)
            {
                throw new ArgumentException("minXyz and maxXyz must each have 3 elements");
            }
            Check(RegNative.regSetRoi(Handle, minXyz, maxXyz), "regSetRoi");
        }

        /// <summary>执行配准。失败抛 <see cref="SgrtSdkException"/>。</summary>
        public RegResult Register()
        {
            RequireAlive();
            var transform = new float[16];
            int status = RegNative.regRegister(
                Handle, transform, out double fitness, out int converged, out double elapsedMs);
            if (status != 0)
            {
                throw new SgrtSdkException("Registration", status, LastError);
            }
            return new RegResult(transform, fitness, converged != 0, elapsedMs);
        }

        /// <summary>取最近一次配准的对齐点云（紧凑 xyz 三元组，已在调用内拷贝）。</summary>
        public float[] GetAlignedPoints()
        {
            RequireAlive();
            int status = RegNative.regGetAlignedPoints(Handle, out IntPtr points, out int count);
            if (status != 0)
            {
                throw new SgrtSdkException("Registration", status, LastError);
            }
            if (points == IntPtr.Zero || count <= 0)
            {
                return Array.Empty<float>();
            }
            var xyz = new float[count * 3];
            Marshal.Copy(points, xyz, 0, xyz.Length);
            return xyz;
        }

        /// <summary>保存最近一次配准的对齐点云为 ASCII PCD。</summary>
        public void SaveAlignedCloud(string pcdFilePath)
        {
            if (pcdFilePath is null) throw new ArgumentNullException(nameof(pcdFilePath));
            Check(RegNative.regSaveAlignedCloud(Handle, pcdFilePath), "regSaveAlignedCloud");
        }

        /// <summary>清除已加载点云与对齐结果，保留参数。</summary>
        public void Clear()
        {
            RequireAlive();
            RegNative.regClear(Handle);
        }

        /// <summary>最近一次操作的错误描述（原生线程级缓冲）。</summary>
        public string LastError => RegNative.LastError(Handle);

        private IntPtr Handle => handle;

        private void RequireAlive()
        {
            if (IsClosed || IsInvalid)
            {
                throw new ObjectDisposedException(nameof(RegistrationEngine));
            }
        }

        private void Check(int status, string what)
        {
            if (status != 0)
            {
                throw new SgrtSdkException("Registration", status, $"{what}: {LastError}");
            }
        }

        protected override bool ReleaseHandle()
        {
            RegNative.regDestroy(handle);
            return true;
        }
    }
}
