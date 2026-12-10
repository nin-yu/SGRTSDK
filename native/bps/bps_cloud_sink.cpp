#include "bps_cloud_sink.h"

#include "bps_config.h"

#include <QDebug>

BpsCloudSink::BpsCloudSink(BpsCallbackRegistry* registry, BpsHandle handle,
                           int decimate, std::atomic<bool>* runningFlag,
                           BpsStats* stats, bool oneshot,
                           std::function<void(bool, int, const char*)> resultReporter,
                           QObject* parent,
                           std::function<void(const float*, int, double)> cloudObserver)
    : IPointCloudSink(parent)
    , m_registry(registry)
    , m_handle(handle)
    , m_decimate(decimate > 1 ? decimate : 1)
    , m_runningFlag(runningFlag)
    , m_stats(stats)
    , m_oneshot(oneshot)
    , m_resultReporter(std::move(resultReporter))
    , m_cloudObserver(std::move(cloudObserver))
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
        // 空云是可恢复错误：交给 bps_c_api.cpp 统一做 1Hz 限流发射 2002、
        // 递增连续错误计数并在达到阈值时发 3005。此处不直接 emitStatus，
        // 避免与限流逻辑重复发射。
        if (m_resultReporter) {
            m_resultReporter(false, BPS_WARN_EMPTY_CLOUD,
                             "reconstruction produced an empty point cloud");
        } else {
            m_registry->emitStatus(m_handle, BPS_WARN_EMPTY_CLOUD,
                                   "reconstruction produced an empty point cloud");
        }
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
            if (m_stats) {
                m_stats->lastBatchIntervalMs.store(dtSec * 1000.0);
            }
        }
    }
    m_lastEmitTime = now;
    m_hasLastEmit  = true;
    m_lastCount    = static_cast<int>(count);

    if (m_stats) {
        m_stats->fps.store(m_lastFps);
        m_stats->pointCount.store(m_lastCount);
        m_stats->batches.fetch_add(1);
    }

    if (m_cloudObserver) {
        m_cloudObserver(out, static_cast<int>(count), m_lastFps);
    }

    // 在处理线程上直接回调（不引入队列信号）
    m_registry->emitCloud(m_handle, out, static_cast<int>(count), m_lastFps);

    // 成功一帧 → 复位连续错误计数（3005 状态机）
    if (m_resultReporter) {
        m_resultReporter(true, 0, nullptr);
    }
}

void BpsCloudSink::finish()
{
    // 管线结束（OneShot 自然完成或 Online 被停止）→ 清零运行标志
    if (m_runningFlag) {
        m_runningFlag->store(false);
    }
    if (m_finished.exchange(true)) {
        return;
    }
    // OneShot 自然完成：通知宿主。不在此处停投影仪/停管线——本函数运行在
    // worker 线程，宿主应在 GUI 线程收到 1006 后调用 bpsStopRecon。
    //
    // D6 契约（等价实现，勿改成 sink 自停）：若在这里调用 pipeline->stop()，
    // worker 线程会等待自己退出而死锁；故自停职责由宿主收 1006 后调
    // bpsStopRecon 承担（见 bps_c_api.h / docs/verification.md）。
    if (m_cloudObserver) {
        m_cloudObserver(nullptr, 0, -1.0);
    }
    if (m_oneshot && m_registry) {
        m_registry->emitStatus(m_handle, BPS_STATUS_ONESHOT_DONE,
                               "oneshot done; call bpsStopRecon to release pipeline");
    }
}
