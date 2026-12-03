#ifndef AMIX_H
#define AMIX_H

struct AMix { float gain[2], to[2], step[2]; };

static inline void amix_init(AMix *m){
    for(int s = 0; s < 2; s++){ m->gain[s] = m->to[s] = 1.0f; m->step[s] = 0.0f; }
}
static inline void amix_set(AMix *m, int s, float volume, float seconds, int rate){
    if(!(volume >= 0.0f)) volume = 0.0f;
    if(volume > 1.0f) volume = 1.0f;
    m->to[s] = volume;
    if(seconds > 0.0f && rate > 0) m->step[s] = (volume - m->gain[s]) / (seconds * rate);
    else { m->gain[s] = volume; m->step[s] = 0.0f; }
}
static inline float amix_next(AMix *m, int s){
    float g = m->gain[s];
    const float to = m->to[s], step = m->step[s];
    if(g == to) return g;
    g += step;
    if(step == 0.0f || (step > 0.0f && g > to) || (step < 0.0f && g < to)) g = to;
    m->gain[s] = g;
    return g;
}
static inline short amix_sat(float v){
    return v > 32767.0f ? (short)32767 : v < -32768.0f ? (short)-32768 : (short)v;
}
static inline void amix_run(AMix *m, short *dst, unsigned frames, unsigned mainFrames, const short *alt, unsigned altFrames){
    for(unsigned f = 0; f < frames; f++){
        const float g0 = amix_next(m, 0), g1 = amix_next(m, 1);
        float l = 0.0f, r = 0.0f;
        if(f < mainFrames){ l = dst[f * 2] * g0; r = dst[f * 2 + 1] * g0; }
        if(f < altFrames){ l += alt[f * 2] * g1; r += alt[f * 2 + 1] * g1; }
        dst[f * 2] = amix_sat(l); dst[f * 2 + 1] = amix_sat(r);
    }
}

#endif
