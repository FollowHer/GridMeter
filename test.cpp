#define NOMINMAX
#include <windows.h>
#include <gdiplus.h>
#include <cstdio>
#include <cassert>
#include <random>
#include "timing.h"
#include "vision.h"
#include "capture.h"
#include "stream.h"
// Deterministic, time-stepped model. All events are in memory, with no OS input.
void trial(double fps,double lag,double feedback,double gain,bool dropInput=false){
    mt19937 rng(3217);Controller c;
    P slots[15];
    for(int i=0;i<15;i++)slots[i]={double((i%5-2)*195),double((i/5-1)*195)};
    int ids[]={2,10,14};int hit=0,miss=0,moves=0,skips=0,clicked=-1,lost=0,recovered=0;
    P camera{},delta{};double busy=0,apply=1e9,refresh=1e9;
    for(double t=0;t<60000;t+=1000./fps){
        if(t>=apply){camera=camera+delta;apply=1e9;}
        if(t>=refresh){
            int n;
            do{n=int(rng()%15);}while(n==ids[0]||n==ids[1]||n==ids[2]);
            ids[clicked]=n;clicked=-1;refresh=1e9;hit++;
        }
        if(t<busy)continue;
        Balls v;
        for(int id:ids){
            P p=slots[id]-camera;
            double k=1+.09*pow(p.len()/900.,2);
            p=p*k;p.x=round(p.x/4)*4;p.y=round(p.y/4)*4;
            v.push_back({p,64*k});
        }
        if(rng()%100<3){v.pop_back();skips++;}
        auto a=c.next(v,t);busy=t+1.6;
        if(a.click){
            busy+=a.holdMs+0.8;c.fireTime=busy;
            if(dropInput&&(hit==2||hit==3||hit%7==6)&&a.holdMs==normalHold){++lost;continue;}
            if(a.holdMs==retryHold)++recovered;
            int match=-1;
            for(int i=0;i<3;i++)if((slots[ids[i]]-camera).len()<64)match=i;
            if(match<0||clicked!=-1){printf("MISSDIAG at %.2f match=%d clicked=%d pending %.2f dist=%.2f retries=%d size=%zu\n",t,match,clicked,refresh-t,nearest(v).p.len(),c.retries,v.size());miss++;continue;}
            clicked=match;refresh=t+1.6+feedback;
        }else if(a.x||a.y){
            double len=hypot(a.x,a.y);
            int steps=min(int(len),clamp(4+int(len)/95,4,13));
            busy+=1.0*(steps-1);c.lastMove=busy;
            assert(apply>=1e9);
            delta=P{double(a.x),double(a.y)}*gain;apply=busy+lag;moves++;
        }
        if(c.blocked)break;
    }
    printf("60s fps=%.0f moveLag=%.0f clickLag=%.0f gain=%.2f changes=%d miss=%d moves=%d drop=%d /s=%.2f blocked=%d\n",
        fps,lag,feedback,gain,hit,miss,moves,skips,hit/60.,int(c.blocked));fflush(stdout);
    assert(!c.blocked&&miss==0);
    if(dropInput){
        printf("lost input on balls 3, 4 and every 7th: lost=%d retries=%d\n",lost,recovered);fflush(stdout);
        assert(!c.blocked&&hit>100&&lost>10&&lost-recovered<=1&&miss==0);
    }
}
int wmain(int argc,wchar_t**argv){
    if(argc!=2)return 2;
    if(!wcscmp(argv[1],L"--dxgi")){
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        Grab g;auto hr=g.open(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY));
        printf("DXGI create 0x%08lx\n",hr);if(FAILED(hr))return 1;
        int frames=0;
        for(int i=0;i<25&&frames<3;i++){
            hr=g.read(g.bounds,[&](const unsigned char*,int w,int h,int stride){
                printf("Map %d x %d, pitch %d\n",w,h,stride);frames++;
            });if(FAILED(hr))break;
        }
        printf("Mapped frames=%d, status=0x%08lx\n",frames,hr);return frames?0:1;
    }
    if(!wcscmp(argv[1],L"--rate")){
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        DEVMODEW cfg{};cfg.dmSize=sizeof(cfg);
        if(EnumDisplaySettingsW(nullptr,ENUM_CURRENT_SETTINGS,&cfg))
            printf("Display %lu x %lu @ %lu Hz\n",cfg.dmPelsWidth,cfg.dmPelsHeight,cfg.dmDisplayFrequency);
        Grab g;auto hr=g.open(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY));
        if(FAILED(hr)){printf("DXGI failed 0x%08lx\n",hr);return 1;}
        FrameClock gate;int frames=0;double begin=ms();
        while(ms()-begin<2200){
            gate.limit();
            hr=g.read(g.bounds,[](const unsigned char*,int,int,int){});
            if(FAILED(hr)){printf("read failed 0x%08lx\n",hr);return 1;}
            if(hr==S_OK){gate.delivered();frames++;}
        }
        printf("Desktop new frames %d, rate %.2f, target %d, GPU sample=%d. No input.\n",frames,frames*1000./(ms()-begin),captureTarget,int(g.reduced));
        g.gpu.disabled=true;
        for(int pass=0;pass<2;pass++){
            begin=ms();int n=0,extra=0;
            while(ms()-begin<1600){
                if(!pass)hr=g.read(g.bounds,[](const unsigned char*,int,int,int){});
                else{
                    DXGI_OUTDUPL_FRAME_INFO info{};ComPtr<IDXGIResource> res;
                    hr=g.dup->AcquireNextFrame(5,&info,&res);
                    if(hr==DXGI_ERROR_WAIT_TIMEOUT)continue;
                    if(FAILED(hr))break;
                    g.dup->ReleaseFrame();
                    if(!info.LastPresentTime.QuadPart)continue;
                    extra+=max(0,int(info.AccumulatedFrames)-1);
                }
                if(hr==S_OK)n++;
            }
            printf("raw test, %s: %.2f FPS, coalesced=%d\n",pass?"metadata":"texture map",n*1000./(ms()-begin),extra);
        }
        return frames?0:1;
    }
    ULONG_PTR token;Gdiplus::GdiplusStartupInput init;
    Gdiplus::GdiplusStartup(&token,&init,nullptr);
    Detector d;
    {
        Gdiplus::Bitmap im(argv[1]);int w=im.GetWidth(),h=im.GetHeight();assert(w&&h);
        Gdiplus::Rect rc(0,0,w,h);Gdiplus::BitmapData data{};
        assert(im.LockBits(&rc,Gdiplus::ImageLockModeRead,PixelFormat32bppARGB,&data)==Gdiplus::Ok);
        auto balls=d.scan((const unsigned char*)data.Scan0,w,h,data.Stride);
        im.UnlockBits(&data);assert(triple(balls));
        for(auto b:balls)printf("PNG %.1f %.1f r=%.1f\n",b.p.x+(w-1)*.5,b.p.y+(h-1)*.5,b.r);
        assert((nearest(balls,{469-548.5,424-396}).p-P{469-548.5,424-396}).len()<3);
        assert((nearest(balls,{599-548.5,424-396}).p-P{599-548.5,424-396}).len()<3);
        assert((nearest(balls,{856-548.5,298-396}).p-P{856-548.5,298-396}).len()<3);
    }
    Gdiplus::GdiplusShutdown(token);
    vector<uint32_t> pix(2560*1440,0x454548);
    vector<uint32_t> compressed(640*360);
    {
        vector<uint32_t> z(320*200,0x3569ad);
        assert(d.scan((const unsigned char*)z.data(),320,200,1280).empty());
        z[0]=0xff00ffff;
        auto one=d.scan((const unsigned char*)z.data(),320,200,1280);
        assert(one.size()==1&&one[0].p.x==-159.5&&one[0].p.y==-99.5);
        for(int y=40;y<200;y++)for(int x=80;x<310;x++)z[y*320+x]=0x10dfea;
        z[319]=z[120]=z[15*320+140]=0x10dfea;
        auto many=d.scan((const unsigned char*)z.data(),320,200,1280);
        assert(many.size()==5&&visibleSet(many));
        Controller tiny;Balls point={{{.5,-.5},2}};
        assert(tiny.next(point,0).click);assert(!tiny.next(point,4).click);
        Sweep run;int total=0,events=0;
        for(int t=0;t<5000;t+=4){int dx=run.step(false,t,1);if(dx)events++;total+=dx;}
        assert(total==0&&events==3&&run.phase==3);
        run.step(true,5001,1);assert(!run.step(false,5010,1));
        for(int t=5050;t<5200;t+=4)assert(!run.step(true,t,1));
        assert(run.phase==0);
        assert(!run.step(false,5200,1));assert(!run.step(false,5220,1));assert(run.step(false,5250,1));
        assert(!run.step(true,5255,1)&&run.phase==3);
        assert(!run.step(false,5399,1)&&!run.step(false,5500,1)&&!run.step(false,5600,1));
        printf("PASS: one-pixel, boundary, large and 5 regions; one search only, rearm and early cancel.\n");
    }
    assert(d.scan((unsigned char*)pix.data(),2560,1440,10240).empty());
    P targets[]={{-329,-126},{120,135},{446,-210}};
    for(P p:targets){
        for(int i=-64;i<=64;i++)for(int j=-64;j<=64;j++)
            if(i*i+j*j<=64*64)pix[(720+int(p.y)+i)*2560+1280+int(p.x)+j]=0x16d6ef;
    }
    {
        Grab g;
        HRESULT hr=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&g.dev,nullptr,&g.ctx);
        if(FAILED(hr))hr=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&g.dev,nullptr,&g.ctx);
        assert(SUCCEEDED(hr));
        for(int bind:{0,8}){
            ComPtr<ID3D11Texture2D> tex;D3D11_TEXTURE2D_DESC desc{};
            desc.Width=2560;desc.Height=1440;desc.MipLevels=desc.SampleDesc.Count=desc.ArraySize=1;
            desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.BindFlags=bind;
            D3D11_SUBRESOURCE_DATA initData{pix.data(),2560*4,0};
            assert(SUCCEEDED(g.dev->CreateTexture2D(&desc,&initData,&tex)));
            assert(SUCCEEDED(g.gpu.run(g.dev.Get(),g.ctx.Get(),tex.Get(),0,0,2560,1440)));
            D3D11_MAPPED_SUBRESOURCE map{};
            assert(SUCCEEDED(g.ctx->Map(g.gpu.staging.Get(),0,D3D11_MAP_READ,0,&map)));
            auto downscaled=d.scan((const unsigned char*)map.pData,640,360,int(map.RowPitch),true);
            assert(triple(downscaled));
            for(int i=0;i<360;i++)memcpy(compressed.data()+i*640,(unsigned char*)map.pData+i*map.RowPitch,640*4);
            auto large=d.scan((const unsigned char*)pix.data(),2560,1440,10240);
            for(auto b:downscaled){
                auto ref=nearest(large,b.p);
                assert((ref.p-b.p).len()<.01&&fabs(b.r-ref.r)<.01);
            }
            g.ctx->Unmap(g.gpu.staging.Get(),0);
            auto check=pix;check[1439*2560+2559]=0xff00ffff;
            g.ctx->UpdateSubresource(tex.Get(),0,nullptr,check.data(),10240,0);
            assert(SUCCEEDED(g.gpu.run(g.dev.Get(),g.ctx.Get(),tex.Get(),0,0,2560,1440)));
            assert(SUCCEEDED(g.ctx->Map(g.gpu.staging.Get(),0,D3D11_MAP_READ,0,&map)));
            auto edge=d.scan((const unsigned char*)map.pData,640,360,int(map.RowPitch),true);
            assert(edge.size()==4&&edge.back().p.x==1279.5&&edge.back().p.y==719.5);
            g.ctx->Unmap(g.gpu.staging.Get(),0);
            printf("2K D3D11 sample bind=%d: 3 centers and radii identical to CPU\n",bind);
        }
    }
    vector<double> bench;
    for(int i=0;i<420;i++){
        auto t=ms();auto balls=d.scan((unsigned char*)compressed.data(),640,360,2560,true);
        if(i>=20)bench.push_back(ms()-t);
        assert(triple(balls));for(auto p:targets)assert((nearest(balls,p).p-p).len()<3);
    }
    sort(bench.begin(),bench.end());
    printf("GPU mask CPU analysis 2560x1440 N=400 median %.3f ms p95 %.3f ms\n",bench[200],bench[379]);
    for(double gain:{.08,.2,.6,1.,2.,4.,8.,16.}){
        Controller c;Balls v={{{-329,-126},64},{{120,135},64},{{446,-210},64}};
        int shots=0,moves=0;P pending{};double due=1e9;
        for(double t=0;t<5000&&shots<25;t+=3.6){
            if(t>=due){for(auto& b:v)b.p=b.p-pending;due=1e9;}
            auto a=c.next(v,t);
            if(a.click){
                auto selected=nearest(v);assert(selected.p.len()<=clickZone*selected.r);
                for(auto& b:v)if((b.p-selected.p).len()<.01){b.p=targets[shots%3]*1.2;break;}
                shots++;
            }else if(a.x||a.y){
                pending={a.x*gain,a.y*gain};due=t+7.2;moves++;
            }
            if(c.blocked)break;
        }
        printf("Sim gain %.2f clicks %d moves %d\n",gain,shots,moves);fflush(stdout);assert(shots==25);
    }
    Controller frozen;Balls v={{{0,0},60},{{205,302},60},{{-150,120},60}};
    int clicks=0;
    for(int i=0;i<250;i++){
        auto a=frozen.next(v,i*4.);
        if(a.click){++clicks;if(clicks>1)assert(a.holdMs==retryHold);}
    }
    assert(clicks==3&&frozen.blocked&&frozen.changes==0);
    Controller delay;
    for(int i=0;i<13;i++)delay.next(v,i*4.);
    auto u=v;u[0].p={370,-40};delay.next(u,55.);
    assert(delay.changes==1&&!delay.retries);
    Controller odd;odd.waiting=true;odd.before=v;odd.before[1].p={-500,500};odd.sent={20,20};
    assert(odd.next(v,25.).click&&!odd.blocked);assert(!odd.next(v,30.).click);
    Controller missing;v.pop_back();
    for(int i=0;i<100;i++){auto a=missing.next({},i*4.);assert(!a.click&&!a.x&&!a.y);}
    assert(visibleSet(v));
    assert(missing.next(v,401).click&&!missing.next(v,405).click);
    Controller pair;
    Balls real={{{-260,-25},49},{{-16,-12},47},{{-472,526},68}};
    assert(triple(real));real.pop_back();
    assert(visibleSet(real));
    pair.gain=1.;
    int taken=0;
    for(double t=0;t<800&&taken<2;t+=4){
        auto a=pair.next(real,t);
        if(a.click){
            assert(nearest(real).p.len()<=nearest(real).r*clickZone);
            ++taken;real.pop_back();
        }else if(a.x||a.y){
            for(auto& b:real)b.p=b.p-P{double(a.x),double(a.y)};
        }
    }
    assert(taken==2&&!pair.blocked);
    Controller priority;priority.gain=1;
    Balls leftAndCenter={{{-260,-25},49},{{-16,-12},47}};
    assert(priority.next(leftAndCenter,0).click);
    assert(!priority.next(leftAndCenter,4).click);
    leftAndCenter[1].p={150,20};
    priority.next(leftAndCenter,20);priority.next(leftAndCenter,28);
    assert(priority.next(leftAndCenter,32).x<0);
    printf("PASS: original second ball before closer respawn.\n");
    Controller occluded;
    Balls partial={{{-260,-25},49},{{-16,-12},47}};
    int count=0;
    for(double t=0;t<6000;t+=4){
        if(t>720&&t<1580){auto a=occluded.next({},t);assert(!a.click&&!a.x&&!a.y);continue;}
        auto a=occluded.next(partial,t);
        if(a.click){
            ++count;
            auto selected=nearest(partial);assert(selected.p.len()<=selected.r*clickZone);
            for(auto& b:partial)if((b.p-selected.p).len()<.01){b.p={count%2?250.:-250.,count%2?140.:-140.};break;}
        }else for(auto& b:partial)b.p=b.p-P{double(a.x),double(a.y)};
    }
    printf("Occlusion regression: 3 unequal sizes accepted, 2->1 clicks=%d, sustained 2 with 856ms gap: clicks=%d blocked=%d\n",taken,count,int(occluded.blocked));fflush(stdout);
    assert(count>40&&!occluded.blocked);
    Controller stuck;v.push_back({{-150,120},60});v[0].p={155,100};
    for(int i=0;i<100;i++)assert(!stuck.next(v,i*4.).click);
    assert(stuck.blocked);
    printf("PASS: max two retries, delayed refresh, peripheral change, no click without color, stop on no motion.\n");
    InputTimer timer;
    vector<double> times;
    for(int i=0;i<200;i++){double t=ms();timer.tick(.42);times.push_back(ms()-t);}
    sort(times.begin(),times.end());
    printf("trajectory timer (no input) N=200 median %.3f ms p95 %.3f ms\n",times[100],times[189]);
    for(auto g:{.08,.2,.6,2.}){
        trial(280,10,18,g);
        trial(144,16,35,g);
        trial(60,21,55,g);
    }
    trial(280,10,18,.6,true);
    trial(144,16,35,.2,true);
    {
        FrameStream stream;Sample f;
        stream.start([&](auto fn)->HRESULT{
            fn((const unsigned char*)compressed.data(),640,360,2560,true);return S_OK;
        });
        double start=ms();int reads=0;
        while(ms()-start<3000.){
            if(stream.get(f)==S_OK){assert(triple(f.balls));reads++;Sleep(12);}
        }
        double rate=f.seq*1000./(ms()-start);
        printf("Simulated 2K source, slow consumer N=%d, producer N=%llu, processed %.2f FPS, panel %d FPS\n",reads,f.seq,rate,f.fps);
        fflush(stdout);assert(rate>260&&rate<284&&reads*2<f.seq);
    }
}
