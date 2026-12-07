#ifndef AEC_H
#define AEC_H

#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
#include "speexdsp/speex/speex_echo.h"
#include "speexdsp/speex/speex_preprocess.h"
}

#define AEC_RATE 16000
#define AEC_FRAME 160
#define AEC_TAPS 2048
#define AEC_RING 32768
#define AEC_ENVDIV 8
#define AEC_ENVRING 4096
#define AEC_MAXLAG 8000
#define AEC_WINDOW 1000
#define AEC_EVERY 500
#define AEC_LEAD 96
#define AEC_MINLEVEL 40.0

struct AEC {
    pthread_mutex_t m;
    SpeexEchoState *echo;
    SpeexPreprocessState *pre;
    short ring[AEC_RING];
    float renv[AEC_ENVRING], menv[AEC_ENVRING];
    unsigned long wc, rj;
    float racc;
    int rn;
    unsigned long mc, mj;
    float macc;
    int mn;
    unsigned long base;
    int started, lag, locked, lost, cand, candn;
    unsigned long since;
    double peak;
    int pend;
    short mic[AEC_FRAME];
};

static inline void aec_clear(AEC *a){
    memset(a->ring, 0, sizeof a->ring);
    memset(a->renv, 0, sizeof a->renv);
    memset(a->menv, 0, sizeof a->menv);
    a->wc = a->rj = a->mc = a->mj = a->base = a->since = 0;
    a->racc = a->macc = 0.0f;
    a->rn = a->mn = a->pend = 0;
    a->started = a->locked = a->lost = a->cand = a->candn = 0;
    a->lag = 1600;
    a->peak = 0.0;
}

static inline int aec_make_pre(AEC *a){
    a->pre = speex_preprocess_state_init(AEC_FRAME, AEC_RATE);
    if(!a->pre) return -1;
    speex_preprocess_ctl(a->pre, SPEEX_PREPROCESS_SET_ECHO_STATE, a->echo);
    int sup = -40, supa = -25;
    speex_preprocess_ctl(a->pre, SPEEX_PREPROCESS_SET_ECHO_SUPPRESS, &sup);
    speex_preprocess_ctl(a->pre, SPEEX_PREPROCESS_SET_ECHO_SUPPRESS_ACTIVE, &supa);
    return 0;
}

static inline int aec_init(AEC *a){
    memset(a, 0, sizeof *a);
    pthread_mutex_init(&a->m, NULL);
    a->echo = speex_echo_state_init(AEC_FRAME, AEC_TAPS);
    if(!a->echo) return -1;
    int rate = AEC_RATE;
    speex_echo_ctl(a->echo, SPEEX_ECHO_SET_SAMPLING_RATE, &rate);
    if(aec_make_pre(a) != 0) return -1;
    aec_clear(a);
    return 0;
}

static inline void aec_free(AEC *a){
    if(a->echo) speex_echo_state_destroy(a->echo);
    if(a->pre) speex_preprocess_state_destroy(a->pre);
    pthread_mutex_destroy(&a->m);
    a->echo = 0; a->pre = 0;
}

static inline void aec_restart(AEC *a){
    pthread_mutex_lock(&a->m);
    speex_echo_state_reset(a->echo);
    speex_preprocess_state_destroy(a->pre);
    a->pre = 0;
    aec_make_pre(a);
    aec_clear(a);
    pthread_mutex_unlock(&a->m);
}

static inline void aec_ref(AEC *a, const short *x, int n){
    pthread_mutex_lock(&a->m);
    for(int i = 0; i < n; i++){
        a->ring[a->wc & (AEC_RING - 1)] = x[i];
        a->wc++;
        a->racc += (float)(x[i] < 0 ? -x[i] : x[i]);
        if(++a->rn == AEC_ENVDIV){
            a->renv[a->rj & (AEC_ENVRING - 1)] = a->racc / AEC_ENVDIV;
            a->rj++; a->racc = 0.0f; a->rn = 0;
        }
    }
    pthread_mutex_unlock(&a->m);
}

