#pragma once

// BPSSDK 导出宏
// 构建 DLL 时定义 BPSDLL_EXPORTS → dllexport
// 引用 DLL 时未定义 → dllimport
#ifdef BPSDLL_EXPORTS
#   define BPS_API __declspec(dllexport)
#else
#   define BPS_API __declspec(dllimport)
#endif
