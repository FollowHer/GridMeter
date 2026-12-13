#define NOMINMAX
#include <windows.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include "capture.h"
#include "timing.h"
#include "records.h"
#include "vision.h"

void verify(const std::vector<double>& stamps){
    assert(stamps.size()>2);
    double d=1e9;int limit=0,peak10=0;
    for(size_t i=0,first=0,start10=0;i<stamps.size();++i){
        if(i)d=min(d,stamps[i]-stamps[i-1]);
        while(stamps[i]-stamps[first]>=1000.)++first;
        limit=max(limit,int(i-first+1));
        while(stamps[i]-stamps[start10]>=10000.)++start10;
        peak10=max(peak10,int(i-start10+1));
    }
    printf("events=%zu min=%.6f ms peak_1s=%d peak_10s=%d avg=%.4f/s\n",stamps.size(),d,limit,peak10,1000*(stamps.size()-1)/(stamps.back()-stamps.front()));
    fflush(stdout);
    assert(d>=1000./8.1&&limit<=9&&peak10<=81&&stamps.size()<=486);
}
int main(int argc,char** argv){
    if(argc==2&&strcmp(argv[1],"records")==0){
        auto s=localResults();
        int n=WideCharToMultiByte(CP_UTF8,0,s.c_str(),-1,nullptr,0,nullptr,nullptr);
        std::string u(n,'\0');WideCharToMultiByte(CP_UTF8,0,s.c_str(),-1,u.data(),n,nullptr,nullptr);
        puts(u.c_str());return 0;
    }
    for(double fps:{60.,144.,230.,280.,500.}){
        ClickClock gate;Controller c;std::vector<double> times;
        int count=0,retries=0;
        for(double t=0;t<60000;t+=1000./fps){
            if(t>=21000&&t<21750)continue;
            if(t>=18000&&t<18000+1000./fps)c=Controller{};
            Balls v={{{0,0},50},{{250,130},50},{{-150,0},50}};
            if(c.afterFire&&count%4!=1&&t-c.fireTime>18)v.front().p={130,0};
            auto a=c.next(v,t,gate.due()-5.5);
            if(!a.click)continue;
            double press=max(t,gate.due());if(press>=60000)break;
            gate.record(press);times.push_back(press);count++;retries+=a.holdMs==retryHold;
            c.rhythm.down=press;c.fireTime=press+a.holdMs;
        }
        printf("mock %.0f fps retries=%d ",fps,retries);verify(times);assert(retries>0);
    }
    if(argc==2&&strcmp(argv[1],"clock")==0){
        std::vector<double> stamps;ClickClock clock;InputTimer timer;
        double begin=ms();
        while(ms()-begin<60000.){
            if(!timer.until(min(begin+60000.,clock.due()),ms,[](){return true;}))break;
            double now=ms();if(now>=begin+60000.)break;
            stamps.push_back(now);clock.record(now);
        }
        printf("wall clock only, no mouse events: ");verify(stamps);
    }
}
