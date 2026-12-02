using System;
using System.Runtime.InteropServices;

namespace SgrtSdk.Registration
{
    /// <summary>配准模式（与 RegistrationDLL 的 regParams.mode 同值，取值 0..4）。</summary>
    public enum RegMode
    {
        /// <summary>NDT 粗对齐 + ICP 精配准（推荐）。</summary>
        StaticPipeline = 0,

        /// <summary>仅 NDT 粗对齐。</summary>
        StaticCoarse = 1,

        /// <summary>仅 ICP 精配准。</summary>
        StaticFine = 2,

        /// <summary>轻量 ICP 热启动追踪（在线逐帧）；此模式下 algorithm 固定为 ICP。</summary>
        DynamicTrack = 3,

        /// <summary>1.1.0 新增：沿用 DynamicTrack 预设，但按 algorithm 字段选择算法。</summary>
        DynamicFree = 4
    }

    /// <summary>
    /// 配准算法（与 RegistrationDLL 的 regParams.algorithm 同值，取值 0..3）。
    /// 1.1.0 修正了枚举语义：0=点对点 ICP，1=点对面 ICP，2=GICP，3=NDT。
    /// </summary>
    public enum RegAlgorithm
    {
        PointToPointIcp = 0,
        PointToPlaneIcp = 1,
        Gicp = 2,
        Ndt = 3,

        /// <summary>旧名，语义等价于 <see cref="Gicp"/>；1.1.0 起值由 1 修正为 2。</summary>
        [Obsolete("Use Gicp (2) or PointToPlaneIcp (1); 1.1.0 修正了算法枚举语义。")]
        GeneralizedIcp = Gicp
    }

    /// <summary>配准参数；字段 &lt;=0 表示沿用模式预设值。</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct RegParamsC
    {
        public int mode;
        public int algorithm;
        public int maximumIterations;
        public float maxCorrespondenceDistance;
        public float transformationEpsilon;
        public float euclideanFitnessEpsilon;
        public float leafSize;
        public float ndtResolution;
        public float ndtStepSize;

        public static RegParamsC Default => new RegParamsC
        {
            mode = (int)RegMode.StaticPipeline,
            algorithm = (int)RegAlgorithm.PointToPointIcp
        };
    }

    /// <summary>一次配准的结果。变换矩阵为行主序 4x4（源 → 目标）。</summary>
    public sealed class RegResult
    {
        internal RegResult(float[] transform16, double fitness, bool converged, double elapsedMs)
        {
            Transform16 = transform16;
            Fitness = fitness;
            Converged = converged;
            ElapsedMs = elapsedMs;
        }

        /// <summary>行主序 4x4 变换矩阵，可直接传给 SetInitialGuess。</summary>
        public float[] Transform16 { get; }

        /// <summary>PCL 适应度分数（平均对应点距离平方，mm^2，越小越好）。</summary>
        public double Fitness { get; }

        public bool Converged { get; }

        public double ElapsedMs { get; }
    }
}
