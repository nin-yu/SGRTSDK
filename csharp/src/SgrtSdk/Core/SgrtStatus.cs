namespace SgrtSdk
{
    /// <summary>
    /// 公共层的操作结果，只描述 SGRTSdk 自身（版本校验、初始化）的结果。
    /// 不映射也不替代两个原生模块各自的返回码，详见 docs/architecture.md。
    /// </summary>
    public enum SgrtStatus
    {
        Ok = 0,

        /// <summary>调用方传入的参数不合法。</summary>
        InvalidArgument = -1,

        /// <summary>原生 DLL 缺失或无法加载。</summary>
        NotAvailable = -2,

        /// <summary>原生 DLL 的 ABI 版本与托管层不一致。</summary>
        AbiMismatch = -3,

        /// <summary>原生调用失败，具体原因见异常中的模块与原生码。</summary>
        NativeFailure = -4
    }
}
