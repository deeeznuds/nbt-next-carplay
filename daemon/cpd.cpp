#include <stdio.h>
#include <emmintrin.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <semaphore.h>
#include <math.h>
#include <stdint.h>
#include <inttypes.h>
#include <limits.h>
#include <sys/usbdi.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <dlfcn.h>

extern "C" {
#include <libavutil/log.h>
#include <libavutil/cpu.h>
#include <libavcodec/avcodec.h>
}

#ifndef USB_VERSION
#define USB_VERSION 0x0110
#endif
#ifndef USB_DESC_ENDPOINT
#define USB_DESC_ENDPOINT 5
#endif
#include "amix.h"
#include "ares.h"
#include "amic.h"
#include "aec.h"
#include "adapter.h"
#define MAGIC 0x55aa55aaUL

#include <stdarg.h>
#define LOGFILE "/dev/shmem/cpd.log"
#define LOGMAX  (384*1024)
static int g_logfd = -1; static long g_logsz = 0;
static pthread_mutex_t g_lm; static int g_lm_ok = 0;
static int lg(const char *fmt, ...){
    char b[700]; struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    int n = snprintf(b, 16, "[%7.2f] ", ts.tv_sec + ts.tv_nsec / 1e9);
    va_list ap; va_start(ap, fmt); int m = vsnprintf(b + n, sizeof b - n, fmt, ap); va_end(ap);
    if(m < 0) return m;
    if(m > (int)sizeof b - n - 1) m = (int)sizeof b - n - 1;
    if(g_lm_ok) pthread_mutex_lock(&g_lm);
    fwrite(b, 1, n + m, stdout);
    if(g_logfd >= 0 && g_logsz < LOGMAX){ int w = write(g_logfd, b, n + m); if(w > 0) g_logsz += w; }
    if(g_lm_ok) pthread_mutex_unlock(&g_lm);
    return m;
}
#define printf(...) lg(__VA_ARGS__)
#define BODYMAX (512*1024)

struct KDWindow;
namespace wal {
class WalListener;
class WalApplicationInterface {
  void* m_impl;
public:
  WalApplicationInterface();
  ~WalApplicationInterface();
  bool createWindow(unsigned long id, void* dpy, void* cfg, KDWindow** win, void** surf, WalListener* l);
  void destroyWindow(unsigned long id);
};
}

static struct usbd_connection *g_conn;
static struct usbd_device     *g_dev;
static struct usbd_pipe       *g_pout, *g_pin;
static volatile int            g_ready = 0, g_fail = 0, g_devgone = 0;
static volatile unsigned       g_gen = 0;

static void io_cb(struct usbd_urb *urb, struct usbd_pipe *pipe, void *hdl){
    (void)urb;(void)pipe; sem_post((sem_t*)hdl);
}
static int bulk_xfer(struct usbd_pipe *pipe, int dir_in, void *buf, int len, int tmo){
    struct usbd_urb *urb = usbd_alloc_urb(NULL);
    _Uint32t flags = dir_in ? (URB_DIR_IN | URB_SHORT_XFER_OK) : URB_DIR_OUT;
    _Uint32t st = 0, xl = 0; sem_t sem; int rc, ret;
    if(!urb) return -1;
    sem_init(&sem, 0, 0);
    usbd_setup_bulk(urb, flags, buf, len);
    rc = usbd_io(urb, pipe, io_cb, &sem, tmo);
    if(rc != EOK){ sem_destroy(&sem); usbd_free_urb(urb); return -1; }
    while(sem_wait(&sem) == -1 && errno == EINTR){}
    usbd_urb_status(urb, &st, &xl);
    ret = (st & USBD_STATUS_TIMEOUT) ? 0 : (int)xl;
    sem_destroy(&sem); usbd_free_urb(urb);
    return ret;
}
static int read_exact(void *buf, int n, int tmo){
    int got = 0, r; unsigned char *p = (unsigned char*)buf;
    while(got < n){ r = bulk_xfer(g_pin, 1, p+got, n-got, tmo);
        if(r <= 0) return got ? got : r; got += r; }
    return got;
}
static pthread_mutex_t g_sm;
static void send_msg(unsigned type, const void *body, int blen){
    static unsigned char *out;
    if(!g_ready) return;
    pthread_mutex_lock(&g_sm);
    if(!out) out = (unsigned char*)usbd_alloc(16 + 4096);
    unsigned *h = (unsigned*)out;
    h[0]=(unsigned)MAGIC; h[1]=blen; h[2]=type; h[3]=~type;
    if(blen && body) memcpy(out+16, body, blen);
    bulk_xfer(g_pout, 0, out, 16+blen, 3000);
    pthread_mutex_unlock(&g_sm);
}
static void send_file(const char *name, const void *content, int clen){
    unsigned char buf[512]; int nlen=(int)strlen(name)+1;
    *(unsigned*)buf=nlen; memcpy(buf+4,name,nlen);
    *(unsigned*)(buf+4+nlen)=clen;
    if(clen) memcpy(buf+8+nlen,content,clen);
    send_msg(153, buf, 8+nlen+clen);
}
static void send_int_file(const char *name, unsigned v){ send_file(name,&v,4); }

static void on_insert(struct usbd_connection *c, usbd_device_instance_t *inst){
    struct usbd_desc_node *ifnode=NULL,*node;
    usbd_interface_descriptor_t *id;
    usbd_endpoint_descriptor_t *ep_out=NULL,*ep_in=NULL;
    int i, rc;
    if(g_ready) return;
    rc = usbd_attach(c, inst, 0, &g_dev);
    if(rc||!g_dev){ printf("usb: attach failed rc=%d\n", rc); fflush(stdout); return; }
    id = usbd_interface_descriptor(g_dev, 1, 0, 0, &ifnode);
    if(!id){ printf("usb: no interface descriptor\n"); fflush(stdout); g_fail=1; return; }
    for(i=0; i<=id->bNumEndpoints+1; i++){
        usbd_descriptors_t *d = usbd_parse_descriptors(g_dev, ifnode, USB_DESC_ENDPOINT, i, &node);
        if(!d) continue;
        usbd_endpoint_descriptor_t *e = &d->endpoint;
        if(e->bDescriptorType != USB_DESC_ENDPOINT) continue;
        if(e->bEndpointAddress==0x01) ep_out=e;
        if(e->bEndpointAddress==0x81) ep_in =e;
    }
    if(!ep_out||!ep_in){ printf("usb: bulk endpoints not found\n"); fflush(stdout); g_fail=1; return; }
    rc = usbd_open_pipe(g_dev, (usbd_descriptors_t*)ep_out, &g_pout);
    if(rc){ printf("usb: open out pipe rc=%d\n", rc); fflush(stdout); g_fail=1; return; }
    rc = usbd_open_pipe(g_dev, (usbd_descriptors_t*)ep_in, &g_pin);
    if(rc){ printf("usb: open in pipe rc=%d\n", rc); fflush(stdout); g_fail=1; return; }
    g_gen++; g_ready = 1;
    printf("usb: dongle attached\n"); fflush(stdout);
}
static void on_remove(struct usbd_connection *c, usbd_device_instance_t *i){(void)c;(void)i;
    g_ready = 0; g_devgone = 1;
    printf("usb: dongle removed\n"); fflush(stdout); }
static void on_event (struct usbd_connection *c, usbd_device_instance_t *i,_Uint16t t){(void)c;(void)i;(void)t;}

static AVCodecContext*       ctx;
static AVCodecParserContext* parser;
static AVPacket*             pkt;
static AVFrame*              frm;
static long                  g_shown=0;

static int g_flip = 0;
static int g_asm = 1, g_threads = 2, g_deblock = 1;
static int g_skip = 4;
static int g_ld = 3;

static volatile sig_atomic_t g_quit = 0;
static void on_quit(int){ g_quit = 1; }
static volatile sig_atomic_t g_crashing = 0, g_aclosed = 0, g_astarted = 0;
static void on_crash(int sig);

static long long now_us(void){
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec*1000000 + ts.tv_nsec/1000;
}

static int g_audio_off = 0;
static const char *g_audiodev = "input_multich_0";
static int g_mme_zone = 4, g_mme_out = 4;
static int g_mme_detached = 0;
#define ARING (1<<20)
#define AFRAMES 2048
static int g_arate = 44100;
#define APREBUF (g_arate * 300 / 1000)
#define AMAXLAT g_arate
static int g_asrc_set = 0;
static int g_asrc = 0;
static unsigned g_aconn = 0xB8;
static const char *g_adev = "input_stereo_3";
#define AROUTE_IDLE_S 10
#define AROUTE_FLAG "/dev/shmem/cpd-aroute"
static volatile long long g_alast = 0;
static volatile int g_ar_built = 0;
static volatile long long g_ar_want = 0;
static int g_grab = 0;
static int aroute(int build);
static void hmi_menu(void);
static unsigned char g_ar[ARING];
static unsigned g_aw = 0, g_ard = 0;
static pthread_mutex_t g_am;
static pthread_t g_atid;
static int g_athread = 0;
static unsigned long g_adrop = 0, g_aunder = 0;
#define ARING2 (1<<19)
#define APREBUF2 (g_arate * 60 / 1000)
#define AVOLMAX_S 5.0f
static unsigned char g_ar2[ARING2];
static unsigned g_aw2 = 0, g_ard2 = 0;
static long long g_alt_last = 0;
static AMix g_mix;
static void audio_mix(short *dst, unsigned frames, unsigned mainFrames){
    static short alt[AFRAMES * 2];
    static int prebuf = 1;
    const unsigned n = frames > AFRAMES ? AFRAMES : frames;
    unsigned take = 0;
    pthread_mutex_lock(&g_am);
    unsigned avail = (g_aw2 - g_ard2) / 4;
    if(avail > (unsigned)AMAXLAT){ g_ard2 += (avail - APREBUF2) * 4; avail = APREBUF2; g_adrop++; }
    if(prebuf && (avail >= (unsigned)APREBUF2 || (avail && now_us() - g_alt_last > 100000))) prebuf = 0;
    if(!prebuf){
        take = avail < n ? avail : n;
        for(unsigned i = 0; i < take * 4; i++) ((unsigned char *)alt)[i] = g_ar2[(g_ard2 + i) & (ARING2 - 1)];
        g_ard2 += take * 4;
        if(take < n) prebuf = 1;
    }
    amix_run(&g_mix, dst, frames, mainFrames, alt, take);
    pthread_mutex_unlock(&g_am);
}
static void audio_volume(unsigned audioType, float volume, float seconds){
    if(seconds > AVOLMAX_S) seconds = AVOLMAX_S;
    pthread_mutex_lock(&g_am);
    amix_set(&g_mix, audioType == 1 ? 0 : 1, volume, seconds, g_arate);
    pthread_mutex_unlock(&g_am);
    printf("audio: stream %u volume %.2f over %.2f s\n", audioType, volume, seconds); fflush(stdout);
}

typedef struct {
    unsigned reserved0, devType, gapMode, uNumberOfPackages, uSizeOfPackage, uNumChannels,
             uSizeOfSample, uSampleRate, muxType;
    const char *pDevIdentifier;
    unsigned eBufferFormat, notifyEvent, audioDataBitFormat, writeTrigger, uTimeout, pad[4];
} A2I_Params;
typedef int (*a2i_open_t)(void **, A2I_Params *);
typedef int (*a2i_h_t)(void *);
typedef int (*a2i_getbuf_t)(void *, void **, unsigned *);
typedef int (*a2i_write_t)(void *, void *, unsigned, unsigned);
typedef int (*a2i_close_t)(void **);
typedef int (*a2i_info_t)(const char *, void *);

