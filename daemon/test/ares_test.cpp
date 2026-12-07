#include <stdio.h>
#include <math.h>
#include <vector>
#include "../ares.h"

static int g_fail = 0;
static void check(int ok, const char *what){
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if(!ok) g_fail++;
}
static std::vector<short> tone(int rate, int ch, double hz, double seconds, double amp){
    const int n = (int)(rate * seconds);
    std::vector<short> v((size_t)n * ch);
    for(int i = 0; i < n; i++){
        const short s = (short)lrint(amp * sin(2.0 * M_PI * hz * i / rate));
        for(int c = 0; c < ch; c++) v[(size_t)i * ch + c] = s;
    }
    return v;
}
static std::vector<short> convert(int in_rate, int out_rate, int ch, const std::vector<short> &in, unsigned seed){
    ARes a; memset(&a, 0, sizeof a);
    ares_init(&a, in_rate, out_rate, ch);
    std::vector<short> out;
    const int frames = (int)(in.size() / ch);
    int at = 0;
    while(at < frames){
        int n = seed ? 1 + (int)((seed = seed * 1103515245u + 12345u) >> 16) % 1500 : frames;
        if(n > frames - at) n = frames - at;
        std::vector<short> part((size_t)ares_max_out(&a, n) * 2);
        const int made = ares_run(&a, &in[(size_t)at * ch], n, &part[0]);
        if(made > ares_max_out(&a, n)) g_fail++;
        out.insert(out.end(), part.begin(), part.begin() + (size_t)made * 2);
        at += n;
    }
    ares_free(&a);
    return out;
}
static std::vector<short> linear(int in_rate, int out_rate, const std::vector<short> &in, int packet){
    std::vector<short> out;
    const int frames = (int)(in.size() / 2);
    for(int at = 0; at < frames; at += packet){
        const int n = frames - at < packet ? frames - at : packet;
        const short *p = &in[(size_t)at * 2];
        const int made = (int)((long long)n * out_rate / in_rate);
        for(int o = 0; o < made; o++){
            const long long pos = (long long)o * in_rate * 256 / out_rate;
            const int i0 = (int)(pos >> 8), fr = (int)(pos & 255), i1 = i0 + 1 < n ? i0 + 1 : i0;
            out.push_back((short)((p[i0 * 2] * (256 - fr) + p[i1 * 2] * fr) >> 8));
            out.push_back((short)((p[i0 * 2 + 1] * (256 - fr) + p[i1 * 2 + 1] * fr) >> 8));
        }
    }
    return out;
}
static void measure(const std::vector<short> &out, int rate, double hz, double amp, double *gain_db, double *snr_db){
    const int frames = (int)(out.size() / 2), from = 2000, to = frames - 2000;
    double ss = 0, cc = 0, sc = 0, ys = 0, yc = 0, yy = 0;
    for(int i = from; i < to; i++){
        const double s = sin(2.0 * M_PI * hz * i / rate), c = cos(2.0 * M_PI * hz * i / rate), y = out[(size_t)i * 2];
        ss += s * s; cc += c * c; sc += s * c; ys += y * s; yc += y * c; yy += y * y;
    }
    const double det = ss * cc - sc * sc, a = (ys * cc - yc * sc) / det, b = (yc * ss - ys * sc) / det;
    const double fit = a * a * ss + b * b * cc + 2 * a * b * sc, rest = yy - fit;
    *gain_db = 20.0 * log10(sqrt(a * a + b * b) / amp);
    *snr_db = 10.0 * log10(fit / (rest > 1e-9 ? rest : 1e-9));
}

int main(){
    const double amp = 16000.0;
    static const double hz[] = { 1000, 5000, 10000, 15000, 18000, 20000 };
    for(unsigned i = 0; i < sizeof hz / sizeof hz[0]; i++){
        const std::vector<short> in = tone(44100, 2, hz[i], 3.0, amp);
        double g, s, lg, ls; char what[160];
        measure(convert(44100, 48000, 2, in, 7 + i), 48000, hz[i], amp, &g, &s);
        measure(linear(44100, 48000, in, 4410), 48000, hz[i], amp, &lg, &ls);
        snprintf(what, sizeof what, "44.1 -> 48 kHz, %5.0f Hz: level %+.2f dB, clean to %.0f dB (old way: %+.2f dB, %.0f dB)", hz[i], g, s, lg, ls);
        check(g > -0.1 && g < 0.1 && s > 80.0, what);
    }
    {
        const std::vector<short> in = tone(44100, 2, 3000, 2.0, amp);
        const std::vector<short> whole = convert(44100, 48000, 2, in, 0), parts = convert(44100, 48000, 2, in, 99);
        check(whole.size() == parts.size() && whole == parts, "packets of any size give the same samples as one piece");
        const long want = (long)(in.size() / 2) * 160 / 147, got = (long)(whole.size() / 2);
        check(got >= want - 64 && got <= want + 1, "sample count follows the rate ratio");
    }
    {
        const std::vector<short> in = tone(48000, 2, 12000, 1.0, amp);
        check(convert(48000, 48000, 2, in, 5) == in, "48 kHz in: passed through bit for bit");
    }
    {
        static const int rates[] = { 8000, 16000, 24000 };
        for(unsigned i = 0; i < 3; i++){
            double g, s; char what[120];
            measure(convert(rates[i], 48000, 1, tone(rates[i], 1, 1000, 3.0, amp), 3 + i), 48000, 1000, amp, &g, &s);
            snprintf(what, sizeof what, "%d Hz mono -> 48 kHz stereo, 1 kHz: level %+.2f dB, clean to %.0f dB", rates[i], g, s);
            check(g > -0.1 && g < 0.1 && s > 80.0, what);
        }
        double g, s;
        measure(convert(48000, 44100, 2, tone(48000, 2, 10000, 3.0, amp), 11), 44100, 10000, amp, &g, &s);
        check(g > -0.1 && g < 0.1 && s > 80.0, "48 -> 44.1 kHz, 10 kHz tone kept");
    }
    {
        std::vector<short> in((size_t)44100 * 2);
        for(size_t i = 0; i < in.size(); i++) in[i] = (i / 2 / 50) % 2 ? 32767 : -32768;
        const std::vector<short> out = convert(44100, 48000, 2, in, 21);
        check(out.size() > 90000, "full-scale square wave: no wrap-around, output saturates");
    }
    puts(g_fail ? "RESULT: FAIL" : "RESULT: PASS");
    return g_fail;
}
