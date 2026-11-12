#include "registration_c_api.h"

#include "registration_engine.h"

#include <pcl/io/pcd_io.h>
#include <pcl/point_types.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <new>

/* ====================================================================
 * RegistrationDLL C API 实现
 * 封装 Mono-BPS RegistrationPanel 的 RegistrationEngine，
 * 提供句柄式 C 接口供 C# / Python P/Invoke 调用。
 * ==================================================================== */

namespace {

/* 线程级错误缓冲 */
thread_local char g_lastError[512] = {0};

void setError(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vsnprintf(g_lastError, sizeof(g_lastError), fmt, args);
    va_end(args);
}

/* 引擎上下文：RegistrationEngine + 对齐点云缓存 */
struct RegContext
{
    RegistrationEngine engine;
    float* alignedBuffer = nullptr;
    int    alignedCount  = 0;

    /* 持久状态：regSetParams 会整体重建 ICPParameters，故 initialGuess
     * 必须存在上下文里并在每次构建参数后回填，否则热启动会被静默清零 */
    Eigen::Matrix4f initialGuess    = Eigen::Matrix4f::Identity();
    bool            useInitialGuess = false;

    /* 表面点与 ROI 互斥，仅保留后设者 */
    bool          useRoi = false;
    pcl::PointXYZ roiMin{0.0f, 0.0f, 0.0f};
    pcl::PointXYZ roiMax{0.0f, 0.0f, 0.0f};

    ~RegContext() { clearAligned(); }

    void clearAligned()
    {
        delete[] alignedBuffer;
        alignedBuffer = nullptr;
        alignedCount  = 0;
    }
};

/* 把紧凑 xyz 三元组数组转成 PCL 点云（与 ReconDLL / regGetAlignedPoints 布局一致） */
PointCloudT::Ptr cloudFromBuffer(const float* xyz, int count)
{
    PointCloudT::Ptr cloud(new PointCloudT);
    if (!xyz || count <= 0) {
        return cloud;
    }
    cloud->reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        PointT pt;
        pt.x = xyz[i * 3 + 0];
        pt.y = xyz[i * 3 + 1];
        pt.z = xyz[i * 3 + 2];
        cloud->push_back(pt);
    }
    return cloud;
}

/* 参数转换：模式预设 → 算法覆盖 → 用户微调（与 Mono-BPS 面板三级覆盖一致）
 * 字段值 <= 0 表示不覆盖预设值 */
ICPParameters buildParams(const RegParamsC* p)
{
    RegistrationMode mode = RegistrationMode::StaticPipeline;
    if (p && p->mode >= 0 && p->mode <= 3) {
        mode = static_cast<RegistrationMode>(p->mode);
    }

    ICPParameters params = ICPParameters::preset(mode);
    if (!p) {
        return params;
    }

    if (p->algorithm >= 0 && p->algorithm <= 2) {
        params.algorithm = static_cast<RegistrationAlgorithm>(p->algorithm);
    }
    if (p->maximumIterations > 0) {
        params.maximumIterations = p->maximumIterations;
    }
    if (p->maxCorrespondenceDistance > 0.0f) {
        params.maxCorrespondenceDistance = p->maxCorrespondenceDistance;
    }
    if (p->transformationEpsilon > 0.0f) {
        params.transformationEpsilon = p->transformationEpsilon;
    }
    if (p->euclideanFitnessEpsilon > 0.0f) {
        params.euclideanFitnessEpsilon = p->euclideanFitnessEpsilon;
    }
    if (p->leafSize > 0.0f) {
        params.leafSize = p->leafSize;
    }
    if (p->ndtResolution > 0.0f) {
        params.ndtResolution = p->ndtResolution;
    }
    if (p->ndtStepSize > 0.0f) {
        params.ndtStepSize = p->ndtStepSize;
    }
    /* DynamicTrack 固定轻量 ICP，不允许切换算法 */
    if (mode == RegistrationMode::DynamicTrack) {
        params.algorithm = RegistrationAlgorithm::PointToPointICP;
    }
    return params;
}

} // namespace

