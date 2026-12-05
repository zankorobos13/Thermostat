#pragma once
#include <stdint.h>
#include <math.h>

// Profile least squares: T = baseline + A*(1-exp(-(t-L)/tau)).
// One grid candidate per update; no blocking optimization loop.
class AutoTune {
public:
    enum Phase { Idle, Baseline, Heating, Done, Failed };
    Phase phase=Idle;
    const char* message="Не запущена";
    float kp=0,ki=0,kd=0,gain=0,tau=0,lag=0;
    bool active() const { return phase==Baseline || phase==Heating; }
    void cancel(const char* why) { if(active()){phase=Failed;message=why; fitting_=false;} }
    bool start(uint32_t now,float t,float limit,float power){
        if(active()||!isfinite(t)||!isfinite(limit)||!isfinite(power)||power<1||power>30||t>limit-8)return false;
        phase=Baseline;message="Стабилизация без нагрева"; start_=last_=now;
        low_=high_=base_=t;limit_=limit;power_=power;count_=0;fitting_=false;stable_=0;prevTau_=0;return true;
    }
    float update(uint32_t now,float t){
        if(!active())return 0;
        if(!isfinite(t)||t>=limit_){cancel("Достигнут предел теста");return 0;}
        if(phase==Baseline){
            if(t<low_)low_=t;if(t>high_)high_=t;
            if(high_-low_>0.4f){start_=now;low_=high_=t;}
            if(uint32_t(now-last_)>300000){cancel("Температура не стабилизировалась");return 0;}
            if(uint32_t(now-start_)>=60000){base_=(low_+high_)*0.5f;phase=Heating;message="Нагрев: сбор данных";start_=last_=lastFit_=now; samples_[0]=base_;times_[0]=0;count_=1;return power_;}
            return 0;
        }
        if(uint32_t(now-start_)>=1800000){cancel("За 30 минут модель не подтверждена");return 0;}
        if(uint32_t(now-last_)>=5000){last_=now;if(count_>=361){cancel("Переполнение истории");return 0;}samples_[count_]=t;times_[count_]=uint32_t(now-start_)*0.001f;++count_;}
        if(!fitting_ && count_>=61 && t-base_>=3 && uint32_t(now-lastFit_)>=60000){
            lastFit_=now;n_=count_;duration_=times_[n_-1];index_=0;pass_=0;best_=1e30f;fitting_=true;message="Нагрев: оценка модели";
        }
        if(fitting_)stepFit();
        return active()?power_:0;
    }
private:
    float samples_[361],times_[361],low_,high_,base_,limit_,power_;
    uint32_t start_,last_,lastFit_; unsigned count_=0,n_=0,index_=0,pass_=0,stable_=0;
    bool fitting_=false;
    float duration_,best_,bestA_,bestTau_,bestLag_,minA_,maxA_,minTau_,maxTau_,minLag_,maxLag_,prevTau_,prevA_,prevLag_;
    static constexpr unsigned NT=41, NL=31;
    void candidate(unsigned idx,float& a,float& tc,float& l,float& sse) const {
        // Logarithmic tau grid, 10 s to 7200 s; lag 0 to half the observed duration.
        tc=10.0f*expf(logf(720.0f)*float(idx%NT)/float(NT-1));
        l=0.5f*duration_*float(idx/NT)/float(NL-1);
        float xy=0,xx=0,yy=0;
        for(unsigned i=0;i<n_;++i){float x=times_[i]>l? -expm1f(-(times_[i]-l)/tc):0;float y=samples_[i]-base_;xy+=x*y;xx+=x*x;yy+=y*y;}
        a=xx>1e-8f?xy/xx:0;
        sse=a>0?fmaxf(0,yy-xy*a):1e30f;
    }
    void stepFit(){
        float a,tc,l,sse;candidate(index_,a,tc,l,sse);
        if(pass_==0){if(sse<best_){best_=sse;bestA_=a;bestTau_=tc;bestLag_=l;}}
        else {
            // Practical ambiguity envelope, not a statistical confidence interval.
            float tolerance=fmaxf(0.04f*n_,0.25f*best_);
            if(sse<=best_+tolerance){minA_=fminf(minA_,a);maxA_=fmaxf(maxA_,a);minTau_=fminf(minTau_,tc);maxTau_=fmaxf(maxTau_,tc);minLag_=fminf(minLag_,l);maxLag_=fmaxf(maxLag_,l);}
        }
        if(++index_<NT*NL)return;
        if(pass_==0){pass_=1;index_=0;minA_=maxA_=bestA_;minTau_=maxTau_=bestTau_;minLag_=maxLag_=bestLag_;return;}
        fitting_=false;
        float rise=samples_[n_-1]-base_;
        bool good=bestA_>=3 && rise>=3 && rise>=0.45f*bestA_ && bestTau_>10 && bestTau_<6000 && bestLag_<0.45f*duration_ &&
            sqrtf(best_/n_)<=fmaxf(0.25f,0.04f*rise) && maxA_<=1.5f*minA_ && maxTau_<=1.7f*minTau_ && maxLag_-minLag_<=fmaxf(15,0.15f*bestTau_);
        if(!good){stable_=0;message="Нагрев: пока недостаточно данных";return;}
        bool agrees=stable_>0 && fabsf(bestTau_-prevTau_)<=0.2f*prevTau_ && fabsf(bestA_-prevA_)<=0.15f*prevA_ && fabsf(bestLag_-prevLag_)<=fmaxf(10,0.1f*prevTau_);
        stable_=agrees?stable_+1:1;prevTau_=bestTau_;prevA_=bestA_;prevLag_=bestLag_;
        if(stable_<3){message="Нагрев: проверка устойчивости модели";return;}
        tau=bestTau_;lag=fmaxf(5,maxLag_);gain=bestA_/power_;
        float lambda=fmaxf(3*lag,0.5f*tau),ti=tau+0.5f*lag,td=tau*lag/(2*tau+lag);
        kp=ti/(gain*(lambda+0.5f*lag));ki=kp/ti;kd=kp*td;
        if(!isfinite(kp)||!isfinite(ki)||!isfinite(kd)||kp<=0||kp>100||ki>10||kd>1000){cancel("Коэффициенты вне диапазона");return;}
        phase=Done;message="Модель подтверждена; нагрев остановлен";
    }
};
