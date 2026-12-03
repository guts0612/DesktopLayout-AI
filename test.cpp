#define LAYOUT_TEST
#include "layout.cpp"
#include <iostream>
void test(bool ok,const wchar_t* name) {
    if (!ok) throw L"Test failed: "+wstring(name);
    wcout<<L"PASS "<<name<<endl;
}
template<class F> bool rejects(F fn,const wstring& why) {
    try { fn(); } catch(const wstring& e) { return e.find(why)!=wstring::npos; }
    return false;
}
Icon icon(const wchar_t* id,POINT p) { return {id,id,nullptr,p}; }
void simulation() {
    vector<Monitor> monitors={{{0,0,1920,1080},{0,0,1920,1032},true},{{1920,0,3840,1080},{1920,0,3840,1032},false}};
    vector<Icon> icons;
    icons.push_back(icon(L"L",{90,2})); icons.push_back(icon(L"R",{1762,302}));
    icons.push_back(icon(L"Other",{1934,2}));
    auto g=gridFor({76,100},48,96,FWF_SNAPTOGRID,monitors,icons);
    Layout l=capture(icons,monitors,g);
    test(l.size()==2 && l.at(L"L").edge==1 && !l.at(L"L").right && l.at(L"R").right &&
         l.at(L"R").edge==1 && l.at(L"R").row==3,L"primary only, correct left and right distances");
    icons[0].pt.x=166;
    auto sameScreen=planRestore(l,icons,monitors,g);
    test(same(sameScreen.positions[0],{90,2}) && same(sameScreen.positions[1],{1762,302}) &&
         same(sameScreen.positions[2],icons[2].pt),L"same display restores exact grid coordinates");
    vector<Monitor> next={{{1920,120,4480,1720},{1920,120,4480,1672},true},{{0,0,1920,1080},{0,0,1920,1032},false}};
    icons.push_back(icon(L"new",{1970,123}));
    auto hi=gridFor({114,150},72,144,0,next,icons);
    auto p=planRestore(l,icons,next,hi);
    test(same(p.positions[0],hi.point({1,0})) && same(p.positions[1],hi.point({hi.cols-2,3}))
         && same(p.positions[2],icons[2].pt)==false,L"resolution, scaling, and primary monitor switch");
    icons.resize(2);
    icons[0].pt={14,902};
    test(rejects([&]{capture(icons,monitors,g);},L"L（第 10 行"),L"tenth row rejection identifies icon");
    icons[0].pt={14,1050};
    test(rejects([&]{capture(icons,monitors,g);},L"L（"),L"taskbar excluded");
    icons[0].pt={-120,22};
    test(rejects([&]{capture(icons,monitors,g);},L"显示器工作区外"),L"offscreen icon rejected");
    Grid narrowGrid=g; narrowGrid.cols=3;
    test(rejects([&]{planRestore(l,icons,monitors,narrowGrid);},L"交叠"),L"crossed groups on distinct rows rejected");
    narrowGrid.cols=2; narrowGrid.rows=2; narrowGrid.area={0,0,152,200};
    Layout two={{L"L",{false,0,0}},{L"R",{true,0,1}},{L"deleted",{true,0,0}}};
    icons[0].pt=narrowGrid.point({1,1}); icons[1].pt=narrowGrid.point({0,0});
    icons.push_back(icon(L"keep",narrowGrid.point({1,0}))); icons.push_back(icon(L"collides",narrowGrid.point({0,0})));
    auto fresh=planRestore(two,icons,monitors,narrowGrid);
    test(fresh.matched==2 && fresh.newMoved==1 && same(fresh.positions[2],icons[2].pt) &&
         same(fresh.positions[3],narrowGrid.point({0,1})),L"deleted, new and conflicting icons");
    icons.push_back(icon(L"too many",narrowGrid.point({1,2})));
    test(rejects([&]{planRestore(two,icons,monitors,narrowGrid);},L"空格不足"),L"over-capacity rejected");
    narrowGrid.rows=1;
    test(rejects([&]{planRestore(two,icons,monitors,narrowGrid);},L"目标位置超出范围"),L"not enough vertical space");
    auto temp=fs::current_path()/L"test-layout.v1";
    l.emplace(L"C:\\测试\\a & b.lnk",Place{true,1,3});
    storeLayout(temp,l); auto decoded=readLayout(temp);
    test(decoded.size()==l.size() && decoded.at(L"C:\\测试\\a & b.lnk").right,L"file round trip including Unicode");
    writeText(temp,L"DesktopLayout9 1 3\n\"foo\" 0 0 0\n");
    test(rejects([&]{readLayout(temp);},L"不完整"),L"partial saved file rejected");
    DeleteFileW(temp.c_str());
}
void live() {
    Desktop d; Grid g=gridFor(d);
    wcout<<L"Geometry "<<g.cols<<L"x"<<g.rows<<L" pitch "<<g.step.x<<L"x"<<g.step.y<<L" first "<<g.first.x<<L","<<g.first.y
        <<L" image "<<d.imageSize<<L" DPI "<<d.dpi<<L" count "<<d.icons.size()<<endl;
    auto fixture=fs::current_path()/L"test-layout.v1";
    Layout marker={{L"marker",{false,0,0}}}; storeLayout(fixture,marker);
    wstring refusal; try {save(fixture,d);} catch(const wstring& e) {refusal=e;}
    writeText(L"live-result.txt",refusal);
    test(refusal.find(L"第 10 行")!=wstring::npos && readLayout(fixture).count(L"marker")==1,
         L"live save rejects row ten and preserves previous file");
    DeleteFileW(fixture.c_str());
    PWSTR path{}; check(SHGetKnownFolderPath(FOLDERID_Desktop,0,nullptr,&path),L"Desktop path");
    fs::path ours=fs::path(path)/L"桌面排布.lnk"; CoTaskMemFree(path);
    vector<POINT> before; set<pair<int,int>> used; int index=-1;
    for(size_t k=0;k<d.icons.size();++k) {
        auto& i=d.icons[k]; auto c=g.cell(i.pt); used.emplace(c.col,c.row); before.push_back(i.pt);
        if (_wcsicmp(i.id.c_str(),ours.c_str())==0) index=static_cast<int>(k);
    }
    test(index>=0,L"desktop shortcut is visible to Explorer");
    POINT destination{}; bool found=false;
    for(int c=0;c<g.cols && !found;++c) for(int r=0;r<g.rows && !found;++r)
        if (!used.count({c,r})) {destination=g.point({c,r}); found=true;}
    test(found,L"unused grid cell available for shortcut-only move");
    // Keep the file round-trip test isolated from the user's three out-of-range
    // icons while still using the real Shell view and verifying every position.
    POINT home=before[index];
    LONG x=home.x-(g.first.x-g.area.left), y=home.y-(g.first.y-g.area.top);
    RECT cellArea{x,y,x+g.step.x,y+g.step.y};
    auto fixtureScreens=d.monitors;
    fixtureScreens.front().primary=false;
    fixtureScreens.insert(fixtureScreens.begin(),Monitor{cellArea,cellArea,true});
    auto actualScreens=d.monitors;
    d.monitors=fixtureScreens;
    save(fixture,d);
    d.monitors=actualScreens;
    test(readLayout(fixture).size()==1,L"isolated shortcut layout saved through normal save function");
    vector<POINT> target=before; target[index]=destination;
    try {
        applyPositions(d,target);
        test(positionsMatch(d,target),L"real Explorer batch moves only shortcut");
        Desktop current; current.monitors=fixtureScreens;
        restore(fixture,current);
        test(positionsMatch(d,before),L"shortcut restored and all original positions verified");
        DeleteFileW(fixture.c_str());
    } catch(...) {
        positionBatch(d,before); waitForPositions(d,before); throw;
    }
}
void testDisplayWatch() {
    DisplaySurface primary={L"DISPLAY1",0,0,1920,1080,true,96};
    DisplaySurface secondary={L"DISPLAY2",1920,0,3840,1080,false,96};
    DisplayRoute laptop={0,1,0,0,1,10,1,L"internal"};
    DisplayRoute external={0,1,1,0,1,20,1,L"external"};
    DisplayState pc{{primary},{laptop}}, extended{{primary,secondary},{laptop,external}};
    DisplayState second{{primary},{external}}, clone=second;
    auto shared=external; get<2>(shared)=0; clone.routes={laptop,shared};
    DisplayWatch w;
    test(!w.sample(pc,0) && !w.sample(pc,10000),L"idle startup does not apply");
    ULONGLONG now=20000;
    for (const auto& state:{extended,second,clone,pc}) {
        test(!w.sample(state,now) && !w.sample(state,now+2499) && w.sample(state,now+2500)
             && !w.sample(state,now+2501),L"one restore per stable display mode");
        now+=10000;
    }
    w.changed(now); w.changed(now+350);
    test(!w.sample(pc,now+2500) && w.sample(pc,now+2850),L"burst collapses including same geometry broadcast");
    w.changed(now+3000);
    test(!w.sample({},now+5500) && !w.sample(pc,now+6000) && w.sample(pc,now+8000),L"wait for usable display after blank transition");
    for(int n=0;n<3;++n){ w.retry(now); test(w.sample(pc,now+2500),L"Explorer readiness retry"); }
    w.retry(now); test(!w.sample(pc,now+3000),L"retry count is bounded");
    auto liveState=currentDisplays();
    test(!liveState.surfaces.empty() && !liveState.routes.empty() && liveState==currentDisplays(),L"current live display geometry and active routes read consistently");
}
void assessCurrent() {
    Desktop d; auto target=planRestore(readLayout(layoutPath()),d.icons,d.monitors,gridFor(d));
    size_t changes=0; for(size_t i=0;i<d.icons.size();++i) if(!same(d.icons[i].pt,target.positions[i])) ++changes;
    wcout<<L"CURRENT_MATCHED="<<target.matched<<L" CURRENT_CHANGES="<<changes<<endl;
}
int wmain(int argc,wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    int rc=0; try { simulation(); testDisplayWatch();
        if (argc>1 && wstring(argv[1])==L"live") live();
        if (argc>1 && wstring(argv[1])==L"assess") assessCurrent();
    }
    catch(const wstring& e) {writeText(L"test-error.txt",e); wcerr<<L"FAIL"<<endl; rc=1;}
    catch(const exception& e) {cerr<<e.what()<<endl; rc=1;}
    CoUninitialize(); return rc;
}
