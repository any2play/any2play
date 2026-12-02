// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef CHIAKI_FRAMEPACER_H
#define CHIAKI_FRAMEPACER_H

#include <QtGlobal>

#include <array>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

// Any2Play: decides when direct-mapped stream frames are shown.
//  - VRR pacing: a new frame is shown one stream interval after the previous
//    one, but never more than a few ms after it arrived, so a VRR display gets
//    a steady cadence instead of the network's arrival jitter.
//  - Frame generation x2 (experimental): a new frame is first shown blended
//    with the previous one (the intermediate), then on its own half an interval
//    later. Repeated frames (a 30 fps game in a 60 fps stream) are recognized by
//    their tiny encoded size and skipped, so the blends fall between distinct
//    frames.
class FramePacer
{
public:
    enum class Phase { Real, Intermediate };
    // Asks for a render of the given phase. Called on the GUI thread for
    // immediate renders and on the pacer thread for scheduled ones.
    using RenderRequest = std::function<void(Phase)>;

    explicit FramePacer(RenderRequest request);
    ~FramePacer();

    // GUI thread, between sessions.
    void configure(bool vrr_pacing, bool frame_generation);
    void reset();
    bool active() const { return vrr_pacing || frame_generation; }
    bool vrrPacing() const { return vrr_pacing; }
    bool frameGeneration() const { return frame_generation; }

    // GUI thread. Records the frame's encoded size and tells whether it looks
    // like a repeat of the previous frame.
    bool isRepeatedFrame(quint32 encoded_size);
    // GUI thread. A new decoded frame was stored for rendering just now.
    void frameReady();
    // GUI thread. Current estimate of the time between new frames.
    qint64 intervalUs() const;

private:
    struct Request {
        qint64 when_us;
        Phase phase;
    };
    void replacePending(const std::vector<Request> &requests);
    void run();

    RenderRequest request;
    bool vrr_pacing = false;
    bool frame_generation = false;

    // GUI thread only.
    std::array<qint64, 15> recent_gaps{}; // between frames becoming ready
    size_t gap_count = 0;
    size_t gap_next = 0;
    qint64 interval_us = 0;               // median of recent_gaps, 0 until known
    qint64 last_ready_us = 0;
    qint64 last_target_us = 0;
    bool has_previous = false;
    std::array<quint32, 32> recent_sizes{};
    size_t recent_count = 0;
    size_t recent_next = 0;

    void signalWorker();

    std::mutex mutex;
    std::condition_variable wake;
    std::vector<Request> pending; // sorted by time, guarded by mutex
    bool stopping = false;        // guarded by mutex
    // Windows: a high-resolution waitable timer and a wake event, since
    // condition-variable timeouts follow the ~15.6 ms system timer tick.
    void *wait_timer = nullptr;
    void *wake_event = nullptr;
    std::thread worker;
};

#endif // CHIAKI_FRAMEPACER_H
