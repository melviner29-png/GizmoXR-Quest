#include <android/log.h>
#pragma once
#include <chrono>
#include <algorithm>
#include <cstdint>

// Single-owner, bounded samples. Report every 300 observations, never per frame.
namespace GX42 {
using Clock = std::chrono::steady_clock;
inline int64_t nowUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        Clock::now().time_since_epoch()).count();
}
struct Metric {
    int64_t samples[300]{};
    unsigned count = 0;
    int64_t previous = 0;
    void record(const char* name, int64_t us) {
        if (us < 0) return;
        samples[count++] = us;
        if (count != 300) return;
        std::sort(samples, samples + count);
        const auto median = static_cast<long long>(samples[149]);
        const auto p95 = static_cast<long long>(samples[284]);
        const auto peak = static_cast<long long>(samples[299]);
        __android_log_print(ANDROID_LOG_INFO,"GX42","%s n=300 us p50=%lld p95=%lld max=%lld",name,median,p95,peak);
        count = 0;
    }
    void tick(const char* name, int64_t stamp) {
        if (previous) record(name, stamp - previous);
        previous = stamp;
    }
};
}