static int g_mic_mode = 0, g_mic_gain = 4;
static AEC g_aec;
static int g_aec_on = 1, g_aec_ok = 0;
static void aec_tap(const short *mix, unsigned frames){
    static ARes rs; static int ready = 0;
    static short conv[(AFRAMES / 3 + 8) * 2], mono[AFRAMES / 3 + 8];
    if(!g_aec_ok) return;
    if(!ready){ if(ares_init(&rs, 48000, 16000, 2) != 0) return; ready = 1; }
    if(ares_max_out(&rs, (int)frames) > AFRAMES / 3 + 8) return;
    const int made = ares_run(&rs, mix, (int)frames, conv);
    for(int i = 0; i < made; i++) mono[i] = (short)(((int)conv[i * 2] + conv[i * 2 + 1]) / 2);
    aec_ref(&g_aec, mono, made);
}
static volatile int g_mic_want = 0;
static unsigned long g_mic_packets = 0;
static void mic_packet(const short *samples, int count, void *){
    unsigned char b[12 + AMIC_PACKET * 2];
    const unsigned decodeType = 5, audioType = 3; const float volume = 0.0f;
    memcpy(b, &decodeType, 4); memcpy(b + 4, &volume, 4); memcpy(b + 8, &audioType, 4);
    if(g_aec_ok && count == AMIC_PACKET){
        short clean[AMIC_PACKET];
        const int n = aec_run(&g_aec, samples, count, clean);
        memcpy(b + 12, clean, (size_t)n * 2);
        send_msg(7, b, 12 + n * 2);
    } else {
        memcpy(b + 12, samples, (size_t)count * 2);
        send_msg(7, b, 12 + count * 2);
    }
    g_mic_packets++;
}
static void *mic_thread(void *){
    void *lib = dlopen("liba2i_client.so", RTLD_NOW | RTLD_GLOBAL);
    a2i_open_t   a_open  = lib ? (a2i_open_t)  dlsym(lib, "A2I_Client_Open") : 0;
    a2i_h_t      a_start = lib ? (a2i_h_t)     dlsym(lib, "A2I_Client_Start") : 0;
    a2i_h_t      a_stop  = lib ? (a2i_h_t)     dlsym(lib, "A2I_Client_Stop") : 0;
    a2i_h_t      a_note  = lib ? (a2i_h_t)     dlsym(lib, "A2I_Client_GetNotification") : 0;
    a2i_getbuf_t a_get   = lib ? (a2i_getbuf_t)dlsym(lib, "A2I_Client_GetBuffer") : 0;
    a2i_close_t  a_close = lib ? (a2i_close_t) dlsym(lib, "A2I_Client_Close") : 0;
    if(!a_open || !a_start || !a_stop || !a_note || !a_get || !a_close){
        printf("mic: liba2i_client.so or its functions are missing, the car microphone is off\n"); fflush(stdout); return 0; }
    const unsigned rate = 22050, ch = 4;
    A2I_Params p; memset(&p, 0, sizeof(p));
    p.reserved0 = 0x02000000; p.devType = 1; p.gapMode = 1; p.uNumberOfPackages = 8; p.uSizeOfPackage = 2048;
    p.uNumChannels = ch; p.uSizeOfSample = 2; p.uSampleRate = rate; p.pDevIdentifier = "/output_multich_0";
    p.eBufferFormat = 1; p.writeTrigger = 0x0ABABABA; p.uTimeout = 2000;
    while(!g_quit){
        if(!g_mic_want){ usleep(20000); continue; }
        AMic m;
        if(amic_init(&m, (int)rate, 16000, g_mic_gain) != 0){ printf("mic: no memory\n"); fflush(stdout); g_mic_want = 0; continue; }
        void *h = NULL; int rc = a_open(&h, &p);
        if(rc == 0 && h) rc = a_start(h);
        if(rc != 0 || !h){
            printf("mic: /output_multich_0 not opened (%d)\n", rc); fflush(stdout);
            if(h) a_close(&h);
            amic_free(&m); g_mic_want = 0; continue; }
        printf("mic: car microphones (%u Hz, %u channels) -> adapter (16000 Hz mono), gain %d\n", rate, ch, m.gain); fflush(stdout);
        unsigned long buffers = 0; int reopens = 0, lost = 0; long long last = now_us();
        g_mic_packets = 0;
        if(g_aec_ok) aec_restart(&g_aec);
        while(g_mic_want && !g_quit && h){
            if(now_us() - last > 1500000){
                a_stop(h); a_close(&h); h = NULL;
                usleep(300000);
                if(!g_mic_want || g_quit) break;
                reopens++;
                if(a_open(&h, &p) != 0 || !h || a_start(h) != 0){
                    printf("mic: opening again failed\n"); fflush(stdout);
                    if(h) a_close(&h);
                    h = NULL; lost = 1; break; }
                if(reopens <= 3){ printf("mic: nothing for 1.5 s, opened again (%d)\n", reopens); fflush(stdout); }
                last = now_us();
                continue;
            }
            if(a_note(h) != 0){ usleep(1000); continue; }
            void *buf = NULL; unsigned size = 0;
            if(a_get(h, &buf, &size) != 0 || !buf || !size) continue;
            if(!buffers++){ printf("mic: first buffer (%u bytes)\n", size); fflush(stdout); }
            last = now_us();
            amic_feed(&m, (const short *)buf, (int)(size / (2 * ch)), (int)ch, mic_packet, 0);
        }
        if(h){ a_stop(h); a_close(&h); }
        printf("mic: stopped, %lu buffers taken, %lu packets sent, peak level %d of 32767\n", buffers, g_mic_packets, m.peak); fflush(stdout);
        amic_free(&m);
        if(lost) g_mic_want = 0;
    }
    return 0;
}
static void *audio_thread(void *){
    void *lib = dlopen("liba2i_client.so", RTLD_NOW | RTLD_GLOBAL);
    if(!lib){ printf("audio: dlopen liba2i_client.so failed: %s\n", dlerror()); fflush(stdout); g_audio_off = 1; return 0; }
    a2i_open_t   a_open  = (a2i_open_t)  dlsym(lib, "A2I_Client_Open");
    a2i_h_t      a_start = (a2i_h_t)     dlsym(lib, "A2I_Client_Start");
    a2i_h_t      a_stop  = (a2i_h_t)     dlsym(lib, "A2I_Client_Stop");
    a2i_getbuf_t a_get   = (a2i_getbuf_t)dlsym(lib, "A2I_Client_GetBuffer");
    a2i_write_t  a_write = (a2i_write_t) dlsym(lib, "A2I_Client_Out_Write");
    a2i_close_t  a_close = (a2i_close_t) dlsym(lib, "A2I_Client_Close");
    a2i_info_t   a_info  = (a2i_info_t)  dlsym(lib, "A2I_Client_GetDeviceInformation");
    if(!a_open || !a_start || !a_stop || !a_get || !a_write || !a_close){
        printf("audio: liba2i_client.so symbols missing\n"); fflush(stdout); g_audio_off = 1; return 0; }

    unsigned ch = 8, info[64]; memset(info, 0, sizeof(info));
    if(a_info && a_info(g_audiodev, info) == 0 && info[1] >= 2 && info[1] <= 10) ch = info[1];

    A2I_Params p; memset(&p, 0, sizeof(p));
    p.devType = 0; p.gapMode = 1; p.uNumberOfPackages = 2; p.uSizeOfPackage = AFRAMES * ch * 4;
    p.uNumChannels = ch; p.uSizeOfSample = 4; p.uSampleRate = 0x90000800; p.muxType = 0;
    p.pDevIdentifier = g_audiodev; p.eBufferFormat = 1; p.audioDataBitFormat = 2;
    p.writeTrigger = 0xabababa; p.uTimeout = 10000;
    void *h = NULL;
    int rc = a_open(&h, &p);
    printf("audio: A2I open %s ch=%u rc=%d\n", g_audiodev, ch, rc); fflush(stdout);
    if(rc != 0 || !h){ g_audio_off = 1; return 0; }
    g_astarted = 1;

    static short tmp[AFRAMES * 2];
    int started = 0, prebuf = 1, errs = 0;
    while(!g_quit){
        void *buf = NULL; unsigned size = 0;
        int g = a_get(h, &buf, &size);
        if(g != 0 || !buf || !size){
            if(g != 20 && errs++ < 3){ printf("audio: GetBuffer rc=%d\n", g); fflush(stdout); }
            usleep(g == 20 ? 5000 : 20000);
            continue;
        }
        unsigned frames = size / (ch * 4), take = 0;
        if(frames > AFRAMES) frames = AFRAMES;
        pthread_mutex_lock(&g_am);
        unsigned avail = (g_aw - g_ard) / 4;
        if(avail > AMAXLAT){ g_ard += (avail - APREBUF) * 4; avail = APREBUF; g_adrop++; }
        if(prebuf && avail >= APREBUF) prebuf = 0;
        if(!prebuf){
            take = avail < frames ? avail : frames;
            for(unsigned i = 0; i < take * 4; i++) ((unsigned char *)tmp)[i] = g_ar[(g_ard + i) & (ARING - 1)];
            g_ard += take * 4;
            if(take < frames){ prebuf = 1; g_aunder++; }
        }
        pthread_mutex_unlock(&g_am);
        audio_mix(tmp, frames, take);
        aec_tap(tmp, frames);
        float *o = (float *)buf;
        for(unsigned f = 0; f < frames; f++){
            float l = tmp[f * 2] / 32768.0f;
            float r = tmp[f * 2 + 1] / 32768.0f;
            o[0] = l; o[1] = r;
            for(unsigned c = 2; c < ch; c++) o[c] = 0.0f;
            o += ch;
        }
        int w = a_write(h, buf, frames * ch * 4, 0);
        if(w != 0 && errs++ < 3){ printf("audio: Out_Write rc=%d\n", w); fflush(stdout); }
        if(!started){ rc = a_start(h); printf("audio: A2I start rc=%d\n", rc); fflush(stdout); started = 1; }
    }
    a_stop(h); a_close(&h); g_aclosed = 1;
    printf("audio: closed (underruns=%lu drops=%lu)\n", g_aunder, g_adrop); fflush(stdout);
    return 0;
}

static void mme_route(int attach){
    if(!g_mme_zone && !g_mme_out) return;
    typedef void *(*conn_t)(const char *, uint32_t);
    typedef int (*io_t)(void *, uint64_t, uint64_t);
    typedef int (*dis_t)(void *);
    void *lib = dlopen("libmme.so.1", RTLD_NOW | RTLD_GLOBAL);
    if(!lib){ printf("mme: dlopen libmme.so.1 failed: %s\n", dlerror()); fflush(stdout); return; }
    conn_t c = (conn_t)dlsym(lib, "mme_connect");
    io_t  io = (io_t)dlsym(lib, attach ? "mme_play_attach_output" : "mme_play_detach_output");
    dis_t  d = (dis_t)dlsym(lib, "mme_disconnect");
    void *h = c ? c("/dev/mme/multichannel", 0) : NULL;
    if(!h || !io){ printf("mme: connect failed\n"); fflush(stdout); return; }
    int rc = io(h, (uint64_t)g_mme_zone, (uint64_t)g_mme_out);
    printf("mme: %s zone %d output %d rc=%d\n", attach ? "attach" : "detach", g_mme_zone, g_mme_out, rc); fflush(stdout);
    if(rc == 0) g_mme_detached = !attach;
    if(d) d(h);
}

static void *audio_thread_browser(void *){
    void *lib = dlopen("liba2i_client.so", RTLD_NOW | RTLD_GLOBAL);
    if(!lib){ printf("audio: dlopen liba2i_client.so failed: %s\n", dlerror()); fflush(stdout); g_audio_off = 1; return 0; }
    a2i_open_t   a_open  = (a2i_open_t)  dlsym(lib, "A2I_Client_Open");
    a2i_getbuf_t a_get   = (a2i_getbuf_t)dlsym(lib, "A2I_Client_GetBuffer");
    a2i_write_t  a_write = (a2i_write_t) dlsym(lib, "A2I_Client_Out_Write");
    a2i_close_t  a_close = (a2i_close_t) dlsym(lib, "A2I_Client_Close");
    if(!a_open || !a_get || !a_write || !a_close){ printf("audio: liba2i_client.so symbols missing\n"); fflush(stdout); g_audio_off = 1; return 0; }
    void *h = NULL; int rc = -1; unsigned pkg = 0;
    static const unsigned sizes[2] = { 4096, 1024 };
    for(int t = 0; t < 2 && (rc != 0 || !h); t++){
        A2I_Params p; memset(&p, 0, sizeof(p));
        p.reserved0 = 0x02000000; p.devType = 0; p.gapMode = 1; p.uNumberOfPackages = 2; p.uSizeOfPackage = pkg = sizes[t];
        p.uNumChannels = 2; p.uSizeOfSample = 2; p.uSampleRate = 48000; p.pDevIdentifier = g_adev;
        p.eBufferFormat = 1; p.audioDataBitFormat = 0; p.writeTrigger = 0x05555555; p.uTimeout = 2000;
        h = NULL; rc = a_open(&h, &p);
        printf("audio: A2I open %s 48000 Hz, %u-byte packages x2 rc=%d\n", g_adev, pkg, rc); fflush(stdout);
    }
    if(rc != 0 || !h){ g_audio_off = 1; return 0; }
    int prebuf = 1, errs = 0; long long last_try = 0; unsigned long written = 0;
    if(access(AROUTE_FLAG, F_OK) == 0){ printf("audio: route left over from an earlier run, removing it\n"); fflush(stdout); aroute(0); }
    while(!g_quit){
        long long now = now_us();
        pthread_mutex_lock(&g_am); unsigned avail = (g_aw - g_ard) / 4 + (g_aw2 - g_ard2) / 4; pthread_mutex_unlock(&g_am);
        const int mainsrc = g_aconn == 0xF6;
        const long long want = g_ar_want;
        if(mainsrc && want && now >= want){
            g_ar_want = 0;
            if(g_grab){
                last_try = now;
                int r = aroute(1); if(r == 1) g_ar_built = 1;
                printf("audio: CarPlay on screen, source 0x%02X %s\n", g_aconn, r == 1 ? "granted" : r < 0 ? "REFUSED by the car" : "not answered"); fflush(stdout);
            }
        } else if(!g_ar_built && (!mainsrc || g_grab) && avail > 0 && now - g_alast < 2000000 && now - last_try > 15000000){
            last_try = now;
            int r = aroute(1); if(r == 1) g_ar_built = 1;
            printf("audio: source 0x%02X %s\n", g_aconn, r == 1 ? "granted" : r < 0 ? "REFUSED by the car" : "not answered"); fflush(stdout);
        } else if(!mainsrc && g_ar_built && now - g_alast > (long long)AROUTE_IDLE_S * 1000000 && now - last_try > 5000000){
            last_try = now;
            if(aroute(0) == 1){ g_ar_built = 0; printf("audio: silent for %d s, source 0x%02X removed\n", AROUTE_IDLE_S, g_aconn); fflush(stdout); }
        }
        void *buf = NULL; unsigned size = 0;
        int g = a_get(h, &buf, &size);
        if(g != 0 || !buf || !size){
            if(g != 20 && errs++ < 3){ printf("audio: GetBuffer rc=%d\n", g); fflush(stdout); }
            usleep(g == 20 ? 2000 : 20000);
            continue;
        }
        unsigned frames = size / 4, take = 0;
        unsigned char *o = (unsigned char *)buf;
        pthread_mutex_lock(&g_am);
        avail = (g_aw - g_ard) / 4;
        if(avail > (unsigned)AMAXLAT){ g_ard += (avail - APREBUF) * 4; avail = APREBUF; g_adrop++; }
        if(prebuf && avail >= (unsigned)APREBUF) prebuf = 0;
        if(!prebuf){
            take = avail < frames ? avail : frames;
            for(unsigned i = 0; i < take * 4; i++) o[i] = g_ar[(g_ard + i) & (ARING - 1)];
            g_ard += take * 4;
            if(take < frames){ prebuf = 1; if(take) g_aunder++; }
        }
        pthread_mutex_unlock(&g_am);
        memset(o + take * 4, 0, size - take * 4);
        audio_mix((short *)o, frames, take);
        aec_tap((short *)o, frames);
        int w = a_write(h, buf, size, 0);
        if(w != 0 && errs++ < 6){ printf("audio: Out_Write rc=%d\n", w); fflush(stdout); }
        if(++written == 2){ printf("audio: A2I stream started\n"); fflush(stdout); }
    }
    if(g_ar_built || access(AROUTE_FLAG, F_OK) == 0){ int r = aroute(0); if(r == 1) g_ar_built = 0;
        printf("audio: exit, source 0x%02X %s\n", g_aconn, r == 1 ? "removed" : "NOT removed (start cpd again or restart the head if the radio stays muted)"); fflush(stdout); }
    a_close(&h);
    printf("audio: closed (underruns=%lu drops=%lu)\n", g_aunder, g_adrop); fflush(stdout);
    return 0;
}

static void audio_feed(unsigned decodeType, unsigned audioType, unsigned char *pcm, int len){
    if(g_audio_off) return;
    int rate = 44100, ch = 2;
    switch(decodeType){
        case 1: case 2: rate=44100; ch=2; break;
        case 3: rate=8000;  ch=1; break;
        case 4: rate=48000; ch=2; break;
        case 5: rate=16000; ch=1; break;
        case 6: rate=24000; ch=1; break;
        case 7: rate=16000; ch=2; break;
        default: break;
    }
    const int alt = audioType != 1;
    static unsigned lastType[2];
    if(decodeType != lastType[alt]){ printf("audio: stream %u decodeType=%u (%d Hz, %d ch)\n", audioType, decodeType, rate, ch); fflush(stdout); lastType[alt] = decodeType; }
    if(!g_athread){
        g_athread = 1;
        if(pthread_create(&g_atid, NULL, g_asrc ? audio_thread_browser : audio_thread, NULL) != 0){ g_athread = 0; g_audio_off = 1; return; }
    }
    const short *in = (const short*)pcm;
    int inFrames = len / (2*ch);
    if(inFrames <= 0) return;
    if(g_asrc){
        int loud = 0; for(int i = 0; i < inFrames * ch && !loud; i += 16) if(in[i] > 8 || in[i] < -8) loud = 1;
        if(loud) g_alast = now_us(); }
    static ARes rs[2]; static short *obuf[2]; static int ocap[2];
    ARes *r = &rs[alt];
    if(r->in_rate != rate || r->out_rate != g_arate || r->ch != ch){
        if(ares_init(r, rate, g_arate, ch) != 0) return; }
    const int maxOut = ares_max_out(r, inFrames);
    if(maxOut > ocap[alt]){
        short *nb = (short *)realloc(obuf[alt], (size_t)maxOut * 4);
        if(!nb) return;
        obuf[alt] = nb; ocap[alt] = maxOut; }
    const int outFrames = ares_run(r, in, inFrames, obuf[alt]);
    const unsigned char *src = (const unsigned char *)obuf[alt];
    unsigned char *ring = alt ? g_ar2 : g_ar;
    const unsigned mask = (alt ? ARING2 : ARING) - 1;
    pthread_mutex_lock(&g_am);
    unsigned *wp = alt ? &g_aw2 : &g_aw;
    unsigned freeb = mask + 1 - (*wp - (alt ? g_ard2 : g_ard));
    if((unsigned)outFrames*4 > freeb){ g_adrop++; pthread_mutex_unlock(&g_am); return; }
    if(alt) g_alt_last = now_us();
    for(int b = 0; b < outFrames * 4; b++){ ring[*wp & mask] = src[b]; *wp += 1; }
    pthread_mutex_unlock(&g_am);
}