static inline void aec_find_lag(AEC *a){
    const int w = AEC_WINDOW;
    if(a->mj < (unsigned long)w + 64) return;
    const unsigned long m0 = a->mj - w - 64;
    const long r0 = (long)(a->base / AEC_ENVDIV) + (long)m0;
    if(r0 < 8) return;
    const int maxl = r0 < AEC_MAXLAG / AEC_ENVDIV ? (int)r0 : AEC_MAXLAG / AEC_ENVDIV;
    if((long)a->rj < r0 + w) return;
    static double mv[AEC_WINDOW], rv[AEC_WINDOW + AEC_MAXLAG / AEC_ENVDIV + 1];
    double mm = 0.0;
    for(int i = 0; i < w; i++){ mv[i] = a->menv[(m0 + i) & (AEC_ENVRING - 1)]; mm += mv[i]; }
    mm /= w;
    double mn = 0.0;
    for(int i = 0; i < w; i++){ mv[i] -= mm; mn += mv[i] * mv[i]; }
    const int rl = w + maxl;
    double rm = 0.0;
    for(int i = 0; i < rl; i++){ rv[i] = a->renv[(unsigned long)(r0 - maxl + i) & (AEC_ENVRING - 1)]; rm += rv[i]; }
    rm /= rl;
    for(int i = 0; i < rl; i++) rv[i] -= rm;
    if(mn < 1e-3) return;
    double best = 0.0, cur = 0.0; int bestl = -1;
    const int curl = a->locked ? a->lag / AEC_ENVDIV : -1;
    for(int l = 0; l <= maxl; l++){
        const double *r = rv + (maxl - l);
        double c = 0.0, rn = 0.0;
        for(int i = 0; i < w; i++){ c += mv[i] * r[i]; rn += r[i] * r[i]; }
        if(rn < 1e-3) continue;
        const double v = c / sqrt(mn * rn);
        if(v > best){ best = v; bestl = l; }
        if(l == curl) cur = v;
    }
    if(bestl < 0 || best < 0.5) return;
    a->peak = best;
    if(a->locked && (best < 0.6 || best < cur + 0.25)){ a->candn = 0; return; }
    if(!a->locked){ a->lag = bestl * AEC_ENVDIV; a->locked = 1; a->candn = 0; return; }
    if(abs(bestl - a->lag / AEC_ENVDIV) <= 2){ a->candn = 0; return; }
    if(abs(bestl - a->cand) <= 1) a->candn++; else { a->cand = bestl; a->candn = 1; }
    if(a->candn >= 3){
        speex_echo_state_reset(a->echo);
        a->lag = bestl * AEC_ENVDIV; a->candn = 0;
    }
}

static inline void aec_frame(AEC *a, const short *mic, short *out){
    short far[AEC_FRAME];
    pthread_mutex_lock(&a->m);
    if(!a->started){ a->base = a->wc; a->started = 1; }
    const long d = (long)a->base + (long)a->mc - (long)(a->lag > AEC_LEAD ? a->lag - AEC_LEAD : 0);
    for(int i = 0; i < AEC_FRAME; i++){
        const long idx = d + i;
        far[i] = (idx >= 0 && (unsigned long)idx < a->wc && (unsigned long)idx + AEC_RING > a->wc) ? a->ring[(unsigned long)idx & (AEC_RING - 1)] : 0;
    }
    for(int i = 0; i < AEC_FRAME; i++){
        a->macc += (float)(mic[i] < 0 ? -mic[i] : mic[i]);
        if(++a->mn == AEC_ENVDIV){
            a->menv[a->mj & (AEC_ENVRING - 1)] = a->macc / AEC_ENVDIV;
            a->mj++; a->macc = 0.0f; a->mn = 0;
        }
    }
    a->mc += AEC_FRAME;
    a->since += AEC_FRAME;
    if(a->since >= (unsigned long)AEC_EVERY * AEC_ENVDIV){ a->since = 0; aec_find_lag(a); }
    pthread_mutex_unlock(&a->m);
    speex_echo_cancellation(a->echo, mic, far, out);
    speex_preprocess_run(a->pre, out);
}

static inline int aec_run(AEC *a, const short *in, int n, short *out){
    int made = 0;
    while(n > 0){
        const int room = AEC_FRAME - a->pend;
        const int take = n < room ? n : room;
        memcpy(a->mic + a->pend, in, (size_t)take * 2);
        a->pend += take; in += take; n -= take;
        if(a->pend == AEC_FRAME){
            aec_frame(a, a->mic, out + made);
            made += AEC_FRAME; a->pend = 0;
        }
    }
    return made;
}

#endif
