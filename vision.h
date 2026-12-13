#pragma once
#include <cmath>
#include <vector>
#include <array>
#include <algorithm>
#include <cstdint>
using namespace std;
struct P {
    double x=0,y=0;
    P operator+(P b)const{return {x+b.x,y+b.y};}
    P operator-(P b)const{return {x-b.x,y-b.y};}
    P operator*(double k)const{return {x*k,y*k};}
    double dot(P b)const{return x*b.x+y*b.y;}
    double len()const{return sqrt(dot(*this));}
};
struct Ball{P p;double r;};
using Balls=vector<Ball>;
struct Detector {
    vector<unsigned short> mask;
    vector<int> queue;
    Balls scan(const unsigned char* base,int w,int h,int pitch,bool packed=false){
        const int cols=packed?w:(w+3)/4,rows=packed?h:(h+3)/4;
        const int a=cols+2,b=rows+2;
        mask.assign(a*b,0);
        for(int y=0;y<h;y++){
            const auto row=base+size_t(y)*pitch;
            if(packed){
                auto dst=mask.data()+(y+1)*a+1;
                const auto src=reinterpret_cast<const uint32_t*>(row);
                for(int x=0;x<w;x++)dst[x]=static_cast<unsigned short>(src[x]);
            }else{
                auto dst=mask.data()+((y/4)+1)*a+1;
                for(int x=0;x<w;x++){
                    auto p=row+4*x;
                    int chroma=min(p[0],p[1])-int(p[2]);
                    if(chroma>50 && abs(int(p[0])-p[1])*4<=chroma)
                        dst[x/4]|=static_cast<unsigned short>(1u<<((y%4)*4+x%4));
                }
            }
        }
        if(packed){w*=4;h*=4;}
        Balls out;
        const int offsets[]={1,-1,a,-a,a+1,a-1,-a+1,-a-1};
        for(int i=a;i<(b-1)*a;i++){
            if(!mask[i])continue;
            queue.clear();int l=w,t=h,r=0,d=0;
            auto visit=[&](int n){
                unsigned bits=mask[n];mask[n]=0;
                int y=n/a,x=(n-y*a-1)*4;y=(y-1)*4;
                unsigned col=(bits|(bits>>4)|(bits>>8)|(bits>>12))&15;
                l=min(l,x+((col&1)?0:(col&2)?1:(col&4)?2:3));
                r=max(r,x+((col&8)?3:(col&4)?2:(col&2)?1:0));
                t=min(t,y+((bits&15)?0:(bits&255)?1:(bits&4095)?2:3));
                d=max(d,y+((bits&61440)?3:(bits&3840)?2:(bits&240)?1:0));
                queue.push_back(n);
            };
            visit(i);
            for(size_t k=0;k<queue.size();k++){
                int n=queue[k];
                for(int o:offsets)if(mask[n+o])visit(n+o);
            }
            // The extent informs click tolerance only. Even a single corner pixel qualifies.
            double x=(l+r)*.5,y=(t+d)*.5;
            out.push_back({{x-(w-1)*.5,y-(h-1)*.5},clamp((min(r-l,d-t)+1)*.5,2.,h*.06)});
        }
        return out;
    }
};
bool visibleSet(const Balls& v){return !v.empty();}
bool triple(const Balls& v){return v.size()==3&&visibleSet(v);}
Ball nearest(const Balls& v,P q={}){
    return *min_element(v.begin(),v.end(),[&](auto a,auto b){return (a.p-q).len()<(b.p-q).len();});
}
// Fit two distinct correspondences even when a third ball leaves or enters view.
P translation(const Balls& prev,const Balls& cur,double& residual,P expected){
    P best;residual=1e9;double score=1e12;
    if(prev.size()>4||cur.size()>4){auto a=nearest(prev);residual=0;return a.p-nearest(cur,a.p-expected).p;}
    if(prev.size()==1||cur.size()==1){
        for(auto a:prev)for(auto b:cur){
            P d=a.p-b.p;
            double cost=(d-expected).len();
            if(cost<score){score=cost;best=d;residual=0;}
        }
        return best;
    }
    for(size_t i=0;i<prev.size();++i)for(size_t j=i+1;j<prev.size();++j)
    for(size_t k=0;k<cur.size();++k)for(size_t l=0;l<cur.size();++l){
        if(k==l)continue;
        P a=prev[i].p-cur[k].p,b=prev[j].p-cur[l].p;
        P mean=(a+b)*.5;
        double e=(a-b).len()*.5;
        double cost=e+.20*(mean-expected).len();
        if(cost<score){score=cost;best=mean;residual=e;}
    }
    return best;
}
constexpr int normalHold=6,retryHold=8;
constexpr double clickZone=.76;
struct Action {int x=0,y=0;bool click=false;int holdMs=normalHold;};
// A single clock for initial clicks and retries, carried across hotkey releases.
struct ClickClock{
    static constexpr double rate=8.1;
    static constexpr double period=1000./rate+.02;
    double last=-1e6;
    double due()const{return last+period;}
    double delay(double now)const{return max(0.,due()-now);}
    void record(double actual){last=actual;}
};
struct Sweep {
    double lost=-1,seen=-1,due=0;
    int phase=0,frames=0,amount=0;
    int step(bool colored,double now,double gain){
        if(colored){
            lost=-1;frames=0;
            if(seen<0)seen=now;
            if(phase>0)phase=3;
            if(now-seen>=60)phase=0;
            return 0;
        }
        seen=-1;
        if(lost<0)lost=now;
        ++frames;
        if(phase==3||now-lost<45||frames<3||now<due)return 0;
        if(!phase)amount=gain>0?int(round(clamp(88./gain,2.,180.))):48;
        ++phase;due=now+16;
        return phase==2?-2*amount:amount;
    }
};
struct Rhythm {
    // Timestamps of visible changes are estimates only. No game data is read.
    double previous=-1e5,down=0,missed=0,gap=0,feedback=0;
    int repeated=0;
    void primary(double now){down=now;missed=0;}
    void retry(double now){
        missed=down-previous;down=now;
    }
    void changed(double now,int retries){
        double visible=clamp(now-down,4.,100.);
        feedback=feedback==0?visible:max(visible,feedback*.80+visible*.20);
        double dt=down-previous;
        if(!retries){
            repeated=max(0,repeated-1);
            gap=max(0.,min(gap-.5,dt-1));
        }else if(missed>0&&missed<142&&dt<=210){
            repeated=min(10,repeated+2);
            if(repeated>=3){
                if(retries>=2)gap=clamp(missed+min(7.,(dt-missed)*.35),0.,132.);
                else if(gap<=0)gap=min(132.,.5*(missed+dt));
                else gap=clamp(max(missed+4.,min(gap-.22,dt-1.)),0.,132.);
            }
        }
        previous=down;
    }
    bool due(double now,int retries)const{
        double wait=feedback==0?57.:clamp(feedback+6.,17.,110.);
        double deadline=down+wait;
        if(!retries&&repeated>=2)deadline=max(deadline,previous+gap);
        if(retries)deadline=max({deadline,down+26.,previous+126.});
        return now>=deadline;
    }
};
struct Controller {
    Rhythm rhythm;
    double gain=0,lastMove=-100,fireTime=-100,stableAt=0;
    int tries=0,probe=12;
    bool blocked=false,afterFire=false,waiting=false;
    Balls before,previous;
    P sent,retryPosition;
    int retries=0,confirmed=0,badFeedback=0,absentFrames=0;
    size_t clickedCount=0;
    double refreshEstimate=35;
    Balls survivors;

