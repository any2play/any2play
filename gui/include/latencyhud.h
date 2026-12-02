// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef CHIAKI_LATENCYHUD_H
#define CHIAKI_LATENCYHUD_H

#include <QByteArray>
#include <QMutex>
#include <QString>
#include <QVector>

#include <array>
#include <atomic>

struct AVFrame;
struct pl_render_info;

// Any2Play: rolling per-stage latency statistics for the stream stats overlay
// and the session log. Each stage keeps its own one-second window (upstream's
// logLatencyStats() shares one accumulator across most labels), and GPU time
// comes from libplacebo's per-pass timer queries instead of CPU timestamps.
class LatencyHud
{
public:
    enum class Stage {
        FrameAge,    // encoded frame complete -> first present of its decoded frame returned
        Decode,      // encoded frame complete -> decoded frame pulled by the GUI
        Handoff,     // decoded frame prepared -> received by the window (GUI thread)
        RenderWait,  // received by the window -> taken by a render (direct mapping)
        ArrivalGap,  // time between consecutive encoded frames reaching the decoder
        PresentGap,  // time between first presents of consecutive frames (on-screen cadence)
        GpuFrame,    // sum of libplacebo pass GPU times for one rendered frame
        GpuUpscale,  // part of GpuFrame spent in upscaler user shaders
        RenderCpu,   // pl_render_image() call
        AcquireWait, // pl_swapchain_start_frame() blocking for an image
        Submit,      // pl_swapchain_submit_frame() call
        Present,     // pl_swapchain_swap_buffers() call
        Count
    };

    static LatencyHud &instance();

    // Prefixes every //!DESC of an mpv-style upscaler shader so its passes can
    // be told apart from libplacebo's own passes in the info callback.
    static QByteArray tagUpscaleShader(const QByteArray &shader);

    // pl_render_params::info_callback; priv must point to a LatencyHud.
    static void plInfoCallback(void *priv, const struct pl_render_info *info);

    // Arrival time of an encoded frame, carried in the decoded AVFrame's metadata
    // (its opaque field already holds the window). 0 when unknown.
    static void setFrameArrival(AVFrame *frame, quint64 arrival_us);
    static quint64 frameArrival(const AVFrame *frame);

    // The frame a render is about to show; its age is sampled when the present
    // that shows it returns ("swap_call"), once per frame.
    void noteRenderedFrame(quint64 arrival_us);

    // A decoded frame reached the GUI: samples decode time and the arrival gap.
    void noteFrameArrival(quint64 arrival_us, quint64 decoded_us);

    // Expected time between new frames on screen when it differs from the
    // arrival gap (frame generation skips repeated frames); 0 uses the arrival gap.
    void setExpectedFrameInterval(qint64 interval_us)
    {
        expected_frame_interval_us.store(interval_us, std::memory_order_relaxed);
    }

    void addSample(Stage stage, qint64 delta_us);
    // Routes upstream logLatencyStats() labels to stages; other labels are ignored.
    void addLabeledSample(const char *label, qint64 delta_us);

    // Bracket a pl_render_image*() call on the render thread.
    void beginRender();
    void endRender();

    struct Summary {
        int count = 0;
        double avg_ms = 0.0;
        double p99_ms = 0.0;
        double max_ms = 0.0;
    };
    struct Snapshot {
        std::array<Summary, static_cast<size_t>(Stage::Count)> stages;
        qint64 window_us = 0;
        const Summary &operator[](Stage stage) const { return stages[static_cast<size_t>(stage)]; }
    };

    // Closes the current window once it is at least a second old. Returns false
    // while the window is still open or when it had no samples.
    bool publish(qint64 now_us, QString *hud_text, QString *log_line, Snapshot *snapshot = nullptr);
    void reset();

private:
    static Summary summarize(QVector<qint64> &samples_us);
    void logHitch(qint64 present_gap_us, qint64 expected_us, qint64 frame_age_us);

    QMutex mutex;
    std::array<QVector<qint64>, static_cast<size_t>(Stage::Count)> samples;
    qint64 window_start_us = 0;

    // Render thread only, between beginRender() and endRender().
    quint64 frame_gpu_ns = 0;
    quint64 frame_upscale_ns = 0;
    bool frame_timed = false;

    // Written by the render thread, read where the present returns (may be the
    // deferred swap thread).
    std::atomic<quint64> rendered_arrival_us{0};
    std::atomic<quint64> presented_arrival_us{0};
    std::atomic<quint64> last_present_us{0};
    // Frame-delivery thread only.
    quint64 last_arrival_us = 0;
    // Smoothed arrival gap, the expected frame interval for hitch detection.
    std::atomic<qint64> arrival_gap_ema_us{0};
    std::atomic<qint64> expected_frame_interval_us{0};
    // Latest sample of each stage, reported with a hitch.
    std::array<std::atomic<qint64>, static_cast<size_t>(Stage::Count)> last_sample_us{};
};

#endif // CHIAKI_LATENCYHUD_H