extern "C" {

/* ---------------- 生命周期 ---------------- */

REG_C_API int32_t reg_abi_version(void)
{
    return REG_ABI_VERSION;
}

REG_C_API int regCreate(RegHandle* outHandle)
{
    if (!outHandle) {
        setError("regCreate: outHandle is NULL");
        return -1;
    }
    *outHandle = nullptr;
    try {
        *outHandle = new RegContext();
        return 0;
    } catch (const std::exception& e) {
        setError("regCreate: %s", e.what());
        return -1;
    } catch (...) {
        setError("regCreate: unknown exception");
        return -1;
    }
}

REG_C_API void regDestroy(RegHandle handle)
{
    delete static_cast<RegContext*>(handle);
}

/* ---------------- 点云加载 ---------------- */

static int loadCloudInto(RegContext* ctx, const char* pcdFilePath, bool asSource)
{
    if (!ctx) {
        setError("invalid handle");
        return -1;
    }
    if (!pcdFilePath || pcdFilePath[0] == '\0') {
        setError("pcd file path is empty");
        return -1;
    }
    PointCloudT::Ptr cloud(new PointCloudT);
    try {
        if (pcl::io::loadPCDFile<PointT>(pcdFilePath, *cloud) != 0) {
            setError("loadPCDFile failed: %s", pcdFilePath);
            return -2;
        }
        if (cloud->empty()) {
            setError("point cloud is empty: %s", pcdFilePath);
            return -3;
        }
    } catch (const std::exception& e) {
        setError("loadPCDFile exception: %s (%s)", pcdFilePath, e.what());
        return -2;
    }

    if (asSource) {
        ctx->engine.setSourceCloud(cloud);
    } else {
        ctx->engine.setTargetCloud(cloud);
    }
    return 0;
}

REG_C_API int regLoadSourceCloud(RegHandle handle, const char* pcdFilePath)
{
    return loadCloudInto(static_cast<RegContext*>(handle), pcdFilePath, true);
}

REG_C_API int regLoadTargetCloud(RegHandle handle, const char* pcdFilePath)
{
    return loadCloudInto(static_cast<RegContext*>(handle), pcdFilePath, false);
}

/* 内存加载：与 loadCloudInto 同语义，省去 PCD 落盘往返 */
static int loadCloudFromBufferInto(RegContext* ctx, const float* xyz, int count, bool asSource)
{
    if (!ctx) {
        setError("invalid handle");
        return -1;
    }
    if (!xyz || count <= 0) {
        setError("point buffer is empty (count=%d)", count);
        return -1;
    }
    try {
        PointCloudT::Ptr cloud = cloudFromBuffer(xyz, count);
        if (asSource) {
            ctx->engine.setSourceCloud(cloud);
        } else {
            ctx->engine.setTargetCloud(cloud);
        }
    } catch (const std::exception& e) {
        setError("loadCloudFromBuffer exception: %s", e.what());
        return -2;
    }
    return 0;
}

REG_C_API int regLoadSourceCloudFromBuffer(RegHandle handle, const float* xyz, int count)
{
    return loadCloudFromBufferInto(static_cast<RegContext*>(handle), xyz, count, true);
}

REG_C_API int regLoadTargetCloudFromBuffer(RegHandle handle, const float* xyz, int count)
{
    return loadCloudFromBufferInto(static_cast<RegContext*>(handle), xyz, count, false);
}

/* ---------------- 参数设置 ---------------- */

REG_C_API void regSetParams(RegHandle handle, const RegParamsC* params)
{
    RegContext* ctx = static_cast<RegContext*>(handle);
    if (!ctx) {
        setError("regSetParams: invalid handle");
        return;
    }
    try {
        ICPParameters p = buildParams(params);
        /* 回填持久热启动位姿：regSetParams 每次整体重建参数，
         * 若不回填，此前 regSetInitialGuess 设置的初值会被静默清成单位阵 */
        if (ctx->useInitialGuess) {
            p.initialGuess = ctx->initialGuess;
        }
        ctx->engine.setIcpParameters(p);
    } catch (const std::exception& e) {
        setError("regSetParams: %s", e.what());
    }
}

REG_C_API int regSetInitialGuess(RegHandle handle, const float* transform16)
{
    RegContext* ctx = static_cast<RegContext*>(handle);
    if (!ctx) {
        setError("regSetInitialGuess: invalid handle");
        return -1;
    }
    try {
        if (!transform16) {
            ctx->initialGuess    = Eigen::Matrix4f::Identity();
            ctx->useInitialGuess = false;
        } else {
            /* 行主序 4x4 → Eigen 列主序 */
            for (int r = 0; r < 4; ++r) {
                for (int c = 0; c < 4; ++c) {
                    ctx->initialGuess(r, c) = transform16[r * 4 + c];
                }
            }
            ctx->useInitialGuess = true;
        }
        /* 立即生效，使调用顺序无关（先设初值后设参数亦可） */
        ICPParameters p = ctx->engine.getIcpParameters();
        p.initialGuess = ctx->useInitialGuess ? ctx->initialGuess : Eigen::Matrix4f::Identity();
        ctx->engine.setIcpParameters(p);
    } catch (const std::exception& e) {
        setError("regSetInitialGuess: %s", e.what());
        return -2;
    }
    return 0;
}

REG_C_API int regSetSurfacePoints(RegHandle handle, const float* xyz, int count)
{
    RegContext* ctx = static_cast<RegContext*>(handle);
    if (!ctx) {
        setError("regSetSurfacePoints: invalid handle");
        return -1;
    }
    try {
        if (!xyz || count <= 0) {
            ctx->engine.setSurfacePoints(PointCloudT::Ptr(new PointCloudT));
        } else {
            ctx->engine.setSurfacePoints(cloudFromBuffer(xyz, count));
            ctx->useRoi = false;   /* 与 ROI 互斥，后设者生效 */
        }
    } catch (const std::exception& e) {
        setError("regSetSurfacePoints: %s", e.what());
        return -2;
    }
    return 0;
}

REG_C_API int regSetRoi(RegHandle handle, const float* minXyz, const float* maxXyz)
{
    RegContext* ctx = static_cast<RegContext*>(handle);
    if (!ctx) {
        setError("regSetRoi: invalid handle");
        return -1;
    }
    if (!minXyz || !maxXyz) {
        ctx->useRoi = false;
        return 0;
    }
    for (int i = 0; i < 3; ++i) {
        if (minXyz[i] > maxXyz[i]) {
            setError("regSetRoi: min[%d]=%.3f > max[%d]=%.3f", i, minXyz[i], i, maxXyz[i]);
            return -2;
        }
    }
    ctx->roiMin = pcl::PointXYZ(minXyz[0], minXyz[1], minXyz[2]);
    ctx->roiMax = pcl::PointXYZ(maxXyz[0], maxXyz[1], maxXyz[2]);
    ctx->useRoi = true;
    /* 与表面点互斥，后设者生效 */
    ctx->engine.setSurfacePoints(PointCloudT::Ptr(new PointCloudT));
    return 0;
}

/* ---------------- 配准 ---------------- */

REG_C_API int regRegister(RegHandle handle,
                          float* transform,
                          double* fitnessScore,
                          int* converged,
                          double* elapsedMs)
{
    RegContext* ctx = static_cast<RegContext*>(handle);
    if (!ctx) {
        setError("regRegister: invalid handle");
        return -1;
    }
    if (!transform) {
        setError("regRegister: transform buffer is NULL");
        return -1;
    }

    try {
        if (!ctx->engine.getSourceCloud() || ctx->engine.getSourceCloud()->empty()) {
            setError("regRegister: source cloud not loaded");
            return -2;
        }
        if (!ctx->engine.getTargetCloud() || ctx->engine.getTargetCloud()->empty()) {
            setError("regRegister: target cloud not loaded");
            return -2;
        }

        Eigen::Matrix4f mat = Eigen::Matrix4f::Identity();
        double fitness = 0.0;
        bool   conv    = false;
        double elapsed = 0.0;

        bool ok = ctx->useRoi
                      ? ctx->engine.registerCloud(ctx->roiMin, ctx->roiMax, mat, fitness, conv)
                      : ctx->engine.registerCloud(mat, fitness, conv);
        elapsed = ctx->engine.getLastElapsedMs();

        if (!ok) {
            /* 粗对齐(NDT)失败或未收敛且无有效变换时，视为硬失败 */
            setError("regRegister: registration failed to produce a valid transform"
                     " (fitness=%.3f converged=%d)", fitness, conv ? 1 : 0);
            return -3;
        }

        /* 行主序输出 */
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                transform[r * 4 + c] = mat(r, c);
            }
        }
        if (fitnessScore) {
            *fitnessScore = fitness;
        }
        if (converged) {
            *converged = conv ? 1 : 0;
        }
        if (elapsedMs) {
            *elapsedMs = elapsed;
        }

        /* 缓存对齐点云（供 regGetAlignedPoints / regSaveAlignedCloud） */
        ctx->clearAligned();
        PointCloudT::Ptr aligned = ctx->engine.getAlignedCloud();
        if (aligned && !aligned->empty()) {
            ctx->alignedCount = static_cast<int>(aligned->size());
            ctx->alignedBuffer = new float[static_cast<size_t>(ctx->alignedCount) * 3];
            for (int i = 0; i < ctx->alignedCount; ++i) {
                ctx->alignedBuffer[i * 3 + 0] = aligned->points[i].x;
                ctx->alignedBuffer[i * 3 + 1] = aligned->points[i].y;
                ctx->alignedBuffer[i * 3 + 2] = aligned->points[i].z;
            }
        }
        return 0;
    } catch (const std::exception& e) {
        setError("regRegister: %s", e.what());
        return -4;
    } catch (...) {
        setError("regRegister: unknown exception");
        return -4;
    }
}

