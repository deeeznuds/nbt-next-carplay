#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "../adapter.h"

static int g_fail = 0;
static void check(int ok, const char *what){
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if(!ok) g_fail++;
}

int main(){
    Adapter a; memset(&a, 0, sizeof a);
    char out[1024];

    const char *box = "{\"uuid\":\"651e\",\"productType\":\"A15W\",\"WiFiChannel\":36,\"DevList\":[{\"id\":\"DE:AD:BE:EF:00:03\",\"type\":\"CarPlay\",\"name\":\"lePhone\",\"index\":\"1\"},{\n\t\"id\":\t\"DE:AD:BE:EF:00:08\",\n\t\"type\":\t\"AndroidAuto\",\n\t\"name\":\t\"Pixel 10\"}]}";
    check(ad_settings(&a, box, (int)strlen(box)) == 1 && a.ndev == 2, "device list read from the settings message");
    check(!strcmp(a.dev[0].mac, "DE:AD:BE:EF:00:03") && !strcmp(a.dev[0].name, "lePhone") && !strcmp(a.dev[0].type, "CarPlay"), "first device fields");
    check(!strcmp(a.dev[1].name, "Pixel 10") && !strcmp(a.dev[1].type, "AndroidAuto"), "second device with spaced JSON");

    const char *phone = "{\"MDLinkType\":\"CarPlay\",\"MDModel\":\"iPhone18,4\",\"MDOSVersion\":\"23D5089e\",\"btMacAddr\":\"DE:AD:BE:EF:00:08\",\"cpuTemp\":53}";
    check(ad_settings(&a, phone, (int)strlen(phone)) == 1 && !strcmp(a.model, "iPhone18,4") && !strcmp(a.os, "23D5089e") && !strcmp(a.mac, "DE:AD:BE:EF:00:08"), "connected phone read");
    check(a.ndev == 2 && !strcmp(a.dev[0].mac, "DE:AD:BE:EF:00:08") && !strcmp(a.dev[1].mac, "DE:AD:BE:EF:00:03"), "connected phone moved to the top, list kept");

    strcpy(a.name, "AutoKit-1234");
    ad_render(&a, out, sizeof out);
    check(!strcmp(out, "name=AutoKit-1234\nactive=iPhone18,4|23D5089e|DE:AD:BE:EF:00:08\ndev=DE:AD:BE:EF:00:08|Pixel 10|AndroidAuto\ndev=DE:AD:BE:EF:00:03|lePhone|CarPlay\n"), "state file text");

    ad_unplugged(&a);
    ad_render(&a, out, sizeof out);
    check(!strstr(out, "active=") && strstr(out, "dev=DE:AD:BE:EF:00:08|"), "no active line after unplug, order kept");

    const char *other = "{\"mediaDelay\":300}";
    check(ad_settings(&a, other, (int)strlen(other)) == 0 && a.ndev == 2, "unrelated settings change nothing");

    a.mic = 1; ad_render(&a, out, sizeof out); check(strstr(out, "mic=car\n") != 0, "microphone of the car shown");
    a.mic = 3; ad_render(&a, out, sizeof out); check(strstr(out, "mic=phone\n") != 0, "microphone of the phone shown");
    a.mic = 0;

    Adapter b; memset(&b, 0, sizeof b);
    const char raw[] = "DE:AD:BE:EF:00:06User\0";
    check(ad_paired(&b, raw, sizeof raw - 1) == 1 && b.ndev == 1 && !strcmp(b.dev[0].mac, "DE:AD:BE:EF:00:06") && !strcmp(b.dev[0].name, "User"), "plain paired list, one device");
    Adapter c; memset(&c, 0, sizeof c);
    const char two[] = "DE:AD:BE:EF:00:06UserAA:BB:CC:DD:EE:FFMy|Phone";
    check(ad_paired(&c, two, sizeof two - 1) == 1 && c.ndev == 2 && !strcmp(c.dev[1].name, "MyPhone"), "plain paired list, two devices, separator removed from a name");
    check(ad_paired(&a, raw, sizeof raw - 1) == 0 && a.ndev == 2, "plain list ignored once the settings list is known");

    Adapter e; memset(&e, 0, sizeof e);
    ad_pair(&e, 1); ad_pin(&e, "12 34\0", 6);
    ad_render(&e, out, sizeof out);
    check(strstr(out, "pair=1\n") && strstr(out, "pin=1234\n"), "pairing and PIN shown while pairing");
    ad_settings(&e, phone, (int)strlen(phone));
    ad_render(&e, out, sizeof out);
    check(!strstr(out, "pair=") && !strstr(out, "pin=") && strstr(out, "active="), "pairing ends when a phone connects");
    ad_pair(&e, 1); ad_pair(&e, 0);
    ad_render(&e, out, sizeof out);
    check(!strstr(out, "pair="), "pairing cancelled");

    Adapter d; memset(&d, 0, sizeof d);
    const char *bad = "{\"DevList\":[{\"id\":\"not a mac\",\"name\":\"x\"},{\"id\":\"AA:BB:CC:DD:EE:FF\"";
    check(ad_settings(&d, bad, (int)strlen(bad)) == 1 && d.ndev == 1 && !d.dev[0].name[0], "broken JSON does not crash, bad address skipped");
    char many[2048]; int k = snprintf(many, sizeof many, "{\"DevList\":[");
    for(int i = 0; i < 20; i++) k += snprintf(many + k, sizeof many - k, "{\"id\":\"AA:BB:CC:DD:EE:%02X\",\"name\":\"n\"},", i);
    snprintf(many + k, sizeof many - k, "]}");
    check(ad_settings(&d, many, (int)strlen(many)) == 1 && d.ndev == AD_MAXDEV, "device list capped");

    printf(g_fail ? "adapter: %d failed\n" : "adapter: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
