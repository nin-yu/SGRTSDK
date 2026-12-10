#pragma once

#include <atomic>

/// 实时统计（回调线程写、宿主线程读；均为原子，避免悬空引用）
struct BpsStats
{
    std::atomic<double>    fps{0.0};
    std::atomic<int>       pointCount{0};
    std::atomic<long long> batches{0};
    std::atomic<double>    lastBatchIntervalMs{0.0};
    std::atomic<double>    lastCloudLatencyMs{0.0};
    std::atomic<double>    lastCaptureMs{0.0};
};
