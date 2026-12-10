#include "bps_callback_registry.h"

int BpsCallbackRegistry::addCloud(BpsCloudCallback cb, void* userData)
{
    if (!cb) {
        return -1;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    const int id = m_nextId++;
    m_cloud.push_back(CloudEntry{id, cb, userData});
    return id;
}

int BpsCallbackRegistry::addStatus(BpsStatusCallback cb, void* userData)
{
    if (!cb) {
        return -1;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    const int id = m_nextId++;
    m_status.push_back(StatusEntry{id, cb, userData});
    return id;
}

int BpsCallbackRegistry::addFrame(BpsFrameCallback cb, void* userData)
{
    if (!cb) {
        return -1;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    const int id = m_nextId++;
    m_frame.push_back(FrameEntry{id, cb, userData});
    return id;
}

bool BpsCallbackRegistry::removeCloud(int subscriptionId)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto it = m_cloud.begin(); it != m_cloud.end(); ++it) {
        if (it->id == subscriptionId) {
            m_cloud.erase(it);
            return true;
        }
    }
    return false;
}

bool BpsCallbackRegistry::removeStatus(int subscriptionId)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto it = m_status.begin(); it != m_status.end(); ++it) {
        if (it->id == subscriptionId) {
            m_status.erase(it);
            return true;
        }
    }
    return false;
}

bool BpsCallbackRegistry::removeFrame(int subscriptionId)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto it = m_frame.begin(); it != m_frame.end(); ++it) {
        if (it->id == subscriptionId) {
            m_frame.erase(it);
            return true;
        }
    }
    return false;
}

void BpsCallbackRegistry::clear()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_cloud.clear();
    m_status.clear();
    m_frame.clear();
}

void BpsCallbackRegistry::emitCloud(BpsHandle h, const float* xyz, int count, double fps)
{
    std::vector<CloudEntry> snapshot;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        snapshot = m_cloud;
    }
    // 不持锁调用用户回调；C 回调不得让 C++ 异常越过 ABI 边界。
    for (const auto& e : snapshot) {
        try {
            e.cb(h, xyz, count, fps, e.userData);
        } catch (...) {
        }
    }
}

void BpsCallbackRegistry::emitStatus(BpsHandle h, int code, const char* msg)
{
    std::vector<StatusEntry> snapshot;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        snapshot = m_status;
    }
    for (const auto& e : snapshot) {
        try {
            e.cb(h, code, msg ? msg : "", e.userData);
        } catch (...) {
        }
    }
}

void BpsCallbackRegistry::emitFrame(BpsHandle h, const unsigned char* data,
                                    int width, int height, int step,
                                    int pixelFormat, double fps)
{
    std::vector<FrameEntry> snapshot;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        snapshot = m_frame;
    }
    for (const auto& e : snapshot) {
        try {
            e.cb(h, data, width, height, step, pixelFormat, fps, e.userData);
        } catch (...) {
        }
    }
}

size_t BpsCallbackRegistry::cloudCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_cloud.size();
}

size_t BpsCallbackRegistry::statusCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_status.size();
}

size_t BpsCallbackRegistry::frameCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_frame.size();
}
