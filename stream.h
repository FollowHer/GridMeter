#pragma once
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <chrono>
constexpr int captureTarget=280;
struct FrameClock{
    static constexpr double interval=1000./captureTarget;
    InputTimer timer;
    double next=0;
    void limit(){
        double t=ms();
        if(next==0||t>next+interval)next=t;
        if(next-t>.65)timer.tick(next-t-.56);
        while(ms()<next)YieldProcessor();
    }
    void delivered(){
        double t=ms();
        next=std::max(next+interval,t+.1);
    }
};
struct Sample{
    Balls balls;
    double at=0,cpu=0;
    int fps=0;
    unsigned long long seq=0;
};
// Publish just the newest result. Input sleeps never hold up desktop acquisition.
class FrameStream{
    std::mutex m;
    std::condition_variable cv;
    std::atomic<bool> done{false};
    Sample latest;
    HRESULT failure=S_OK;
    std::thread producer;
public:
    template<class Read>void start(Read read){
        producer=std::thread([this,read](){
            FrameClock clock;
            Detector detector;
            int count=0,fps=0;
            double cost=0,avg=0,mark=ms();
            while(!done){
                clock.limit();
                if(done)break;
                Sample fresh;
                auto hr=read([&](const unsigned char* pixels,int w,int h,int pitch,bool reduced=false){
                    fresh.at=ms();
                    fresh.balls=detector.scan(pixels,w,h,pitch,reduced);
                    cost+=ms()-fresh.at;
                });
                if(hr==S_FALSE)continue;
                if(FAILED(hr)){
                    {std::lock_guard<std::mutex> lock(m);failure=hr;}
                    cv.notify_one();return;
                }
                clock.delivered();
                ++count;
                double end=ms();
                if(end-mark>=400){
                    avg=cost/count;fps=int(round(1000.*count/(end-mark)));
                    count=0;cost=0;mark=end;
                }
                fresh.fps=fps;fresh.cpu=avg;
                {
                    std::lock_guard<std::mutex> lock(m);
                    fresh.seq=latest.seq+1;latest=std::move(fresh);
                }
                cv.notify_one();
            }
        });
    }
    HRESULT get(Sample& out){
        std::unique_lock<std::mutex> lock(m);
        if(!cv.wait_for(lock,std::chrono::milliseconds(6),
            [&](){return latest.seq!=out.seq||FAILED(failure);}))return S_FALSE;
        if(FAILED(failure))return failure;
        out=latest;return S_OK;
    }
    ~FrameStream(){done=true;if(producer.joinable())producer.join();}
};
