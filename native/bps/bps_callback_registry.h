#pragma once

#include "bps_c_api.h"

#include <mutex>
#include <vector>

/// 多订阅者回调注册表
///
/// 与 CameraControlDLL 的 CCS_RegisterFrameCallback 不同：后者全局只保留一个
/// connection、重复注册直接覆盖（CameraControlAPI.cpp:299-302），多消费者场景
/// 会静默丢订阅者。本表为每个订阅者分配独立 id，互不影响。
///
/// 线程安全：内部 mutex 保护。**调用用户回调时不持锁**（先快照再回调），
/// 避免用户在回调里再次调用 bpsUnregister* 造成自死锁。
class BpsCallbackRegistry
{
public:
    int addCloud(BpsCloudCallback cb, void* userData);
    int addStatus(BpsStatusCallback cb, void* userData);
    int addFrame(BpsFrameCallback cb, void* userData);
    bool removeCloud(int subscriptionId);
    bool removeStatus(int subscriptionId);
    bool removeFrame(int subscriptionId);
    void clear();

    /// 在处理线程上直接回调所有点云订阅者（本 DLL 不引入队列信号）
    void emitCloud(BpsHandle h, const float* xyz, int count, double fps);

    /// 直接回调所有状态订阅者；msg 可为 nullptr
    void emitStatus(BpsHandle h, int code, const char* msg);

    /// 直接回调所有预览帧订阅者；data 生命周期由调用方保证
    void emitFrame(BpsHandle h, const unsigned char* data, int width, int height,
                   int step, int pixelFormat, double fps);

    size_t cloudCount() const;
    size_t statusCount() const;
    size_t frameCount() const;

private:
    struct CloudEntry  { int id; BpsCloudCallback cb;  void* userData; };
    struct StatusEntry { int id; BpsStatusCallback cb; void* userData; };
    struct FrameEntry  { int id; BpsFrameCallback cb;  void* userData; };

    mutable std::mutex      m_mutex;
    std::vector<CloudEntry>  m_cloud;
    std::vector<StatusEntry> m_status;
    std::vector<FrameEntry>  m_frame;
    int m_nextId = 1;
};
