#ifndef REGISTRATION_C_API_H
#define REGISTRATION_C_API_H

#include <stdint.h>

#include "RegistrationDLL_exports.h"

/* 结构体 layout（RegParamsC）变化时递增 */
#define REG_ABI_VERSION 1

#ifdef __cplusplus
extern "C" {
#endif

/* ====================================================================
 * RegistrationDLL C API — 供 C# / Python 通过 P/Invoke 调用
 *
 * 算法来源: Mono-BPS RegistrationPanel 的 RegistrationEngine
 *   （PCL: ICP / GICP / NDT，静态流水线 NDT粗对齐+ICP精配准，
 *     动态轻量ICP热启动追踪）
 *
 * 使用流程:
 *   1. regCreate()             创建引擎句柄
 *   2. regLoadTargetCloud()    加载目标点云（基准 reference/pointcloud.pcd）
 *   3. regLoadSourceCloud()    加载源点云（当前 new/pointcloud.pcd）
 *   4. regSetParams()          设置配准参数（模式/算法/迭代/距离/降采样）
 *   5. regRegister()           执行配准，输出 4x4 变换矩阵 + 适应度 + 收敛标志
 *   6. regSaveAlignedCloud()   保存配准后的对齐点云（可选）
 *   7. regGetAlignedPoints()   获取对齐点云原始点（可选，读取后无需释放）
 *   8. regDestroy()            销毁引擎句柄
 *
 * 在线追踪流程（内存点云 + 热启动）:
 *   1. regCreate()
 *   2. regLoadTargetCloudFromBuffer()  基准帧点云（来自重建回调）
 *   3. regSetParams(mode=DynamicTrack)
 *   4. 每帧循环:
 *        regLoadSourceCloudFromBuffer()  当前帧点云
 *        regSetInitialGuess()            上一帧变换（热启动，必需）
 *        regRegister()                   得增量/绝对变换
 *   5. regDestroy()
 *
 * 可选区域限制（互斥，后设者生效）:
 *   - regSetSurfacePoints()  用 ROI 勾画得到的表面点
 *   - regSetRoi()            用包围盒
 *
 * 注意:
 *   - 单个句柄非线程安全，调用方需自行串行化
 *   - 点云坐标为毫米（与 ReconDLL pointcloud.pcd 一致）
 * ==================================================================== */

/* 不透明句柄（内部指向 RegistrationEngine 上下文） */
typedef void* RegHandle;

/* 配准参数描述符（与 C# RegParamsC 对齐）
 * 参数语义: 值 <= 0 表示不覆盖（使用模式预设值） */
typedef struct {
    int   mode;                      /* 0=StaticPipeline(NDT粗+ICP精,推荐), 1=StaticCoarse(仅NDT),
                                        2=StaticFine(仅ICP), 3=DynamicTrack(轻量ICP热启动) */
    int   algorithm;                 /* 0=PointToPointICP, 1=GeneralizedICP, 2=NDT;
                                        动态模式下固定为 ICP */
    int   maximumIterations;         /* 默认 50 */
    float maxCorrespondenceDistance; /* mm, 默认 50 */
    float transformationEpsilon;     /* 默认 1e-8 */
    float euclideanFitnessEpsilon;   /* 默认 1e-6 */
    float leafSize;                  /* mm, 体素降采样, 默认 2.0 */
    float ndtResolution;             /* mm, NDT网格分辨率, 默认 10.0 */
    float ndtStepSize;               /* NDT线搜索步长, 默认 0.1 */
} RegParamsC;

/* ==================== 生命周期 ==================== */

/* ABI 版本。结构体 layout 变化时会递增；调用方初始化时应比对。 */
REG_C_API int32_t reg_abi_version(void);

/* 创建配准引擎实例
 * 返回: 0=成功, 负数=失败 */
REG_C_API int regCreate(RegHandle* outHandle);

/* 销毁配准引擎实例，释放内部资源 */
REG_C_API void regDestroy(RegHandle handle);

/* ==================== 点云加载 ==================== */

/* 从 PCD 文件加载源点云（当前点云，将被变换对齐到目标）
 * 返回: 0=成功, 负数=失败 */
REG_C_API int regLoadSourceCloud(RegHandle handle, const char* pcdFilePath);

/* 从 PCD 文件加载目标点云（基准/参考点云）
 * 返回: 0=成功, 负数=失败 */
REG_C_API int regLoadTargetCloud(RegHandle handle, const char* pcdFilePath);

/* 从内存加载源点云（无需落盘 PCD，供在线回调点云直接送配准）
 * xyz:   调用方内存，布局为紧凑 xyz 三元组 [x0,y0,z0, x1,y1,z1, ...]，
 *        float，单位 mm；与 ReconDLL reconReconstruct 输出、
 *        regGetAlignedPoints 输出布局完全一致，可零转换直传
 * count: 点数
 * 返回: 0=成功, 负数=失败 */
REG_C_API int regLoadSourceCloudFromBuffer(RegHandle handle, const float* xyz, int count);

/* 从内存加载目标点云（基准/参考点云），布局同 regLoadSourceCloudFromBuffer */
REG_C_API int regLoadTargetCloudFromBuffer(RegHandle handle, const float* xyz, int count);

/* ==================== 参数设置 ==================== */

/* 设置配准参数（三级覆盖：模式预设 → 算法指定 → 用户微调） */
REG_C_API void regSetParams(RegHandle handle, const RegParamsC* params);

/* 设置配准初始位姿（热启动），帧间追踪必需。
 * 不设此项时每次配准都从单位阵冷启动，DynamicTrack 预设
 * （maxCorrespondenceDistance 3mm / 10 次迭代）在偏差较大时会配不上。
 * transform16: 行主序 4x4 矩阵（与 regRegister 输出格式一致）；传 NULL 清除回单位阵
 * 说明: 该设置持久有效，后续 regSetParams 不会将其清零；与调用顺序无关
 * 返回: 0=成功, 负数=失败 */
REG_C_API int regSetInitialGuess(RegHandle handle, const float* transform16);

/* ==================== 表面点 / ROI ==================== */

/* 设置表面点（仅用这些点参与配准），通常来自调用方的 ROI 勾画结果。
 * count <= 0 表示清除，回退为使用全量源点云
 * 注意: 与 regSetRoi 互斥，后设者生效 */
REG_C_API int regSetSurfacePoints(RegHandle handle, const float* xyz, int count);

/* 设置 ROI 包围盒（仅用盒内源点云参与配准）。
 * minXyz / maxXyz: 各 3 个 float（x,y,z），单位 mm；传 NULL 清除
 * 注意: 与 regSetSurfacePoints 互斥，后设者生效 */
REG_C_API int regSetRoi(RegHandle handle, const float* minXyz, const float* maxXyz);

/* ==================== 配准 ==================== */

/* 执行配准
 * handle:       引擎句柄
 * transform:    输出 4x4 变换矩阵（行主序 16 个 float，源→目标）
 * fitnessScore: 输出 适应度分数（PCL: 平均对应点距离平方, mm^2）
 * converged:    输出 是否收敛 (1=是, 0=否)
 * elapsedMs:    输出 耗时(ms)，可为 NULL
 * 返回: 0=成功(变换有效), 负数=失败(点云无效/粗对齐失败/异常) */
REG_C_API int regRegister(RegHandle handle,
                          float* transform,
                          double* fitnessScore,
                          int* converged,
                          double* elapsedMs);

/* ==================== 对齐点云输出 ==================== */

/* 获取最近一次配准的对齐点云原始点（x,y,z 三元组数组）
 * 内存由引擎持有（调用方只读，勿释放），下次配准或 regClear 后失效
 * 返回: 0=成功, 负数=失败 */
REG_C_API int regGetAlignedPoints(RegHandle handle, const float** outPoints, int* outCount);

/* 保存最近一次配准的对齐点云为 ASCII PCD（PCL 兼容） */
REG_C_API int regSaveAlignedCloud(RegHandle handle, const char* pcdFilePath);

/* ==================== 清理 ==================== */

/* 清除已加载的点云与对齐结果 */
REG_C_API void regClear(RegHandle handle);

/* ==================== 错误信息 ==================== */

/* 获取最近一次操作的错误信息（线程级） */
REG_C_API const char* regGetLastError(RegHandle handle);

#ifdef __cplusplus
}
#endif

#endif /* REGISTRATION_C_API_H */
