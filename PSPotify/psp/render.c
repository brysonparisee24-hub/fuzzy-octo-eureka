/* All drawing lives here. No PSP calls, so it can also be previewed on a PC. */
#include <stdio.h>
#include <string.h>
#include "render.h"

/* classic 5x7 font, characters 32..90, one byte per column */
static const uint8_t font[59][5] = {
{0,0,0,0,0},{0,0,95,0,0},{0,7,0,7,0},{20,127,20,127,20},{36,42,127,42,18},{35,19,8,100,98},
{54,73,85,34,80},{0,5,3,0,0},{0,28,34,65,0},{0,65,34,28,0},{20,8,62,8,20},{8,8,62,8,8},
{0,80,48,0,0},{8,8,8,8,8},{0,96,96,0,0},{32,16,8,4,2},
{62,81,73,69,62},{0,66,127,64,0},{66,97,81,73,70},{33,65,69,75,49},{24,20,18,127,16},
{39,69,69,69,57},{60,74,73,73,48},{1,113,9,5,3},{54,73,73,73,54},{6,73,73,41,30},
{0,54,54,0,0},{0,86,54,0,0},{8,20,34,65,0},{20,20,20,20,20},{0,65,34,20,8},{2,1,81,9,6},
{50,73,121,65,62},{126,17,17,17,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},
{127,73,73,73,65},{127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},{0,65,127,65,0},
{32,64,65,63,1},{127,8,20,34,65},{127,64,64,64,64},{127,2,12,2,127},{127,4,8,16,127},
{62,65,65,65,62},{127,9,9,9,6},{62,65,81,33,94},{127,9,25,41,70},{70,73,73,73,49},
{1,1,127,1,1},{63,64,64,64,63},{31,32,64,32,31},{63,64,56,64,63},{99,20,8,20,99},
{7,8,112,8,7},{97,81,73,69,67}};

static void rect(uint32_t *fb, int x, int y, int w, int h, uint32_t c)
{
    int i, j;
    for (j = y < 0 ? 0 : y; j < y + h && j < SCR_H; j++)
        for (i = x < 0 ? 0 : x; i < x + w && i < SCR_W; i++)
            fb[j * STRIDE + i] = c;
}

/* draws text clipped to [x, x+maxw); long text scrolls */
static void text(uint32_t *fb, int x, int y, int maxw, int s, uint32_t c,
                 const char *str, unsigned frame)
{
    int len = (int)strlen(str), full = len * 6 * s, off = 0, n, col, row;
    if (full > maxw) {
        int span = full - maxw;
        off = (int)(frame % (unsigned)(span + 180)) - 90;   /* pause at both ends */
        if (off < 0) off = 0;
        if (off > span) off = span;
    }
    for (n = 0; n < len; n++) {
        int ch = (unsigned char)str[n];
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        if (ch < 32 || ch > 90) ch = '?';
        for (col = 0; col < 5; col++)
            for (row = 0; row < 7; row++) {
                int px = x + n * 6 * s + col * s - off;
                if ((font[ch - 32][col] >> row & 1) && px >= x && px + s <= x + maxw)
                    rect(fb, px, y + row * s, s, s, c);
            }
    }
}

static unsigned rnd(Visual *v)
{
    v->seed = v->seed * 1103515245u + 12345u;
    return v->seed >> 16;
}

void visual_init(Visual *v)
{
    memset(v, 0, sizeof *v);
    v->seed = 7;
    v->r = 30; v->g = 215; v->b = 96;
}

