#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <timeapi.h>
#include <thread>
#include <mutex>
#include <atomic>
#include <string>
#include <cwchar>
#include "capture.h"
#include "timing.h"
#include "vision.h"
#include "stream.h"
#include "records.h"

struct Stats {
    wstring state=L"等待 Aim Lab 前台窗口",note=L"先在游戏中手动开始一轮本地训练。";
    int w=0,h=0,balls=0,clicks=0,changes=0,fps=0,retries=0,sweeps=0;
    double cpu=0,elapsed=0,dispatchSum=0,feedback=0,shortest=1e6,first=0,latest=0;
    bool active=false;
};
Stats ui;mutex guard;
atomic<bool> quit{false};
bool key(int k){return (GetAsyncKeyState(k)&0x8000)!=0;}
bool stop(){return quit||key(VK_ESCAPE)||key(VK_F9);}
void publish(const Stats& s){lock_guard<mutex> l(guard);ui=s;}
bool game(HWND wnd,DWORD& id){
    if(!wnd||IsIconic(wnd)||!GetWindowThreadProcessId(wnd,&id))return false;
    HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,id);
    if(!p)return false;
    wchar_t file[2048]{};DWORD n=2048;
    bool ok=QueryFullProcessImageNameW(p,0,file,&n)!=0;CloseHandle(p);
    auto name=wcsrchr(file,L'\\');
    return ok&&name&&!_wcsicmp(name+1,L"AimLab_tb.exe");
}
bool area(HWND wnd,RECT& r){
    if(!GetClientRect(wnd,&r)||r.right<640||r.bottom<360)return false;
    POINT origin{};if(!ClientToScreen(wnd,&origin))return false;
    OffsetRect(&r,origin.x,origin.y);return true;
}
bool allowed(HWND wnd,DWORD id,RECT region){
    DWORD pid=0;RECT now{};
    return !stop()&&key(VK_F8)&&GetForegroundWindow()==wnd&&
        GetWindowThreadProcessId(wnd,&pid)&&id==pid&&area(wnd,now)&&EqualRect(&now,&region);
}
bool sendMouse(DWORD flags,int x=0,int y=0){
    INPUT ev{};ev.type=INPUT_MOUSE;ev.mi.dx=x;ev.mi.dy=y;ev.mi.dwFlags=flags;
    return SendInput(1,&ev,sizeof ev)==1;
}
bool perform(Action a,HWND hwnd,DWORD id,RECT r,ClickClock& limiter,double* pressedAt=nullptr){
    static thread_local InputTimer timer;
    if(a.click){
        if(!timer.until(limiter.due(),ms,[&](){return allowed(hwnd,id,r);}))return false;
        if(!allowed(hwnd,id,r)||key(VK_LBUTTON))return false;
        if(!sendMouse(MOUSEEVENTF_LEFTDOWN))return false;
        double begin=ms();limiter.record(begin);
        if(pressedAt)*pressedAt=begin;
        while(ms()-begin<a.holdMs&&allowed(hwnd,id,r))timer.tick(.45);
        for(int i=0;i<3;i++){if(sendMouse(MOUSEEVENTF_LEFTUP))return true;Sleep(1);}
        return false;
    }
    int len=int(hypot(a.x,a.y)),steps=min(len,clamp(4+len/95,4,13)),x=0,y=0;
    for(int i=1;i<=steps;i++){
        double t=double(i)/steps,k=t*t*(3-2*t);
        int tx=int(round(a.x*k)),ty=int(round(a.y*k));
        if(!allowed(hwnd,id,r))return false;
        if((tx!=x||ty!=y)&&!sendMouse(MOUSEEVENTF_MOVE,tx-x,ty-y))return false;
        x=tx;y=ty;
        if(i<steps)timer.tick(.42);
    }
    return true;
}
void worker(){
    timeBeginPeriod(1);ClickClock limiter;
    Stats s;bool ready=false;wstring last=L"松开 F8 即停，F9 或 Esc 中止本次测试。";
    while(!quit){
        HWND wnd=GetForegroundWindow();DWORD id=0;
        if(!key(VK_F8))ready=true;
        if(!game(wnd,id)){
            if(key(VK_F8))ready=false;
            s.state=L"等待 Aim Lab 前台窗口";s.active=false;s.note=last;
            publish(s);Sleep(100);continue;
        }
        ready=!key(VK_F8);
        HMONITOR mon=MonitorFromWindow(wnd,MONITOR_DEFAULTTONEAREST);
        Grab grab;HRESULT hr=grab.open(mon);
        if(FAILED(hr)){
            wchar_t buf[100];swprintf_s(buf,L"DXGI 不可用  ·  0x%08lX",hr);
            s.state=buf;last=s.note=L"请试用单屏无边框窗口，关闭其他录屏后重试。";
            publish(s);Sleep(600);continue;
        }
        RECT bounds{};
        if(!area(wnd,bounds)){Sleep(80);continue;}
        FrameStream stream;Sample sample;
        stream.start([&](auto onFrame)->HRESULT{
            if(quit||GetForegroundWindow()!=wnd)return E_ABORT;
            return grab.read(bounds,[&](auto p,int w,int h,int stride){
                onFrame(p,w,h,stride,grab.reduced);
            });
        });
        bool active=false;Controller control;RECT initial{};
        bool waitingForBalls=false;Sweep sweep;
        Balls pausedLayout;
        double changedAt=0;
        auto resetTracking=[&](){
            control=Controller{};control.changes=s.changes;
            pausedLayout.clear();changedAt=0;
        };
        double start=0,good=0,downAt=0,lastSeen=ms(),afterAction=0;
        auto endRun=[&](const wchar_t* reason){
            if(active)s.elapsed=(ms()-start)/1000.;
            active=s.active=false;ready=false;last=s.note=reason;
        };
        while(!quit&&GetForegroundWindow()==wnd){
            bool hold=key(VK_F8);RECT r{};
            if(!area(wnd,r)||!EqualRect(&r,&bounds)||MonitorFromWindow(wnd,MONITOR_DEFAULTTONEAREST)!=mon)break;
            double t=ms();
            if(active&&(!hold||stop()||!EqualRect(&initial,&r))){
                endRun(L"已停止，保留本轮数据。再次按住 F8 可重新开始。");
            }
            if(!hold){ready=true;downAt=0;}
            if(stop()){ready=false;downAt=0;}
            if(hold&&ready&&!downAt)downAt=t;
            hr=stream.get(sample);
            if(FAILED(hr)){
                if(hr==E_ABORT)break;
                endRun(L"采集已中断。请保持游戏完整显示在同一屏幕上。");
                s.state=L"正在重新连接采集";publish(s);Sleep(300);break;
            }
            t=ms();
            if(active&&t-start>65000)endRun(L"单轮已到 65 秒，松开 F8 后可重测。");
            if(hr==S_FALSE){
                if(t-lastSeen>300){
                    if(active)waitingForBalls=true;
                    good=0;s.state=L"等待游戏画面更新";s.fps=0;s.balls=0;publish(s);
                }
                continue;
            }
            if(sample.at<=afterAction||t-sample.at>25)continue;
            const auto& v=sample.balls;
            lastSeen=t;
            s.w=r.right-r.left;s.h=r.bottom-r.top;s.balls=int(v.size());
            s.fps=sample.fps;s.cpu=sample.cpu;
            if(visibleSet(v)){if(!good)good=t;}else good=0;
            if(!active){
                s.state=good?L"检测到青色  ·  仅检测":L"未发现青色  ·  仅检测";
                s.note=last;
                if(!ready&&hold)s.state=L"已暂停  ·  请松开 F8";
                if(ready&&hold&&downAt&&t-downAt>=12&&allowed(wnd,id,r)){
                    active=s.active=true;ready=false;initial=r;start=t;
                    s.clicks=s.changes=s.retries=s.sweeps=0;s.elapsed=s.dispatchSum=s.feedback=0;s.first=s.latest=0;s.shortest=1e6;
                    waitingForBalls=false;sweep=Sweep{};resetTracking();
                }
            }
            if(active){
                s.elapsed=(t-start)/1000.;
                s.state=L"青色追踪中";
                s.note=L"松开 F8 或按 F9 停止。切换窗口自动停止。";
                int dx=sweep.step(!v.empty(),t,control.gain);
                if(!allowed(wnd,id,r)){endRun(L"已停止输入，保留本轮数据。");}
                else if(v.empty()){
                    s.state=sweep.phase==3?L"已扫动一次  ·  等待青色出现":L"未发现青色  ·  搜索中";
                    control.next(v,t);
                    if(dx){
                        if(sweep.phase==1){
                            ++s.sweeps;
                            double keepGain=control.gain;
                            resetTracking();control.gain=keepGain;waitingForBalls=false;
                        }
                        if(!perform({dx,0,false},wnd,id,r,limiter))endRun(L"搜索已中止，松开 F8 后可重新开始。");
                        else {afterAction=ms();sweep.due=afterAction+12;}
                    }
                }
                else if(t<sweep.due&&nearest(v).p.len()>nearest(v).r*clickZone){s.state=L"已找到青色  ·  等待画面稳定";}
                else if(control.blocked){
                    s.state=L"等待球位变化  ·  无输入";
                    s.note=control.reason;
                    bool changed=false;
                    if(pausedLayout.size()!=v.size())changed=true;
                    else if(v.size()>6)changed=(nearest(pausedLayout).p-nearest(v).p).len()>5.;
                    else for(auto b:v)
                        if(pausedLayout.empty()||(nearest(pausedLayout,b.p).p-b.p).len()>max(3.,b.r*.60))changed=true;
                    if(!changed)changedAt=0;
                    else if(!changedAt)changedAt=t;
                    else if(t-changedAt>=35){resetTracking();waitingForBalls=false;}
                }else if(waitingForBalls&&(!good||t-good<15)){
                    s.state=L"等待青色恢复稳定";
                }else{
                    if(waitingForBalls){resetTracking();waitingForBalls=false;}
                    Action a=control.next(v,t,limiter.due()-5.5);
                    s.changes=control.changes;
                    if(control.rhythm.feedback>0)s.feedback=control.rhythm.feedback;
                    if(control.blocked){pausedLayout=v;changedAt=0;last=s.note=control.reason;}
                    else if(a.click||a.x||a.y){
                        double pressedAt=0;
                        if(a.click&&key(VK_LBUTTON)){waitingForBalls=true;good=0;}
                        else if(!perform(a,wnd,id,r,limiter,&pressedAt))endRun(L"输入已中断，松开 F8 后可重试。");
                        else if(a.click){
                            if(s.clicks)s.shortest=min(s.shortest,pressedAt-s.latest);
                            else s.first=pressedAt;
                            s.latest=pressedAt;control.rhythm.down=pressedAt;
                            s.clicks++;if(a.holdMs==retryHold)++s.retries;
                            else s.dispatchSum+=pressedAt-sample.at;
                            afterAction=control.fireTime=ms();
                        }
                        else afterAction=control.lastMove=ms();
                    }
                }
            }
            publish(s);
        }
        if(active)endRun(L"游戏失去焦点，测试已停止。");
        s.active=false;publish(s);
    }
    timeEndPeriod(1);
}

