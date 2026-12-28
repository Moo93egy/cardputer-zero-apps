// Beyond Earth - clock, launches, fireworks, dragons, faces and charts. Original code and art, MIT licence.
#include "be_scene.h"
#include <string.h>

const uint32_t art_nation_color[BE_NATIONS] = { 0x4cc9f0, 0xef476f, 0x8ac926, 0xb388eb };
const uint32_t scene_roof[BE_NATIONS]       = { 0x2f7fb0, 0xb8324f, 0x5f8f1c, 0x7d55b8 };

bool art_victory;

int scene_season(const be_game_t *g)
{
    if (g->ext4.age == BE_AGE_WINTER) return 3;          // a long winter does not end in spring
    return g->month == 11 || g->month <= 1 ? 3 : g->month <= 4 ? 0 : g->month <= 7 ? 1 : 2;
}

// the age of the world lies over the finished picture: sick air, or petals in a golden age
void scene_age(uint16_t *buf, const be_game_t *g, uint32_t ms)
{
    if (g->ext4.age == BE_AGE_FEVER) {
        for (int i = 0; i < ART_W * ART_H; i++) {
            uint32_t c = buf[i], r = c >> 11, gr = c >> 5 & 63, b = c & 31;
            r = r * 220 / 256; b = b * 180 / 256; gr = gr * 240 / 256 + 3;
            buf[i] = (uint16_t)(r << 11 | (gr > 63 ? 63 : gr) << 5 | b);
        }
    } else if (g->ext4.age == BE_AGE_GOLDEN) {
        static const uint16_t petal[3] = { 0xfeb7, 0xff2c, 0xffdf };
        for (int i = 0; i < 44; i++) {
            uint32_t h = p_hash((uint32_t)i, 14, 3);
            int x = (int)((h + ms / 45 + (uint32_t)(p_sin((int)(ms / 25) + i * 40) / 32 + 64)) % ART_W), y = (int)(((h >> 9) + ms / (uint32_t)(50 + i % 3 * 15)) % ART_H);
            buf[y * ART_W + x] = petal[i % 3];
            if (x + 1 < ART_W && (ms / 200 + (uint32_t)i) & 1) buf[y * ART_W + x + 1] = petal[i % 3];
        }
    }
}
int scene_phase(uint32_t ms, int map_x)
{
    if (art_victory) return 700;                             // a feast after sunset
    return ((int)((uint64_t)(ms % SCENE_DAY_MS) * 1024 / SCENE_DAY_MS) + 330 - map_x * 350 / 256 + 2048) & 1023;
}
int art_daytime(const be_game_t *g, int city, uint32_t ms)
{
    const be_city_t *c = &g->city[city];
    int p = scene_phase(ms, c->site == BE_SITE_EARTH ? c->x * 8 : 120);
    return p < 620 ? 0 : p < 735 ? 1 : p < 945 ? 2 : 3;
}
const char *art_daytime_name(const be_game_t *g, int city, uint32_t ms)
{
    static const char *const n[4] = { "Day", "Dusk", "Night", "Dawn" };
    return n[art_daytime(g, city, ms)];
}

/* ---------------- launches and parties ---------------- */
static uint32_t s_launch_at, s_party_at, s_launch_seen;
static uint8_t s_fx, s_cel;
static bool s_launching, s_party, s_known;
void scene_watch(const be_game_t *g, uint32_t ms)
{
    uint32_t id = g->map_seed ^ g->launches;
    if (!s_known) { s_known = true; s_launch_seen = id; }
    if (g->launch_fx && (!s_fx || id != s_launch_seen)) { s_launching = true; s_launch_at = ms; }
    if (g->celebrate && !s_cel) { s_party = true; s_party_at = ms; }
    s_fx = g->launch_fx;
    s_cel = g->celebrate;
    s_launch_seen = id;
    if (s_launching && ms - s_launch_at > 6500) s_launching = false;
    if (s_party && ms - s_party_at > 7000) s_party = false;
}
int scene_launch_ms(uint32_t ms) { return s_launching ? (int)(ms - s_launch_at) : -1; }
int scene_party_ms(uint32_t ms) { return art_victory ? (int)(ms % 7000) : s_party ? (int)(ms - s_party_at) : -1; }

