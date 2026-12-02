// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

#include "displayhdr.h"

#ifdef Q_OS_WIN
#include <windows.h>
#include <dxgi1_6.h>
#endif

DisplayHdrInfo queryDisplayHdr(quintptr native_window)
{
    DisplayHdrInfo info;
#ifdef Q_OS_WIN
    HMONITOR monitor = MonitorFromWindow(reinterpret_cast<HWND>(native_window), MONITOR_DEFAULTTONEAREST);
    if (!monitor)
        return info;

    IDXGIFactory1 *factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory))))
        return info;

    IDXGIAdapter1 *adapter = nullptr;
    for (UINT a = 0; !info.known && factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; a++) {
        IDXGIOutput *output = nullptr;
        for (UINT o = 0; !info.known && adapter->EnumOutputs(o, &output) != DXGI_ERROR_NOT_FOUND; o++) {
            IDXGIOutput6 *output6 = nullptr;
            DXGI_OUTPUT_DESC1 desc = {};
            if (SUCCEEDED(output->QueryInterface(__uuidof(IDXGIOutput6), reinterpret_cast<void **>(&output6)))
                && SUCCEEDED(output6->GetDesc1(&desc)) && desc.Monitor == monitor) {
                info.known = true;
                info.hdr_enabled = desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
                info.max_luminance = desc.MaxLuminance;
                info.min_luminance = desc.MinLuminance;
            }
            if (output6)
                output6->Release();
            output->Release();
        }
        adapter->Release();
    }
    factory->Release();
#else
    Q_UNUSED(native_window);
#endif
    return info;
}
