#pragma once
#include <shellscalingapi.h>
#pragma comment(lib, "shcore.lib")

// Source/target pairs tell clone from extend and distinguish two single-screen
// configurations with equal dimensions. Ignore ordering and refresh-rate jitter.
using DisplayRoute = tuple<LONG,DWORD,UINT32,LONG,DWORD,UINT32,UINT32,wstring>;
vector<DisplayRoute> activeRoutes() {
    constexpr UINT32 flags=QDC_ONLY_ACTIVE_PATHS;
    for (int attempt=0;attempt<3;++attempt) {
        UINT32 paths=0,modes=0;
        if (GetDisplayConfigBufferSizes(flags,&paths,&modes)!=ERROR_SUCCESS || !paths) break;
        vector<DISPLAYCONFIG_PATH_INFO> p(paths);
        vector<DISPLAYCONFIG_MODE_INFO> m(modes);
        LONG rc=QueryDisplayConfig(flags,&paths,p.data(),&modes,m.data(),nullptr);
        if (rc==ERROR_INSUFFICIENT_BUFFER) continue;
        if (rc!=ERROR_SUCCESS) break;
        vector<DisplayRoute> result;
        for (UINT32 k=0;k<paths;++k) {
            const auto& s=p[k].sourceInfo; const auto& t=p[k].targetInfo;
            DISPLAYCONFIG_TARGET_DEVICE_NAME device{};
            device.header={DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME,sizeof(device),t.adapterId,t.id};
            DisplayConfigGetDeviceInfo(&device.header);
            result.emplace_back(s.adapterId.HighPart,s.adapterId.LowPart,s.id,
                t.adapterId.HighPart,t.adapterId.LowPart,t.id,t.rotation,device.monitorDevicePath);
        }
        sort(result.begin(),result.end()); return result;
    }
    return {};
}
using DisplaySurface = tuple<wstring,LONG,LONG,LONG,LONG,bool,UINT>;
struct DisplayState {
    vector<DisplaySurface> surfaces;
    vector<DisplayRoute> routes;
    bool operator==(const DisplayState& b) const {return surfaces==b.surfaces && routes==b.routes;}
};
BOOL CALLBACK collectSurface(HMONITOR monitor,HDC,LPRECT,LPARAM arg) {
    MONITORINFOEXW info{}; info.cbSize=sizeof(info);
    if (!GetMonitorInfoW(monitor,&info)) return FALSE;
    UINT x=0,y=0;
    GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&x,&y);
    RECT r=info.rcMonitor;
    reinterpret_cast<vector<DisplaySurface>*>(arg)->emplace_back(info.szDevice,r.left,r.top,r.right,r.bottom,
            (info.dwFlags & MONITORINFOF_PRIMARY)!=0,x);
    return TRUE;
}
DisplayState currentDisplays() {
    DisplayState state;
    if (!EnumDisplayMonitors(nullptr,nullptr,collectSurface,reinterpret_cast<LPARAM>(&state.surfaces)))
        state.surfaces.clear();
    sort(state.surfaces.begin(),state.surfaces.end());
    state.routes=activeRoutes();
    return state;
}
struct DisplayWatch {
    DisplayState last;
    ULONGLONG due=0;
    unsigned retries=0;
    void changed(ULONGLONG now) {due=now+2500; retries=0;}
    // Also observe quietly when Windows sends no resolution-change broadcast.
    bool sample(DisplayState state,ULONGLONG now) {
        if (state.surfaces.empty()) {if (due) due=now+2500; return false;}
        if (!last.surfaces.empty() && !(last==state)) changed(now);
        last=move(state);
        if (!due || now<due) return false;
        due=0; return true;
    }
    void retry(ULONGLONG now) {
        if (retries<3) {due=now+2500; ++retries;}
    }
};
