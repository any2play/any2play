// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef CHIAKI_PERFOVERLAY_H
#define CHIAKI_PERFOVERLAY_H

#include <QString>

#include <libplacebo/gpu.h>
#include <libplacebo/renderer.h>

// Any2Play: performance panel drawn into the video frame as a libplacebo overlay.
// Being part of the frame (no separate window on top of the stream) keeps the
// fullscreen swapchain eligible for VRR. Render thread only.
class PerfOverlay
{
public:
    // Re-rasterizes the text into the overlay texture when it changed.
    bool update(pl_gpu gpu, const QString &text);
    // The overlay, anchored to the target's top-left corner; null before the
    // first successful update.
    const struct pl_overlay *overlay() const { return tex ? &overlay_desc : nullptr; }
    void destroy(pl_gpu gpu);

private:
    pl_tex tex = nullptr;
    QString current_text;
    struct pl_overlay overlay_desc = {};
    struct pl_overlay_part part = {};
};

#endif // CHIAKI_PERFOVERLAY_H
