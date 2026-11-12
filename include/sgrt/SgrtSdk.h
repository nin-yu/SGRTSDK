/**
 * @file SgrtSdk.h
 * @brief SGRTSdk 公共 C 面伞头。
 *
 * 只聚合各模块已存在的公共头，不新增结构体、不做类型别名，避免出现第二份定义。
 * 三个模块仍是独立 DLL；调用方按需链接：
 *   BPSSDK.dll          → bps_*       （include "sgrt/bps/bps_c_api.h"）
 *   RegistrationDLL.dll → reg_*       （include "sgrt/registration/registration_c_api.h"）
 *   KvProcessing.dll    → kv_*        （include "sgrt/kv/kv_api.h"）
 *
 * 用法（INCLUDEPATH 指向 include\ 或 include\sgrt）：
 *   #include "sgrt/SgrtSdk.h"     或     #include "SgrtSdk.h"
 */
#ifndef SGRT_SDK_H
#define SGRT_SDK_H

#include "sgrt_version.h"

#include "common/triotrack_sdk_common.h"
#include "bps/bps_c_api.h"
#include "registration/registration_c_api.h"
#include "kv/kv_api.h"

#endif /* SGRT_SDK_H */
