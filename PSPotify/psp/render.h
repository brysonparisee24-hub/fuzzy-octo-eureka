#ifndef RENDER_H
#define RENDER_H
#include <stdint.h>

#define SCR_W 480
#define SCR_H 272
#define STRIDE 512
#define BARS 24
#define ART 128
#define RGB(r,g,b) (0xFF000000u | ((uint32_t)(b)<<16) | ((uint32_t)(g)<<8) | (uint32_t)(r))

typedef struct {
    int playing, progress_ms, duration_ms, volume, has_art;
    int r, g, b;                 /* theme colour from the album cover */
    char title[96], artist[96], status[96];
    uint16_t art[ART * ART];     /* RGB565 */
} Track;

typedef struct {
    float level[BARS], peak[BARS], vel[BARS];
    int hold[BARS];
    float r, g, b;               /* current colour, fades toward the target */
    unsigned frame, seed;
} Visual;

void visual_init(Visual *v);
void visual_step(Visual *v, const Track *t);
void render(uint32_t *fb, const Visual *v, const Track *t);
#endif