void scene_fireworks(int cx, int cy, int sx, int sy, uint32_t ms, uint32_t seed)
{
    static const uint32_t cols[6] = { 0xff5a5a, 0xffd34d, 0x6fd0ff, 0x9bff7a, 0xff8ae0, 0xffffff };
    for (int k = 0; k < 4; k++) {
        uint32_t m = ms + (uint32_t)k * 470;
        uint32_t h = p_hash((uint32_t)k, seed, m / 1900);
        int t = (int)(m % 1900), x = cx + (int)(h % (uint32_t)(sx * 2 + 1)) - sx, y = cy + (int)(h >> 8) % (sy * 2 + 1) - sy;
        uint32_t c = SHINE(cols[(h >> 16) % 6]), c2 = SHINE(cols[(h >> 20) % 6]);
        if (t < 500) {                                       // the rocket climbs
            int up = (500 - t) * (sy * 2 + 14) / 500;
            for (int j = 0; j < 4; j++) px_mix(x, y + up + j, SHINE(0xffe8b0), 240 - j * 55);
            continue;
        }
        t -= 500;
        int r = 3 + (sx > 20 ? 20 : 10) * (1400 - (1400 - t) * (1400 - t) / 1400) / 1400, fade = 256 - t * 256 / 1400;
        for (int j = 0; j < 22; j++) {
            int a = j * 256 / 22 + (int)(h & 15), rr = j & 1 ? r : r * 2 / 3;
            int fx = x + p_cos(a) * rr / 256, fy = y + p_sin(a) * rr / 256 + t * t / 160000;
            px_mix(fx, fy, j & 1 ? c : c2, fade);
            px_mix(fx - p_cos(a) / 200, fy - p_sin(a) / 200, j & 1 ? c : c2, fade / 2);
        }
        if (t < 180) p_disc(x, y, 2, SHINE(0xffffff));
        p_glow(x, y, r * 3 + 8, cols[(h >> 16) % 6], fade * 3 / 4);
    }
}

/* ---------------- dragons ---------------- */
void scene_dragon_small(int x, int y, uint32_t body, uint32_t ms)
{
    int f = p_sin((int)(ms / 3));
    p_rect(x - 3, y, 6, 1, body); px(x + 3, y - 1, body); px(x + 4, y - 1, p_lite(body, 60)); px(x - 4, y + 1, p_dark(body, 60));
    for (int k = 0; k < 4; k++) { px(x - k, y - f * k / 170, p_lite(body, 50)); px(x + 1 - k / 2, y - f * k / 170, p_dark(body, 50)); }
}
void scene_dragon(int x, int y, uint32_t body, uint32_t ms, bool flying)       // x,y = belly
{
    uint32_t dark = p_dark(body, 90), belly = p_mix(body, 0xf0d090, 130);
    int f = p_sin((int)(ms / (flying ? 3 : 14))), lift = flying ? f : 120 + f / 8;
    for (int k = 0; k < 14; k++) {                           // far wing
        int top = y - 5 - lift * k / 330, len = 7 - k / 3;
        for (int j = 0; j < len; j++) px(x + 1 + k / 2 - k / 3, top + j, j ? p_dark(body, 120) : dark);
    }
    for (int k = 0; k < 13; k++) px(x - 9 - k, y - 3 + k / 4 + p_sin((int)(ms / 6) + k * 14) / 150, k % 3 ? body : dark);   // tail
    p_tri(x - 24, y + 1 + p_sin((int)(ms / 6) + 182) / 150, 4, 3, dark, dark);
    p_ellipse(x - 1, y - 3, 9, 4, body, 256);
    p_ellipse(x, y - 1, 7, 2, belly, 256);
    for (int k = 0; k < 7; k++) p_rect(x + 7 + k * 2 / 3, y - 5 - k, 3, 2, k % 2 ? body : p_lite(body, 30));      // neck
    p_rect(x + 10, y - 14, 7, 4, body); p_rect(x + 14, y - 11, 4, 2, belly); px(x + 13, y - 13, SHINE(0xffe04a)); px(x + 17, y - 13, dark);
    px(x + 10, y - 15, 0xf0e0c0); px(x + 9, y - 16, 0xf0e0c0); px(x + 12, y - 15, 0xf0e0c0);
    for (int k = -7; k < 8; k += 3) px(x + k, y - 7, dark);
    if (!flying) { p_rect(x - 6, y, 2, 4, dark); p_rect(x + 4, y, 2, 4, dark); }
    for (int k = 0; k < 17; k++) {                           // near wing, with ribs
        int top = y - 5 - lift * k / 290, len = 9 - k / 3;
        for (int j = 0; j < len; j++) px(x + 2 - k * 2 / 3, top + j, k % 5 == 0 || j == 0 ? body : p_lite(body, 70));
    }
}