#define VQN 128
#define VQ_RESYNC 45
struct VSlot { unsigned char *buf; int cap; int len; };
static VSlot g_vq[VQN];
static unsigned g_vqh = 0, g_vqt = 0;
static pthread_mutex_t g_vm;
static pthread_cond_t  g_vc;
static pthread_t g_vtid;
static volatile int g_vdepth = 0;
static unsigned long g_vdropped = 0, g_vskipped = 0;

#define HW_DIR "/dev/shmem/cpd-hw"
#define HW_BIN "/fs/sda0/carplay/nbt_decoder"
static int g_hw = 0;
static char g_hw_dummy[16] = "-236";
static int g_hw_value_day = 15, g_hw_value_night = 18;
#define F_NIGHT "/dev/shmem/cpd-night"
#define F_HMIKEY "/dev/shmem/cpd-hmikey"
static volatile int g_night = 0;
static int g_msound = -1;
static char g_hw_bin[96] = HW_BIN;
static int g_hw_fps = 60;
#define HW_FAIL "/var/carplay_hwfail"
static volatile int g_hw_fd = -1, g_hw_live = 0;
static volatile long g_hw_video_ms = 0;
static long ms_now(void);
static void hw_write(const unsigned char *data, int len){
    const int fd = g_hw_fd;
    if(fd < 0) return;
    while(len > 0){
        const int w = (int)write(fd, data, len);
        if(w > 0){ data += w; len -= w; continue; }
        if(w < 0 && errno == EINTR) continue;
        g_hw_fd = -1; close(fd);
        { int f = open(HW_FAIL, O_WRONLY | O_CREAT | O_TRUNC, 0644); if(f >= 0) close(f); }
        printf("hw: the decoder stopped reading (%s), no picture until the head unit restarts\n", strerror(errno)); fflush(stdout);
        return;
    }
}
static void vq_push(const unsigned char *data, int len){
    if(g_hw) g_hw_video_ms = ms_now();
    pthread_mutex_lock(&g_vm);
    if(g_vqt - g_vqh >= VQN){ g_vdropped++; pthread_mutex_unlock(&g_vm); return; }
    VSlot *sl = &g_vq[g_vqt % VQN];
    if(sl->cap < len){
        free(sl->buf);
        sl->cap = len + 4096;
        sl->buf = (unsigned char *)malloc(sl->cap);
        if(!sl->buf){ sl->cap = 0; g_vdropped++; pthread_mutex_unlock(&g_vm); return; }
    }
    memcpy(sl->buf, data, len); sl->len = len;
    g_vqt++; g_vdepth = (int)(g_vqt - g_vqh);
    pthread_cond_signal(&g_vc);
    pthread_mutex_unlock(&g_vm);
}

static void send_key(unsigned code);

extern "C" {
int  kdInitializeNV(void);
void* eglGetDisplay(void*); unsigned eglInitialize(void*, int*, int*);
unsigned eglChooseConfig(void*, const int*, void**, int, int*);
void* eglCreateContext(void*, void*, void*, const int*);
unsigned eglMakeCurrent(void*, void*, void*, void*); unsigned eglSwapBuffers(void*, void*);
unsigned eglDestroyContext(void*, void*); unsigned eglTerminate(void*); int eglGetError(void);
unsigned glCreateShader(unsigned); void glShaderBinary(int, const unsigned*, unsigned, const void*, int);
unsigned glCreateProgram(void); void glAttachShader(unsigned, unsigned); void glLinkProgram(unsigned);
void glGetProgramiv(unsigned, unsigned, int*); void glUseProgram(unsigned);
int glGetAttribLocation(unsigned, const char*); int glGetUniformLocation(unsigned, const char*);
void glUniform1i(int, int); void glGenTextures(int, unsigned*); void glBindTexture(unsigned, unsigned);
void glTexParameteri(unsigned, unsigned, int); void glPixelStorei(unsigned, int);
void glTexImage2D(unsigned, int, int, int, int, int, unsigned, unsigned, const void*);
void glTexSubImage2D(unsigned, int, int, int, int, int, unsigned, unsigned, const void*);
void glVertexAttribPointer(unsigned, int, unsigned, unsigned char, int, const void*);
void glEnableVertexAttribArray(unsigned); void glDrawArrays(unsigned, int, int);
void glViewport(int, int, int, int); void glDisable(unsigned); void glEnable(unsigned);
void glBlendFunc(unsigned, unsigned); void glBlendEquation(unsigned);
void glBlendColor(float, float, float, float); unsigned glGetError(void);
void glGenFramebuffers(int, unsigned*); void glBindFramebuffer(unsigned, unsigned);
void glFramebufferTexture2D(unsigned, unsigned, unsigned, unsigned, int); unsigned glCheckFramebufferStatus(unsigned);
}
#include "nvshaders.h"

#define WIN_ID     1024UL
#define WALCTL     "/opt/sys/bin/WalControl"
#define LOCKF      "/dev/shmem/wal1024.pid"
#define LOCKF_TEST "/dev/shmem/waltest.pid"
static int g_chroma = 2;
static int g_fbo = 1;
static int g_vthreads = 1;
static int g_gsplit = 1;
static int g_autoshow = 1;
static int g_wcretry = 5;
#define F_LIVE   "/dev/shmem/cpd-live"
#define F_LOADING "/dev/shmem/cpd-loading"
#define F_HOLD   "/dev/shmem/cpd-hold"
#define F_LEAVE  "/dev/shmem/cpd-leave"
#define F_REHOLD "/dev/shmem/cpd-rehold"
static void ftouch(const char *p){ int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644); if(fd >= 0) close(fd); }
static unsigned long g_cam = 0;
static int g_cam_log = 1;
static volatile int g_cam_active = 0;
static unsigned long g_ovl[8]; static int g_novl = 0;
static volatile unsigned g_vbeat = 0;
static int g_stale = 0;
static long long g_dec_us = 0; static long g_dec_n = 0;
static unsigned long g_vresync = 0;
static long long g_last_show = 0;

static struct {
    wal::WalApplicationInterface *app;
    void *dpy, *ctx, *surf; KDWindow *kdw;
    unsigned prog; int la, lt;
    unsigned texY, texC[4];
    unsigned fbo, texFB;
    unsigned texU, texV, texW, fboC[4], texCF[4];
    int gs;
    float quad2[16];
    int fw, fh, cw, ch, pw, ph;
    unsigned char *yprev, *pl[4];
    int up, shown_win, locked;
    float quad[16];
    long long t_prep, t_up, t_draw, bytes; long n;
} G;

static int lock_alive(const char *f){
    char b[32]; int fd = open(f, O_RDONLY); if(fd < 0) return 0;
    int n = read(fd, b, sizeof b - 1); close(fd); if(n <= 0) return 0;
    b[n] = 0; long pid = strtol(b, 0, 10);
    return pid > 1 && pid != getpid() && (kill((pid_t)pid, 0) == 0 || errno == EPERM);
}
static void walctl(const char *args){
    char cmd[256]; snprintf(cmd, sizeof cmd, WALCTL " %s >/dev/null 2>&1", args);
    if(system(cmd) != 0){ printf("video: WalControl %s failed\n", args); fflush(stdout); }
}
#define F_SHOW "/dev/shmem/cpd-show"
static long ms_now(void){ struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); return ts.tv_sec*1000L+ts.tv_nsec/1000000L; }
static void cam_hide(void){
    g_cam_active = 1; walctl("1024 visible 0");
    printf("wal: camera %lu visible, hiding CarPlay\n", g_cam); fflush(stdout);
}
static void cam_restore(void){
    if(!g_grab){ g_cam_active = 0; int fd = open(F_SHOW, O_WRONLY | O_CREAT | O_TRUNC, 0644); if(fd >= 0) close(fd);
        printf("wal: camera gone, the plugin is told\n"); fflush(stdout); return; }
    g_cam_active = 0; walctl("zorder 1024 100"); walctl("1024 visible 1"); G.shown_win = 1;
    printf("wal: camera gone, CarPlay restored\n"); fflush(stdout);
}
static void wl_noop(void){}
static void wl_connected(void *self){ (void)self; }
static void wl_wcreated(void *self, unsigned id){ (void)self;
    if(g_cam_log){ printf("wal: window created id=%u\n", id); fflush(stdout); } }
static void wl_wdestroyed(void *self, unsigned id){ (void)self;
    if(g_cam_log){ printf("wal: window destroyed id=%u\n", id); fflush(stdout); }
    if(g_cam && id == (unsigned)g_cam) cam_restore(); }
static void ovl_raise(unsigned id){
    char c[48]; snprintf(c, sizeof c, "zorder %u 50", id); walctl(c);
    printf("wal: overlay %u raised above CarPlay\n", id); fflush(stdout);
}
static int is_ovl(unsigned id){ for(int i=0;i<g_novl;i++) if((unsigned)g_ovl[i]==id) return 1; return 0; }
static void wl_vis(void *self, unsigned id, void *a, void *b, char vis){ (void)self;(void)a;(void)b;
    if(id == (unsigned)WIN_ID) return;
    if(g_cam_log){ printf("wal: window %u visible=%d\n", id, vis ? 1 : 0); fflush(stdout); }
    if(g_cam && id == (unsigned)g_cam){ if(vis) cam_hide(); else cam_restore(); return; }
    if(vis && is_ovl(id)) ovl_raise(id); }
static void *g_wl_vtbl[9] = { (void*)wl_connected, (void*)wl_wcreated, (void*)wl_wdestroyed,
    (void*)wl_noop, (void*)wl_noop, (void*)wl_vis, (void*)wl_noop, (void*)wl_noop, (void*)wl_noop };
static void *g_wl_obj[1] = { (void*)g_wl_vtbl };

