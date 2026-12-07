#ifndef ARES_H
#define ARES_H

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define ARES_TAPS 64

struct ARes {
    int in_rate, out_rate, ch, phases, step, phase, skip;
    float *taps;
    short hist[(ARES_TAPS - 1) * 2];
};

static inline int ares_gcd(int a, int b){ while(b){ const int t = a % b; a = b; b = t; } return a; }
static inline double ares_bessel(double x){
    double sum = 1.0, term = 1.0;
    for(int k = 1; k < 64; k++){ term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; if(term < sum * 1e-17) break; }
    return sum;
}
static inline void ares_free(ARes *a){ free(a->taps); memset(a, 0, sizeof *a); }
static inline int ares_init(ARes *a, int in_rate, int out_rate, int ch){
    ares_free(a);
    if(in_rate <= 0 || out_rate <= 0 || (ch != 1 && ch != 2)) return -1;
    const int g = ares_gcd(in_rate, out_rate);
    a->in_rate = in_rate; a->out_rate = out_rate; a->ch = ch;
    a->phases = out_rate / g; a->step = in_rate / g;
    if(in_rate == out_rate) return 0;
    a->taps = (float *)malloc(sizeof(float) * a->phases * ARES_TAPS);
    if(!a->taps){ memset(a, 0, sizeof *a); return -1; }
    const double pi = 3.14159265358979323846, beta = 9.2, cut = out_rate < in_rate ? (double)out_rate / in_rate : 1.0;
    const double norm = ares_bessel(beta);
    for(int p = 0; p < a->phases; p++){
        float *h = a->taps + p * ARES_TAPS;
        const double frac = (double)p / a->phases;
        double sum = 0.0, v[ARES_TAPS];
        for(int j = 0; j < ARES_TAPS; j++){
            const double d = j - (ARES_TAPS / 2 - 1) - frac, x = d * cut * pi;
            const double r = d / (ARES_TAPS / 2);
            const double w = r > -1.0 && r < 1.0 ? ares_bessel(beta * sqrt(1.0 - r * r)) / norm : 0.0;
            v[j] = (x > -1e-9 && x < 1e-9 ? 1.0 : sin(x) / x) * cut * w;
            sum += v[j];
        }
        for(int j = 0; j < ARES_TAPS; j++) h[j] = (float)(v[j] / sum);
    }
    return 0;
}
static inline int ares_max_out(const ARes *a, int in_frames){
    if(a->in_rate == a->out_rate) return in_frames;
    return (int)((long long)in_frames * a->phases / a->step) + 2;
}
static inline short ares_sat(float v){
    v += v >= 0.0f ? 0.5f : -0.5f;
    return v > 32767.0f ? (short)32767 : v < -32768.0f ? (short)-32768 : (short)v;
}
static inline short ares_at(const ARes *a, const short *in, int frame, int c){
    const int n = ARES_TAPS - 1;
    if(frame < n) return a->hist[frame * 2 + c];
    return a->ch == 2 ? in[(frame - n) * 2 + c] : in[frame - n];
}
static inline int ares_run(ARes *a, const short *in, int in_frames, short *out){
    if(in_frames <= 0) return 0;
    if(a->in_rate == a->out_rate){
        if(a->ch == 2) memcpy(out, in, (size_t)in_frames * 4);
        else for(int i = 0; i < in_frames; i++) out[i * 2] = out[i * 2 + 1] = in[i];
        return in_frames;
    }
    const int n = ARES_TAPS - 1;
    int made = 0, w = a->skip;
    while(w < in_frames){
        const float *h = a->taps + a->phase * ARES_TAPS;
        float l = 0.0f, r = 0.0f;
        if(w >= n && a->ch == 2){
            const short *s = in + (w - n) * 2;
            for(int j = 0; j < ARES_TAPS; j++){ l += h[j] * s[j * 2]; r += h[j] * s[j * 2 + 1]; }
        } else {
            for(int j = 0; j < ARES_TAPS; j++){ l += h[j] * ares_at(a, in, w + j, 0); r += h[j] * ares_at(a, in, w + j, 1); }
        }
        out[made * 2] = ares_sat(l); out[made * 2 + 1] = ares_sat(r); made++;
        a->phase += a->step;
        w += a->phase / a->phases;
        a->phase %= a->phases;
    }
    a->skip = w - in_frames;
    short keep[(ARES_TAPS - 1) * 2];
    for(int i = 0; i < n; i++){ const int f = in_frames + i; keep[i * 2] = ares_at(a, in, f, 0); keep[i * 2 + 1] = ares_at(a, in, f, 1); }
    memcpy(a->hist, keep, sizeof keep);
    return made;
}

#endif
