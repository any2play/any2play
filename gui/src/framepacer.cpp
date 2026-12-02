// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "framepacer.h"

#include <chiaki/time.h>

#include <algorithm>
#include <chrono>

#ifdef _WIN32
#include <windows.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

namespace {

constexpr qint64 default_interval_us = 16667;
constexpr qint64 min_interval_us = 4000;
constexpr qint64 max_interval_us = 100000;
// Never hold a frame longer than this after it arrived (capped at a quarter
// of the interval), so pacing only absorbs small jitter.
constexpr qint64 max_hold_us = 4000;
// Requests this close to now are served immediately.
constexpr qint64 immediate_slack_us = 300;
// The last stretch before a scheduled request is waited out by spinning; the
// OS timer alone can be ~1 ms late.
constexpr qint64 spin_window_us = 500;
// Repeated frames encode to a small fraction of a typical new frame.
constexpr quint32 repeat_reference_floor = 4096;
constexpr quint32 repeat_ratio = 12;

qint64 now_us()
{
    return static_cast<qint64>(chiaki_time_now_monotonic_us());
}

}

FramePacer::FramePacer(RenderRequest request)
    : request(std::move(request))
{
#ifdef _WIN32
    // High-resolution timers need Windows 10 1803; fall back to a plain one.
    wait_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!wait_timer)
        wait_timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    wake_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
#endif
    worker = std::thread([this]() { run(); });
}

FramePacer::~FramePacer()
{
    {
        std::lock_guard<std::mutex> lock(mutex);
        stopping = true;
        pending.clear();
    }
    signalWorker();
    worker.join();
#ifdef _WIN32
    if (wait_timer)
        CloseHandle(static_cast<HANDLE>(wait_timer));
    if (wake_event)
        CloseHandle(static_cast<HANDLE>(wake_event));
#endif
}

void FramePacer::signalWorker()
{
    wake.notify_all();
#ifdef _WIN32
    if (wake_event)
        SetEvent(static_cast<HANDLE>(wake_event));
#endif
}

void FramePacer::configure(bool vrr_pacing, bool frame_generation)
{
    this->vrr_pacing = vrr_pacing;
    this->frame_generation = frame_generation;
    reset();
}

void FramePacer::reset()
{
    gap_count = 0;
    gap_next = 0;
    interval_us = 0;
    last_ready_us = 0;
    last_target_us = 0;
    has_previous = false;
    recent_count = 0;
    recent_next = 0;
    replacePending({});
}

qint64 FramePacer::intervalUs() const
{
    return std::clamp(interval_us > 0 ? interval_us : default_interval_us, min_interval_us, max_interval_us);
}

bool FramePacer::isRepeatedFrame(quint32 encoded_size)
{
    if (encoded_size == 0) // size unknown
        return false;
    std::array<quint32, 32> sorted = recent_sizes;
    const size_t count = recent_count;
    recent_sizes[recent_next] = encoded_size;
    recent_next = (recent_next + 1) % recent_sizes.size();
    recent_count = std::min(recent_count + 1, recent_sizes.size());
    if (count < 8)
        return false;

    // Compare against the 75th percentile, i.e. a typical new frame when
    // every other frame is a repeat.
    std::sort(sorted.begin(), sorted.begin() + count);
    const quint32 reference = sorted[count * 3 / 4];
    return reference >= repeat_reference_floor && encoded_size * repeat_ratio < reference;
}

void FramePacer::frameReady()
{
    // Pacing works on when frames become ready to show (after decoding), which
    // is what the display cadence has to absorb.
    const qint64 now = now_us();
    if (last_ready_us > 0 && now > last_ready_us) {
        recent_gaps[gap_next] = now - last_ready_us;
        gap_next = (gap_next + 1) % recent_gaps.size();
        gap_count = std::min(gap_count + 1, recent_gaps.size());
        if (gap_count >= 3) {
            // The median ignores stalls and bursts and follows rate changes
            // (e.g. a game dropping to 30 fps) within a few frames.
            std::array<qint64, 15> sorted = recent_gaps;
            std::nth_element(sorted.begin(), sorted.begin() + gap_count / 2, sorted.begin() + gap_count);
            interval_us = sorted[gap_count / 2];
        }
    }
    last_ready_us = now;

    const qint64 interval = intervalUs();
    const qint64 hold_us = std::min(max_hold_us, interval / 4);
    qint64 target_us = last_target_us > 0 ? last_target_us + interval : now;
    target_us = std::clamp(target_us, now, now + hold_us);
    last_target_us = target_us;

    std::vector<Request> scheduled;
    const Phase first = frame_generation && has_previous ? Phase::Intermediate : Phase::Real;
    const bool immediate = target_us - now <= immediate_slack_us;
    if (!immediate)
        scheduled.push_back({target_us, first});
    if (first == Phase::Intermediate)
        scheduled.push_back({target_us + interval / 2, Phase::Real});
    has_previous = true;
    // Cancel the previous frame's requests before asking for this one.
    replacePending(scheduled);
    if (immediate)
        request(first);
}

void FramePacer::replacePending(const std::vector<Request> &requests)
{
    {
        std::lock_guard<std::mutex> lock(mutex);
        pending = requests;
    }
    signalWorker();
}

void FramePacer::run()
{
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
#endif
    std::unique_lock<std::mutex> lock(mutex);
    while (!stopping) {
        if (pending.empty()) {
            wake.wait(lock);
            continue;
        }
        const Request next = pending.front();
        const qint64 wait_us = next.when_us - now_us();
        if (wait_us > spin_window_us) {
            // Wake up early and spin the rest; a newer frame may replace the request.
            const qint64 sleep_us = wait_us - spin_window_us;
#ifdef _WIN32
            if (wait_timer && wake_event) {
                lock.unlock();
                LARGE_INTEGER due;
                due.QuadPart = -static_cast<LONGLONG>(sleep_us) * 10; // relative, 100 ns units
                if (SetWaitableTimer(static_cast<HANDLE>(wait_timer), &due, 0, nullptr, nullptr, FALSE)) {
                    HANDLE handles[] = { static_cast<HANDLE>(wake_event), static_cast<HANDLE>(wait_timer) };
                    WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                } else {
                    Sleep(1);
                }
                lock.lock();
                continue;
            }
#endif
            wake.wait_for(lock, std::chrono::microseconds(sleep_us));
            continue;
        }
        if (wait_us > 0) {
            lock.unlock();
            while (now_us() < next.when_us)
                std::this_thread::yield();
            lock.lock();
            if (stopping || pending.empty() || pending.front().when_us != next.when_us)
                continue;
        }
        pending.erase(pending.begin());
        lock.unlock();
        request(next.phase);
        lock.lock();
    }
}
