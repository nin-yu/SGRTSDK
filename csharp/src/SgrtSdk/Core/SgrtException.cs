using System;

namespace SgrtSdk
{
    /// <summary>
    /// 三个原生模块共用的异常类型。保留原始模块名、原生返回码与原生错误文本，
    /// 不做跨模块的状态码归一（BPS / Registration / KV 的负数含义各不相同）。
    /// </summary>
    public class SgrtSdkException : Exception
    {
        /// <summary>模块名："BPS" / "Registration" / "KV"。</summary>
        public string Module { get; }

        /// <summary>原生函数返回的状态码（通常为负数）。</summary>
        public int NativeCode { get; }

        /// <summary>原生模块给出的错误描述；没有时为空字符串。</summary>
        public string NativeMessage { get; }

        public SgrtSdkException(string module, int nativeCode, string? nativeMessage)
            : this(module, nativeCode, nativeMessage,
                   $"{module} native error {nativeCode}: {nativeMessage}")
        {
        }

        protected SgrtSdkException(string module, int nativeCode, string? nativeMessage, string message)
            : base(message)
        {
            Module = module;
            NativeCode = nativeCode;
            NativeMessage = nativeMessage ?? string.Empty;
        }
    }
}