static unsigned shader_bin(unsigned type, const unsigned char *bin, unsigned len){
    unsigned sh = glCreateShader(type); if(!sh) return 0;
    while(glGetError()){}
    glShaderBinary(1, &sh, 0x890B, bin, (int)len);
    return glGetError() ? 0 : sh;
}
static int gfx_init(void){
    { char b[32]; int fd = open(LOCKF, O_WRONLY | O_CREAT | O_TRUNC, 0644);
      if(fd >= 0){ int n = snprintf(b, sizeof b, "%d\n", (int)getpid()); if(write(fd, b, n) != n){} close(fd); } }
    G.locked = 1;
    G.dpy = eglGetDisplay(0);
    if(!G.dpy || !eglInitialize(G.dpy, 0, 0)){ printf("video: EGL init failed 0x%x\n", eglGetError()); return -1; }
    static const int cattr[] = { 0x3033,4, 0x3040,4, 0x3025,24, 0x3029,0, 0x3034,-1,
                                 0x3024,8, 0x3023,8, 0x3022,8, 0x3021,8, 0x3032,0, 0x3031,0, 0x3028,-1, 0x3038 };
    void *cfg = 0; int ncfg = 0;
    if(!eglChooseConfig(G.dpy, cattr, &cfg, 1, &ncfg) || ncfg < 1){ printf("video: no EGL config\n"); return -1; }
    static const int xattr[] = { 0x3098, 2, 0x3038 };
    G.ctx = eglCreateContext(G.dpy, cfg, 0, xattr);
    if(!G.ctx){ printf("video: no EGL context 0x%x\n", eglGetError()); return -1; }
    G.app->createWindow(WIN_ID, G.dpy, cfg, &G.kdw, &G.surf, (wal::WalListener *)g_wl_obj);
    if(!G.surf || !eglMakeCurrent(G.dpy, G.surf, G.surf, G.ctx)){ printf("video: no window surface 0x%x\n", eglGetError()); return -1; }
    unsigned vs = shader_bin(0x8B31, vs_bin, vs_bin_len), fs = shader_bin(0x8B30, fs_bin, fs_bin_len);
    int ok = 0;
    if(vs && fs){ G.prog = glCreateProgram(); glAttachShader(G.prog, vs); glAttachShader(G.prog, fs);
                  glLinkProgram(G.prog); glGetProgramiv(G.prog, 0x8B82, &ok); }
    if(!ok){ printf("video: shader setup failed\n"); return -1; }
    G.la = glGetAttribLocation(G.prog, "a_position"); G.lt = glGetAttribLocation(G.prog, "a_texCoord");
    if(G.la < 0 || G.lt < 0){ printf("video: shader attributes missing\n"); return -1; }
    glUseProgram(G.prog);
    { int ls = glGetUniformLocation(G.prog, "s_atexture"); if(ls >= 0) glUniform1i(ls, 0); }
    float u0 = (g_flip & 2) ? 1.f : 0.f, u1 = 1.f - u0, v0 = (g_flip & 1) ? 1.f : 0.f, v1 = 1.f - v0;
    const float q[16] = { -1,-1, u0,v1,   1,-1, u1,v1,   -1,1, u0,v0,   1,1, u1,v0 };
    memcpy(G.quad, q, sizeof q);
    glVertexAttribPointer(G.la, 2, 0x1406, 0, 16, G.quad);     glEnableVertexAttribArray(G.la);
    glVertexAttribPointer(G.lt, 2, 0x1406, 0, 16, G.quad + 2); glEnableVertexAttribArray(G.lt);
    unsigned t5[5]; glGenTextures(5, t5); G.texY = t5[0]; for(int i = 0; i < 4; i++) G.texC[i] = t5[1+i];
    for(int i = 0; i < 5; i++){ glBindTexture(0x0DE1, t5[i]);
        glTexParameteri(0x0DE1, 0x2801, 0x2601); glTexParameteri(0x0DE1, 0x2800, 0x2601);
        glTexParameteri(0x0DE1, 0x2802, 0x812F); glTexParameteri(0x0DE1, 0x2803, 0x812F); }
    glPixelStorei(0x0CF5, 1);
    glDisable(0x0B71); glDisable(0x0BE2); glViewport(0, 0, 1280, 480);
    if(g_fbo){
        const float q2[16] = { -1,-1, 0,0,   1,-1, 1,0,   -1,1, 0,1,   1,1, 1,1 };
        memcpy(G.quad2, q2, sizeof q2);
        glGenTextures(1, &G.texFB); glBindTexture(0x0DE1, G.texFB);
        glTexParameteri(0x0DE1, 0x2801, 0x2601); glTexParameteri(0x0DE1, 0x2800, 0x2601);
        glTexParameteri(0x0DE1, 0x2802, 0x812F); glTexParameteri(0x0DE1, 0x2803, 0x812F);
        glTexImage2D(0x0DE1, 0, 0x1908, 1280, 480, 0, 0x1908, 0x1401, 0);
        glGenFramebuffers(1, &G.fbo); glBindFramebuffer(0x8D40, G.fbo);
        glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, G.texFB, 0);
        unsigned st = glCheckFramebufferStatus(0x8D40);
        glBindFramebuffer(0x8D40, 0);
        if(st != 0x8CD5){ printf("video: off-screen target not available (0x%x), drawing straight to the window\n", st); G.fbo = 0; }
    }
    G.up = 1;
    return 0;
}
static void session_hide(void){
    if(g_hw) return;
    if(G.shown_win){ walctl("1024 visible 0"); walctl("zorder 1024 1024"); G.shown_win = 0; }
}
static void session_show(void){
    if(g_hw) return;
    if(!G.shown_win && !g_cam_active){ walctl("zorder 1024 100"); walctl("1024 visible 1"); G.shown_win = 1; }
}
static void gfx_fini(void){
    if(G.shown_win){ walctl("1024 visible 0"); walctl("zorder 1024 1024"); G.shown_win = 0; }
    g_vbeat++;
    if(G.dpy){
        eglMakeCurrent(G.dpy, 0, 0, 0); g_vbeat++;
        if(G.surf) G.app->destroyWindow(WIN_ID);
        g_vbeat++;
        if(G.ctx) eglDestroyContext(G.dpy, G.ctx);
        eglTerminate(G.dpy); g_vbeat++;
    }
    if(G.locked){ unlink(LOCKF); G.locked = 0; }
}
static int gfx_resize(int fw, int fh, int cw, int ch){
    int s = g_chroma / 2; if(s < 1) s = 1;
    free(G.yprev); for(int i = 0; i < 4; i++) free(G.pl[i]);
    G.fw = fw; G.fh = fh; G.cw = cw; G.ch = ch; G.pw = cw / s; G.ph = ch / s;
    G.yprev = (unsigned char *)malloc((size_t)fw * fh);
    for(int i = 0; i < 4; i++) G.pl[i] = (unsigned char *)calloc(1, (size_t)G.pw * G.ph);
    if(!G.yprev || !G.pl[0] || !G.pl[1] || !G.pl[2] || !G.pl[3]) return -1;
    memset(G.yprev, 0, (size_t)fw * fh);
    glBindTexture(0x0DE1, G.texY); glTexImage2D(0x0DE1, 0, 0x1909, fw, fh, 0, 0x1909, 0x1401, G.yprev);
    for(int i = 0; i < 4; i++){ glBindTexture(0x0DE1, G.texC[i]);
        glTexImage2D(0x0DE1, 0, 0x1909, G.pw, G.ph, 0, 0x1909, 0x1401, G.pl[i]); }
    G.gs = 0;
    if(g_gsplit && s == 1){
        static const unsigned char white = 255;
        if(!G.texU){ unsigned t[3 + 4]; glGenTextures(7, t); G.texU = t[0]; G.texV = t[1]; G.texW = t[2];
            for(int i = 0; i < 4; i++) G.texCF[i] = t[3 + i];
            for(int i = 0; i < 7; i++){ glBindTexture(0x0DE1, t[i]);
                glTexParameteri(0x0DE1, 0x2801, 0x2601); glTexParameteri(0x0DE1, 0x2800, 0x2601);
                glTexParameteri(0x0DE1, 0x2802, 0x812F); glTexParameteri(0x0DE1, 0x2803, 0x812F); }
            glGenFramebuffers(4, G.fboC); }
        glBindTexture(0x0DE1, G.texU); glTexImage2D(0x0DE1, 0, 0x1909, G.pw, G.ph, 0, 0x1909, 0x1401, G.pl[0]);
        glBindTexture(0x0DE1, G.texV); glTexImage2D(0x0DE1, 0, 0x1909, G.pw, G.ph, 0, 0x1909, 0x1401, G.pl[0]);
        glBindTexture(0x0DE1, G.texW); glTexImage2D(0x0DE1, 0, 0x1909, 1, 1, 0, 0x1909, 0x1401, &white);
        int ok = 1;
        for(int i = 0; i < 4 && ok; i++){
            glBindTexture(0x0DE1, G.texCF[i]); glTexImage2D(0x0DE1, 0, 0x1908, G.pw, G.ph, 0, 0x1908, 0x1401, 0);
            glBindFramebuffer(0x8D40, G.fboC[i]); glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, G.texCF[i], 0);
            if(glCheckFramebufferStatus(0x8D40) != 0x8CD5) ok = 0; }
        glBindFramebuffer(0x8D40, 0);
        while(glGetError()){}
        G.gs = ok;
        if(!ok){ printf("video: gsplit targets not available, chroma stays on the CPU\n"); fflush(stdout); }
    }
    printf("video: stream %dx%d, chroma planes %dx%d (%d bytes per full frame%s)\n",
           fw, fh, G.pw, G.ph, G.gs ? fw*fh + 2*G.pw*G.ph : fw*fh + 4*G.pw*G.ph, G.gs ? ", gsplit" : ""); fflush(stdout);
    return 0;
}
static inline unsigned char sat2(int v){ v *= 2; return v > 255 ? 255 : (unsigned char)v; }
static void gfx_show(AVFrame *f){
    if(!G.up || f->width <= 0 || f->height <= 0 || !f->data[0] || !f->data[1] || !f->data[2]) return;
    int cw = (f->width + 1) / 2, ch = (f->height + 1) / 2;
    if(f->width != G.fw || f->height != G.fh){ if(gfx_resize(f->width, f->height, cw, ch) < 0){ G.up = 0; return; } }
    long long ta = now_us(), bytes = 0;
    const unsigned char *ysrc = f->data[0];
    if(f->linesize[0] != G.fw){
        for(int y = 0; y < G.fh; y++) memcpy(G.yprev + (size_t)y * G.fw, f->data[0] + (size_t)y * f->linesize[0], G.fw);
        ysrc = G.yprev; }
    static unsigned char Lp[256], Ln[256]; static int lut = 0;
    if(!lut){ for(int i = 0; i < 256; i++){ int d = i - 128; Lp[i] = d > 0 ? sat2(d) : 0; Ln[i] = d < 0 ? sat2(-d) : 0; } lut = 1; }
    int s = G.cw / G.pw;
    const unsigned char *usrc = f->data[1], *vsrc = f->data[2];
    if(G.gs){
        if(f->linesize[1] != G.pw){ for(int y = 0; y < G.ph; y++) memcpy(G.pl[0] + (size_t)y * G.pw, f->data[1] + (size_t)y * f->linesize[1], G.pw); usrc = G.pl[0]; }
        if(f->linesize[2] != G.pw){ for(int y = 0; y < G.ph; y++) memcpy(G.pl[1] + (size_t)y * G.pw, f->data[2] + (size_t)y * f->linesize[2], G.pw); vsrc = G.pl[1]; }
    }
    for(int y = 0; y < G.ph && !G.gs; y++){
        unsigned char *vp = G.pl[0] + (size_t)y * G.pw, *vn = G.pl[1] + (size_t)y * G.pw;
        unsigned char *upp = G.pl[2] + (size_t)y * G.pw, *un = G.pl[3] + (size_t)y * G.pw;
        if(s == 1){
            const unsigned char *us = f->data[1] + (size_t)y * f->linesize[1], *vs = f->data[2] + (size_t)y * f->linesize[2];
            int x = 0;
#ifdef __SSE2__
            const __m128i c128 = _mm_set1_epi8((char)0x80);
            for(; x + 16 <= G.pw; x += 16){
                __m128i U = _mm_loadu_si128((const __m128i *)(us + x));
                __m128i V = _mm_loadu_si128((const __m128i *)(vs + x));
                __m128i up_ = _mm_subs_epu8(U, c128), un_ = _mm_subs_epu8(c128, U);
                __m128i vp_ = _mm_subs_epu8(V, c128), vn_ = _mm_subs_epu8(c128, V);
                _mm_storeu_si128((__m128i *)(upp + x), _mm_adds_epu8(up_, up_));
                _mm_storeu_si128((__m128i *)(un  + x), _mm_adds_epu8(un_, un_));
                _mm_storeu_si128((__m128i *)(vp  + x), _mm_adds_epu8(vp_, vp_));
                _mm_storeu_si128((__m128i *)(vn  + x), _mm_adds_epu8(vn_, vn_));
            }
#endif
            for(; x < G.pw; x++){ unsigned u = us[x], v = vs[x];
                vp[x] = Lp[v]; vn[x] = Ln[v]; upp[x] = Lp[u]; un[x] = Ln[u]; }
        } else {
            int ya = y * 2, yb = ya + 1 < ch ? ya + 1 : ya;
            const unsigned char *u0 = f->data[1] + (size_t)ya * f->linesize[1], *u1 = f->data[1] + (size_t)yb * f->linesize[1];
            const unsigned char *v0 = f->data[2] + (size_t)ya * f->linesize[2], *v1 = f->data[2] + (size_t)yb * f->linesize[2];
            for(int x = 0; x < G.pw; x++){
                unsigned u = (u0[2*x] + u0[2*x+1] + u1[2*x] + u1[2*x+1] + 2) >> 2;
                unsigned v = (v0[2*x] + v0[2*x+1] + v1[2*x] + v1[2*x+1] + 2) >> 2;
                vp[x] = Lp[v]; vn[x] = Ln[v]; upp[x] = Lp[u]; un[x] = Ln[u]; }
        }
    }
    long long tb = now_us();
    glBindTexture(0x0DE1, G.texY);
    glTexSubImage2D(0x0DE1, 0, 0, 0, G.fw, G.fh, 0x1909, 0x1401, ysrc);
    bytes += (long long)G.fw * G.fh;
    if(G.gs){
        glBindTexture(0x0DE1, G.texU); glTexSubImage2D(0x0DE1, 0, 0, 0, G.pw, G.ph, 0x1909, 0x1401, usrc);
        glBindTexture(0x0DE1, G.texV); glTexSubImage2D(0x0DE1, 0, 0, 0, G.pw, G.ph, 0x1909, 0x1401, vsrc);
        bytes += 2LL * G.pw * G.ph;
    } else {
        for(int i = 0; i < 4; i++){ glBindTexture(0x0DE1, G.texC[i]);
            glTexSubImage2D(0x0DE1, 0, 0, 0, G.pw, G.ph, 0x1909, 0x1401, G.pl[i]); }
        bytes += 4LL * G.pw * G.ph;
    }
    long long tc = now_us();
    if(G.gs){
        const float h = 128.0f / 255.0f;
        if(!G.quad2[4]){ const float q2[16] = { -1,-1, 0,0,   1,-1, 1,0,   -1,1, 0,1,   1,1, 1,1 }; memcpy(G.quad2, q2, sizeof q2); }
        glVertexAttribPointer(G.la, 2, 0x1406, 0, 16, G.quad2); glVertexAttribPointer(G.lt, 2, 0x1406, 0, 16, G.quad2 + 2);
        glViewport(0, 0, G.pw, G.ph);
        for(int i = 0; i < 4; i++){
            unsigned csrc = i < 2 ? G.texV : G.texU;
            glBindFramebuffer(0x8D40, G.fboC[i]);
            if(!(i & 1)){
                glDisable(0x0BE2); glBindTexture(0x0DE1, csrc); glDrawArrays(5, 0, 4);
                glEnable(0x0BE2); glBlendEquation(0x800B); glBlendFunc(0x8001, 1); glBlendColor(h, h, h, 0.0f);
                glBindTexture(0x0DE1, G.texW); glDrawArrays(5, 0, 4);
            } else {
                glEnable(0x0BE2); glBlendEquation(0x8006); glBlendFunc(0x8001, 0); glBlendColor(h, h, h, 0.0f);
                glBindTexture(0x0DE1, G.texW); glDrawArrays(5, 0, 4);
                glBlendEquation(0x800B); glBlendFunc(1, 1);
                glBindTexture(0x0DE1, csrc); glDrawArrays(5, 0, 4);
            }
            glBlendEquation(0x8006); glBlendFunc(0x0306  , 1);
            glBindTexture(0x0DE1, G.texW); glDrawArrays(5, 0, 4);
        }
        glViewport(0, 0, 1280, 480);
        glBindFramebuffer(0x8D40, G.fbo ? G.fbo : 0);
        glVertexAttribPointer(G.la, 2, 0x1406, 0, 16, G.quad); glVertexAttribPointer(G.lt, 2, 0x1406, 0, 16, G.quad + 2);
    } else
    if(G.fbo){ glBindFramebuffer(0x8D40, G.fbo);
        glVertexAttribPointer(G.la, 2, 0x1406, 0, 16, G.quad); glVertexAttribPointer(G.lt, 2, 0x1406, 0, 16, G.quad + 2); }
    glDisable(0x0BE2); glBindTexture(0x0DE1, G.texY); glDrawArrays(5, 0, 4);
    glEnable(0x0BE2); glBlendFunc(0x8001  , 1  );
    static const struct { int pl; unsigned eq; float r, g, b; } P[8] = {
        { 1, 0x800B, 0.701f, 0, 0 }, { 3, 0x800B, 0, 0, 0.886f },
        { 0, 0x8006, 0.701f, 0, 0 }, { 2, 0x8006, 0, 0, 0.886f },
        { 0, 0x800B, 0, 0.357f, 0 }, { 2, 0x800B, 0, 0.172f, 0 },
        { 1, 0x8006, 0, 0.357f, 0 }, { 3, 0x8006, 0, 0.172f, 0 } };
    for(int i = 0; i < 8; i++){
        glBindTexture(0x0DE1, G.gs ? G.texCF[P[i].pl] : G.texC[P[i].pl]); glBlendEquation(P[i].eq);
        glBlendColor(P[i].r, P[i].g, P[i].b, 0.0f); glDrawArrays(5, 0, 4); }
    glDisable(0x0BE2);
    if(G.fbo){
        glBindFramebuffer(0x8D40, 0);
        glVertexAttribPointer(G.la, 2, 0x1406, 0, 16, G.quad2); glVertexAttribPointer(G.lt, 2, 0x1406, 0, 16, G.quad2 + 2);
        glBindTexture(0x0DE1, G.texFB); glDrawArrays(5, 0, 4);
    }
    eglSwapBuffers(G.dpy, G.surf);
    long long td = now_us();
    if(!G.shown_win && g_autoshow && !g_cam_active && g_grab){ walctl("zorder 1024 100"); walctl("1024 visible 1"); G.shown_win = 1;
        printf("video: first frame drawn, window shown\n"); fflush(stdout); }
    G.t_prep += tb - ta; G.t_up += tc - tb; G.t_draw += td - tc; G.bytes += bytes; G.n++;
    if(++g_shown % 300 == 0){
        static long long tprev = 0; long long tn = now_us();
        printf("shown=%ld fps=%.1f  ms/frame: decode=%.1f prep=%.1f upload=%.1f draw=%.1f  kB/frame=%lld  skipped=%lu resync=%lu vdrop=%lu  audio underruns=%lu drops=%lu\n",
               g_shown, tprev ? 300e6 / (double)(tn - tprev) : 0.0, g_dec_n ? g_dec_us / 1e3 / g_dec_n : 0.0,
               G.t_prep / 1e3 / G.n, G.t_up / 1e3 / G.n, G.t_draw / 1e3 / G.n,
               G.bytes / G.n / 1000, g_vskipped, g_vresync, g_vdropped, g_aunder, g_adrop); fflush(stdout);
        tprev = tn; G.t_prep = G.t_up = G.t_draw = G.bytes = 0; G.n = 0; g_dec_us = 0; g_dec_n = 0;
    }
}
static void *stall_watchdog(void *){
    unsigned last = g_vbeat; int idle = 0;
    for(;;){ sleep(1);
        if(g_vbeat != last){ last = g_vbeat; idle = 0; continue; }
        if(++idle >= 5){ static const char m[] = "video: GPU call stalled >5s -> hard exit\n";
            if(write(1, m, sizeof m - 1) < 0){} unlink(LOCKF); _exit(3); } }
    return 0;
}

#define FQN 2
static AVFrame *g_fq[FQN]; static int g_fqn = 0;
static pthread_mutex_t g_fm; static pthread_cond_t g_fc;
static void fq_drop_oldest(void){
    AVFrame *o = g_fq[0]; av_frame_unref(o);
    for(int i = 1; i < FQN; i++) g_fq[i-1] = g_fq[i];
    g_fq[FQN-1] = o; g_fqn--; g_vskipped++;
}
static void fq_push(AVFrame *f){
    pthread_mutex_lock(&g_fm);
    if(g_fqn == FQN) fq_drop_oldest();
    av_frame_move_ref(g_fq[g_fqn++], f);
    pthread_cond_signal(&g_fc);
    pthread_mutex_unlock(&g_fm);
}

