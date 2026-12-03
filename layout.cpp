#define WIN32_LEAN_AND_MEAN
#define _SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <exdisp.h>
#include <servprov.h>
#include <commctrl.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <codecvt>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>
using namespace Microsoft::WRL;
using namespace std;
namespace fs = std::filesystem;
const wchar_t* title = L"桌面排布 · 9 行";
void check(HRESULT hr, const wchar_t* msg) {
    if (FAILED(hr)) {
        wchar_t code[16];
        swprintf_s(code, L"%08X", static_cast<unsigned>(hr));
        throw wstring(msg) + L"（" + code + L"）";
    }
}
void require(bool ok, const wchar_t* msg) { if (!ok) throw wstring(msg); }
struct FreeTask { void operator()(void* p) const { CoTaskMemFree(p); } };
using Pidl = unique_ptr<ITEMIDLIST, FreeTask>;
struct Icon { wstring id, label; Pidl pidl; POINT pt; };
struct Monitor { RECT bounds, area; bool primary; };
BOOL CALLBACK collectMonitor(HMONITOR mon, HDC, LPRECT, LPARAM ctx) {
    MONITORINFOEXW mi{}; mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return FALSE;
    reinterpret_cast<vector<Monitor>*>(ctx)->push_back({mi.rcMonitor, mi.rcWork, (mi.dwFlags & MONITORINFOF_PRIMARY) != 0});
    return TRUE;
}
struct Desktop {
    ComPtr<IFolderView2> view;
    HWND list{};
    POINT origin{}, step{};
    DWORD flags{};
    int imageSize{};
    int dpi{};
    vector<Monitor> monitors;
    vector<Icon> icons;
    Desktop() {
        ComPtr<IShellWindows> windows;
        check(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&windows)), L"无法连接资源管理器");
        VARIANT location{}, empty{}; location.vt = VT_I4; location.lVal = CSIDL_DESKTOP;
        long handle = 0; ComPtr<IDispatch> disp;
        check(windows->FindWindowSW(&location, &empty, SWC_DESKTOP, &handle, SWFO_NEEDDISPATCH, &disp), L"找不到桌面");
        require(disp.Get() != nullptr, L"桌面还没有准备好，请稍后重试。");
        ComPtr<IServiceProvider> service; ComPtr<IShellBrowser> browser; ComPtr<IShellView> shell;
        check(disp.As(&service), L"无法读取桌面服务");
        check(service->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser)), L"无法读取桌面窗口");
        check(browser->QueryActiveShellView(&shell), L"无法读取桌面视图");
        check(shell.As(&view), L"无法读取桌面图标");
        HWND parent{}; check(shell->GetWindow(&parent), L"无法定位桌面");
        list = FindWindowExW(parent, nullptr, WC_LISTVIEWW, nullptr);
        require(list && ClientToScreen(list, &origin), L"未找到 Windows 桌面图标网格。");
        check(view->GetSpacing(&step), L"无法读取图标间距");
        require(step.x > 0 && step.y > 0, L"桌面图标间距无效。");
        check(view->GetCurrentFolderFlags(&flags), L"无法读取桌面设置");
        dpi = GetDpiForWindow(list);
        FOLDERVIEWMODE mode{};
        check(view->GetViewModeAndIconSize(&mode, &imageSize), L"无法读取桌面图标大小");
        require(imageSize > 0 && dpi > 0, L"无法读取桌面缩放。");
        require(EnumDisplayMonitors(nullptr, nullptr, collectMonitor, reinterpret_cast<LPARAM>(&monitors)) && !monitors.empty(), L"无法读取显示器工作区。");
        auto primary = find_if(monitors.begin(), monitors.end(), [](auto& m){ return m.primary; });
        require(primary != monitors.end(), L"未找到主显示器。");
        iter_swap(monitors.begin(), primary);
        // Shell view positions are relative to the desktop list client, including when
        // another monitor is to the left of or above the primary.
        for (auto& m : monitors) {
            OffsetRect(&m.bounds, -origin.x, -origin.y);
            OffsetRect(&m.area, -origin.x, -origin.y);
        }
        ComPtr<IEnumIDList> entries;
        check(view->Items(SVGIO_ALLVIEW, IID_PPV_ARGS(&entries)), L"无法枚举桌面图标");
        require(entries.Get() != nullptr, L"没有可读取的桌面图标。");
        while (true) {
            ITEMIDLIST* raw{}; HRESULT hr = entries->Next(1, &raw, nullptr);
            if (hr == S_FALSE) break;
            check(hr, L"读取图标时桌面发生变化，请重试");
            Pidl p(raw); PWSTR name{}; POINT pt{};
            check(SHGetNameFromIDList(p.get(), SIGDN_DESKTOPABSOLUTEPARSING, &name), L"无法识别一个桌面项目");
            unique_ptr<wchar_t,FreeTask> owner(name);
            PWSTR display{};
            SHGetNameFromIDList(p.get(), SIGDN_NORMALDISPLAY, &display);
            unique_ptr<wchar_t,FreeTask> label(display);
            check(view->GetItemPosition(p.get(), &pt), L"无法读取图标位置");
            icons.push_back({name, display ? display : name, move(p), pt});
        }
    }
};
void writeText(const fs::path& path, const wstring& text) {
    wofstream f; f.imbue(locale(locale::classic(), new codecvt_utf8_utf16<wchar_t>));
    f.open(path, ios::binary|ios::trunc); f << text; f.close();
    require(f.good(), L"无法写入排布文件，请检查磁盘空间与文件权限。");
}

