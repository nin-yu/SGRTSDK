using SgrtSdk.Bps;
using SgrtSdk.Registration;

namespace SgrtSdk
{
    /// <summary>
    /// SGRTSdk 交付版本与 ABI 校验入口。
    /// </summary>
    public static class SgrtVersion
    {
        public const int Major = 1;
        public const int Minor = 2;
        public const int Patch = 0;

        /// <summary>公共 C 头的 ABI 版本（include/sgrt/sgrt_version.h）。</summary>
        public const int AbiVersion = 1;

        /// <summary>BPS 模块 ABI（bps_abi_version）。</summary>
        public const int BpsAbiVersion = 2;

        /// <summary>Registration 模块 ABI（reg_abi_version）；1.1.0 修正算法枚举语义后升到 2。</summary>
        public const int RegAbiVersion = 2;

        /// <summary>托管程序集版本。</summary>
        public static System.Version Current { get; } = new System.Version(Major, Minor, Patch);

        /// <summary>
        /// 校验两个原生 DLL 的 ABI 版本；任一不匹配立即抛
        /// <see cref="SgrtSdkException"/>，异常中带模块名与原生版本号。
        /// </summary>
        public static void RequireBps()
        {
            Require("BPS", BpsNative.bps_abi_version(), BpsAbiVersion);
        }

        public static void RequireAll()
        {
            RequireBps();
            Require("Registration", RegNative.reg_abi_version(), RegAbiVersion);
        }

        /// <summary>非异常版本的 <see cref="RequireAll"/>。</summary>
        public static SgrtStatus Check()
        {
            try
            {
                RequireAll();
                return SgrtStatus.Ok;
            }
            catch (SgrtSdkException)
            {
                return SgrtStatus.AbiMismatch;
            }
            catch (System.DllNotFoundException)
            {
                return SgrtStatus.NotAvailable;
            }
            catch (System.BadImageFormatException)
            {
                return SgrtStatus.NotAvailable;
            }
        }

        private static void Require(string module, int actual, int expected)
        {
            if (actual != expected)
            {
                throw new SgrtSdkException(
                    module, actual,
                    $"native ABI version {actual}, expected {expected}; " +
                    "managed and native binaries are out of sync");
            }
        }
    }
}