/* ---------------- faces ---------------- */
static const uint32_t k_skin[] = { 0xf1c27d, 0xe0ac69, 0xc68642, 0x8d5524, 0xffdbac };
static const uint32_t k_hair[] = { 0x2b1d14, 0x5a3825, 0xc8a165, 0x9a3b1e, 0x181414 };
static const uint32_t k_role[] = { 0x7ab526, 0x9c6b4a, 0x3fa8d8, 0xe0b040, 0xc84040, 0xe8ecf0 };

void art_face(uint16_t *out, const be_game_t *g, int ci, uint32_t ms)
{
    const be_citizen_t *c = &g->cit[ci];
    enum { S = ART_FACE };
    uint32_t h = p_hash((uint32_t)c->first[0] * 131u + (uint32_t)c->first[1], c->family, (uint32_t)ci);
    int site = g->city[c->city].site;
    p_ox = p_top = 0;
    p_glow_clear();
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) px(x, y, site == BE_SITE_MARS ? p_mix(0x6a3a34, 0xd89060, y * 5) : site == BE_SITE_MOON ? p_mix(0x0a0e1c, 0x3a3e50, y * 5) : p_mix(0x3a5a8a, 0xa8c4d8, y * 5));
    if (site == BE_SITE_EARTH) { p_puff(8, 12, 5, 0xf0f4fa, 150); p_puff(14, 11, 4, 0xf0f4fa, 150); }
    else for (int k = 0; k < 9; k++) px((int)(p_hash((uint32_t)k, 1, 2) % S), (int)(p_hash((uint32_t)k, 3, 2) % 18), 0xffffff);
    bool kid = c->age < 16, old = c->age > 55, suit = site != BE_SITE_EARTH;
    uint32_t skin = k_skin[h % 5], hair = old ? 0xcfcfd4 : k_hair[(h >> 4) % 5], role = c->role < BE_R_COUNT ? c->role : 0;
    uint32_t shirt = kid ? 0xe884b4 : suit ? 0xe8ecf0 : k_role[role];
    int cx = 22, fw = kid ? 8 : 9, top = kid ? 15 : 10, fh = kid ? 17 : 21;
    // shoulders and neck
    for (int y = 32; y < S; y++) { int w = p_min(9 + (y - 32) * 3, kid ? 14 : 18); for (int x = cx - w; x <= cx + w; x++) px(x, y, x > cx + w / 2 ? p_dark(shirt, 70) : shirt); }
    p_rect(cx - 4, 28, 9, 6, p_dark(skin, 60));
    p_rect(cx - 3, 34, 7, 2, p_dark(shirt, 90));
    if (role == BE_R_SOLDIER && !kid) { p_rect(cx - 15, 37, 7, 2, 0xffd34d); p_rect(cx + 9, 37, 7, 2, 0xffd34d); }
    if (role == BE_R_MERCHANT && !kid) p_line(cx - 6, 34, cx, 42, 0xffe9a0), p_line(cx + 6, 34, cx, 42, 0xffe9a0);
    int style = (int)(h >> 8) % 5;
    if (style == 1 || style == 3) p_rect(cx - fw - 2, top, fw * 2 + 5, fh - (style == 3 ? 0 : 6), p_dark(hair, 50));      // long hair behind
    // head
    for (int y = 0; y < fh; y++) {
        int w = y < 3 ? fw - 3 + y : y > fh - 7 ? fw - (y - (fh - 7)) * 2 / 3 : fw;
        for (int x = -w; x <= w; x++) px(cx + x, top + y, x > w - 3 ? p_dark(skin, 45) : x < -w + 2 ? p_lite(skin, 30) : skin);
    }
    p_rect(cx - fw - 1, top + 8, 2, 4, skin); p_rect(cx + fw, top + 8, 2, 4, p_dark(skin, 45));
    // hair on top
    for (int y = -3; y < (style == 4 ? 3 : 5); y++) {
        int w = fw + (y > 0 ? 0 : -y * -2) + (y == -3 ? -1 : 0);
        for (int x = -w; x <= w; x++) if (y < 2 || x < -w + 2 + style || x > w - 2 || ((x + y) & 3) == 0) px(cx + x, top + y, x < 0 && y < 0 ? p_lite(hair, 40) : hair);
    }
    if (style == 2) p_ellipse(cx, top - 4, 5, 3, hair, 256);
    // eyes that blink, brows, nose and mouth
    int ey = top + fh / 2 - 1;
    bool blink = (ms + h % 3000) % 3400 < 130;
    for (int s = -1; s <= 1; s += 2) {
        int x = cx + s * 4;
        p_rect(x - 1, ey - 3, 4, 1, p_dark(hair, 40));
        if (blink) p_rect(x - 1, ey + 1, 3, 1, p_dark(skin, 120));
        else { p_rect(x - 1, ey, 3, 2, 0xffffff); p_rect(x + (int)((ms / 2300 + h) % 3) / 2, ey, 1, 2, (h >> 12) & 1 ? 0x2a4a7a : 0x2a1a12); }
    }
    p_rect(cx, ey + 3, 1, 3, p_dark(skin, 70)); px(cx + 1, ey + 5, p_dark(skin, 70));
    int my = top + fh - 5;
    uint32_t lip = p_mix(skin, 0x9a3030, 170);
    if (c->mood > 60) { p_rect(cx - 2, my + 1, 6, 1, lip); px(cx - 3, my, lip); px(cx + 4, my, lip); p_rect(cx - 1, my, 4, 1, 0xffffff); }
    else if (c->mood > 30) p_rect(cx - 2, my, 5, 1, lip);
    else { p_rect(cx - 2, my, 5, 1, lip); px(cx - 3, my + 1, lip); px(cx + 3, my + 1, lip); }
    if (c->health < 30) { px_mix(cx - 6, ey + 3, 0x7a9a6a, 150); p_shade(cx - fw + 1, top + 2, fw * 2 - 2, fh - 5, 0x8aa878, 60); }
    if (old && (h >> 14) & 1) { p_rect(cx - 5, my - 2, 11, 1, hair); p_rect(cx - 4, my + 2, 9, 4, hair); }
    if (role == BE_R_SCHOLAR && !kid) { for (int s = -1; s <= 1; s += 2) { int x = cx + s * 4; p_rect(x - 2, ey - 1, 6, 1, 0x3a3a44); p_rect(x - 2, ey + 2, 6, 1, 0x3a3a44); px(x - 2, ey, 0x3a3a44); px(x + 3, ey, 0x3a3a44); } }
    if (role == BE_R_FARMER && !kid && !suit) { p_rect(cx - 14, top, 29, 2, 0xd8b45a); p_rect(cx - 7, top - 5, 15, 5, 0xe6c874); p_rect(cx - 7, top - 1, 15, 1, 0xa0522d); }
    if (role == BE_R_MINER && !kid && !suit) { p_rect(cx - 10, top - 3, 21, 5, 0xe0b030); p_rect(cx - 11, top + 1, 23, 1, 0xb08820); p_disc(cx, top - 2, 2, 0xffffd0); }
    if (role == BE_R_SOLDIER && !kid) { p_rect(cx - 10, top - 4, 21, 6, p_dark(art_nation_color[g->city[c->city].owner], 90)); p_rect(cx - 10, top + 1, 21, 1, 0xffd34d); }
    if (suit) {                                              // helmet glass
        for (int a = 0; a < 256; a++) { int x = cx + p_cos(a) * 17 / 256, y = top + 10 + p_sin(a) * 17 / 256; px_mix(x, y, 0xffffff, 170); px_mix(x, y + 1, 0x9ab8d0, 90); }
        p_line(cx - 11, top + 1, cx - 7, top - 3, 0xffffff);
    }
    if (c->title) { p_disc(37, 7, 4, 0xc89a20); p_disc(37, 7, 3, 0xffd34d); px(37, 5, 0xffffff); p_rect(36, 6, 3, 1, 0xffffff); p_rect(36, 8, 3, 1, 0xffffff); }
    if (c->fav) { static const uint8_t heart[5] = { 0x36, 0x7f, 0x3e, 0x1c, 0x08 }; for (int y = 0; y < 5; y++) for (int x = 0; x < 7; x++) if (heart[y] >> x & 1) px(4 + x, 5 + y, 0xff5a7a); }
    for (int i = 0; i < S; i++) { px(i, 0, 0xf2c14e); px(i, S - 1, 0xc89a30); px(0, i, 0xf2c14e); px(S - 1, i, 0xc89a30); }
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            uint32_t p = P[y * ART_W + x];
            out[y * S + x] = (uint16_t)((p >> 19 & 31) << 11 | (p >> 10 & 63) << 5 | (p >> 3 & 31));
        }
}

