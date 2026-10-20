#pragma once

// RegistrationDLL 导出宏
// 构建 DLL 时定义 REGDLL_EXPORTS → dllexport
// 引用 DLL 时未定义 → dllimport
//
// REG_C_API : 纯 C 接口导出（extern "C" + POD 结构体），供 C#/Python 调用
#ifdef REGDLL_EXPORTS
#   define REG_C_API __declspec(dllexport)
#else
#   define REG_C_API __declspec(dllimport)
#endif
