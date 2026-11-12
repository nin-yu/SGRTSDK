using SgrtSdk.Bps;
using SgrtSdk.Kv;
using SgrtSdk.Registration;

namespace SgrtSdk
{
    /// <summary>
    /// SGRTSdk 交付版本与 ABI 校验入口。
    /// </summary>
    public static class SgrtVersion
    {
        public const int Major = 1;
        public const int Minor = 0;
        public const int Patch = 0;

        /// <summary>公共 C 头的 ABI 版本（include/sgrt/sgrt_version.h）。</summary>
        public const int AbiVersion = 1;

        /// <summary>托管程序集版本。</summary>
        public static System.Version Current { get; } = new System.Version(Major, Minor, Patch);

        /// <summary>
        /// 校验三个原生 DLL 的 ABI 版本均为 1；任一不匹配立即抛
        /// <see cref="SgrtSdkException"/>，异常中带模块名与原生版本号。
        /// </summary>
        public static void RequireAll()
        {
            Require("BPS", BpsNative.bps_abi_version());
            Require("Registration", RegNative.reg_abi_version());
            Require("KV", KvNative.kv_abi_version());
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

        private static void Require(string module, int actual)
        {
            if (actual != AbiVersion)
            {
                throw new SgrtSdkException(
                    module, actual,
                    $"native ABI version {actual}, expected {AbiVersion}; " +
                    "managed and native binaries are out of sync");
            }
        }
    }
}
