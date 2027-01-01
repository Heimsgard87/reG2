#pragma once
#include <cstdint>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace net
{
// Only report unusually long steps or intervals between session callbacks.
// A gap includes the native tick, presentation, pacing and OS scheduling.
class GwTiming
{
    using Clock = std::chrono::steady_clock;
    const char* side;
    unsigned index;
    const uint32_t& tick;
    Clock::time_point& previousEnd;
    Clock::time_point start{}, last{};
    double gap = 0, peak = 0;
    const char* slowest = "none";
    static bool Enabled()
    {
        static const bool on = [] {
            const char* value = std::getenv("REG2_GW_TIMING");
            return value && !std::strcmp(value, "1");
        }();
        return on;
    }
    static double Ms(Clock::duration d)
    {
        return std::chrono::duration<double, std::milli>(d).count();
    }
public:
    GwTiming(const char* name, unsigned frame, const uint32_t& current, Clock::time_point& end)
        : side(name), index(frame), tick(current), previousEnd(end)
    {
        if (!Enabled()) return;
        last = start = Clock::now();
        if (previousEnd != Clock::time_point{})
            gap = Ms(start - previousEnd);
    }
    void Mark(const char* stage)
    {
        if (!Enabled()) return;
        const auto now = Clock::now();
        const double elapsed = Ms(now - last);
        if (elapsed > peak)
        {
            peak = elapsed;
            slowest = stage;
        }
        last = now;
    }
    ~GwTiming()
    {
        if (!Enabled()) return;
        Mark("finish");
        const double work = Ms(last - start);
        if (gap >= 75 || work >= 40)
            std::printf("GW timing: %s frame=%u tick=%u startMs=%.1f outsideMs=%.1f workMs=%.1f slowest=%s peakMs=%.1f\n",
                        side, index, tick, Ms(start.time_since_epoch()), gap, work, slowest, peak);
        previousEnd = last;
    }
};
}
