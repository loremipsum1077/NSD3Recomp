// HDR output (setting hdr_output): whether the monitor the game is on has HDR turned on, how bright
// it gets and how bright Windows shows ordinary windows on it. Windows only: DXGI knows the first
// two (EDID's numbers), the display settings the last ("SDR content brightness").
#include "host/hdr_display.h"

#ifdef _WIN32
#include "host/window.h"

#include <SDL.h>
#include <SDL_syswm.h>
#include <windows.h>
#include <dxgi1_6.h>
#include <stdio.h>
#include <wchar.h>

#include <vector>

namespace {

// DISPLAYCONFIG_SDR_WHITE_LEVEL, which older headers lack: thousandths of 80 nits.
struct SdrWhiteLevel
{
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    ULONG level;
};

float SdrWhite(const wchar_t * device)
{
    UINT32 paths = 0, modes = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &paths, &modes) != ERROR_SUCCESS)
    {
        return 0;
    }
    std::vector<DISPLAYCONFIG_PATH_INFO> path(paths);
    std::vector<DISPLAYCONFIG_MODE_INFO> mode(modes);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &paths, path.data(), &modes, mode.data(), nullptr) != ERROR_SUCCESS)
    {
        return 0;
    }
    for (UINT32 i = 0; i < paths; i++)
    {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME name = {};
        name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        name.header.size = sizeof name;
        name.header.adapterId = path[i].sourceInfo.adapterId;
        name.header.id = path[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&name.header) != ERROR_SUCCESS || wcscmp(name.viewGdiDeviceName, device) != 0)
        {
            continue;
        }
        SdrWhiteLevel white = {};
        white.header.type = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(11);    // ..._GET_SDR_WHITE_LEVEL
        white.header.size = sizeof white;
        white.header.adapterId = path[i].targetInfo.adapterId;
        white.header.id = path[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&white.header) == ERROR_SUCCESS)
        {
            return static_cast<float>(white.level) * 80.0f / 1000.0f;
        }
    }
    return 0;
}

}  // namespace

D3HdrDisplay d3_hdr_display()
{
    static IDXGIFactory1 * s_factory;
    static HMONITOR s_monitor;
    static D3HdrDisplay s_known = {-1, 0, 0};
    static ULONGLONG s_next;
    const ULONGLONG now = GetTickCount64();
    if (now < s_next)
    {
        return s_known;
    }
    s_next = now + 1000;
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(static_cast<SDL_Window *>(d3_window_sdl()), &info))
    {
        return s_known;
    }
    const HMONITOR monitor = MonitorFromWindow(info.info.win.window, MONITOR_DEFAULTTONEAREST);
    if (s_factory && monitor == s_monitor && s_factory->IsCurrent())
    {
        return s_known;
    }
    if (s_factory)
    {
        s_factory->Release();
        s_factory = nullptr;
    }
    s_monitor = monitor;
    s_known = {-1, 0, 0};
    typedef HRESULT(WINAPI * Create)(REFIID, void **);
    static const HMODULE s_dxgi = LoadLibraryW(L"dxgi.dll");
    const Create create = s_dxgi ? reinterpret_cast<Create>(reinterpret_cast<void *>(GetProcAddress(s_dxgi, "CreateDXGIFactory1"))) : nullptr;
    if (!create || FAILED(create(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&s_factory))))
    {
        s_factory = nullptr;
        return s_known;
    }
    IDXGIAdapter1 * adapter = nullptr;
    for (UINT a = 0; s_known.on < 0 && s_factory->EnumAdapters1(a, &adapter) == S_OK; a++)
    {
        IDXGIOutput * output = nullptr;
        for (UINT o = 0; s_known.on < 0 && adapter->EnumOutputs(o, &output) == S_OK; o++)
        {
            IDXGIOutput6 * output6 = nullptr;
            DXGI_OUTPUT_DESC1 desc;
            if (SUCCEEDED(output->QueryInterface(__uuidof(IDXGIOutput6), reinterpret_cast<void **>(&output6))))
            {
                if (SUCCEEDED(output6->GetDesc1(&desc)) && desc.Monitor == monitor)
                {
                    s_known.on = desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
                    s_known.peak = desc.MaxLuminance;
                    s_known.white = s_known.on ? SdrWhite(desc.DeviceName) : 0;
                }
                output6->Release();
            }
            output->Release();
        }
        adapter->Release();
    }
    fprintf(stderr, "hdr: HDR is %s on this monitor; it reports a peak of %.0f nits, and Windows shows white at %.0f nits\n",
            s_known.on > 0 ? "on" : s_known.on == 0 ? "off" : "not known to be on", s_known.peak, s_known.white);
    return s_known;
}

#else

D3HdrDisplay d3_hdr_display()
{
    return {-1, 0, 0};
}

#endif
