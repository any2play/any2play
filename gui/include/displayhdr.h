// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#ifndef CHIAKI_DISPLAYHDR_H
#define CHIAKI_DISPLAYHDR_H

#include <QtGlobal>

// Any2Play: whether the OS drives the monitor showing a window in HDR mode, and
// the monitor's luminance range as the OS reports it. known stays false where
// this can't be queried (non-Windows, or no matching DXGI output).
struct DisplayHdrInfo
{
    bool known = false;
    bool hdr_enabled = false;
    float max_luminance = 0.0f; // nits
    float min_luminance = 0.0f; // nits
};

DisplayHdrInfo queryDisplayHdr(quintptr native_window);

#endif // CHIAKI_DISPLAYHDR_H
