using System.Runtime.InteropServices;

namespace SgrtSdk.Registration
{
    /// <summary>配准模式（与 RegistrationDLL 的 regParams.mode 同值）。</summary>
    public enum RegMode
    {
        /// <summary>NDT 粗对齐 + ICP 精配准（推荐）。</summary>
        StaticPipeline = 0,

        /// <summary>仅 NDT 粗对齐。</summary>
        StaticCoarse = 1,

        /// <summary>仅 ICP 精配准。</summary>
        StaticFine = 2,

        /// <summary>轻量 ICP 热启动追踪（在线逐帧）。</summary>
        DynamicTrack = 3
    }

    /// <summary>配准算法（与 RegistrationDLL 的 regParams.algorithm 同值）。</summary>
    public enum RegAlgorithm
    {
        PointToPointIcp = 0,
        GeneralizedIcp = 1,
        Ndt = 2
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
