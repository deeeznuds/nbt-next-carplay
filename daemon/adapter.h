#ifndef ADAPTER_H
#define ADAPTER_H

#include <stdio.h>
#include <string.h>

#define AD_MAXDEV 8

struct AdDev { char mac[18], name[40], type[16]; };
struct Adapter {
    char name[40];
    char model[24], os[24], mac[18];
    char last[18];
    int mic;
    int pairing;
    char pin[12];
    int ndev;
    AdDev dev[AD_MAXDEV];
};

static inline void ad_copy(char *dst, int cap, const char *src, int n){
    int k = 0;
    for(int i = 0; i < n && k < cap - 1; i++){
        const unsigned char c = (unsigned char)src[i];
        if(c == 0) break;
        if(c < 32 || c == '|') continue;
        dst[k++] = (char)c;
    }
    dst[k] = 0;
}
static inline int ad_is_mac(const char *s, int n){
    if(n < 17) return 0;
    for(int i = 0; i < 17; i++){
        const char c = s[i];
        if(i % 3 == 2){ if(c != ':') return 0; }
        else if(!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f'))) return 0;
    }
    return 1;
}
static inline int ad_json_str(const char *j, const char *end, const char *key, char *out, int cap){
    char pat[40];
    const int pl = snprintf(pat, sizeof pat, "\"%s\"", key);
    out[0] = 0;
    for(const char *p = j; p + pl < end; p++){
        if(memcmp(p, pat, pl)) continue;
        const char *q = p + pl;
        while(q < end && (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r')) q++;
        if(q >= end || *q != ':') continue;
        q++;
        while(q < end && (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r')) q++;
        if(q >= end || *q != '"') return 0;
        q++;
        const char *e = q;
        while(e < end && *e != '"'){ if(*e == '\\' && e + 1 < end) e++; e++; }
        ad_copy(out, cap, q, (int)(e - q));
        return 1;
    }
    return 0;
}
static inline void ad_sort_last(Adapter *a){
    if(!a->last[0]) return;
    for(int i = 1; i < a->ndev; i++){
        if(strcasecmp(a->dev[i].mac, a->last)) continue;
        const AdDev t = a->dev[i];
        memmove(&a->dev[1], &a->dev[0], sizeof(AdDev) * i);
        a->dev[0] = t;
        return;
    }
}
static inline void ad_pair(Adapter *a, int on){ a->pairing = on; a->pin[0] = 0; }
static inline int ad_settings(Adapter *a, const char *j, int n){
    const char *end = j + n;
    int changed = 0;
    const char *dl = 0;
    for(const char *p = j; p + 9 < end; p++) if(!memcmp(p, "\"DevList\"", 9)){ dl = p + 9; break; }
    if(dl){
        const char *close = dl;
        while(close < end && *close != ']') close++;
        a->ndev = 0;
        for(const char *p = dl; p < close && a->ndev < AD_MAXDEV; ){
            while(p < close && *p != '{') p++;
            if(p >= close) break;
            const char *oe = p;
            while(oe < close && *oe != '}') oe++;
            AdDev d; memset(&d, 0, sizeof d);
            ad_json_str(p, oe, "id", d.mac, sizeof d.mac);
            ad_json_str(p, oe, "name", d.name, sizeof d.name);
            ad_json_str(p, oe, "type", d.type, sizeof d.type);
            if(ad_is_mac(d.mac, (int)strlen(d.mac))) a->dev[a->ndev++] = d;
            p = oe + 1;
        }
        changed = 1;
    }
    char mac[18];
    if(ad_json_str(j, end, "btMacAddr", mac, sizeof mac) && ad_is_mac(mac, (int)strlen(mac))){
        strcpy(a->mac, mac); strcpy(a->last, mac);
        ad_json_str(j, end, "MDModel", a->model, sizeof a->model);
        ad_json_str(j, end, "MDOSVersion", a->os, sizeof a->os);
        ad_pair(a, 0);
        changed = 1;
    }
    if(changed) ad_sort_last(a);
    return changed;
}
static inline int ad_paired(Adapter *a, const char *b, int n){
    if(a->ndev) return 0;
    int k = 0;
    while(k + 17 <= n && a->ndev < AD_MAXDEV){
        if(!ad_is_mac(b + k, n - k)){ k++; continue; }
        AdDev d; memset(&d, 0, sizeof d);
        memcpy(d.mac, b + k, 17);
        k += 17;
        int e = k;
        while(e < n && b[e] != 0 && b[e] != '\n' && !(e + 17 <= n && ad_is_mac(b + e, n - e))) e++;
        ad_copy(d.name, sizeof d.name, b + k, e - k);
        a->dev[a->ndev++] = d;
        k = e;
    }
    ad_sort_last(a);
    return a->ndev > 0;
}
static inline void ad_pin(Adapter *a, const char *b, int n){
    int k = 0;
    for(int i = 0; i < n && k < (int)sizeof a->pin - 1; i++) if(b[i] >= '0' && b[i] <= '9') a->pin[k++] = b[i];
    a->pin[k] = 0;
}
static inline void ad_unplugged(Adapter *a){ a->model[0] = a->os[0] = a->mac[0] = 0; }
static inline int ad_render(const Adapter *a, char *out, int cap){
    static const char *const mics[3] = { "car", "box", "phone" };
    int k = snprintf(out, cap, "name=%s\n", a->name);
    if(a->mic >= 1 && a->mic <= 3 && k < cap) k += snprintf(out + k, cap - k, "mic=%s\n", mics[a->mic - 1]);
    if(a->pairing && k < cap) k += snprintf(out + k, cap - k, "pair=1\n");
    if(a->pairing && a->pin[0] && k < cap) k += snprintf(out + k, cap - k, "pin=%s\n", a->pin);
    if(a->mac[0] && k < cap) k += snprintf(out + k, cap - k, "active=%s|%s|%s\n", a->model, a->os, a->mac);
    for(int i = 0; i < a->ndev && k < cap; i++)
        k += snprintf(out + k, cap - k, "dev=%s|%s|%s\n", a->dev[i].mac, a->dev[i].name, a->dev[i].type);
    return k < cap ? k : cap - 1;
}

#endif