    bool preferSurvivor=false;
    Ball planned{};
    bool plannedValid=false;
    const wchar_t* reason=L"";
    Action halt(const wchar_t* why){blocked=true;reason=why;return {};}
    Action next(const Balls& v,double now,double earliest=-1e5){
        if(blocked)return {};
        if(v.empty()){
            previous.clear();plannedValid=false;
            confirmed=absentFrames=0;
            if(waiting&&now-lastMove>160){waiting=false;tries=0;}
            return {};
        }
        Ball target=nearest(v);


        double radius=target.r,dist=target.p.len();
        if(afterFire){
            if(dist<radius*.82){
                absentFrames=0;
                if(dist>radius*clickZone){
                    confirmed=0;
                    if(now-fireTime<20)return {};
                    // Recenter after drift without counting a refresh.
                    afterFire=false;previous.clear();tries=0;
                    return {};
                }
                if(!confirmed||(target.p-retryPosition).len()>max(4.,radius*.08)){
                    retryPosition=target.p;confirmed=1;
                }else ++confirmed;
                if(retries>=2&&now-fireTime>=350)
                    return halt(L"补点两次后球仍在中心，已停止。请确认本轮仍在进行。");
                if(retries<2&&confirmed>=3&&now>=earliest&&rhythm.due(now,retries)){
                    rhythm.retry(now);
                    ++retries;confirmed=0;fireTime=now;
                    return {0,0,true,retryHold};
                }
                return {};
            }
            // A briefly missing region is not evidence that an earlier click took effect.
            if(v.size()<3&&now-rhythm.down<clamp(rhythm.feedback+2.,14.,65.))return {};
            if(v.size()<clickedCount&&now-fireTime<clamp(refreshEstimate*1.5,28.,85.))return {};
            if(v.size()<3&&++absentFrames<2)return {};
            rhythm.changed(now,retries);
            if(!retries)refreshEstimate=.7*refreshEstimate+.3*clamp(now-fireTime,3.,100.);
            afterFire=false;previous.clear();tries=0;retries=0;confirmed=absentFrames=0;++changes;
        }
        // Fresh and already on the colored area: no stability frame or motion delay.
        const bool aligned=dist<=radius*clickZone;
        if(!aligned&&waiting&&now-lastMove<7)return {};
        if(!aligned&&preferSurvivor&&survivors.size()==1){
            auto old=survivors.front();
            auto matched=nearest(v,old.p);
            if((old.p-matched.p).len()<=old.r*.6){
                target=matched;radius=target.r;dist=target.p.len();
            }else preferSurvivor=false;
        }
        if(!aligned&&(!plannedValid||previous.empty()||(planned.p-target.p).len()>max(4.,radius*.07))){
            stableAt=now;previous=v;planned=target;plannedValid=true;return {};
        }
        previous=v;planned=target;
        if(!aligned&&now-stableAt<2.0)return {};
        if(waiting){
            if(!aligned&&before.size()>v.size()&&now-stableAt<10)return {};
            // Never infer a large shift from a different pair while the old pair is still present.
            if((!aligned||before.size()<v.size())&&now-lastMove<23&&before.size()<=4){
                int unmoved=0;
                for(auto b:before)if((nearest(v,b.p).p-b.p).len()<3.5)++unmoved;
                if(unmoved>=int(min({size_t(2),before.size(),v.size()})))return {};
            }
            double error;P delta=translation(before,v,error,sent*gain);
            double n=sent.len(),m=delta.len(),proj=sent.dot(delta)/n;
            if(!aligned&&m<3.5&&now-lastMove<23)return {};
            waiting=false;
            if(m>=3.5){
                double g=proj/n;
                if(proj<.68*m||error>max(radius*.6,m*.65)||g<.015||g>60){
                    // A changed peripheral ball invalidates calibration, not a stable centered ball.
                    if(!aligned){
                        if(++badFeedback>2)return halt(L"连续三次移动方向异常，已停止。请检查鼠标设置。");
                        previous.clear();gain=0;probe=12;return {};
                    }
                }else{
                    badFeedback=0;
                    gain=gain==0?g:(.65*gain+.35*clamp(g,gain*.55,gain*1.8));
                }
            }else if(gain==0){
                if(probe>=96&&!aligned)return halt(L"连续移动后画面没有响应，已停止。");
                probe=min(probe*2,96);
            }
        }
        if(aligned){
            if(now<earliest)return {};
            rhythm.primary(now);
            clickedCount=v.size();
            survivors.clear();
            preferSurvivor=v.size()==2;
            if(preferSurvivor)for(auto b:v)if(b.p.len()>b.r)survivors.push_back(b);
            fireTime=now;afterFire=true;previous.clear();badFeedback=0;confirmed=0;return {0,0,true};
        }
        if(++tries>14)return halt(L"多次移动未对准，已停止。请松开 F8 再试。");
        double counts=gain>0?clamp((dist-radius*.10)*.94/gain,1.,1500.):probe;
        P step=target.p*(counts/dist);
        if(preferSurvivor){
            if(gain>0)survivors[0].p=target.p-step*gain;
            else preferSurvivor=false;
        }
        int dx=int(round(step.x)),dy=int(round(step.y));
        sent={double(dx),double(dy)};before=v;previous.clear();lastMove=now;waiting=true;
        return {dx,dy,false};
    }
    int changes=0;
};