/* ---------------- charts ---------------- */
int32_t art_chart(uint16_t *buf, int w, int h, const be_game_t *g, int what)
{
#define C565(c) ((uint16_t)(((c) >> 19 & 31) << 11 | ((c) >> 10 & 63) << 5 | ((c) >> 3 & 31)))
    int32_t top = 4;
    for (int n = 0; n < BE_NATIONS; n++)
        for (int i = 0; i < g->ext3.hist_n; i++) if (be_hist(g, n, what, i) > top) top = be_hist(g, n, what, i);
    top += top / 12;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) buf[y * w + x] = y == h - 1 ? C565(0x5a6a90) : (h - 1 - y) % (h / 4) == 0 && x % 3 == 0 ? C565(0x2a3350) : C565(0x11182c);
    int m = g->ext3.hist_n;
    if (m < 2) return top;
    for (int k = BE_NATIONS - 1; k >= 0; k--) {              // the player last, on top
        int px0 = 0, py0 = 0;
        for (int i = 0; i < m; i++) {
            int x = 1 + i * (w - 4) / (m - 1), y = h - 2 - (int)((int64_t)be_hist(g, k, what, i) * (h - 5) / top);
            if (i) {
                int dx = x - px0, dy = y - py0, st = p_max(p_max(dx, dy < 0 ? -dy : dy), 1);
                for (int s = 0; s <= st; s++) {
                    int xx = px0 + dx * s / st, yy = py0 + dy * s / st;
                    for (int t = 0; t < 2; t++) if (xx >= 0 && xx < w && yy + t >= 0 && yy + t < h) buf[(yy + t) * w + xx] = C565(art_nation_color[k]);
                    if (k == 0 && (xx & 1)) for (int q = yy + 3; q < h - 1; q += 2) if (buf[q * w + xx] == C565(0x11182c)) buf[q * w + xx] = C565(0x18304a);
                }
            }
            px0 = x; py0 = y;
        }
    }
    return top;
}
