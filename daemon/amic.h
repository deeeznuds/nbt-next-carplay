#ifndef AMIC_H
#define AMIC_H

#include "ares.h"

#define AMIC_PACKET 320
#define AMIC_CHUNK 128
#define AMIC_CONV 1024

struct AMic { ARes rs; int gain, n, peak; short pkt[AMIC_PACKET]; };
typedef void (*amic_out_t)(const short *samples, int count, void *arg);

static inline int amic_init(AMic *m, int in_rate, int out_rate, int gain){
    memset(m, 0, sizeof *m);
    m->gain = gain < 1 ? 1 : gain > 16 ? 16 : gain;
    if(ares_init(&m->rs, in_rate, out_rate, 1) != 0) return -1;
    if(ares_max_out(&m->rs, AMIC_CHUNK) > AMIC_CONV){ ares_free(&m->rs); return -1; }
    return 0;
}
static inline void amic_free(AMic *m){ ares_free(&m->rs); }
static inline void amic_feed(AMic *m, const short *in, int frames, int ch, amic_out_t out, void *arg){
    short mono[AMIC_CHUNK], conv[AMIC_CONV * 2];
    while(frames > 0){
        const int n = frames < AMIC_CHUNK ? frames : AMIC_CHUNK;
        for(int i = 0; i < n; i++){
            const int a = in[i * ch], b = ch > 1 ? in[i * ch + 1] : a;
            const int v = (a + b) / 2 * m->gain;
            mono[i] = v > 32767 ? (short)32767 : v < -32768 ? (short)-32768 : (short)v;
        }
        const int made = ares_run(&m->rs, mono, n, conv);
        for(int i = 0; i < made; i++){
            const short s = conv[i * 2];
            const int level = s < 0 ? -(int)s : s;
            if(level > m->peak) m->peak = level;
            m->pkt[m->n++] = s;
            if(m->n == AMIC_PACKET){ out(m->pkt, AMIC_PACKET, arg); m->n = 0; }
        }
        in += n * ch; frames -= n;
    }
}

#endif