const COLORREF teal=RGB(0,101,94),ink=RGB(21,40,53),dim=RGB(70,94,105);
void paint(HWND wnd){
    PAINTSTRUCT ps;HDC target=BeginPaint(wnd,&ps);RECT r{};GetClientRect(wnd,&r);
    HDC dc=CreateCompatibleDC(target);auto bmp=CreateCompatibleBitmap(target,r.right,r.bottom);
    auto oldBmp=SelectObject(dc,bmp);SetBkMode(dc,TRANSPARENT);
    SetMapMode(dc,MM_ANISOTROPIC);SetWindowExtEx(dc,660,456,nullptr);SetViewportExtEx(dc,r.right,r.bottom,nullptr);
    auto box=[&](int x,int y,int w,int h,COLORREF c){
        HBRUSH brush=CreateSolidBrush(c);RECT b{x,y,x+w,y+h};FillRect(dc,&b,brush);DeleteObject(brush);
    };
    auto label=[&](int x,int y,int sz,COLORREF color,const wstring& text,int weight=400){
        auto font=CreateFontW(-sz,0,0,0,weight,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");
        auto old=SelectObject(dc,font);SetTextColor(dc,color);TextOutW(dc,x,y,text.c_str(),int(text.size()));
        SelectObject(dc,old);DeleteObject(font);
    };
    Stats s;{lock_guard<mutex> l(guard);s=ui;}
    box(0,0,660,456,RGB(246,249,249));box(0,0,660,86,RGB(15,42,52));
    label(26,16,25,RGB(243,255,255),L"GridMeter  2.6   /   每秒 8.1 次",650);
    label(27,53,14,RGB(153,214,213),L"10 秒最多 81 次     ·     补点共用上限     ·     不补发");
    label(435,32,16,RGB(107,237,211),s.active?L"●    正在发送输入":L"○    无输入",600);
    label(26,106,21,teal,s.state,600);label(27,141,15,dim,s.note);
    box(24,177,612,106,RGB(226,239,238));
    wchar_t rate[48],elapsed[48],status[160];
    swprintf_s(rate,L"%.2f",s.clicks>1?(s.clicks-1)*1000./(s.latest-s.first):0.);
    swprintf_s(elapsed,L"%.1f s",s.elapsed);
    wstring names[]={L"实际点击 / 秒",L"画面变化",L"点击次数",L"本轮用时"};
    wstring values[]={rate,to_wstring(s.changes),to_wstring(s.clicks),elapsed};
    for(int i=0;i<4;i++){
        label(42+151*i,194,14,dim,names[i]);label(41+151*i,220,29,i?ink:teal,values[i],650);
    }
    swprintf_s(status,L"%d × %d   /   青色区域 %d   /   采集 %d FPS（目标 %d）  /   扫动 %d 次   /   补点 %d",s.w,s.h,s.balls,s.fps,captureTarget,s.sweeps,s.retries);
    label(27,296,15,dim,status);
    label(27,343,18,ink,L"手动开始训练后按住 F8，松开停止。F9 或 Esc 急停。",600);
    label(27,380,15,dim,L"切回此面板按 F6 查看本机最近的 Gridshot 分数、命中数与准确率。");
    if(s.clicks>1){
        swprintf_s(status,L"本轮最短间隔 %.3f ms    /    补点占比 %.1f%%    /    有效命中以游戏记录为准",s.shortest,100.*s.retries/s.clicks);
        label(27,408,14,teal,status);
    }else label(27,408,14,dim,L"切回此窗口查看上轮数据。只在 AimLab_tb.exe 位于前台时采集。");
    SetMapMode(dc,MM_TEXT);BitBlt(target,0,0,r.right,r.bottom,dc,0,0,SRCCOPY);
    SelectObject(dc,oldBmp);DeleteObject(bmp);DeleteDC(dc);EndPaint(wnd,&ps);
}
LRESULT CALLBACK windowProc(HWND wnd,UINT msg,WPARAM w,LPARAM l){
    switch(msg){
        case WM_KEYDOWN:
            if(w==VK_F6&&!(l&(1L<<30))){
                auto info=localResults();
                MessageBoxW(wnd,info.c_str(),L"Gridshot  ·  本地最近记录",MB_OK|MB_ICONINFORMATION);
                return 0;
            }
            break;
        case WM_PAINT:paint(wnd);return 0;
        case WM_TIMER:if(!IsIconic(wnd))InvalidateRect(wnd,nullptr,FALSE);return 0;
        case WM_ERASEBKGND:return 1;
        case WM_DESTROY:quit=true;PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(wnd,msg,w,l);
}
int WINAPI wWinMain(HINSTANCE h,HINSTANCE,LPWSTR args,int show){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HANDLE unique=CreateMutexW(nullptr,FALSE,L"Local\\GridMeter.Single.2026");
    if(!unique||GetLastError()==ERROR_ALREADY_EXISTS)return 1;
    WNDCLASSW cls{};cls.lpfnWndProc=windowProc;cls.hInstance=h;cls.lpszClassName=L"GridMeterForm";
    cls.hCursor=LoadCursor(nullptr,IDC_ARROW);cls.hIcon=LoadIcon(nullptr,IDI_APPLICATION);
    if(!RegisterClassW(&cls))return 2;
    DWORD style=WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;int dpi=GetDpiForSystem();
    RECT rc{0,0,MulDiv(660,dpi,96),MulDiv(456,dpi,96)};AdjustWindowRectExForDpi(&rc,style,FALSE,0,dpi);
    HWND wnd=CreateWindowW(cls.lpszClassName,L"GridMeter 2.6  ·  每秒 8.1 次上限",style,CW_USEDEFAULT,CW_USEDEFAULT,
        rc.right-rc.left,rc.bottom-rc.top,nullptr,nullptr,h,nullptr);
    if(!wnd)return 3;
    if(!wcscmp(args,L"--ui-test")){
        InvalidateRect(wnd,nullptr,FALSE);paint(wnd);DestroyWindow(wnd);CloseHandle(unique);return 0;
    }
    ShowWindow(wnd,show);UpdateWindow(wnd);SetTimer(wnd,1,200,nullptr);thread task(worker);
    MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    quit=true;task.join();CloseHandle(unique);return 0;
}
