#ifndef ARES_H
#define ARES_H

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <emmintrin.h>

#define ARES_TAPS 64

struct ARes {
    int in_rate, out_rate, ch, phases, step, phase, skip, cap;
    float *taps, *work;
    float hist[(ARES_TAPS - 1) * 2];
};

static inline int ares_gcd(int a, int b){ while(b){ const int t = a % b; a = b; b = t; } return a; }
static inline double ares_bessel(double x){
    double sum = 1.0, term = 1.0;
    for(int k = 1; k < 64; k++){ term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; if(term < sum * 1e-17) break; }
    return sum;
}
static inline void ares_free(ARes *a){ free(a->taps); free(a->work); memset(a, 0, sizeof *a); }
static inline int ares_init(ARes *a, int in_rate, int out_rate, int ch){
    ares_free(a);
    if(in_rate <= 0 || out_rate <= 0 || (ch != 1 && ch != 2)) return -1;
    const int g = ares_gcd(in_rate, out_rate);
    a->in_rate = in_rate; a->out_rate = out_rate; a->ch = ch;
    a->phases = out_rate / g; a->step = in_rate / g;
    if(in_rate == out_rate) return 0;
    a->taps = (float *)malloc(sizeof(float) * a->phases * ARES_TAPS * 2);
    if(!a->taps){ memset(a, 0, sizeof *a); return -1; }
    const double pi = 3.14159265358979323846, beta = 9.2, cut = out_rate < in_rate ? (double)out_rate / in_rate : 1.0;
    const double norm = ares_bessel(beta);
    for(int p = 0; p < a->phases; p++){
        float *h = a->taps + p * ARES_TAPS * 2;
        const double frac = (double)p / a->phases;
        double sum = 0.0, v[ARES_TAPS];
        for(int j = 0; j < ARES_TAPS; j++){
            const double d = j - (ARES_TAPS / 2 - 1) - frac, x = d * cut * pi;
            const double r = d / (ARES_TAPS / 2);
            const double w = r > -1.0 && r < 1.0 ? ares_bessel(beta * sqrt(1.0 - r * r)) / norm : 0.0;
            v[j] = (x > -1e-9 && x < 1e-9 ? 1.0 : sin(x) / x) * cut * w;
            sum += v[j];
        }
        for(int j = 0; j < ARES_TAPS; j++) h[j * 2] = h[j * 2 + 1] = (float)(v[j] / sum);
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
static inline int ares_run(ARes *a, const short *in, int in_frames, short *out){
    if(in_frames <= 0) return 0;
    if(a->in_rate == a->out_rate){
        if(a->ch == 2) memcpy(out, in, (size_t)in_frames * 4);
        else for(int i = 0; i < in_frames; i++) out[i * 2] = out[i * 2 + 1] = in[i];
        return in_frames;
    }
    const int n = ARES_TAPS - 1, total = n + in_frames;
    if(total > a->cap){
        float *nw = (float *)realloc(a->work, sizeof(float) * (size_t)total * 2);
        if(!nw) return 0;
        a->work = nw; a->cap = total;
    }
    float *f = a->work;
    memcpy(f, a->hist, sizeof a->hist);
    if(a->ch == 2) for(int i = 0; i < in_frames * 2; i++) f[n * 2 + i] = (float)in[i];
    else for(int i = 0; i < in_frames; i++) f[(n + i) * 2] = f[(n + i) * 2 + 1] = (float)in[i];
    int made = 0, w = a->skip;
    while(w < in_frames){
        const float *h = a->taps + a->phase * ARES_TAPS * 2, *s = f + w * 2;
        __m128 acc = _mm_setzero_ps();
        for(int j = 0; j < ARES_TAPS * 2; j += 4) acc = _mm_add_ps(acc, _mm_mul_ps(_mm_loadu_ps(s + j), _mm_loadu_ps(h + j)));
        float lr[4]; _mm_storeu_ps(lr, acc);
        out[made * 2] = ares_sat(lr[0] + lr[2]); out[made * 2 + 1] = ares_sat(lr[1] + lr[3]); made++;
        a->phase += a->step;
        w += a->phase / a->phases;
        a->phase %= a->phases;
    }
    a->skip = w - in_frames;
    memmove(a->hist, f + in_frames * 2, sizeof a->hist);
    return made;
}

#endif