struct Cell { int col, row; };
bool same(POINT a, POINT b) { return a.x == b.x && a.y == b.y; }
int monitorOf(POINT p, const vector<Monitor>& monitors) {
    for (size_t i=0; i<monitors.size(); ++i)
        if (PtInRect(&monitors[i].bounds,p)) return static_cast<int>(i);
    return -1;
}
struct Grid {
    RECT area;
    POINT first, step;
    int cols, rows, imageSize;
    Cell cell(POINT p) const {
        return {static_cast<int>(lround(double(p.x-first.x)/step.x)),
                static_cast<int>(lround(double(p.y-first.y)/step.y))};
    }
    POINT point(Cell c) const { return {first.x + c.col*step.x, first.y + c.row*step.y}; }
    bool fits(Cell c) const { return c.col>=0 && c.col<cols && c.row>=0 && c.row<rows; }
    bool footprintFits(POINT p) const {
        return p.x>=area.left && p.y>=area.top &&
               p.x+imageSize<=area.right && p.y+imageSize<=area.bottom;
    }
};
int phase(const map<int,int>& counts, int fallback) {
    int best=fallback, votes=0;
    for (auto [value,count]: counts)
        if (count>votes || (count==votes && abs(value-fallback)<abs(best-fallback))) {
            votes=count; best=value;
        }
    return best;
}
Grid gridFor(POINT step, int imageSize, int dpi, DWORD flags, const vector<Monitor>& monitors, const vector<Icon>& icons) {
    RECT area=monitors.front().area;
    // Explorer's grid has a small leading inset. Measure its phase from snapped
    // primary-screen icons, even if the first occupied column or row is empty.
    map<int,int> xs,ys;
    if (flags & FWF_SNAPTOGRID) {
        for (auto& i:icons) if (PtInRect(&area,i.pt)) {
            xs[(i.pt.x-area.left)%step.x]++;
            ys[(i.pt.y-area.top)%step.y]++;
        }
    }
    int x=phase(xs,max(0,(int(step.x)-imageSize)/2));
    int y=phase(ys,MulDiv(2,dpi,96));
    int cols=int((area.right-area.left)/step.x), rows=int((area.bottom-area.top)/step.y);
    // Count whole Windows grid cells and exclude any whose bitmap would be clipped.
    if (cols && x+(cols-1)*step.x+imageSize>area.right-area.left) --cols;
    if (rows && y+(rows-1)*step.y+imageSize>area.bottom-area.top) --rows;
    return {area,{area.left+x,area.top+y},step,cols,min(9,rows),imageSize};
}
Grid gridFor(const Desktop& d) { return gridFor(d.step,d.imageSize,d.dpi,d.flags,d.monitors,d.icons); }
struct Place { bool right; int edge,row; };
using Layout = map<wstring,Place>;
Layout capture(const vector<Icon>& icons, const vector<Monitor>& monitors, const Grid& g) {
    Layout layout;
    wstring problems;
    map<pair<int,int>,wstring> used;
    for (auto& i:icons) {
        int screen=monitorOf(i.pt,monitors);
        if (screen>0) continue;
        Cell c=g.cell(i.pt);
        wstring issue;
        if (screen<0) issue=L"位于显示器工作区外";
        else if (c.row>=9) issue=L"第 "+to_wstring(c.row+1)+L" 行";
        else if (!g.fits(c) || !g.footprintFits(i.pt)) issue=L"超出主屏可用网格";
        else {
            auto taken=used.emplace(make_pair(c.col,c.row),i.label);
            if (!taken.second) issue=L"与「"+taken.first->second+L"」位于同一格";
        }
        if (!issue.empty()) { problems+=L"\r\n• "+i.label+L"（"+issue+L"）"; continue; }
        int fromRight=g.cols-1-c.col;
        bool right=fromRight<c.col;
        require(layout.emplace(i.id,Place{right,right?fromRight:c.col,c.row}).second,L"桌面图标标识重复，请刷新桌面后重试。");
    }
    if (!problems.empty()) throw L"未保存。请调整以下图标后重新保存。"+problems;
    require(!layout.empty(), L"主屏没有可保存的桌面图标。");
    return layout;
}
fs::path layoutPath() {
    PWSTR p{}; check(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&p),L"无法定位配置文件夹");
    unique_ptr<wchar_t,FreeTask> owner(p);
    return fs::path(p)/L"DesktopLayout9"/L"layout.v1";
}
void storeLayout(const fs::path& file, const Layout& layout) {
    wostringstream s;
    s << L"DesktopLayout9 1 " << layout.size() << L'\n';
    for (auto& [id,v]:layout) s<<quoted(id)<<L' '<<int(v.right)<<L' '<<v.edge<<L' '<<v.row<<L'\n';
    fs::create_directories(file.parent_path());
    fs::path temp=file; temp += L".tmp."+to_wstring(GetCurrentProcessId());
    try {
        writeText(temp,s.str());
        require(MoveFileExW(temp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0,
                L"无法替换排布文件，之前的排布已保留。");
    } catch (...) { DeleteFileW(temp.c_str()); throw; }
}
Layout readLayout(const fs::path& file) {
    require(fs::exists(file),L"还没有已保存的排布。请先整理主屏图标，再点「保存当前排布」。");
    wifstream f; f.imbue(locale(locale::classic(),new codecvt_utf8_utf16<wchar_t>)); f.open(file,ios::binary);
    wstring magic; int version=0,count=0;
    const wchar_t* invalid=L"排布文件无法读取或内容不完整。请重新保存。";
    require(bool(f>>magic>>version>>count) && magic==L"DesktopLayout9" && version==1 && count>0 && count<=100000,invalid);
    Layout result;
    for(int n=0;n<count;++n) {
        wstring id; int right,edge,row;
        require(bool(f>>quoted(id)>>right>>edge>>row) && !id.empty() && (right==0||right==1)
                && edge>=0 && edge<100000 && row>=0 && row<9,invalid);
        require(result.emplace(id,Place{right!=0,edge,row}).second,invalid);
    }
    f>>ws; require(f.eof() && !f.bad(),invalid);
    return result;
}
struct Plan {
    vector<POINT> positions;
    int matched=0, newMoved=0;
};
Plan planRestore(const Layout& layout,const vector<Icon>& icons,const vector<Monitor>& monitors,const Grid& g) {
    Plan plan; set<pair<int,int>> reserved; vector<size_t> added;
    int lastLeft=-1, firstRight=g.cols;
    for (size_t k=0;k<icons.size();++k) {
        auto& i=icons[k]; plan.positions.push_back(i.pt);
        auto it=layout.find(i.id);
        if (it==layout.end()) { if (monitorOf(i.pt,monitors)<=0) added.push_back(k); continue; }
        Place v=it->second; Cell c={v.right ? g.cols-1-v.edge : v.edge,v.row};
        if (!g.fits(c)) throw L"已取消应用。当前主屏有 "+to_wstring(g.cols)+L" 列、"+to_wstring(g.rows)+
            L" 行可用。「"+i.label+L"」的目标位置超出范围。";
        require(reserved.emplace(c.col,c.row).second,L"已取消应用。目标图标会占用同一格，请增大主屏可用宽度。");
        if (v.right) firstRight=min(firstRight,c.col); else lastLeft=max(lastLeft,c.col);
        plan.positions[k]=g.point(c); ++plan.matched;
    }
    require(lastLeft<firstRight || !plan.matched,L"已取消应用。主屏太窄，左右两组图标会交叠。");
    if (!plan.matched) return plan;
    vector<size_t> displaced;
    // Reserve unchanged new icons first so moving one never displaces another unnecessarily.
    for (auto k:added) {
        POINT p=icons[k].pt; Cell c=g.cell(p);
        if (g.fits(c) && g.footprintFits(p) && same(p,g.point(c)) && reserved.emplace(c.col,c.row).second)
            continue;
        displaced.push_back(k);
    }
    for (auto k:displaced) {
        Cell old=g.cell(icons[k].pt), best{};
        int distance=INT_MAX;
        for(int col=0;col<g.cols;++col) for(int row=0;row<g.rows;++row) {
            if (reserved.count({col,row})) continue;
            int cost=abs(col-old.col)+abs(row-old.row);
            if (cost<distance) { distance=cost; best={col,row}; }
        }
        require(distance!=INT_MAX,L"已取消应用。前 9 行的可用空格不足以容纳主屏上的图标。");
        reserved.emplace(best.col,best.row); plan.positions[k]=g.point(best);
        if (!same(icons[k].pt,plan.positions[k])) ++plan.newMoved;
    }
    return plan;
}

// Verify the full snapshot, including icons Explorer was asked to leave in place.
bool positionsMatch(Desktop& d,const vector<POINT>& expected) {
    int count=0;
    if (FAILED(d.view->ItemCount(SVGIO_ALLVIEW,&count)) || count!=int(d.icons.size())) return false;
    for (size_t k=0;k<expected.size();++k) {
        POINT p{};
        if (d.view->GetItemPosition(d.icons[k].pidl.get(),&p)!=S_OK || !same(p,expected[k])) return false;
    }
    return true;
}
bool waitForPositions(Desktop& d,const vector<POINT>& expected) {
    for (int attempt=0;attempt<7;++attempt) {
        if (attempt) Sleep(80);
        if (positionsMatch(d,expected)) return true;
    }
    return false;
}
HRESULT positionBatch(Desktop& d,const vector<POINT>& target) {
    vector<PCUITEMID_CHILD> ids; vector<POINT> coords;
    for (size_t k=0;k<target.size();++k) {
        POINT p{}; HRESULT hr=d.view->GetItemPosition(d.icons[k].pidl.get(),&p);
        if (FAILED(hr)) return hr;
        if (!same(p,target[k])) { ids.push_back(d.icons[k].pidl.get()); coords.push_back(target[k]); }
    }
    return ids.empty() ? S_OK : d.view->SelectAndPositionItems(static_cast<UINT>(ids.size()),ids.data(),coords.data(),SVSI_POSITIONITEM);
}
struct DesktopSettling : wstring {using wstring::wstring;};
void applyPositions(Desktop& d,const vector<POINT>& target) {
    vector<POINT> before; for (auto& i:d.icons) before.push_back(i.pt);
    if (!positionsMatch(d,before)) throw DesktopSettling(L"操作期间桌面内容有变化，请重试。");
    if (equal(before.begin(),before.end(),target.begin(),same)) return;
    require(!(d.flags&FWF_AUTOARRANGE),L"Windows 已开启自动排列。请在桌面空白处右键，打开「查看」，取消「自动排列图标」，然后再应用。");
    if (SUCCEEDED(positionBatch(d,target)) && waitForPositions(d,target)) return;
    HRESULT hr=positionBatch(d,before);
    if (SUCCEEDED(hr) && waitForPositions(d,before))
        throw DesktopSettling(L"Windows 未能按目标位置放置图标，已恢复操作前的位置。请刷新桌面后重试。");
    throw wstring(L"Windows 中途改变了桌面，未能完整恢复操作前的位置。已保存的排布仍在，请等桌面稳定后重试。");
}
wstring save(const fs::path& path,Desktop& d) {
    Layout snapshot=capture(d.icons,d.monitors,gridFor(d));
    storeLayout(path,snapshot);
    return L"已保存当前主屏的 "+to_wstring(snapshot.size())+L" 个图标。";
}
wstring restore(const fs::path& path,Desktop& d) {
    auto snapshot=readLayout(path);
    Plan plan=planRestore(snapshot,d.icons,d.monitors,gridFor(d));
    if (!plan.matched) return L"已保存的图标在当前桌面上均未找到。";
    applyPositions(d,plan.positions);
    wstring result=L"已应用排布，"+to_wstring(plan.matched)+L" 个图标已就位。";
    size_t missing=snapshot.size()-plan.matched;
    if (missing) result+=L"\r\n已跳过 "+to_wstring(missing)+L" 个已移除或改名的图标。";
    if (plan.newMoved) result+=L"\r\n"+to_wstring(plan.newMoved)+L" 个新增图标已安排到附近空位。";
    return result;
}
#include "display-watch.h"
#ifndef LAYOUT_TEST
constexpr UINT_PTR sampleTimer=1, fallbackTimer=2;
struct Resident {
    DisplayWatch watch;
    bool busy=false;
};
void scheduleCheck(HWND w,Resident& r) {
    if (r.watch.due) {
        ULONGLONG now=GetTickCount64();
        UINT delay=r.watch.due>now ? UINT(r.watch.due-now) : 1;
        SetTimer(w,sampleTimer,delay,nullptr);
    }
}
void showAutoResult(HWND w,const wstring& message) {
    SYSTEMTIME st{}; GetLocalTime(&st); wchar_t prefix[64];
    swprintf_s(prefix,L"%02u:%02u:%02u  切屏自动恢复\r\n",st.wHour,st.wMinute,st.wSecond);
    SetDlgItemTextW(w,104,(prefix+message).c_str());
}
void onSample(HWND w,Resident& r) {
    if (r.busy) {SetTimer(w,sampleTimer,500,nullptr); return;}
    if (r.watch.sample(currentDisplays(),GetTickCount64())) {
        r.busy=true;
        bool shellReady=false;
        try {
            auto path=layoutPath();
            if (fs::exists(path)) {
                Desktop d;
                require(!d.icons.empty(),L"桌面图标尚未就绪。");
                shellReady=true;
                showAutoResult(w,restore(path,d));
            } else showAutoResult(w,L"请先点「保存当前排布」。");
        } catch(const DesktopSettling& e) {
            r.watch.retry(GetTickCount64()); showAutoResult(w,e);
        } catch(const wstring& e) {
            if (!shellReady) r.watch.retry(GetTickCount64());
            showAutoResult(w,e);
        } catch(const exception&) { showAutoResult(w,L"无法读取已保存的排布。"); }
        r.busy=false;
    }
    scheduleCheck(w,r);
}
wstring lastSave(const fs::path& path) {
    WIN32_FILE_ATTRIBUTE_DATA attrs{};
    if (!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&attrs)) return L"尚未保存排布";
    FILETIME local{}; SYSTEMTIME time{};
    if (!FileTimeToLocalFileTime(&attrs.ftLastWriteTime,&local) || !FileTimeToSystemTime(&local,&time)) return L"已有一份主屏排布";
    wchar_t buf[100];
    swprintf_s(buf,L"上次保存   %04d-%02d-%02d  %02d:%02d",time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute);
    return buf;
}
INT_PTR CALLBACK dialog(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    auto* r=reinterpret_cast<Resident*>(GetWindowLongPtrW(w,DWLP_USER));
    try {
        if (msg==WM_INITDIALOG) {
            r=reinterpret_cast<Resident*>(lp);
            SetWindowLongPtrW(w,DWLP_USER,lp);
            r->watch.last=currentDisplays();
            SetTimer(w,fallbackTimer,10000,nullptr);
            SetDlgItemTextW(w,103,lastSave(layoutPath()).c_str());
            HMONITOR m=MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY);
            MONITORINFO mi{sizeof(mi)}; RECT rect{};
            if (GetMonitorInfoW(m,&mi) && GetWindowRect(w,&rect))
                SetWindowPos(w,nullptr,(mi.rcWork.left+mi.rcWork.right-rect.right+rect.left)/2,
                             (mi.rcWork.top+mi.rcWork.bottom-rect.bottom+rect.top)/2,0,0,SWP_NOSIZE|SWP_NOZORDER);
            return TRUE;
        }
        if (!r) return FALSE;
        if (msg==WM_CLOSE || (msg==WM_COMMAND && LOWORD(wp)==IDCANCEL)) { ShowWindow(w,SW_HIDE); return TRUE; }
        if (msg==WM_ENDSESSION && wp) {PostQuitMessage(0); return TRUE;}
        if (msg==WM_DESTROY) {PostQuitMessage(0); return TRUE;}
        if (msg==WM_DISPLAYCHANGE) {
            r->watch.changed(GetTickCount64()); scheduleCheck(w,*r); return TRUE;
        }
        if (msg==WM_DEVICECHANGE || msg==WM_SETTINGCHANGE) {
            // Wait until we have returned from the system's broadcast.
            SetTimer(w,sampleTimer,400,nullptr); return FALSE;
        }
        if (msg==WM_TIMER && (wp==sampleTimer || wp==fallbackTimer)) {
            if (wp==sampleTimer) KillTimer(w,sampleTimer);
            onSample(w,*r); return TRUE;
        }
        if (msg==WM_COMMAND && (LOWORD(wp)==101||LOWORD(wp)==102) && HIWORD(wp)==BN_CLICKED) {
            // Explorer uses an STA. Leave a synchronous control/accessibility
            // notification before making outgoing Shell COM calls.
            PostMessageW(w,WM_APP+1,LOWORD(wp),0);
            return TRUE;
        }
        if (msg==WM_APP+1) {
            if (r->busy) return TRUE;
            r->busy=true;
            fs::path path=layoutPath(); Desktop d;
            wstring result=LOWORD(wp)==101 ? save(path,d) : restore(path,d);
            r->busy=false;
            SetDlgItemTextW(w,104,result.c_str());
            SetDlgItemTextW(w,103,lastSave(path).c_str()); return TRUE;
        }
    } catch(const wstring& e) { if (r) r->busy=false; SetDlgItemTextW(w,104,e.c_str()); return TRUE; }
      catch(const exception&) { if (r) r->busy=false; SetDlgItemTextW(w,104,L"操作未完成，请检查排布文件的读写权限后重试。"); return TRUE; }
    return FALSE;
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR command,int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    bool background=wcscmp(command,L"--background")==0;
    HANDLE guard=CreateMutexW(nullptr,FALSE,L"Local\\DesktopLayout9.ShellWindow");
    if (guard && GetLastError()==ERROR_ALREADY_EXISTS) {
        if (!background) {
            HWND w=nullptr;
            for (int i=0;i<30 && !w;++i) {w=FindWindowW(L"#32770",title); if (!w) Sleep(50);}
            if (w) {ShowWindowAsync(w,SW_RESTORE); SetForegroundWindow(w);}
        }
        CloseHandle(guard); return 0;
    }
    HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    int rc=1;
    if (SUCCEEDED(hr)) {
        Resident resident;
        HWND w=CreateDialogParamW(instance,MAKEINTRESOURCEW(100),nullptr,dialog,reinterpret_cast<LPARAM>(&resident));
        if (w) {
            if (!background) ShowWindow(w,SW_SHOW);
            MSG msg{}; BOOL got;
            while ((got=GetMessageW(&msg,nullptr,0,0))>0) {
                if (!IsDialogMessageW(w,&msg)) {TranslateMessage(&msg); DispatchMessageW(&msg);}
            }
            if (IsWindow(w)) DestroyWindow(w);
            rc=got<0 ? 1 : 0;
        }
        CoUninitialize();
    }
    if (rc) MessageBoxW(nullptr,L"无法打开桌面排布窗口。",title,MB_ICONERROR);
    if (guard) CloseHandle(guard);
    return rc;
}
#endif
