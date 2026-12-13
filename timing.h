#pragma once
// Keep short waits independent of coarse system timer resolution when the panel is covered.
struct InputTimer{
    HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                      TIMER_MODIFY_STATE|SYNCHRONIZE);
    ~InputTimer(){if(timer)CloseHandle(timer);}
    void tick(double delay=1.0){
        LARGE_INTEGER due;due.QuadPart=-1-static_cast<LONGLONG>(delay*10000);
        if(timer&&SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE)){
            WaitForSingleObject(timer,5);
        }else Sleep(1);
    }
    template<class Time, class Continue>bool until(double deadline,Time clockFn,Continue keep){
        while(true){
            double left=deadline-clockFn();
            if(left<=0)return keep();
            if(!keep())return false;
            if(left>1.2)tick(left-.85);
            else YieldProcessor();
        }
    }
};
