/**
 * @file SgrtSdk.h
 * @brief SGRTSdk 公共 C 面伞头。
 *
 * 只聚合各模块已存在的公共头，不新增结构体、不做类型别名，避免出现第二份定义。
 * 两个模块仍是独立 DLL；调用方按需链接：
 *   BPSSDK.dll          → bps_*       （include "sgrt/bps/bps_c_api.h"）
 *   RegistrationDLL.dll → reg_*       （include "sgrt/registration/registration_c_api.h"）
 *
 * 注意：registration/ 下的两个头**不在本仓库维护**。RegistrationDLL 的算法和 C ABI
 * 外壳都由开发平台 Mono-BPS（Shared/RegistrationPanel）构建，头文件也随之归属那边，
 * 打包时由 scripts/package_sdk.bat 装配进交付包的 include\sgrt\registration\。
 * 本仓库 include\ 目录因此在源码态不完整，属于设计选择而非缺失。
 *
 * 用法（INCLUDEPATH 指向交付包的 include\ 或 include\sgrt）：
 *   #include "sgrt/SgrtSdk.h"     或     #include "SgrtSdk.h"
 */
#ifndef SGRT_SDK_H
#define SGRT_SDK_H

#include "sgrt_version.h"

#include "bps/bps_c_api.h"
#include "registration/registration_c_api.h"

#endif /* SGRT_SDK_H */
