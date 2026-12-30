#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <psputility.h>
#include <pspnet.h>
#include <pspnet_inet.h>
#include <pspnet_apctl.h>
#include <pspwlan.h>
#include <psppower.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "render.h"

PSP_MODULE_INFO("PSPotify", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024);

static volatile int running = 1;
static volatile int command = 0;       /* button press waiting to be sent */
static volatile int profile = 1;       /* saved Wi-Fi connection number */
static volatile int reconnect = 1;
static Track track;                    /* shared, guarded by lock */
static SceUID lock;
static char host[64] = "auto", key[64] = "";
static uint32_t backbuf[STRIDE * SCR_H] __attribute__((aligned(64)));

enum { CMD_NONE, CMD_TOGGLE, CMD_NEXT, CMD_PREV, CMD_UP, CMD_DOWN };
static const char *paths[] = { "s", "toggle", "next", "prev", "volup", "voldown" };

static void set_status(const char *s)
{
    sceKernelWaitSema(lock, 1, NULL);
    snprintf(track.status, sizeof track.status, "%s", s);
    sceKernelSignalSema(lock, 1);
}

static int exit_cb(int a, int b, void *c) { running = 0; return 0; }
static int cb_thread(SceSize args, void *argp)
{
    sceKernelRegisterExitCallback(sceKernelCreateCallback("exit", exit_cb, NULL));
    sceKernelSleepThreadCB();
    return 0;
}

static int wifi_connect(void)
{
    int state = 0, i;
    char msg[96];
    sceNetApctlDisconnect();
    sceKernelDelayThread(500 * 1000);
    if (!sceWlanGetSwitchState()) { set_status("Turn on the WLAN switch"); return 0; }
    snprintf(msg, sizeof msg, "Joining Wi-Fi profile %d...", profile);
    set_status(msg);
    if (sceNetApctlConnect(profile) < 0) { set_status("No such profile (SELECT = next)"); return 0; }
    for (i = 0; i < 200 && running; i++) {
        if (sceNetApctlGetState(&state) < 0) break;
        if (state == 4) return 1;                 /* got an IP address */
        sceKernelDelayThread(100 * 1000);
    }
    set_status("Wi-Fi failed (SELECT = next profile)");
    return 0;
}

/* HTTP GET /key/path. Returns body length, or -1. */
static int http_get(const char *path, char *body, int max)
{
    static char buf[40000];
    char ip[64], req[256];
    struct sockaddr_in sa;
    struct timeval tv = { 4, 0 };
    int s, n, len = 0, port = 8080;
    char *colon, *p;

    snprintf(ip, sizeof ip, "%s", host);
    colon = strchr(ip, ':');
    if (colon) { *colon = 0; port = atoi(colon + 1); }
    if (!strcmp(ip, "auto")) {                    /* phone hotspot: phone is the gateway */
        union SceNetApctlInfo info;
        if (sceNetApctlGetInfo(PSP_NET_APCTL_INFO_GATEWAY, &info) < 0) return -1;
        snprintf(ip, sizeof ip, "%s", info.gateway);
    }
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr.s_addr = inet_addr(ip);
    if (connect(s, (struct sockaddr *)&sa, sizeof sa) < 0) { close(s); return -1; }
    n = snprintf(req, sizeof req, "GET /%s/%s HTTP/1.0\r\nHost: psp\r\n\r\n", key, path);
    if (send(s, req, n, 0) != n) { close(s); return -1; }
    while (len < (int)sizeof buf - 1 && (n = recv(s, buf + len, sizeof buf - 1 - len, 0)) > 0)
        len += n;
    close(s);
    buf[len] = 0;
    if (strncmp(buf, "HTTP/1.", 7) || strncmp(buf + 9, "200", 3)) return -1;
    p = strstr(buf, "\r\n\r\n");                  /* headers are text, so strstr is safe */
    if (!p) return -1;
    p += 4;
    n = len - (int)(p - buf);
    if (n > max) n = max;
    memcpy(body, p, n);
    return n;
}

/* reply lines: playing, title, artist, progress, duration, volume, r, g, b, art id, status */
static void apply(char *body, char *art_id)
{
    static uint16_t art[ART * ART];
    char *f[11], *p = body;
    int i;
    for (i = 0; i < 11; i++) {
        f[i] = p;
        p = strchr(p, '\n');
        if (!p) return;
        *p++ = 0;
    }
    sceKernelWaitSema(lock, 1, NULL);
    track.playing = atoi(f[0]);
    snprintf(track.title, sizeof track.title, "%s", f[1]);
    snprintf(track.artist, sizeof track.artist, "%s", f[2]);
    track.progress_ms = atoi(f[3]);
    track.duration_ms = atoi(f[4]);
    track.volume = atoi(f[5]);
    track.r = atoi(f[6]); track.g = atoi(f[7]); track.b = atoi(f[8]);
    snprintf(track.status, sizeof track.status, "%s", f[10]);
    if (strcmp(art_id, f[9])) { track.has_art = 0; art_id[0] = 0; }
    sceKernelSignalSema(lock, 1);

    if (!art_id[0] && strcmp(f[9], "-") &&
        http_get("art", (char *)art, sizeof art) == (int)sizeof art) {
        sceKernelWaitSema(lock, 1, NULL);
        memcpy(track.art, art, sizeof art);
        track.has_art = 1;
        sceKernelSignalSema(lock, 1);
        snprintf(art_id, 64, "%s", f[9]);
    }
}

