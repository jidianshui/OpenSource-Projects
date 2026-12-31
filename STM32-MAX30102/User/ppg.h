#ifndef PPG_H
#define PPG_H
#include <stdint.h>

/* 100 conversions/s, four-sample hardware averaging -> 25 FIFO frames/s.
 * Single translation unit for the existing Keil target. */
#define N_RAW 150
#define N_AC (N_RAW - 20)
static uint32_t red_buf[N_RAW], ir_buf[N_RAW];
static int32_t ac[N_AC];
static float score[40];
static unsigned used, contact, beats, oxygen, evaluated, settle;
static int32_t wave[128], baseline;
static unsigned wave_at;
static volatile uint32_t raw_ir, raw_red;

static const char *quality;
static unsigned ratio_milli, periodicity, coherence;
static int32_t red_ac[N_AC];
static uint8_t usable[N_AC];

static void reset_window(void)
{
    unsigned i;
    used = beats = oxygen = evaluated = wave_at = 0;
    quality="SAMPLING";
    ratio_milli=periodicity=coherence=0;
    baseline = 0;
    for (i=0; i<128; ++i) wave[i]=0;
}

static int32_t filtered(const uint32_t *p)
{
    unsigned j;
    uint32_t sum=0;
    for (j=0; j<21; ++j) sum+=p[j];
    return (int32_t)((p[9]+p[10]+p[11])/3) - (int32_t)(sum/21);
}

/* Five blocks of 26 samples. Allow one brief, older disturbance.
 * A disturbed latest block must not produce a new reading. */
#define BLOCK 26
static int64_t median_energy(const int64_t *energy)
{
    int64_t t[5],v;
    unsigned i,j;
    for(i=0;i<5;++i) {
        v=energy[i];
        for(j=i;j && t[j-1]>v;--j) t[j]=t[j-1];
        t[j]=v;
    }
    return t[2];
}

static void estimate(void)
{
    static int64_t ir_e[5],red_e[5];
    unsigned i,lag,peak=0,k,count=0,pairs;
    uint32_t dc_r=0,dc_i=0;
    int64_t rr=0,ii=0,ri=0,aa,bb,ab,limit_i,limit_r;
    int32_t r,v;
    float best=0,period,ratio,sat,power_r,power_i,corr;
    oxygen=beats=ratio_milli=periodicity=coherence=0;
    quality="WEAK IR";
    for(k=0;k<5;++k) ir_e[k]=red_e[k]=0;
    for(i=0;i<N_AC;++i) {
        r=red_ac[i]=filtered(red_buf+i);
        v=ac[i]=filtered(ir_buf+i);
        ir_e[i/BLOCK]+=(int64_t)v*v;
        red_e[i/BLOCK]+=(int64_t)r*r;
    }
    limit_i=9*median_energy(ir_e);
    limit_r=9*median_energy(red_e);
    for(i=0;i<N_AC;++i) {
        k=i/BLOCK;
        usable[i]=(ir_e[k]<=limit_i);
        if(!usable[i]) continue;
        dc_i+=ir_buf[i+10];
        ii+=(int64_t)ac[i]*ac[i];
        ++count;
    }
    if(count<4*BLOCK || !usable[N_AC-1]) { quality="MOTION"; return; }
    dc_i/=count;
    if(dc_i<20000) return;
    power_i=(float)ii/count/dc_i/dc_i;
    if(power_i<0.00000009f) return;
    if(power_i>0.0025f) { quality="MOTION"; return; }

    /* Determine HR from IR alone. Never reuse the preceding estimate. */
    quality="LOW PULSE";
    for(lag=7;lag<=39;++lag) {
        aa=bb=ab=0; pairs=0;
        for(i=lag;i<N_AC;++i) {
            if(!usable[i] || !usable[i-lag]) continue;
            v=ac[i]; r=ac[i-lag];
            aa+=(int64_t)v*v; bb+=(int64_t)r*r; ab+=(int64_t)v*r;
            ++pairs;
        }
        score[lag]=(pairs>=45 && aa+bb>0) ? 2.0f*(float)ab/(float)(aa+bb) : 0;
    }
    for(lag=8;lag<=38;++lag) {
        if(score[lag]>=score[lag-1] && score[lag]>score[lag+1] &&
           (score[lag]>best+0.08f || (best<0.55f && score[lag]>best))) {
            peak=lag; best=score[lag];
        }
    }
    periodicity=(unsigned)(100*best+0.5f);
    if(!peak || best<0.55f) return;
    period=peak+0.5f*(score[peak-1]-score[peak+1])/
        (score[peak-1]-2*best+score[peak+1]);
    beats=(unsigned)(1500.0f/period+0.5f);
    if(beats<40 || beats>185) { beats=0; quality="HR RANGE"; return; }

    /* Use matched samples for the RED/IR ratio. */
    quality="RED NOISE";
    dc_i=0; ii=0; count=0;
    for(i=0;i<N_AC;++i) {
        if(!usable[i] || red_e[i/BLOCK]>limit_r) continue;
        dc_r+=red_buf[i+10]; dc_i+=ir_buf[i+10];
        r=red_ac[i]; v=ac[i];
        rr+=(int64_t)r*r; ii+=(int64_t)v*v; ri+=(int64_t)r*v;
        ++count;
    }
    if(count<4*BLOCK || red_e[4]>limit_r) return;
    dc_r/=count; dc_i/=count;
    if(dc_r<2000 || !dc_i || !ii) return;
    power_i=(float)ii/count/dc_i/dc_i;
    power_r=(float)rr/count/dc_r/dc_r;
    if(power_i<0.00000009f || power_i>0.0025f ||
       power_r<0.00000001f || power_r>0.0025f) return;
    quality="LOW CORR";
    if(ri<=0) return;
    corr=(float)ri*ri/((float)rr*ii);
    coherence=(unsigned)(100*corr+0.5f);
    if(corr<0.64f) return;

    /* Local demo polynomial; uncalibrated estimate. */
    quality="O2 RANGE";
    ratio=1.0f;
    for(i=0;i<12;++i) ratio=0.5f*(ratio+power_r/power_i/ratio);
    ratio_milli=(unsigned)(ratio*1000+0.5f);
    if(ratio<0.35f || ratio>1.14f) return;
    sat=94.845f+ratio*(30.354f-45.060f*ratio);
    if(sat<70.0f || sat>100.0f) return;
    oxygen=(unsigned)(sat+0.5f);
    quality="TRACKING";
}

static void sample(uint32_t red, uint32_t ir)
{
    unsigned i;
    raw_red=red; raw_ir=ir;
    if(ir<20000 || ir>=260000 || red>=260000 || red<2000) {
        if(contact) reset_window();
        contact=0; settle=0;
        return;
    }
    if(!contact) {
        if(ir<50000) { settle=0; return; }
        if(++settle<15) return;
        contact=1;
        baseline=(int32_t)ir;
    }
    baseline+=((int32_t)ir-baseline)/12;
    wave[wave_at]=baseline-(int32_t)ir;
    wave_at=(wave_at+1)%128;
    red_buf[used]=red; ir_buf[used]=ir;
    ++used;
    if(used==N_RAW) {
        estimate();
        evaluated=1;
        for(i=0;i<N_RAW-25;++i) {
            red_buf[i]=red_buf[i+25]; ir_buf[i]=ir_buf[i+25];
        }
        used=N_RAW-25;
    }
}
#endif