void visual_step(Visual *v, const Track *t)
{
    int i, beat = v->frame % 29;          /* about 124 BPM at 60 fps */
    float kick = beat < 8 ? 1.0f - beat / 8.0f : 0.0f;
    v->frame++;
    v->r += (t->r - v->r) * 0.04f;
    v->g += (t->g - v->g) * 0.04f;
    v->b += (t->b - v->b) * 0.04f;

    for (i = 0; i < BARS; i++) {
        float target = 0.0f;
        if (t->playing) {
            float low = 1.0f - (float)i / BARS;           /* bass hits the left side */
            target = 0.12f + (rnd(v) % 100) / 190.0f + kick * low * low * 0.5f;
            if (target > 1.0f) target = 1.0f;
        }
        v->level[i] += (target - v->level[i]) * (target > v->level[i] ? 0.45f : 0.12f);

        if (v->level[i] >= v->peak[i]) {                  /* new peak: hold it */
            v->peak[i] = v->level[i];
            v->hold[i] = 36;                              /* 0.6 seconds */
            v->vel[i] = 0.0f;
        } else if (v->hold[i] > 0) {
            v->hold[i]--;
        } else {                                          /* then sink slowly */
            v->vel[i] += 0.0004f;
            v->peak[i] -= v->vel[i];
            if (v->peak[i] < v->level[i]) v->peak[i] = v->level[i];
        }
    }
}

static uint32_t shade(const Visual *v, float k, float white)
{
    int r = (int)(v->r * k + 255 * white), g = (int)(v->g * k + 255 * white),
        b = (int)(v->b * k + 255 * white);
    return RGB(r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
}

void render(uint32_t *fb, const Visual *v, const Track *t)
{
    int x, y, i;
    char tm[32];

    for (y = 0; y < SCR_H; y++) {                         /* background gradient */
        uint32_t c = shade(v, 0.34f - 0.30f * y / SCR_H, 0);
        for (x = 0; x < SCR_W; x++) fb[y * STRIDE + x] = c;
    }

    rect(fb, 14, 14, ART + 4, ART + 4, shade(v, 1, 0.15f));
    rect(fb, 16, 16, ART, ART, RGB(18, 18, 18));
    if (t->has_art)
        for (y = 0; y < ART; y++)
            for (x = 0; x < ART; x++) {
                int p = t->art[y * ART + x];
                int r = p >> 11, g = p >> 5 & 63, b = p & 31;
                fb[(16 + y) * STRIDE + 16 + x] =
                    RGB(r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2);
            }

    text(fb, 160, 26, 304, 3, RGB(255, 255, 255), t->title, v->frame);
    text(fb, 160, 60, 304, 2, shade(v, 0.6f, 0.4f), t->artist, v->frame);
    text(fb, 160, 88, 304, 1, RGB(190, 190, 190), t->status, v->frame);

    rect(fb, 160, 112, 304, 4, RGB(60, 60, 60));
    if (t->duration_ms > 0) {
        int w = (int)(304.0f * t->progress_ms / t->duration_ms);
        rect(fb, 160, 112, w > 304 ? 304 : w, 4, shade(v, 1, 0.2f));
    }
    snprintf(tm, sizeof tm, "%d:%02d / %d:%02d", t->progress_ms / 60000,
             t->progress_ms / 1000 % 60, t->duration_ms / 60000, t->duration_ms / 1000 % 60);
    text(fb, 160, 124, 160, 1, RGB(220, 220, 220), tm, 0);
    if (t->volume >= 0) snprintf(tm, sizeof tm, "VOL %3d%%", t->volume);
    else snprintf(tm, sizeof tm, "VOL: USE PHONE");
    text(fb, 376, 124, 88, 1, RGB(220, 220, 220), tm, 0);

    for (i = 0; i < BARS; i++) {                          /* equalizer */
        int bx = 16 + i * 19, base = 252, maxh = 96, s;
        int h = (int)(v->level[i] * maxh), p = (int)(v->peak[i] * maxh);
        for (s = 0; s < h; s += 6)                        /* LED-style segments */
            rect(fb, bx, base - s - 4, 15, 4,
                 shade(v, 0.65f + 0.35f * s / maxh, 0.55f * s / maxh));
        rect(fb, bx, base - p - 7, 15, 3, shade(v, 0.3f, 0.75f));
    }
    text(fb, 16, 260, 448, 1, RGB(150, 150, 150),
         "X PLAY/PAUSE  L/R SKIP  UP/DOWN VOLUME  SELECT WIFI PROFILE  START QUIT", 0);
}
