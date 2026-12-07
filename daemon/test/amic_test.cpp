#include <stdio.h>
#include <math.h>
#include <vector>
#include "../amic.h"

static int g_fail = 0;
static void check(int ok, const char *what){
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if(!ok) g_fail++;
}
struct Got { std::vector<short> s; int packets, odd; };
static void take(const short *p, int n, void *arg){
    Got *g = (Got *)arg; g->packets++; if(n != AMIC_PACKET) g->odd++;
    g->s.insert(g->s.end(), p, p + n);
}
static Got run(double hz, double amp, int gain, double seconds, unsigned seed){
    AMic m; Got g; g.packets = g.odd = 0;
    if(amic_init(&m, 22050, 16000, gain) != 0){ g_fail++; return g; }
    const int frames = (int)(22050 * seconds);
    std::vector<short> in((size_t)frames * 4);
    for(int i = 0; i < frames; i++){
        const short s = (short)lrint(amp * sin(2.0 * M_PI * hz * i / 22050));
        in[(size_t)i * 4] = s; in[(size_t)i * 4 + 1] = s;
        in[(size_t)i * 4 + 2] = (short)((i * 7919) % 20000 - 10000); in[(size_t)i * 4 + 3] = (short)(i % 2 ? 15000 : -15000);
    }
    for(int at = 0; at < frames; ){
        int n = 1 + (int)((seed = seed * 1103515245u + 12345u) >> 16) % 700;
        if(n > frames - at) n = frames - at;
        amic_feed(&m, &in[(size_t)at * 4], n, 4, take, &g);
        at += n;
    }
    amic_free(&m);
    return g;
}
static void measure(const std::vector<short> &y, double hz, double *amp, double *snr){
    const int from = 1000, to = (int)y.size() - 1000;
    double ss = 0, cc = 0, sc = 0, ys = 0, yc = 0, yy = 0;
    for(int i = from; i < to; i++){
        const double s = sin(2.0 * M_PI * hz * i / 16000), c = cos(2.0 * M_PI * hz * i / 16000);
        ss += s * s; cc += c * c; sc += s * c; ys += y[i] * s; yc += y[i] * c; yy += (double)y[i] * y[i];
    }
    const double det = ss * cc - sc * sc, a = (ys * cc - yc * sc) / det, b = (yc * ss - ys * sc) / det;
    const double fit = a * a * ss + b * b * cc + 2 * a * b * sc, rest = yy - fit;
    *amp = sqrt(a * a + b * b);
    *snr = 10.0 * log10(fit / (rest > 1e-9 ? rest : 1e-9));
}

int main(){
    double amp, snr; char what[160];
    Got g = run(1000, 2000, 4, 3.0, 5);
    measure(g.s, 1000, &amp, &snr);
    snprintf(what, sizeof what, "1 kHz from microphones 0 and 1, gain 4: level %.0f of 8000, clean to %.0f dB, channels 2 and 3 ignored", amp, snr);
    check(amp > 7900 && amp < 8100 && snr > 60.0, what);
    check(g.packets > 140 && g.odd == 0 && g.s.size() == (size_t)g.packets * AMIC_PACKET, "packets of 320 samples (20 ms at 16 kHz)");
    const long want = (long)(22050 * 3.0) * 320 / 441;
    check((long)g.s.size() > want - 400 && (long)g.s.size() <= want, "16 kHz sample count follows the rate ratio");
    g = run(3000, 2000, 1, 3.0, 9);
    measure(g.s, 3000, &amp, &snr);
    check(amp > 1970 && amp < 2030 && snr > 60.0, "3 kHz, gain 1: level kept");
    g = run(9500, 8000, 1, 3.0, 13);
    double peak = 0; for(size_t i = 1000; i + 1000 < g.s.size(); i++) if(fabs((double)g.s[i]) > peak) peak = fabs((double)g.s[i]);
    snprintf(what, sizeof what, "9.5 kHz (above what 16 kHz can carry) is removed: peak %.0f of 8000", peak);
    check(peak < 40, what);
    g = run(500, 20000, 16, 1.0, 17);
    int lo = 0, hi = 0; for(size_t i = 0; i < g.s.size(); i++){ if(g.s[i] < lo) lo = g.s[i]; if(g.s[i] > hi) hi = g.s[i]; }
    check(hi == 32767 && lo == -32768, "too loud: clipped at full scale, no wrap-around");
    puts(g_fail ? "RESULT: FAIL" : "RESULT: PASS");
    return g_fail;
}
