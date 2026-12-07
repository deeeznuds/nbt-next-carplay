#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "../aec.h"

static int fails = 0;
#define CHECK(c, msg) do{ if(!(c)){ printf("FAIL: %s\n", msg); fails++; } else printf("ok: %s\n", msg); }while(0)

static unsigned rs = 12345;
static double rnd(void){ rs = rs * 1664525u + 1013904223u; return ((rs >> 8) & 0xffff) / 32768.0 - 1.0; }

struct Voice { double lp1, lp2, env; int left; int on; double ph, f0; };
static double voice(Voice *v, int active, double level){
    if(--v->left <= 0){ v->on = active ? (rnd() > -0.2) : 0; v->left = 800 + (int)((rnd() + 1.0) * 2400); }
    const double target = (active && v->on) ? 1.0 : 0.0;
    v->env += (target - v->env) * 0.004;
    v->ph += v->f0 / 16000.0;
    double n = rnd() * 0.15;
    if(v->ph >= 1.0){ v->ph -= 1.0; n += 4.0; }
    v->lp1 += (n - v->lp1) * 0.25;
    v->lp2 += (v->lp1 - v->lp2) * 0.4;
    return v->lp2 * v->env * level * 6000.0;
}

struct Run { double far_only_in, far_only_out, near_in_err, near_out_err; double ref_pow, out_pow; };

static Run scenario(int delay, double gain, int seconds, int echo_tail, int use_aec, double near_level){
    static AEC aec;
    aec_init(&aec);
    const int total = seconds * AEC_RATE;
    short *far = (short *)calloc(total, 2), *mic = (short *)calloc(total, 2), *near = (short *)calloc(total, 2), *out = (short *)calloc(total, 2);
    Voice vf = {0, 0, 0, 1, 0, 0, 113.0}, vn = {0, 0, 0, 1, 0, 0, 187.0};
    for(int i = 0; i < total; i++){
        far[i] = (short)voice(&vf, 1, 1.0);
        near[i] = (short)voice(&vn, i > total / 2, near_level);
    }
    double ir[2400];
    for(int i = 0; i < echo_tail; i++) ir[i] = (rnd() * 0.5 + (i < 40 ? 1.0 : 0.0)) * exp(-i / (echo_tail / 5.0));
    for(int i = 0; i < total; i++){
        double e = 0.0;
        for(int k = 0; k < echo_tail; k += 4){ const int j = i - delay - k; if(j >= 0) e += ir[k] * far[j]; }
        double v = e * gain * 0.25 + near[i] + rnd() * 4.0;
        mic[i] = (short)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    int made = 0;
    const int chunk = 320;
    for(int i = 0; i + chunk <= total; i += chunk){
        aec_ref(&aec, far + i, chunk);
        if(use_aec) made += aec_run(&aec, mic + i, chunk, out + made);
        else { memcpy(out + made, mic + i, chunk * 2); made += chunk; }
    }
    Run r; memset(&r, 0, sizeof r);
    const int a0 = 3 * AEC_RATE, a1 = total / 2;
    double pin = 0, pout = 0;
    for(int i = a0; i < a1; i++){ pin += (double)mic[i] * mic[i]; pout += (double)out[i] * out[i]; }
    r.far_only_in = pin / (a1 - a0); r.far_only_out = pout / (a1 - a0);
    double ee = 0, en = 0, ne = 0, cc = 0;
    for(int i = a1 + 2 * AEC_RATE; i + AEC_FRAME < total; i++){ const double o = out[i + AEC_FRAME]; const double d = o - near[i]; ee += d * d; cc += o * near[i]; en += (double)near[i] * near[i]; ne += o * o; }
    r.near_out_err = cc / sqrt((en > 1 ? en : 1) * (ne > 1 ? ne : 1)); r.near_in_err = en; r.out_pow = ne;
    printf("   lag found %d (true %d), peak %.2f, locked %d\n", aec.lag, delay, aec.peak, aec.locked);
    aec_free(&aec);
    free(far); free(mic); free(near); free(out);
    return r;
}

int main(void){
    {
        Run r = scenario(1900, 1.0, 14, 800, 1, 1.0);
        const double erle = 10.0 * log10((r.far_only_in + 1) / (r.far_only_out + 1));
        printf("far end only: echo power in %.0f out %.0f, reduction %.1f dB\n", r.far_only_in, r.far_only_out, erle);
        CHECK(erle > 20.0, "echo reduced by more than 20 dB with one-way talk (delay 119 ms)");
        printf("near talk with far talk: correlation with near-end %.2f (near %.0f out %.0f)\n", r.near_out_err, r.near_in_err, r.out_pow);
        CHECK(r.near_out_err > 0.7, "the near-end voice survives when both talk");
    }
    {
        Run r = scenario(900, 0.4, 14, 1200, 1, 1.0);
        const double erle = 10.0 * log10((r.far_only_in + 1) / (r.far_only_out + 1));
        printf("far end only, other path: reduction %.1f dB\n", erle);
        CHECK(erle > 12.0, "echo reduced by more than 12 dB, delay 56 ms, quiet echo with a longer tail");
    }
    {
        Run r = scenario(3200, 1.0, 14, 800, 1, 1.0);
        const double erle = 10.0 * log10((r.far_only_in + 1) / (r.far_only_out + 1));
        printf("far end only, long delay: reduction %.1f dB\n", erle);
        CHECK(erle > 20.0, "echo reduced by more than 20 dB, delay 200 ms");
    }
    {
        Run on = scenario(1900, 1.0, 14, 800, 0, 1.0);
        printf("without canceller correlation %.2f\n", on.near_out_err);
    }
    return fails ? 1 : 0;
}
