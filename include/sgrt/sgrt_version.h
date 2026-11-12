/**
 * @file sgrt_version.h
 * @brief SGRTSdk 交付版本与公共 ABI 版本。
 *
 * 各模块的结构体 layout 版本各自独立（BPS_ABI_VERSION / REG_ABI_VERSION /
 * TT_KV_ABI_VERSION），运行时分别通过 bps_abi_version() / reg_abi_version() /
 * kv_abi_version() 校验；SGRTSDK_ABI_VERSION 只标识公共头这一层的契约。
 */
#ifndef SGRT_VERSION_H
#define SGRT_VERSION_H

#define SGRTSDK_VERSION_MAJOR 1
#define SGRTSDK_VERSION_MINOR 0
#define SGRTSDK_VERSION_PATCH 0

#define SGRTSDK_ABI_VERSION   1

#endif /* SGRT_VERSION_H */