/* ---------------- 对齐点云输出 ---------------- */

REG_C_API int regGetAlignedPoints(RegHandle handle, const float** outPoints, int* outCount)
{
    RegContext* ctx = static_cast<RegContext*>(handle);
    if (!ctx) {
        setError("regGetAlignedPoints: invalid handle");
        return -1;
    }
    if (outPoints) {
        *outPoints = ctx->alignedBuffer;
    }
    if (outCount) {
        *outCount = ctx->alignedCount;
    }
    if (!ctx->alignedBuffer || ctx->alignedCount <= 0) {
        setError("regGetAlignedPoints: no aligned cloud available");
        return -2;
    }
    return 0;
}

REG_C_API int regSaveAlignedCloud(RegHandle handle, const char* pcdFilePath)
{
    RegContext* ctx = static_cast<RegContext*>(handle);
    if (!ctx) {
        setError("regSaveAlignedCloud: invalid handle");
        return -1;
    }
    if (!pcdFilePath || pcdFilePath[0] == '\0') {
        setError("regSaveAlignedCloud: pcd file path is empty");
        return -1;
    }
    try {
        PointCloudT::Ptr aligned = ctx->engine.getAlignedCloud();
        if (!aligned || aligned->empty()) {
            setError("regSaveAlignedCloud: no aligned cloud available");
            return -2;
        }
        if (pcl::io::savePCDFileASCII(pcdFilePath, *aligned) != 0) {
            setError("regSaveAlignedCloud: savePCDFileASCII failed: %s", pcdFilePath);
            return -3;
        }
        return 0;
    } catch (const std::exception& e) {
        setError("regSaveAlignedCloud: %s", e.what());
        return -4;
    }
}

/* ---------------- 清理 ---------------- */

REG_C_API void regClear(RegHandle handle)
{
    RegContext* ctx = static_cast<RegContext*>(handle);
    if (!ctx) {
        return;
    }
    try {
        ctx->engine.clearAll();
        ctx->clearAligned();
    } catch (...) {
        /* 清理阶段异常吞掉，保证不向上抛出 */
    }
}

/* ---------------- 错误信息 ---------------- */

REG_C_API const char* regGetLastError(RegHandle /*handle*/)
{
    return g_lastError;
}

} // extern "C"
