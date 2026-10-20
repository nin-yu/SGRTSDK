#include "bps_cloud_sink.h"

#include "bps_config.h"

#include <QDebug>

BpsCloudSink::BpsCloudSink(BpsCallbackRegistry* registry, BpsHandle handle,
                           int decimate, std::atomic<bool>* runningFlag,
                           QObject* parent)
    : IPointCloudSink(parent)
    , m_registry(registry)
    , m_handle(handle)
    , m_decimate(decimate > 1 ? decimate : 1)
    , m_runningFlag(runningFlag)
{
}

void BpsCloudSink::consume(PointCloudT::Ptr cloud,
                           const cv::Mat& /*xyzMap*/,
                           const cv::Mat& /*projectorMap*/)
{
    if (!m_registry || !cloud) {
        return;
    }
    if (cloud->empty()) {
        m_registry->emitStatus(m_handle, BPS_WARN_EMPTY_CLOUD,
                               "reconstruction produced an empty point cloud");
        return;
    }

    const size_t total = cloud->size();
    const size_t step  = static_cast<size_t>(m_decimate);
    const size_t count = (total + step - 1) / step;

    // 紧凑 xyz 三元组：与 ReconDLL reconReconstruct / regGetAlignedPoints 布局一致
    m_buffer.resize(count * 3);
    float* out = m_buffer.data();
    for (size_t i = 0, src = 0; src < total; ++i, src += step) {
        const PointT& p = cloud->points[src];
        out[i * 3 + 0] = p.x;
        out[i * 3 + 1] = p.y;
        out[i * 3 + 2] = p.z;
    }

    // 滚动帧率（相邻两次回调间隔）
    const auto now = std::chrono::steady_clock::now();
    if (m_hasLastEmit) {
        const double dtSec =
            std::chrono::duration<double>(now - m_lastEmitTime).count();
        if (dtSec > 1e-6) {
            m_lastFps = 1.0 / dtSec;
        }
    }
    m_lastEmitTime = now;
    m_hasLastEmit  = true;
    m_lastCount    = static_cast<int>(count);

    // 在处理线程上直接回调（不引入队列信号）
    m_registry->emitCloud(m_handle, out, static_cast<int>(count), m_lastFps);
}

void BpsCloudSink::finish()
{
    // 管线结束（OneShot 自然完成或 Online 被停止）→ 清零运行标志
    if (m_runningFlag) {
        m_runningFlag->store(false);
    }
}