static int net_thread(SceSize args, void *argp)
{
    char body[1024], art_id[64] = "";
    int connected = 0, wait = 0;
    while (running) {
        int cmd, n;
        if (reconnect) { reconnect = 0; connected = wifi_connect(); wait = 0; }
        if (!connected) { sceKernelDelayThread(100 * 1000); continue; }
        cmd = command;
        if (!cmd && wait > 0) { wait--; sceKernelDelayThread(100 * 1000); continue; }
        command = CMD_NONE;
        n = http_get(paths[cmd], body, sizeof body - 1);
        if (n < 0) set_status("Can't reach the phone app (check server.txt)");
        else { body[n] = 0; apply(body, art_id); }
        wait = 20;                                /* poll every 2 seconds */
    }
    return 0;
}

static void load_config(void)
{
    FILE *f = fopen("server.txt", "r");           /* next to EBOOT.PBP */
    if (!f) return;
    if (fscanf(f, "%63s %63s", host, key) != 2) key[0] = 0;
    fclose(f);
}

int main(int argc, char *argv[])
{
    static Visual vis;
    static Track snap;
    SceCtrlLatch latch;
    uint8_t *vram = (uint8_t *)0x44000000;
    int page = 0, frames = 0;
    SceUID th;

    th = sceKernelCreateThread("cb", cb_thread, 0x11, 0x1000, 0, NULL);
    if (th >= 0) sceKernelStartThread(th, 0, NULL);
    lock = sceKernelCreateSema("lock", 0, 1, 1, NULL);

    track.r = 30; track.g = 215; track.b = 96; track.volume = -1;
    strcpy(track.title, "PSPotify");
    strcpy(track.status, "Starting...");
    load_config();
    visual_init(&vis);
    sceDisplaySetMode(0, SCR_W, SCR_H);

    sceUtilityLoadNetModule(PSP_NET_MODULE_COMMON);
    sceUtilityLoadNetModule(PSP_NET_MODULE_INET);
    if (sceNetInit(128 * 1024, 42, 4096, 42, 4096) < 0 || sceNetInetInit() < 0 ||
        sceNetApctlInit(0x8000, 48) < 0) {
        set_status("Network start failed");
    } else if (!key[0]) {
        set_status("server.txt is missing or incomplete");
    } else {
        th = sceKernelCreateThread("net", net_thread, 0x20, 0x10000, PSP_THREAD_ATTR_USER, NULL);
        if (th >= 0) sceKernelStartThread(th, 0, NULL);
    }

    sceCtrlReadLatch(&latch);
    while (running) {
        sceCtrlReadLatch(&latch);                 /* never misses a tap */
        if (latch.uiMake & PSP_CTRL_CROSS) command = CMD_TOGGLE;
        if (latch.uiMake & PSP_CTRL_RTRIGGER) command = CMD_NEXT;
        if (latch.uiMake & PSP_CTRL_LTRIGGER) command = CMD_PREV;
        if (latch.uiMake & PSP_CTRL_UP) command = CMD_UP;
        if (latch.uiMake & PSP_CTRL_DOWN) command = CMD_DOWN;
        if (latch.uiMake & PSP_CTRL_SELECT) { profile = profile % 10 + 1; reconnect = 1; }
        if (latch.uiMake & PSP_CTRL_START) running = 0;

        sceKernelWaitSema(lock, 1, NULL);
        if (track.playing && ++frames % 6 == 0 && track.progress_ms < track.duration_ms)
            track.progress_ms += 100;             /* smooth clock between polls */
        snap = track;
        sceKernelSignalSema(lock, 1);

        visual_step(&vis, &snap);
        render(backbuf, &vis, &snap);
        page ^= 1;
        memcpy(vram + page * STRIDE * SCR_H * 4, backbuf, sizeof backbuf);
        sceDisplayWaitVblankStart();
        sceDisplaySetFrameBuf(vram + page * STRIDE * SCR_H * 4, STRIDE,
                              PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_NEXTFRAME);
        scePowerTick(0);
    }
    sceKernelExitGame();
    return 0;
}
