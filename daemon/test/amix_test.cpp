#include <stdio.h>
#include <string.h>
#include "../amix.h"

static int g_fail = 0;
static void check(int ok, const char *what){
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if(!ok) g_fail++;
}

int main(){
    AMix m; amix_init(&m);
    short a[8], alt[8];

    for(int i = 0; i < 8; i++){ a[i] = 1000; alt[i] = 0; }
    amix_run(&m, a, 4, 4, alt, 0);
    check(a[0] == 1000 && a[7] == 1000, "music alone passes unchanged");

    for(int i = 0; i < 8; i++){ a[i] = 1000; alt[i] = 500; }
    amix_run(&m, a, 4, 4, alt, 4);
    check(a[0] == 1500 && a[7] == 1500, "two streams are summed");

    for(int i = 0; i < 8; i++){ a[i] = 30000; alt[i] = 30000; }
    amix_run(&m, a, 4, 4, alt, 4);
    check(a[0] == 32767, "sum saturates high");
    for(int i = 0; i < 8; i++){ a[i] = -30000; alt[i] = -30000; }
    amix_run(&m, a, 4, 4, alt, 4);
    check(a[0] == -32768, "sum saturates low");

    for(int i = 0; i < 8; i++){ a[i] = 0; alt[i] = 700; }
    amix_run(&m, a, 4, 0, alt, 2);
    check(a[0] == 700 && a[3] == 700 && a[4] == 0 && a[7] == 0, "second stream alone, short read padded with silence");

    amix_set(&m, 0, 0.2f, 0.0f, 48000);
    for(int i = 0; i < 8; i++){ a[i] = 1000; alt[i] = 500; }
    amix_run(&m, a, 4, 4, alt, 4);
    check(a[0] == 700 && a[7] == 700, "instant duck: music 0.2 plus full notification");

    amix_init(&m);
    amix_set(&m, 0, 0.0f, 1.0f, 100);
    short r[200], z[200];
    for(int i = 0; i < 200; i++){ r[i] = 10000; z[i] = 0; }
    amix_run(&m, r, 100, 100, z, 0);
    check(r[0] < 10000 && r[0] > 9800 && r[98] > 4900 && r[98] < 5200 && r[198] <= 100, "ramp down is gradual and reaches target");
    for(int i = 0; i < 200; i++) r[i] = 10000;
    amix_run(&m, r, 100, 100, z, 0);
    check(r[0] == 0 && r[198] == 0, "gain holds at target after ramp");

    amix_set(&m, 0, 1.0f, 0.5f, 100);
    for(int i = 0; i < 200; i++) r[i] = 10000;
    amix_run(&m, r, 100, 100, z, 0);
    check(r[0] > 0 && r[0] < 400 && r[198] == 10000, "ramp up restores full volume");

    amix_set(&m, 0, 5.0f, 0.0f, 100);
    check(m.gain[0] == 1.0f, "volume above 1 clamped");
    amix_set(&m, 0, -1.0f, 0.0f, 100);
    check(m.gain[0] == 0.0f, "negative volume clamped");
    float nan = 0.0f; nan = nan / nan;
    amix_set(&m, 0, nan, 0.0f, 100);
    check(m.gain[0] == 0.0f, "NaN volume clamped");

    amix_init(&m);
    amix_set(&m, 1, 0.5f, 0.0f, 100);
    for(int i = 0; i < 8; i++){ a[i] = 1000; alt[i] = 1000; }
    amix_run(&m, a, 4, 4, alt, 4);
    check(a[0] == 1500, "second stream has its own gain");

    printf(g_fail ? "amix: %d failed\n" : "amix: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
