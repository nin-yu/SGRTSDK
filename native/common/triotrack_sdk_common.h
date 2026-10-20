/**
 * @file triotrack_sdk_common.h
 * @brief Trio-Track 三个 SDK（KvProcessing / UsProcessing / SignalTracking）共用的
 *        导出宏与错误码。
 *
 * 依据：docs/sdk_integration_plan.md §3.1
 *
 * 硬约束（评审时逐条对照）：
 *  - 导出面一律 `extern "C"` + 固定宽度整型；禁用 `bool`、STL、`cv::`、`Q*`
 *  - 状态码：0 = 成功，负数为错误（见 TtStatus）
 *  - 字符串一律 UTF-8 `const char*`，由调用方分配，DLL 只读，不回传所有权
 *  - 每个 DLL 必须导出 `tt_<name>_abi_version()` 返回 int32_t
 *  - 每个导出函数内部必须 try/catch 包裹，异常转为负状态码
 *    （C++ 异常跨 `extern "C"` 边界是未定义行为）
 *
 * 本头文件只依赖 <stdint.h>，不含任何 extern "C" 块，可由 C 与 C++ 同时包含。
 */
#ifndef TRIOTRACK_SDK_COMMON_H
#define TRIOTRACK_SDK_COMMON_H

#include <stdint.h>

/* ──────────────────────────── 导出宏 ──────────────────────────── */

#ifdef _WIN32
  #define TT_SDK_CALL __cdecl
  #ifdef TT_SDK_EXPORTS
    #define TT_SDK_API __declspec(dllexport)
  #else
    #define TT_SDK_API __declspec(dllimport)
  #endif
#else
  #define TT_SDK_API
  #define TT_SDK_CALL
#endif

/* ──────────────────────────── 错误码 ────────────────────────────
 * 对齐 docs/sdk_integration_plan.md §7，三个 SDK 共用同一套。
 * 新增错误码只能追加，不得改动既有数值（已交付给 WPF 的 ABI）。
 */
typedef enum TtStatus {
    TT_OK                     =  0,  /* 成功 */
    TT_ERR_INVALID_HANDLE     = -1,  /* 句柄为空或已销毁 */
    TT_ERR_INVALID_ARG        = -2,  /* 参数非法（宽高为 0、buffer 为空等） */
    TT_ERR_NOT_CONFIGURED     = -3,  /* 未调用 configure() */
    TT_ERR_UNSUPPORTED_FORMAT = -4,  /* 不支持的 pixelFormat */
    TT_ERR_INTERNAL           = -5,  /* 内部异常（不得让 C++ 异常跨边界） */
    TT_ERR_INSUFFICIENT_DATA  = -6   /* 历史样本不足（如关联建模） */
} TtStatus;

/* ──────────────────────────── ABI 版本 ────────────────────────────
 * 导出结构体的 layout（字段数量/顺序/类型）一旦变化，必须递增对应版本号。
 * 调用方应在初始化时比对 `kv_abi_version()`，不一致则拒绝使用。
 */
#define TT_KV_ABI_VERSION 1

#endif /* TRIOTRACK_SDK_COMMON_H */