static long long last_ok = 0;
static long long g_last_req = 0;
static int g_noout = 0;
static int g_held = 0;
static void kf_check(void){
    long long t = now_us();
    if(t - last_ok > 1000000 && t - g_last_req > 1000000 && g_noout >= (g_ld == 3 ? 2 : 1)){
        send_key(12); g_last_req = t;
        printf("video: no decodable frame, requesting key frame\n"); fflush(stdout);
    }
}
static int idle_push(int gl){
    if(g_ld != 3 || !g_held) return 0;
    g_held = 0;
    static unsigned char q[9 + 64] = { 'Q', '2', '6', '4', 0, 0, 1, 9, 0xF0 };
    static AVPacket *dp = NULL; if(!dp) dp = av_packet_alloc();
    if(!dp) return 0;
    dp->data = q; dp->size = 9;
    avcodec_send_packet(ctx, dp);
    int got = 0;
    while(avcodec_receive_frame(ctx, frm) == 0){
        got = 1; last_ok = now_us(); g_noout = 0;
        if(g_vthreads == 2){ fq_push(frm); continue; }
        if(gl){ gfx_show(frm); g_stale = 0; g_last_show = now_us(); }
    }
    if(!got){ g_noout += 2; kf_check(); }
    return got;
}
static void feed(unsigned char *data, int size){
    while(size > 0){
        int used = av_parser_parse2(parser, ctx, &pkt->data, &pkt->size,
                                    data, size, AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
        if(used < 0) break;
        data += used; size -= used;
        if(pkt->size <= 0) continue;
        long long td0 = now_us();
        g_noout++;
        if(avcodec_send_packet(ctx, pkt) != 0){ g_noout += 2; continue; }
        g_held = 1;
        while(avcodec_receive_frame(ctx, frm) == 0){
            long long td1 = now_us(); g_dec_us += td1 - td0; g_dec_n++; td0 = td1;
            last_ok = td1; g_noout = 0;
            if(g_vthreads == 2){ fq_push(frm); continue; }
            static int skipped_prev = 0;
            int behind = g_vdepth;
            int far = g_skip + 6;
            if((behind > far && td1 - g_last_show < 100000) || (behind > g_skip && behind <= far && !skipped_prev)){
                g_vskipped++; g_stale = 1; skipped_prev = 1; continue; }
            skipped_prev = 0;
            gfx_show(frm); g_stale = 0; g_last_show = now_us();
        }
    }
    kf_check();
}

static void packet_loop(unsigned char *vbuf, int gl){
    while(!g_quit){
        if(gl) g_vbeat++;
        pthread_mutex_lock(&g_vm);
        if(g_vqh == g_vqt && !g_quit){
            struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_nsec += 30000000; if(ts.tv_nsec >= 1000000000){ ts.tv_sec++; ts.tv_nsec -= 1000000000; }
            pthread_cond_timedwait(&g_vc, &g_vm, &ts);
        }
        if(g_quit){ pthread_mutex_unlock(&g_vm); break; }
        if(g_vqh == g_vqt){
            pthread_mutex_unlock(&g_vm);
            if(idle_push(gl)) continue;
            if(gl && g_stale){ gfx_show(frm); g_stale = 0; }
            continue;
        }
        if(g_vqt - g_vqh > VQ_RESYNC){
            g_vqh = g_vqt; g_vdepth = 0;
            pthread_mutex_unlock(&g_vm);
            avcodec_flush_buffers(ctx); g_stale = 0; g_vresync++;
            send_key(12);
            continue;
        }
        VSlot *sl = &g_vq[g_vqh % VQN];
        int len = sl->len;
        if(len > BODYMAX - 64) len = BODYMAX - 64;
        memcpy(vbuf, sl->buf, len); memset(vbuf + len, 0, 64);
        g_vqh++; g_vdepth = (int)(g_vqt - g_vqh);
        pthread_mutex_unlock(&g_vm);
        feed(vbuf, len);
    }
}
static void *decode_thread(void *){
    unsigned char *vbuf = (unsigned char *)malloc(BODYMAX);
    if(vbuf){ packet_loop(vbuf, 0); free(vbuf); }
    return 0;
}
static void draw_loop(void){
    AVFrame *cur = av_frame_alloc();
    while(!g_quit && cur){
        g_vbeat++;
        int got = 0;
        pthread_mutex_lock(&g_fm);
        if(!g_fqn && !g_quit){
            struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_nsec += 30000000; if(ts.tv_nsec >= 1000000000){ ts.tv_sec++; ts.tv_nsec -= 1000000000; }
            pthread_cond_timedwait(&g_fc, &g_fm, &ts);
        }
        if(g_fqn){
            while(g_fqn > 1) fq_drop_oldest();
            av_frame_unref(cur); av_frame_move_ref(cur, g_fq[0]); g_fqn = 0; got = 1;
        }
        pthread_mutex_unlock(&g_fm);
        if(got){ gfx_show(cur); g_last_show = now_us(); }
    }
}

static volatile int g_vready = 0;
static int window_taken(void){
    FILE *f = popen(WALCTL " info 2>/dev/null", "r");
    if(!f) return -1;
    char line[160]; int seen = 0, any = 0;
    while(fgets(line, sizeof line, f)){
        const char *p = strstr(line, "Window id:");
        if(!p) continue;
        any = 1;
        if(atol(p + 10) == (long)WIN_ID) seen = 1;
    }
    pclose(f);
    return any ? seen : -1;
}
static void wait_window_free(void){
    const long t0 = ms_now();
    int said = 0;
    for(;;){
        const int r = window_taken();
        const long waited = ms_now() - t0;
        if(r == 0){ printf("start: window %lu is free (waited %ld ms)\n", WIN_ID, waited); fflush(stdout); return; }
        if(r < 0){ printf("start: the window list could not be read, going on\n"); fflush(stdout); return; }
        if(!said){ said = 1; printf("start: window %lu is still held by the head unit, waiting\n", WIN_ID); fflush(stdout); }
        if(waited > 90000){ printf("start: window %lu still held after 90 s, going on\n", WIN_ID); fflush(stdout); return; }
        if(g_quit) return;
        usleep(300000);
    }
}
static void *video_thread(void *){
    unsigned char *vbuf = (unsigned char *)malloc(BODYMAX);
    if(!vbuf){ g_vready = -1; return 0; }
    if(lock_alive(LOCKF) || lock_alive(LOCKF_TEST)){
        printf("video: window %lu is owned by another cpd/waltest. Stop it first (slay cpd; slay waltest)\n", WIN_ID);
        g_vready = -1; return 0; }
    wait_window_free();
    kdInitializeNV();
    wal::WalApplicationInterface app; G.app = &app;
    if(gfx_init() < 0){ gfx_fini(); g_vready = -1; return 0; }
    { pthread_t wt; pthread_create(&wt, NULL, stall_watchdog, NULL); }
    g_vready = 1;
    if(g_vthreads == 2){
        pthread_t dt; int have = pthread_create(&dt, NULL, decode_thread, NULL) == 0;
        if(have){ printf("video: two threads (decode / draw)\n"); fflush(stdout); draw_loop();
            pthread_mutex_lock(&g_vm); pthread_cond_signal(&g_vc); pthread_mutex_unlock(&g_vm);
            pthread_join(dt, NULL); }
        else { printf("video: decode thread failed, one thread\n"); fflush(stdout); g_vthreads = 1; packet_loop(vbuf, 1); }
    } else packet_loop(vbuf, 1);
    gfx_fini();
    free(vbuf);
    return 0;
}

static int hw_pid_alive(void){
    char b[24]; int fd = open(HW_DIR "/pid", O_RDONLY);
    if(fd < 0) return 0;
    int n = read(fd, b, sizeof b - 1); close(fd);
    if(n <= 0) return 0;
    b[n] = 0;
    const int pid = atoi(b);
    return pid > 1 && kill(pid, 0) == 0;
}
static void hw_text(const char *path, const char *text){
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if(fd < 0) return;
    if(write(fd, text, strlen(text)) < 0){}
    close(fd);
}
static void hw_value_put(void){
    const int v = g_night ? g_hw_value_night : g_hw_value_day;
    if(v >= 0){ char t[16]; snprintf(t, sizeof t, "%d\n", v); hw_text(HW_DIR "/decoder.value", t); }
    else unlink(HW_DIR "/decoder.value");
}
static volatile int g_hw_nudge = 0;
static volatile long g_hw_idle_ms = 0;
static int g_hw_show_s = 40;
static void hw_evidence(void){
    if(system("(tail -25 /var/carplay_dec.log | sed 's/^/dec: /'; sloginfo 2>/dev/null | grep -E 'NEW STREAM|processEventClosed|NEW WINDOW.[0-9]' | tail -8 | cut -c1-230 | sed 's/^/slog: /') 2>/dev/null &") != 0){}
}
static void *hw_ctl_thread(void *){
    int shown = -1, live = -1, asked = 0, live_file = 0, gate_said = 0, stall_said = 0; long last_state = 0, nudged = 0;
    while(!g_quit){
        const long t = ms_now();
        const int l = g_hw_live, open_gate = t >= g_hw_show_s * 1000L;
        if(l && !open_gate && !gate_said){ gate_said = 1; printf("hw: picture held until %d s after the start of the head unit\n", g_hw_show_s); fflush(stdout); }
        if(l && open_gate && !live_file){ live_file = 1; ftouch(F_LIVE); unlink(F_LOADING); }
        if(!l) live_file = 0;
        const int want = g_grab && l && open_gate;
        if(want != shown){ shown = want; if(want) unlink(HW_DIR "/hidden"); else ftouch(HW_DIR "/hidden");
            printf("hw: picture %s\n", want ? "wanted" : "hidden"); fflush(stdout); }
        if(l != live || t - last_state >= 1000){ live = l; last_state = t; hw_text(HW_DIR "/state", l ? "state=running\n" : "state=stopped\n"); }
        if(l && !asked){ asked = 1; send_key(12); }
        if(g_hw_nudge && want && t - g_hw_video_ms > 2500 && t - nudged > 2500){ nudged = t; send_key(12); }
        if(!l) asked = 0;
        if(access(HW_DIR "/keyframe", F_OK) == 0){ unlink(HW_DIR "/keyframe"); send_key(12);
            printf("hw: key frame asked for the decoder\n"); fflush(stdout); }
        if(access(HW_DIR "/camera.gone", F_OK) == 0){ unlink(HW_DIR "/camera.gone");
            if(!g_grab) ftouch(F_SHOW);
            printf("hw: camera gone, %s\n", g_grab ? "the hold page has the focus" : "the plugin is told"); fflush(stdout);
            hw_evidence(); }
        if(l && !stall_said && t - g_hw_idle_ms > 10000){ stall_said = 1;
            printf("hw: the decoder has not taken the stream for 10 s\n"); fflush(stdout);
            hw_evidence(); }
        if(stall_said && t - g_hw_idle_ms < 1000){ stall_said = 0;
            printf("hw: the decoder takes the stream again\n"); fflush(stdout); }
        usleep(50000);
    }
    return 0;
}
static void *hw_thread(void *){
    { char b[32]; int fd = open(LOCKF, O_WRONLY | O_CREAT | O_TRUNC, 0644);
      if(fd >= 0){ int n = snprintf(b, sizeof b, "%d\n", (int)getpid()); if(write(fd, b, n) != n){} close(fd); } }
    mkdir(HW_DIR, 0755);
    static const char *const places[] = { "/fs/ram3/cpd-h264", "/tmp/cpd-h264", "/var/cpd-h264", "/fs/sda0/carplay/cpd-h264" };
    const char *fifo = 0;
    for(unsigned i = 0; i < sizeof places / sizeof places[0] && !fifo; i++){
        struct stat st;
        if(mkfifo(places[i], 0600) == 0 || (errno == EEXIST && stat(places[i], &st) == 0 && S_ISFIFO(st.st_mode))) fifo = places[i];
        else { printf("hw: no pipe at %s (%s)\n", places[i], strerror(errno)); fflush(stdout); }
    }
    if(!fifo){ printf("hw: no place for the stream pipe, stopping\n"); fflush(stdout); g_vready = -1; return 0; }
    printf("hw: stream pipe %s\n", fifo); fflush(stdout);
    ftouch(HW_DIR "/hidden");
    if(!strcmp(g_hw_dummy, "off")) ftouch(HW_DIR "/dummy.off");
    else { unlink(HW_DIR "/dummy.off"); hw_text(HW_DIR "/dummy.id", g_hw_dummy); }
    printf("hw: placeholder stream %s\n", g_hw_dummy); fflush(stdout);
    hw_text(HW_DIR "/decoder.stale", "0\n");
    hw_value_put();
    int nudge = 0;
    if(hw_pid_alive()){ nudge = access(HW_DIR "/nostale", F_OK) != 0;
        printf("hw: decoder already running, using it%s\n", nudge ? " (it hides a still picture, key frames keep it up)" : ""); fflush(stdout); }
    else if(access(HW_DIR "/started", F_OK) == 0){
        printf("hw: the decoder already ran since the head unit started and is gone; not starting it twice, no picture until the head unit restarts\n"); fflush(stdout);
        g_vready = 1; return 0;
    } else if(access(g_hw_bin, X_OK) != 0){
        printf("hw: %s is missing\n", g_hw_bin); fflush(stdout);
        g_vready = -1; return 0;
    } else {
        { struct stat st; if(stat("/var/carplay_dec.log", &st) == 0 && st.st_size > 512 * 1024){ if(truncate("/var/carplay_dec.log", 0) != 0){} } }
        wait_window_free();
        ftouch(HW_DIR "/started");
        ftouch(HW_DIR "/nostale");
        char cmd[512];
        snprintf(cmd, sizeof cmd, "cd " HW_DIR " && LD_LIBRARY_PATH=/proc/boot:/lib:/usr/lib:/opt/sys/lib:/fs/sda0/lib %s"
                 " --input %s --size 1280x480 --fps %d --hw </dev/null >>/var/carplay_dec.log 2>&1 & echo $! > " HW_DIR "/pid", g_hw_bin, fifo, g_hw_fps);
        const int rc = system(cmd);
        printf("hw: decoder started rc=%d\n", rc); fflush(stdout);
    }
    g_vready = 1;
    int fd = -1;
    while(!g_quit && fd < 0){ fd = open(fifo, O_WRONLY | O_NONBLOCK); if(fd < 0) usleep(200000); }
    if(fd < 0) return 0;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
    g_hw_fd = fd;
    printf("hw: decoder is reading the stream\n"); fflush(stdout);
    g_hw_nudge = nudge; g_hw_idle_ms = ms_now();
    pthread_t ctl; const int have_ctl = pthread_create(&ctl, 0, hw_ctl_thread, 0) == 0;
    unsigned long dropped = 0;
    unsigned char *vbuf = (unsigned char *)malloc(BODYMAX);
    while(!g_quit && vbuf){
        int len = 0;
        pthread_mutex_lock(&g_vm);
        if(g_vqh == g_vqt){
            g_hw_idle_ms = ms_now();
            struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_nsec += 30000000; if(ts.tv_nsec >= 1000000000){ ts.tv_sec++; ts.tv_nsec -= 1000000000; }
            pthread_cond_timedwait(&g_vc, &g_vm, &ts);
        }
        if(g_vqh != g_vqt){
            VSlot *sl = &g_vq[g_vqh % VQN];
            len = sl->len > BODYMAX ? BODYMAX : sl->len;
            memcpy(vbuf, sl->buf, len);
            g_vqh++; g_vdepth = (int)(g_vqt - g_vqh);
        }
        const unsigned long d = g_vdropped;
        pthread_mutex_unlock(&g_vm);
        if(len) hw_write(vbuf, len);
        if(d != dropped){ dropped = d; send_key(12); printf("hw: the decoder fell behind, %lu packets dropped, key frame asked\n", d); fflush(stdout); }
    }
    if(have_ctl) pthread_join(ctl, 0);
    free(vbuf);
    ftouch(HW_DIR "/hidden");
    hw_text(HW_DIR "/state", "state=stopped\n");
    return 0;
}
#define CMDFILE "/dev/shmem/cpd.cmd"
static const struct { const char *name; unsigned code; } g_keys[] = {
    {"left",100},{"right",101},{"seldown",104},{"selup",105},{"back",106},{"up",113},{"down",114},
    {"home",200},{"play",201},{"pause",202},{"playpause",203},{"next",204},{"prev",205},
    {"siri",5},{"siriup",6},
};
static void send_key(unsigned code){ send_msg(8, &code, 4); }
#define F_ADAPTER "/dev/shmem/cpd-adapter"
#define F_LASTDEV "/var/carplay_lastdev"
#define F_MICMODE "/var/carplay_mic"
static Adapter g_ad;
static pthread_mutex_t g_adm;
static volatile int g_ad_hold = 0;
static void ad_publish(void){
    char t[1024];
    pthread_mutex_lock(&g_adm);
    const int n = ad_render(&g_ad, t, sizeof t);
    pthread_mutex_unlock(&g_adm);
    int fd = open(F_ADAPTER ".tmp", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if(fd < 0) return;
    if(write(fd, t, n) != n){}
    close(fd);
    rename(F_ADAPTER ".tmp", F_ADAPTER);
}
static void ad_load(void){
    char b[32]; int fd = open(F_LASTDEV, O_RDONLY);
    if(fd >= 0){
        const int n = read(fd, b, sizeof b - 1); close(fd);
        if(n >= 17 && ad_is_mac(b, n)){ memcpy(g_ad.last, b, 17); g_ad.last[17] = 0; } }
    fd = open(F_MICMODE, O_RDONLY);
    if(fd >= 0){
        const int n = read(fd, b, sizeof b - 1); close(fd);
        if(n > 0){ b[n] = 0; g_ad.mic = !strncmp(b, "car", 3) ? 1 : !strncmp(b, "box", 3) ? 2 : !strncmp(b, "phone", 5) ? 3 : 0; } }
}
static void ad_save_last(void){
    int fd = open(F_LASTDEV, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if(fd < 0) return;
    if(write(fd, g_ad.last, 17) != 17){}
    close(fd);
}
static void ad_message(unsigned type, const unsigned char *b, int n){
    char was[18];
    int changed = 0;
    pthread_mutex_lock(&g_adm);
    strcpy(was, g_ad.last);
    if(type == 0x0d || (type == 0x0e && !g_ad.name[0])){ ad_copy(g_ad.name, sizeof g_ad.name, (const char *)b, n); changed = 1; }
    else if(type == 0x12) changed = ad_paired(&g_ad, (const char *)b, n);
    else if(type == 0x19) changed = ad_settings(&g_ad, (const char *)b, n);
    else if(type == 2){ if(g_ad.pairing){ ad_pair(&g_ad, 0); changed = 1; } }
    else if(type == 4){ ad_unplugged(&g_ad); changed = 1; }
    const int newlast = strcmp(was, g_ad.last) != 0;
    pthread_mutex_unlock(&g_adm);
    if(newlast) ad_save_last();
    if(changed) ad_publish();
}
static void ad_mic(int mode){
    static const char *const names[3] = { "car", "box", "phone" };
    static const unsigned codes[3] = { 7, 15, 21 };
    send_key(codes[mode - 1]);
    g_mic_mode = mode;
    if(mode != 1) g_mic_want = 0;
    int fd = open(F_MICMODE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if(fd >= 0){ if(write(fd, names[mode - 1], strlen(names[mode - 1])) < 0){} close(fd); }
    pthread_mutex_lock(&g_adm); g_ad.mic = mode; pthread_mutex_unlock(&g_adm);
}
static int ad_command(const char *w){
    static const unsigned zero = 0;
    if(!strcmp(w, "disconnect")){ g_ad_hold = 1; send_msg(0x0f, NULL, 0); }
    else if(!strcmp(w, "pair")){ g_ad_hold = 1; send_msg(0x0f, NULL, 0);
        pthread_mutex_lock(&g_adm); ad_pair(&g_ad, 1); pthread_mutex_unlock(&g_adm); }
    else if(!strcmp(w, "pairstop")){ g_ad_hold = 0;
        pthread_mutex_lock(&g_adm); ad_pair(&g_ad, 0); pthread_mutex_unlock(&g_adm); }
    else if(!strcmp(w, "mic=car")) ad_mic(1);
    else if(!strcmp(w, "mic=box")) ad_mic(2);
    else if(!strcmp(w, "mic=phone")) ad_mic(3);
    else if(!strncmp(w, "connect=", 8) && ad_is_mac(w + 8, (int)strlen(w + 8))){
        char m[18]; memcpy(m, w + 8, 17); m[17] = 0;
        g_ad_hold = 1;
        pthread_mutex_lock(&g_adm); ad_pair(&g_ad, 0); pthread_mutex_unlock(&g_adm);
        send_msg(0x11, m, 18); }
    else if(!strcmp(w, "factory")){ g_ad_hold = 0; send_msg(0x77, &zero, 4);
        pthread_mutex_lock(&g_adm); g_ad.ndev = 0; g_ad.last[0] = 0; ad_unplugged(&g_ad); ad_pair(&g_ad, 0); pthread_mutex_unlock(&g_adm);
        unlink(F_LASTDEV); }
    else return 0;
    ad_publish();
    printf("cmd: adapter %s\n", w); fflush(stdout);
    return 1;
}
static void run_cmd(const char *w){
    if(!strcmp(w, "sel")){ send_key(104); usleep(80000); send_key(105); printf("cmd: sel (104,105)\n"); fflush(stdout); return; }
    for(unsigned i = 0; i < sizeof(g_keys)/sizeof(g_keys[0]); i++)
        if(!strcmp(w, g_keys[i].name)){ send_key(g_keys[i].code); printf("cmd: %s (%u)\n", w, g_keys[i].code); fflush(stdout); return; }
    if(w[0] >= '0' && w[0] <= '9'){ unsigned c = (unsigned)strtoul(w, 0, 0); send_key(c); printf("cmd: code %u\n", c); fflush(stdout); return; }
    if(ad_command(w)) return;
    printf("cmd: unknown '%s'\n", w); fflush(stdout);
}
static void *cmd_thread(void *){
    char buf[256];
    unlink(CMDFILE);
    while(!g_quit){
        usleep(100000);
        {
            int want = access(F_HOLD, F_OK) == 0;
            if(want != g_grab){ g_grab = want;
                if(want){ g_ar_want = now_us(); session_show(); } else session_hide();
                printf("hold: iDrive %s the hold page -> CarPlay %s\n", want ? "is on" : "left", want ? "shown" : "hidden"); fflush(stdout); }
        }
        {
            const int night = access(F_NIGHT, F_OK) == 0;
            if(night != g_night){ g_night = night;
                if(g_hw) hw_value_put();
                send_key(night ? 16 : 17);
                printf("light: headlights %s -> %s theme\n", night ? "on" : "off", night ? "night" : "day"); fflush(stdout); }
        }
        if(unlink(F_HMIKEY) == 0) hmi_menu();
        int fd = open(CMDFILE, O_RDONLY);
        if(fd < 0) continue;
        int n = read(fd, buf, sizeof(buf) - 1);
        close(fd); unlink(CMDFILE);
        if(n <= 0) continue;
        buf[n] = 0;
        for(char *w = strtok(buf, " \t\r\n"); w; w = strtok(NULL, " \t\r\n")){ run_cmd(w); usleep(120000); }
    }
    return 0;
}

static int  g_knob_on  = 1;
static int  g_knob_inv = 0;
static int  g_wifi5g   = 1;
static int  g_mfl_inv  = 0;
static int  g_mfl_dir  = 0;
static long g_mfl_t    = 0;
typedef void (*kfn_v)(void*);  typedef int  (*kfn_add)(void*, void*);
typedef void (*kfn_cli)(void*, const char*, const char*, int, int);  typedef void (*kfn_set)(void*, unsigned);
static kfn_set g_k_setNotif; static kfn_v g_k_start; static void *g_k_conn, *g_k_cli; static volatile int g_k_att;
static int g_k_lastpos = -1, g_k_push = 0; static unsigned g_k_tilt = 0;
static uint32_t k_le32(const unsigned char*p){ return p[0]|(p[1]<<8)|(p[2]<<16)|((uint32_t)p[3]<<24); }
static uint16_t k_le16(const unsigned char*p){ return (uint16_t)(p[0]|(p[1]<<8)); }
static long k_now(void){ struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); return ts.tv_sec*1000L+ts.tv_nsec/1000000L; }

static void knob_rotary(int delta){
    if(!g_grab) return;
    if(g_knob_inv) delta = -delta;
    unsigned code = delta > 0 ? 101 : 100;
    int n = delta > 0 ? delta : -delta; if(n > 10) n = 10;
    for(int i = 0; i < n; i++){ send_key(code); usleep(15000); }
}
static void knob_push(int down){ if(g_grab && down){ send_key(104); usleep(60000); send_key(105); } }
static void fstamp(const char *p){
    char b[24]; int n = snprintf(b, sizeof b, "%ld\n", ms_now());
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if(fd >= 0){ if(write(fd, b, n) != n){} close(fd); }
}
static void knob_tilt(unsigned dir){
    if(!g_grab) return;
    printf("knob: tilt %u\n", dir); fflush(stdout);
    switch(dir){
        case 1: send_key(113); break;
        case 4: send_key(114); break;
        case 2: fstamp(F_REHOLD); send_key(204); break;
        case 8: fstamp(F_REHOLD); send_key(205); break;
        default: break;
    }
}
static unsigned char g_hk[7];
static void knob_hardkey(int slot, int down){
    int edge = down && !g_hk[slot];
    g_hk[slot] = down ? 1 : 0;
    if(!edge || !g_grab) return;
    printf("knob: key %d\n", slot); fflush(stdout);
    switch(slot){
        case 1: fstamp(F_REHOLD); send_key(200); break;
        case 2: fstamp(F_REHOLD); break;
        case 0: ftouch(F_LEAVE); break;
        case 4: fstamp(F_REHOLD); send_key(203); break;
        case 6: fstamp(F_REHOLD); send_key(5); break;
        default: fstamp(F_REHOLD); break;
    }
    if(slot == 3 || slot == 4) g_ar_want = now_us() + 1200000;
}
static volatile unsigned g_ccs_src = 0, g_ccs_dst = 0, g_ccs_counter = 0, g_ccs_known = 0, g_hmi_src = 0, g_hmi_dst = 0;
static volatile unsigned g_own_c1 = 0x100, g_own_c2 = 0x100; static volatile long g_own_until = 0;
static void knob_feed(const unsigned char *pl, unsigned ln){
    if(ln < 32 || k_le32(pl+4) != 2) return;
    uint8_t fb = pl[16], inst = pl[17], op = pl[20]; uint16_t fkt = k_le16(pl+18);
    uint32_t dlen = k_le32(pl+28); const unsigned char *d = pl+32;
    if(ln < 32+dlen) dlen = ln-32;
    if(fb == 0x15 && inst == 0x02 && op == 0xC && fkt == 0xC30 && dlen >= 1){
        long now = k_now(); int v = d[0], zone = 0;
        if(v <= 0x7e) zone = 1; else if(v >= 0x81) zone = -1;
        if(zone != 0){
            if(zone != g_mfl_dir || now - g_mfl_t >= 400){
                if(g_grab){ unsigned next = g_mfl_inv ? 205 : 204, prev = g_mfl_inv ? 204 : 205;
                    send_key(zone > 0 ? next : prev);
                    printf("mfl: wheel value 0x%02x -> %s track (%u)\n", v, zone > 0 ? "next" : "previous", zone > 0 ? next : prev); fflush(stdout); }
                g_mfl_dir = zone; g_mfl_t = now;
            }
        } else g_mfl_dir = 0;
        return;
    }
    if(fb == 0xE5 && op == 0xC && inst == 0x0F && fkt == 0xC06){ g_hmi_dst = k_le16(pl+12); g_hmi_src = k_le16(pl+14); return; }
    if(fb != 0xE5 || op != 0xC || inst != 0x01) return;
    if(fkt == 0xC10 && dlen >= 7){
        if(d[2]==0xFF || d[5]!=0x1E){ g_k_lastpos = -1; return; }
        int pos = (d[3]<<8)|d[4];
        if(d[6]!=0 || g_k_lastpos<0){ g_k_lastpos = pos; return; }
        int delta = (int)(int16_t)(uint16_t)(pos - g_k_lastpos); g_k_lastpos = pos;
        if(delta) knob_rotary(delta);
    } else if(fkt == 0xC20 && dlen >= 7){
        if(d[2]==0xFF) return;
        if(k_now() < g_own_until && (d[2] == g_own_c1 || d[2] == g_own_c2)) return;
        g_ccs_dst = k_le16(pl+12); g_ccs_src = k_le16(pl+14); g_ccs_counter = d[2]; g_ccs_known = 1;
        uint8_t st=d[3], dir=d[4], clus=d[5], sens=d[6];
        if(st > 2) return; int down = st != 0;
        if(clus == 0x1E){ if(sens==1 && down!=g_k_push){ g_k_push=down; knob_push(down); } }
        else if(clus == 0x1D){ unsigned tk=(down&&dir)?dir:0; if(tk!=g_k_tilt){ if(tk)knob_tilt(tk); g_k_tilt=tk; } }
        else if(clus == 0x00){ if(!down) memset(g_hk, 0, sizeof g_hk); else for(int b=0;b<7;b++) if(sens==(1u<<b)) knob_hardkey(b, 1); }
    }
}
typedef void (*sfn_ctor)(void*, void*, void*, unsigned, unsigned, unsigned, const void*, const void*, int);
typedef void (*sfn_wint)(void*, const int*); typedef int (*sfn_send)(void*, int);
static sfn_ctor g_s_ctor; static sfn_wint g_s_wint; static sfn_send g_s_send; static kfn_v g_s_dtor;
static pthread_mutex_t g_dm;
static volatile unsigned g_m_client = 0xffffffffu, g_m_dev = 0;
static volatile unsigned g_cm_addr = 0, g_cm_inst = 0;
static volatile int g_ar_result = 0; static volatile unsigned g_ar_fkt = 0, g_ar_handle = 0;
static int dsi_request(unsigned id, const unsigned char *p, unsigned n){
    if(!g_s_ctor || !g_s_wint || !g_s_send || !g_s_dtor || !g_k_cli || !g_k_att) return -1;
    uint64_t st[(0xBC + 64) / 8 + 1]; memset(st, 0, sizeof st);
    char *cli = (char *)g_k_cli;
    pthread_mutex_lock(&g_dm);
    g_s_ctor(st, cli + 0x130, cli + 0x138, 0x100u, 7u, id, cli + 0x110, cli + 0x118, 0);
    for(unsigned i = 0; i < n; i += 4){ int w = 0; memcpy(&w, p + i, n - i < 4 ? n - i : 4); g_s_wint(st, &w); }
    int rc = g_s_send(st, -1);
    g_s_dtor(st);
    pthread_mutex_unlock(&g_dm);
    return rc;
}
static void put32(unsigned char *p, unsigned v){ p[0]=v; p[1]=v>>8; p[2]=v>>16; p[3]=v>>24; }
static int aroute(int build){
    if(!g_asrc) return 0;
    for(int w = 0; w < 50 && (g_m_client == 0xffffffffu || !g_cm_addr) && !g_quit; w++) usleep(100000);
    if(g_m_client == 0xffffffffu || !g_cm_addr){
        printf("aroute: not possible (%s)\n", g_m_client == 0xffffffffu ? "MOST registration not answered" : "no ConnectionMaster in the registry"); fflush(stdout);
        return 0; }
    unsigned char m[40]; memset(m, 0, sizeof m);
    unsigned handle = 0x4E00u | (unsigned)(getpid() & 0xff), fkt = build ? 0x053 : 0x054;
    put32(m, g_m_client);
    put32(m + 4, 0); put32(m + 8, 1); put32(m + 12, 0);
    m[16] = g_cm_addr; m[17] = g_cm_addr >> 8; m[18] = g_m_dev; m[19] = g_m_dev >> 8;
    m[20] = 0x03; m[21] = (unsigned char)g_cm_inst; m[22] = fkt; m[23] = fkt >> 8; m[24] = 0x6;
    put32(m + 28, g_m_client); put32(m + 32, 4);
    m[36] = handle >> 8; m[37] = handle; m[38] = 0x00; m[39] = g_aconn;
    g_ar_handle = handle; g_ar_fkt = fkt; g_ar_result = 0;
    if(build){ int fd = open(AROUTE_FLAG, O_WRONLY | O_CREAT | O_TRUNC, 0644); if(fd >= 0) close(fd); }
    int rc = dsi_request(0x2, m, sizeof m);
    printf("aroute: %s 0x%02X -> ConnectionMaster 03/%02X at %04X, own address %04X, send rc=%d\n",
           build ? "build" : "remove", g_aconn, g_cm_inst, g_cm_addr, g_m_dev, rc); fflush(stdout);
    if(rc != 0) return 0;
    for(int w = 0; w < 60 && !g_ar_result; w++) usleep(50000);
    int r = g_ar_result; g_ar_fkt = 0;
    if(!build && r == 1) unlink(AROUTE_FLAG);
    if(build && r == -1) unlink(AROUTE_FLAG);
    return r;
}
static int hmi_key_msg(unsigned src, unsigned dst, unsigned counter, unsigned status, unsigned bit){
    unsigned char m[44]; memset(m, 0, sizeof m);
    put32(m, g_m_client);
    put32(m + 4, 0); put32(m + 8, 1); put32(m + 12, 0);
    m[16] = dst; m[17] = dst >> 8; m[18] = src; m[19] = src >> 8;
    m[20] = 0xE5; m[21] = 0x01; m[22] = 0x20; m[23] = 0x0C; m[24] = 0xC;
    put32(m + 28, g_m_client); put32(m + 32, 7);
    m[36] = 0x01; m[37] = 0x1D; m[38] = counter; m[39] = status; m[42] = bit;
    return dsi_request(0x2, m, sizeof m);
}
static unsigned hmi_next_counter(unsigned c){ c = (c + 1) & 0xff; return c == 0xff ? 0 : c; }
static void hmi_menu(void){
    unsigned src = g_ccs_src, dst = g_ccs_dst; const char *from = "last controller key";
    if(!src || !dst){ src = g_hmi_src; dst = g_hmi_dst; from = "controller's periodic message"; }
    if(g_grab){ printf("hmikey: MENU not sent, CarPlay is on screen\n"); fflush(stdout); return; }
    if(g_m_client == 0xffffffffu){ printf("hmikey: MENU not sent, no MOST registration\n"); fflush(stdout); return; }
    if(!src || !dst){ printf("hmikey: MENU not sent, the controller's address has not been seen yet\n"); fflush(stdout); return; }
    const unsigned known = g_ccs_known, c1 = hmi_next_counter(g_ccs_counter), c2 = hmi_next_counter(c1);
    g_ccs_counter = c2; g_own_c1 = c1; g_own_c2 = c2; g_own_until = k_now() + 1500;
    int r0 = 0;
    if(!known){ r0 = hmi_key_msg(src, dst, 0xFF, 3, 0); usleep(100000); }
    const int r1 = hmi_key_msg(src, dst, c1, 1, 0x01);
    usleep(100000);
    const int r2 = hmi_key_msg(src, dst, c2, 0, 0x01);
    printf("hmikey: MENU to the HMI (%04X->%04X from the %s, counters %02x %02x%s), send rc=%d %d %d\n",
           src, dst, from, c1, c2, known ? "" : ", controller silent so far: ff first", r0, r1, r2); fflush(stdout);
}
static void most_info(unsigned id, const unsigned char *pl, unsigned ln){
    if(id == 0x80000000u && ln >= 6){
        unsigned c = k_le32(pl), d = k_le16(pl + 4);
        printf("most: registered, client %u, own address %04X%s\n", c, d, c == 0xffffffffu ? " (REFUSED)" : ""); fflush(stdout);
        g_m_dev = d; g_m_client = c;
    } else if(id == 0xC0000001u && ln >= 4){
        unsigned cnt = k_le32(pl); if(cnt > 1024 || 4 + cnt * 4 > ln) return;
        for(unsigned i = 0; i < cnt; i++){ unsigned a = k_le16(pl + 4 + i * 4), k = k_le16(pl + 6 + i * 4);
            if((k >> 8) == 0x03){ if(g_cm_addr != a){ printf("most: ConnectionMaster 03/%02X at %04X\n", k & 255, a); fflush(stdout); }
                g_cm_inst = k & 255; g_cm_addr = a; return; } }
    } else if(id == 0x80000001u && ln >= 32 && pl[16] == 0x03 && g_ar_fkt && k_le16(pl + 18) == g_ar_fkt){
        unsigned op = pl[20], dl = k_le32(pl + 28);
        if(op == 0xD && dl >= 2 && ln >= 34 && (unsigned)((pl[32] << 8) | pl[33]) == g_ar_handle) g_ar_result = 1;
        else if(op == 0x9 || op == 0xF) g_ar_result = -1;
    }
}
static void on_k_att(void *s){ g_k_att = 1;
    static const unsigned SUBS[]={0xC0000002u,0xC0000003u,0xC0000001u,0x80000001u,0x80000002u,
        0x80000003u,0x80000004u,0x80000005u,0x80000006u,0x80000007u};
    if(g_asrc){
        static const char nm[] = "CPD_AUDIO"; unsigned char rq[4 + 12]; memset(rq, 0, sizeof rq);
        put32(rq, sizeof nm); memcpy(rq + 4, nm, sizeof nm);
        int rc = dsi_request(0xF, rq, sizeof rq);
        printf("most: registration sent rc=%d\n", rc); fflush(stdout); }
    for(int i=0;i<10;i++) g_k_setNotif(s, SUBS[i]);
    printf("knob: MOST attached (controller FBlock 0xE5)\n"); fflush(stdout); }
static void on_k_det(void *s){ (void)s; }
static void on_k_dat(void *self, void *is){ (void)self; if(!is) return;
    unsigned char *p = (unsigned char*)is;
    uint32_t ln = *(uint32_t*)(p+0x08); unsigned char *pl = *(unsigned char**)(p+0x10);
    if(g_asrc && pl && ln && ln <= 8192) most_info(*(uint32_t*)(p+0x48), pl, ln);
    if(pl && ln>=32 && ln<=4096) knob_feed(pl, ln); }
static void *knob_run(void *a){ (void)a; g_k_start(g_k_conn); return 0; }
static void knob_init(void){
    void *lib = dlopen("libsys_dsi_colibry.so.3", RTLD_NOW|RTLD_GLOBAL);
    if(!lib) lib = dlopen("/opt/sys/lib/libsys_dsi_colibry.so.3", RTLD_NOW|RTLD_GLOBAL);
    if(!lib){ printf("knob: no DSI lib (%s)\n", dlerror()); fflush(stdout); return; }
    kfn_v   connCtor = (kfn_v)  dlsym(lib,"_ZN14CDSIConnectionC1Ev");
    kfn_add connAdd  = (kfn_add)dlsym(lib,"_ZN14CDSIConnection3addER10CDSIClient");
    g_k_start        = (kfn_v)  dlsym(lib,"_ZN14CDSIConnection5startEv");
    kfn_cli cliCtor  = (kfn_cli)dlsym(lib,"_ZN10CDSIClientC1EPKcS1_ii");
    g_k_setNotif     = (kfn_set)dlsym(lib,"_ZN10CDSIClient15setNotificationEj");
    kfn_v   attachIf = (kfn_v)  dlsym(lib,"_ZN10CDSIClient15attachInterfaceEv");
    void *vt = dlsym(lib,"_ZTV10CDSIClient");
    if(g_asrc){
        g_s_ctor = (sfn_ctor)dlsym(lib,"_ZN11CDSIOStreamC1ER11CDSIChannelR13CDSITCPSocketN3DSI11RequestTypeENS4_7CommandEjRK8SPartyIDS9_i");
        g_s_wint = (sfn_wint)dlsym(lib,"_ZN11CDSIOStream5writeIiEEvRKT_");
        g_s_send = (sfn_send)dlsym(lib,"_ZN11CDSIOStream4sendEi");
        g_s_dtor = (kfn_v)dlsym(lib,"_ZN11CDSIOStreamD1Ev");
        if(!g_s_ctor || !g_s_wint || !g_s_send || !g_s_dtor){ printf("most: DSI send symbols missing, the audio source cannot be requested\n"); fflush(stdout); }
    }
    if(!connCtor||!connAdd||!g_k_start||!cliCtor||!g_k_setNotif||!vt){ printf("knob: DSI syms missing\n"); fflush(stdout); return; }
    g_k_conn = calloc(1,0x800); connCtor(g_k_conn);
    g_k_cli  = calloc(1,0x800); cliCtor(g_k_cli, "DSYSMOSTServer", "MOSTSubSystemIntel", 4, 4);
    void **v = (void**)calloc(16,sizeof(void*)); memcpy(v,(char*)vt+8,16*sizeof(void*));
    v[3]=(void*)on_k_att; v[4]=(void*)on_k_det; v[7]=(void*)on_k_dat; *(void***)g_k_cli = v;
    connAdd(g_k_conn, g_k_cli);
    pthread_t th; pthread_create(&th, 0, knob_run, 0);
    for(int i=0;i<30 && !g_k_att;i++) usleep(100000);
    for(int t=0; t<20 && !g_k_att && attachIf; t++){ attachIf(g_k_cli); for(int i=0;i<30 && !g_k_att;i++) usleep(100000); }
    if(!g_k_att){ printf("knob: MOST not attached\n"); fflush(stdout); }
}

static void *knob_init_thread(void *){ knob_init(); return 0; }

static const char *cmd_name(unsigned c){
    switch(c){
        case 1000: return "supportWifi"; case 1001: return "autoConnectEnable"; case 1002: return "wifiConnect";
        case 1003: return "scanningDevice"; case 1004: return "deviceFound"; case 1005: return "deviceNotFound";
        case 1006: return "connectDeviceFailed"; case 1007: return "btConnected"; case 1008: return "btDisconnected";
        case 1009: return "wifiConnected"; case 1010: return "wifiDisconnected"; case 1011: return "btPairStart";
        case 1012: return "wifiPair"; default: return "";
    }
}
static void log_text(const char *what, const unsigned char *b, int n){
    char t[100]; int k = 0;
    for(int i = 0; i < n && k < (int)sizeof t - 1; i++){ unsigned char c = b[i]; if(c >= 32 && c < 127) t[k++] = (char)c; }
    t[k] = 0; printf("dongle: %s \"%s\"\n", what, t); fflush(stdout);
}
static void send_open(int W, int H, int FPS){
    unsigned openb[7] = { (unsigned)W,(unsigned)H,(unsigned)FPS, 5, 49152, 2, 2 };
    send_msg(1, openb, sizeof(openb));
    send_int_file("/tmp/night_mode", (unsigned)g_night);
    send_int_file("/tmp/hand_drive_mode", 0);
    send_int_file("/tmp/charge_mode", 0);
    send_file("/tmp/box_name", "AutoBox", 7);
    send_int_file("/tmp/screen_dpi", 160);
    if(g_msound >= 0){ char j[40]; const int n = snprintf(j, sizeof j, "{\"mediaSound\":%d}", g_msound ? 1 : 0);
        send_msg(0x19, j, n);
        printf("dongle: sound quality %s asked, in force after the adapter starts again\n", g_msound ? "DVD" : "CD"); fflush(stdout); }
}

static void on_crash(int sig){
    if(g_crashing) _exit(3);
    g_crashing = 1; g_quit = 1;
    static const char m[] = "\ncpd: FAULT, cleaning up\n";
    if(write(1, m, sizeof m - 1) < 0){}
    for(int i = 0; i < 60 && g_astarted && !g_aclosed; i++) usleep(10000);
    if(G.shown_win){ G.shown_win = 0; walctl("1024 visible 0"); walctl("zorder 1024 1024"); }
    if(g_mme_detached) mme_route(1);
    static const char e[] = "cpd: exit after fault\n";
    if(write(1, e, sizeof e - 1) < 0){}
    (void)sig; _exit(2);
}
int main(int argc, char **argv){
    pthread_mutex_init(&g_lm, NULL); g_lm_ok = 1;
    if(lock_alive(LOCKF)){ printf("cpd is already running, this one exits\n"); fflush(stdout); return 0; }
    g_logfd = open(LOGFILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    printf("cpd start (pid %d, build " __DATE__ " " __TIME__ ")\n", (int)getpid()); fflush(stdout);
    signal(SIGINT, on_quit); signal(SIGTERM, on_quit); signal(SIGPIPE, SIG_IGN);
    signal(SIGSEGV, on_crash); signal(SIGBUS, on_crash); signal(SIGILL, on_crash); signal(SIGFPE, on_crash); signal(SIGABRT, on_crash);
    signal(SIGHUP, SIG_IGN);
    { int n = 1;
      for(int i = 1; i < argc; i++){
          char *eq = strchr(argv[i], '=');
          if(!eq){ argv[n++] = argv[i]; continue; }
          if(!strncmp(argv[i], "audio=", 6)) g_audio_off = (atoi(eq+1) == 0);
          else if(!strncmp(argv[i], "asrc=", 5)){ g_asrc_set = 1; g_asrc = !strcmp(eq+1, "browser") || !strcmp(eq+1, "f6"); if(g_asrc) g_arate = 48000;
            if(!strcmp(eq+1, "f6")){ g_aconn = 0xF6; g_adev = "input_stereo_1"; } }
          else if(!strncmp(argv[i], "adev=", 5)){ const char *d = eq+1; const char *sl = strrchr(d, '/'); g_audiodev = sl ? sl+1 : d; }
          else if(!strncmp(argv[i], "mme=", 4)){ g_mme_zone = atoi(eq+1); const char *c = strchr(eq+1, ':'); g_mme_out = c ? atoi(c+1) : 0; }
          else if(!strncmp(argv[i], "chroma=", 7)) g_chroma = (atoi(eq+1) >= 4) ? 4 : 2;
          else if(!strncmp(argv[i], "flip=", 5)) g_flip = atoi(eq+1) & 3;
          else if(!strncmp(argv[i], "show=", 5)) g_autoshow = atoi(eq+1) != 0;
          else if(!strncmp(argv[i], "hw=", 3)) g_hw = atoi(eq+1) != 0;
          else if(!strncmp(argv[i], "hwdummy=", 8)) snprintf(g_hw_dummy, sizeof g_hw_dummy, "%s", eq+1);
          else if(!strncmp(argv[i], "hwvalue=", 8)) g_hw_value_day = g_hw_value_night = atoi(eq+1);
          else if(!strncmp(argv[i], "msound=", 7)) g_msound = atoi(eq+1);
          else if(!strncmp(argv[i], "mic=", 4)) g_mic_mode = !strcmp(eq+1, "car") ? 1 : !strcmp(eq+1, "box") ? 2 : !strcmp(eq+1, "phone") ? 3 : 0;
          else if(!strncmp(argv[i], "micgain=", 8)) g_mic_gain = atoi(eq+1);
          else if(!strncmp(argv[i], "aec=", 4)) g_aec_on = atoi(eq+1) != 0;
          else if(!strncmp(argv[i], "hwday=", 6)) g_hw_value_day = atoi(eq+1);
          else if(!strncmp(argv[i], "hwnight=", 8)) g_hw_value_night = atoi(eq+1);
          else if(!strncmp(argv[i], "hwshow=", 7)) g_hw_show_s = atoi(eq+1);
          else if(!strncmp(argv[i], "hwbin=", 6)) snprintf(g_hw_bin, sizeof g_hw_bin, "%s", eq+1);
          else if(!strncmp(argv[i], "hwfps=", 6)) g_hw_fps = atoi(eq+1) == 60 ? 60 : 30;
          else if(!strncmp(argv[i], "fbo=", 4)) g_fbo = atoi(eq+1) != 0;
          else if(!strncmp(argv[i], "vthreads=", 9)) g_vthreads = atoi(eq+1) == 2 ? 2 : 1;
          else if(!strncmp(argv[i], "gsplit=", 7)) g_gsplit = atoi(eq+1) != 0;
          else if(!strncmp(argv[i], "asm=", 4)) g_asm = atoi(eq+1) != 0;
          else if(!strncmp(argv[i], "threads=", 8)) g_threads = atoi(eq+1);
          else if(!strncmp(argv[i], "ld=", 3)) g_ld = atoi(eq+1);
          else if(!strncmp(argv[i], "skip=", 5)){ g_skip = atoi(eq+1); if(g_skip < 1) g_skip = 1; if(g_skip > 20) g_skip = 20; }
          else if(!strncmp(argv[i], "deblock=", 8)) g_deblock = atoi(eq+1) != 0;
          else if(!strncmp(argv[i], "knob=", 5)) g_knob_on = atoi(eq+1) != 0;
          else if(!strncmp(argv[i], "knobinv=", 8)) g_knob_inv = atoi(eq+1) != 0;
          else if(!strncmp(argv[i], "mflinv=", 7)) g_mfl_inv = atoi(eq+1) != 0;
          else if(!strncmp(argv[i], "wifi5g=", 7)) g_wifi5g = atoi(eq+1) != 0;
          else if(!strncmp(argv[i], "wcretry=", 8)){ g_wcretry = atoi(eq+1); if(g_wcretry < 2) g_wcretry = 2; if(g_wcretry > 60) g_wcretry = 60; }
          else if(!strncmp(argv[i], "cam=", 4)) g_cam = strtoul(eq+1, 0, 0);
          else if(!strncmp(argv[i], "camlog=", 7)) g_cam_log = atoi(eq+1) != 0;
          else if(!strncmp(argv[i], "ovl=", 4)){ const char *p = eq+1; while(*p && g_novl < 8){
              g_ovl[g_novl++] = strtoul(p, 0, 0); const char *c = strchr(p, ','); if(!c) break; p = c+1; } }
          else printf("unknown option %s\n", argv[i]);
      }
      argc = n; }
    amix_init(&g_mix);
    pthread_mutex_init(&g_am, NULL); pthread_mutex_init(&g_sm, NULL); pthread_mutex_init(&g_dm, NULL);
    unlink(F_LIVE); unlink(F_LOADING); unlink(F_LEAVE); unlink(F_REHOLD); unlink(F_SHOW);
    unlink(F_HMIKEY);
    g_night = access(F_NIGHT, F_OK) == 0;
    printf("light: %s theme at start\n", g_night ? "night" : "day"); fflush(stdout);
    if(!g_hw && access("/var/carplay_hw", F_OK) == 0) g_hw = 1;
    if(unlink("/var/carplay_hw_once") == 0){ g_hw = 1; printf("hw: /var/carplay_hw_once taken, hardware video for this start only\n"); fflush(stdout); }
    if(g_hw && access(HW_FAIL, F_OK) == 0){ g_hw = 0; printf("hw: " HW_FAIL " exists, drawing in software\n"); fflush(stdout); }
    if(!g_asrc_set && access("/var/carplay_f6", F_OK) == 0){ g_asrc = 1; g_arate = 48000; g_aconn = 0xF6; g_adev = "input_stereo_1"; }
    else if(!g_asrc_set && access("/var/carplay_noasrc", F_OK) != 0){ g_asrc = 1; g_arate = 48000; }
    if(g_asrc && !g_knob_on){ printf("asrc=browser needs the MOST client: knob=0 ignored\n"); g_knob_on = 1; }
    int W=1280, H=480, FPS=30;
    if(argc>=4){ W=atoi(argv[1]); H=atoi(argv[2]); FPS=atoi(argv[3]); }

    usbd_device_ident_t ident = { 0x1314, 0x1521,
        USBD_CONNECT_WILDCARD, USBD_CONNECT_WILDCARD, USBD_CONNECT_WILDCARD };
    usbd_funcs_t funcs = { _USBDI_NFUNCS, on_insert, on_remove, on_event };
    usbd_connect_parm_t parm;
    memset(&parm, 0, sizeof(parm));
    parm.vusb=USB_VERSION; parm.vusbd=USBD_VERSION; parm.ident=&ident; parm.funcs=&funcs;
    if(usbd_connect(&parm, &g_conn)){ printf("usbd_connect failed\n"); return 1; }

    const AVCodec *dec = avcodec_find_decoder(AV_CODEC_ID_H264);
    parser = av_parser_init(AV_CODEC_ID_H264);
    if(!g_asm) av_force_cpu_flags(0);
    ctx = avcodec_alloc_context3(dec);
    ctx->thread_count = g_threads > 0 ? g_threads : 1;
    if(!g_deblock) ctx->skip_loop_filter = AVDISCARD_ALL;
    if(g_ld && parser) parser->flags |= PARSER_FLAG_COMPLETE_FRAMES;
    if(g_ld == 1){ ctx->flags |= AV_CODEC_FLAG_LOW_DELAY; ctx->thread_type = FF_THREAD_SLICE; }
    if(g_ld == 3){ ctx->thread_count = 2; av_log_set_level(AV_LOG_QUIET); }
    printf("decoder: ld=%d skip=%d\n", g_ld, g_skip); fflush(stdout);
    printf("decoder: cpu flags 0x%x, threads %d, deblock %d\n", av_get_cpu_flags(), ctx->thread_count, g_deblock); fflush(stdout);
    av_log_set_level(AV_LOG_FATAL);
    if(avcodec_open2(ctx, dec, NULL) < 0){ printf("codec open failed\n"); return 1; }
    pkt = av_packet_alloc(); frm = av_frame_alloc();
    pthread_mutex_init(&g_vm, NULL); pthread_cond_init(&g_vc, NULL);
    pthread_mutex_init(&g_fm, NULL); pthread_cond_init(&g_fc, NULL);
    for(int i = 0; i < FQN; i++) g_fq[i] = av_frame_alloc();
    if(pthread_create(&g_vtid, NULL, g_hw ? hw_thread : video_thread, NULL) != 0){ printf("video thread failed\n"); return 1; }
    for(int i = 0; i < 2000 && !g_vready && !g_quit; i++) usleep(50000);
    if(g_vready != 1){ printf("window setup failed\n"); return 1; }
    pthread_mutex_init(&g_adm, NULL);
    ad_load();
    if(g_mic_mode) g_ad.mic = g_mic_mode; else if(g_ad.mic == 1) g_mic_mode = 1;
    ad_publish();
    { pthread_t ct; pthread_create(&ct, NULL, cmd_thread, NULL); }
    if(g_aec_on){ g_aec_ok = aec_init(&g_aec) == 0; printf("aec: echo canceller %s\n", g_aec_ok ? "on" : "failed to start, off"); fflush(stdout); }
    { pthread_t mt; pthread_create(&mt, NULL, mic_thread, NULL); }
    if(g_knob_on){ pthread_t kt; pthread_create(&kt, NULL, knob_init_thread, NULL); }
    printf("window up, waiting for dongle\n"); fflush(stdout);

    unsigned char *body = (unsigned char*)usbd_alloc(BODYMAX);
    unsigned      *hdr  = (unsigned*)usbd_alloc(16);

    while(!g_quit){
        g_fail = 0; g_devgone = 0;
        while(!g_quit && !g_ready) usleep(100000);
        if(g_quit) break;
        printf("dongle present, starting session\n"); fflush(stdout);

        unsigned my_gen = g_gen;
        avcodec_flush_buffers(ctx);
        pthread_mutex_lock(&g_vm); g_vqh = g_vqt; g_vdepth = 0; pthread_mutex_unlock(&g_vm);
        send_open(W, H, FPS);
        printf("dongle: open sent\n"); fflush(stdout);
        if(!g_audio_off && !g_asrc) mme_route(0);

        time_t t_sess = time(NULL), last_hb = t_sess, last_open = t_sess, last_wc = 0, last_prog = 0, t_first = 0;
        int got_msg = 0, wifi_init = 0, phone = 0, wc_n = 0, rd_err = 0, first_video = 0;
        static unsigned char seen[256]; memset(seen, 0, sizeof seen);
        while(!g_quit && g_ready && g_gen == my_gen){
            time_t now = time(NULL);
            if(now - last_hb >= 2){ send_msg(170, NULL, 0); last_hb = now; }
            if(!got_msg && now - last_open >= 3 && now - t_sess < 30){
                send_open(W, H, FPS); last_open = now;
                printf("dongle: silent, open sent again\n"); fflush(stdout); }
            if(!wifi_init && (got_msg || now - t_sess >= 6)){
                if(!got_msg){ printf("dongle: still silent after 6 s, continuing anyway\n"); fflush(stdout); t_first = now; }
                send_key(1000); send_key(g_wifi5g ? 25 : 24); wifi_init = 1;
                printf("dongle: wifiEnable + wifi%s\n", g_wifi5g ? "5g" : "24g"); fflush(stdout);
                if(g_mic_mode){ send_key(g_mic_mode == 1 ? 7 : g_mic_mode == 2 ? 15 : 21);
                    printf("dongle: microphone of the %s asked\n", g_mic_mode == 1 ? "car" : g_mic_mode == 2 ? "adapter" : "phone"); fflush(stdout); } }
            if(wifi_init && !phone && !g_ad_hold){
                time_t ref = t_first; if(last_prog > ref) ref = last_prog; if(last_wc > ref) ref = last_wc;
                if(now - ref >= (wc_n ? g_wcretry : 2)){
                    send_key(1002); last_wc = now; wc_n++;
                    printf("dongle: wifiConnect (#%d)\n", wc_n); fflush(stdout); }
            }
            int r = read_exact(hdr, 16, 2000);
            if(r < 0){
                if(++rd_err == 40){ printf("usb: read keeps failing\n"); fflush(stdout); }
                usleep(50000); continue; }
            rd_err = 0;
            if(r < 16) continue;
            if(hdr[0] != (unsigned)MAGIC) continue;
            unsigned blen = hdr[1], type = hdr[2];
            if(blen > BODYMAX) blen = BODYMAX;
            if(blen){ r = read_exact(body, blen, 2000); } else r = 0;
            if(!got_msg){ got_msg = 1; t_first = time(NULL);
                printf("dongle: first message (type %u) %ld s after open\n", type, (long)(t_first - t_sess)); fflush(stdout); }
            if(type == 6 && r > 20){
                if(!first_video){ first_video = 1; phone = 1; g_hw_live = 1; if(!g_hw){ ftouch(F_LIVE); unlink(F_LOADING); } printf("dongle: first video packet\n"); fflush(stdout); }
                vq_push(body + 20, r - 20);
            } else if(type == 7 && r > 12){
                unsigned decodeType = *(unsigned*)body, audioType = *(unsigned*)(body + 8);
                int payload = r - 12;
                if(payload == 1){ printf("audio: stream %u command %d\n", audioType, (int)body[12]); fflush(stdout);
                    if(g_mic_mode == 1){ const int c = body[12];
                        if(c == 8 || c == 4) g_mic_want = 1; else if(c == 9 || c == 5) g_mic_want = 0; } }
                else if(payload == 4) audio_volume(audioType, *(float*)(body + 4), *(float*)(body + 12));
                else if(payload > 4) audio_feed(decodeType, audioType, body + 12, payload);
            } else if(type == 170){
                send_msg(170, NULL, 0);
            } else if(type == 2){
                phone = 1; last_prog = time(NULL); g_ad_hold = 0;
                ad_message(2, body, 0);
                pthread_mutex_lock(&g_am); amix_init(&g_mix); pthread_mutex_unlock(&g_am);
                ftouch(F_LOADING);
                printf("dongle: phone plugged (phoneType %u)\n", r >= 4 ? *(unsigned*)body : 0u); fflush(stdout);
            } else if(type == 4){
                phone = 0; first_video = 0; g_hw_live = 0; g_mic_want = 0; last_prog = time(NULL); unlink(F_LIVE); unlink(F_LOADING);
                ad_message(4, body, 0);
                printf("dongle: phone unplugged\n"); fflush(stdout);
            } else if(type == 3){
                last_prog = time(NULL);
                printf("dongle: phase %u\n", r >= 4 ? *(unsigned*)body : 0u); fflush(stdout);
            } else if(type == 8 && r >= 4){
                unsigned c = *(unsigned*)body;
                if(c >= 1003 && c <= 1012 && c != 1005 && c != 1006 && c != 1008 && c != 1010) last_prog = time(NULL);
                printf("dongle: command %u %s\n", c, cmd_name(c)); fflush(stdout);
            } else if(type == 0x2a && r >= 4){
                static int n_media = 0, n_call = 0, n_other = 0;
                unsigned sub = *(unsigned*)body;
                if(sub == 1 || sub == 100){
                    int *cnt = sub == 1 ? &n_media : &n_call;
                    if(*cnt < 40){ (*cnt)++;
                        char t[560]; int k = 0;
                        for(int i = 4; i < r && k < (int)sizeof t - 1; i++){ unsigned char c = body[i];
                            if(c >= 32 && c < 127) t[k++] = (char)c; else if(c >= 128) t[k++] = '?'; }
                        t[k] = 0; printf("dongle: meta %u: %s\n", sub, t); fflush(stdout);
                        { int hi = 0; for(int i = 4; i < r; i++) if(body[i] >= 128){ hi = 1; break; }
                          if(hi){ char hx[1000]; int h = 0; for(int i = 4; i < r && h < 900; i++) h += sprintf(hx + h, "%02x", body[i]);
                                  printf("dongle: meta %u hex: %s\n", sub, hx); fflush(stdout); } } }
                } else if(n_other < 12){ n_other++; printf("dongle: meta %u len %d\n", sub, r); fflush(stdout); }
            } else if(type == 0x0d || type == 0x0e || type == 0xcc || type == 0x14 || type == 0x19){
                log_text(type == 0x0d ? "bt name" : type == 0x0e ? "wifi name" : type == 0xcc ? "version" :
                         type == 0x14 ? "manufacturer" : "box settings", body, r);
                if(type == 0x0d || type == 0x0e || type == 0x19) ad_message(type, body, r);
            } else if(type == 0x12){
                log_text("paired list", body, r); ad_message(type, body, r);
            } else if(type != 7 && type != 6){
                unsigned char *sc = &seen[type & 255];
                if(*sc < 5){ (*sc)++; printf("dongle: message type 0x%x len %d\n", type, r); fflush(stdout); }
            }
        }

        g_hw_live = 0; g_mic_want = 0; unlink(F_LIVE); unlink(F_LOADING);
        printf("dongle gone, ending session\n"); fflush(stdout);
        if(g_mme_detached) mme_route(1);
        session_hide();
    }
    pthread_mutex_lock(&g_vm); pthread_cond_signal(&g_vc); pthread_mutex_unlock(&g_vm);
    unlink(F_LIVE); unlink(F_LOADING);
    pthread_join(g_vtid, NULL);
    if(g_athread) pthread_join(g_atid, NULL);
    if(g_mme_detached) mme_route(1);
    usleep(300000);
    return 0;
}
