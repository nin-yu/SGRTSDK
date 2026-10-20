#pragma once

#include "reconstruction/io/point_cloud_sink.h"   // ReconDLL: IPointCloudSink
#include "bps_callback_registry.h"

#include <atomic>
#include <chrono>
#include <vector>

/// 点云回调接收器
///
/// 把 ReconDLL 管线的 PointCloudT::Ptr 转成紧凑 xyz 三元组 float 数组后，
/// **在调用者（处理线程）上直接调用 C 回调**——不经 Qt 队列信号，
/// 故宿主没有 Qt 事件循环（WPF）也能收到点云。
///
/// 缓冲区所有权：内部 std::vector 复用，容量只增不减；回调返回后即可能被
/// 下一帧覆写，调用方需留存必须自行拷贝（见 bps_c_api.h 数据契约）。
class BpsCloudSink : public IPointCloudSink
{
    Q_OBJECT

public:
    BpsCloudSink(BpsCallbackRegistry* registry, BpsHandle handle, int decimate,
                 std::atomic<bool>* runningFlag = nullptr,
                 QObject* parent = nullptr);

    void consume(PointCloudT::Ptr cloud,
                 const cv::Mat& xyzMap = cv::Mat(),
                 const cv::Mat& projectorMap = cv::Mat()) override;
    void finish() override;

    int lastPointCount() const { return m_lastCount; }
    double lastFps() const { return m_lastFps; }

private:
    BpsCallbackRegistry* m_registry;
    BpsHandle            m_handle;
    int                  m_decimate;      ///< <=1 全量；>1 每 N 点取 1（等步长抽样）

    /// 管线结束（含 OneShot 自然完成）时清零，使 bpsIsReconRunning 如实反映状态
    std::atomic<bool>*   m_runningFlag;

    std::vector<float>   m_buffer;        ///< 复用缓冲，只在需要时扩容
    std::chrono::steady_clock::time_point m_lastEmitTime{};
    bool                 m_hasLastEmit = false;
    double               m_lastFps = 0.0;
    int                  m_lastCount = 0;
};
