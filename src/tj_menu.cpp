/* In-game settings menu: L3+R3 on a controller, F1 on a keyboard.
 *
 * Input arrives from the pad polling thread (cellPadSetHostMenu), which also
 * draws the picture and hands it to the renderer. Guest memory is written only
 * from the guest's main thread, once a frame (tj_menu_guest_frame), because
 * the game resets its developer variables when a scene starts.
 *
 * The cheats and developer switches are the game's own: the retail program
 * still contains its debug menu, and these are the variables that menu edits.
 * Not offered: "DisAbleMotionBlur" (0xC0408C, on in retail). Clearing it starts
 * an SPU program that is not in the lifted set, and the game waits forever.
 *
 * The Graphics page is saved next to the save data (menu-settings.txt), with
 * the launch preset it was changed under: it applies again as long as the game
 * is started with that preset, so changed launch options still take effect.
 * Cheats and developer switches are off at every start. */
#include "recomp_bridge.h"
#include "tj_menu_font.h"
#include "tj_trophies.h"
#ifdef TJ_RECOMP_ACHIEVEMENTS
#include <rl_achievements.h>
#endif
#include <atomic>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <time.h>
#include <vector>

extern "C" void cellPadSetHostMenu(int (*menu)(unsigned buttons, int key));
extern "C" void cellGcmSetHostFrameRate(int fps);
extern "C" unsigned cellSaveDataHostReadCount(void);
#ifndef TJ_VERSION
#define TJ_VERSION "0.0.0"
#endif
#ifdef TJ_ENABLE_VULKAN_BRIDGE
#include "rsx_vk_bridge.h"
#else
static void rsx_vkb_overlay(const void*, uint32_t, uint32_t, uint32_t, uint32_t) {}
static void rsx_vkb_request_quality(uint32_t, int) {}
static float rsx_vkb_fps(void) { return 0.0f; }
#endif

namespace {

enum { SELECT = 1 << 0, L3 = 1 << 1, R3 = 1 << 2, UP = 1 << 4, RIGHT = 1 << 5, DOWN = 1 << 6,
       LEFT = 1 << 7, L1 = 1 << 10, R1 = 1 << 11, CIRCLE = 1 << 13, CROSS = 1 << 14 };

enum kind { HOST, U8, U32, F32, FILL };   /* FILL: a player meter kept at its maximum */
struct choice { const char* name; float value; };
struct item {
    const char* label;
    const char* help;
    kind type;
    uint32_t ea;                    /* guest variable; 0 for a host setting */
    const choice* choices; int count;
    std::atomic<int> sel;           /* guest variables: 0 leaves the game's own value */
    int applied; uint32_t original; /* main thread only */
};

#define COUNT(a) (int)(sizeof(a) / sizeof *(a))
const choice off_on[]   = { { "Off", 0 }, { "On", 1 } };
const choice profiles[] = { { "Quality", 0 }, { "Balanced", 0 }, { "Performance", 0 }, { "Custom", 0 } };
const choice scales[]   = { { "1x (720p)", 1 }, { "2x (1440p)", 2 }, { "3x (2160p)", 3 }, { "4x (2880p)", 4 } };
const choice rates[]    = { { "30 fps", 30 }, { "60 fps", 60 } };
const choice jumps[]    = { { "Game", 0 }, { "2x", 2 }, { "3x", 3 }, { "5x", 5 } };

#define SWITCH(label, help, ea) { label, help, U8, ea, off_on, 2, {0}, 0, 0 }
#define PICK(label, help, type, ea, list) { label, help, type, ea, list, COUNT(list), {0}, 0, 0 }

enum { G_PROFILE, G_SCALE, G_RATE, G_FXAA, G_COUNTER };
item graphics[] = {
    PICK("Profile", "Quality 3x/30, Balanced 2x/30, Performance 1x/60", HOST, 0, profiles),
    PICK("Render scale", "Higher is sharper and slower", HOST, 0, scales),
    PICK("Frame rate", "60 needs a scale the machine can hold", HOST, 0, rates),
    PICK("Smooth edges (FXAA)", "Best at 1x; higher scales do without", HOST, 0, off_on),
    PICK("Show frame rate", "", HOST, 0, off_on),
};
item cheats[] = {
    { "Full life", "Life is topped up every frame", FILL, 0x108, off_on, 2, {0}, 0, 0 },
    { "Never hungry", "Hunger is topped up every frame", FILL, 0x188, off_on, 2, {0}, 0, 0 },
    SWITCH("Endless stamina", "", 0xC03FF6),
    SWITCH("Food never runs out", "Prey and plants do not shrink as you eat", 0xC03FF7),
    SWITCH("Strong", "The developers' strong mode", 0xC03FF5),
    SWITCH("Super bite", "The developers' super bite mode", 0xBCB952),
    SWITCH("Stealth", "The developers' stealth mode", 0xC03FD0),
    PICK("Jump height", "", F32, 0xB5D3C0, jumps),
};
item developer[] = {
    SWITCH("Performance bar", "The game's own frame time bar", 0xBCB94C),
    SWITCH("Collision boxes", "", 0xBCB94D),
    SWITCH("No lock-on effect", "", 0xC0408E),
    SWITCH("No chapter titles", "", 0xC0408F),
    SWITCH("Freeze populations", "Animal numbers stop changing", 0xC0408D),
};
struct page { const char* title; item* items; int count; };
page pages[] = {
    { "Graphics", graphics, COUNT(graphics) },
    { "Cheats", cheats, COUNT(cheats) },
    { "Developer", developer, COUNT(developer) },
    { "Trophies", nullptr, 0 },          /* rows come from the game's trophy pack */
};
enum { TROPHIES = 3 };

const uint32_t PLAYER = 0x3D0920;     /* pointer to player one's animal */

bool s_open, s_drain;
int s_page, s_row;

uint64_t now_ms()
{
    struct timespec t; timespec_get(&t, TIME_UTC);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

/* ---- picture ------------------------------------------------------------ */
struct canvas {
    int w, h; std::vector<uint32_t> px;
    canvas(int w_, int h_, uint32_t c) : w(w_), h(h_), px((size_t)w_ * h_, c) {}
    void fill(int x, int y, int fw, int fh, uint32_t c)
    {
        for (int j = y; j < y + fh && j < h; j++)
            for (int i = x; i < x + fw && i < w; i++) px[(size_t)j * w + i] = c;
    }
    void text(int x, int y, const char* s, uint32_t c)
    {
        for (; *s; s++, x += TJ_FONT_W) {
            const int g = (unsigned char)*s - 32;
            if (g < 0 || g >= 95 || x < 0 || x + TJ_FONT_W > w || y + TJ_FONT_H > h) continue;
            const uint8_t* bits = tj_menu_font + g * (TJ_FONT_W * TJ_FONT_H / 2);
            for (int j = 0; j < TJ_FONT_H; j++)
                for (int i = 0; i < TJ_FONT_W; i++) {
                    const uint8_t b = bits[(j * TJ_FONT_W + i) / 2];
                    const uint32_t a = ((i & 1) ? b & 15u : b >> 4) * 17u;
                    if (!a) continue;
                    uint32_t& d = px[(size_t)(y + j) * w + x + i];
                    uint32_t o = 0xFF000000u;
                    for (int k = 0; k < 24; k += 8)
                        o |= ((((d >> k) & 255u) * (255u - a) + ((c >> k) & 255u) * a) / 255u) << k;
                    d = o;
                }
        }
    }
    void picture(int x, int y, int size, const uint32_t* src)     /* opaque, size x size */
    {
        for (int j = 0; j < size && y + j < h; j++)
            for (int i = 0; i < size && x + i < w; i++) px[(size_t)(y + j) * w + x + i] = src[j * size + i];
    }
    void show(int x, int y) { rsx_vkb_overlay(px.data(), (uint32_t)w, (uint32_t)h, (uint32_t)x, (uint32_t)y); }
};
constexpr uint32_t rgb(uint32_t r, uint32_t g, uint32_t b) { return 0xFF000000u | b << 16 | g << 8 | r; }
const uint32_t INK = rgb(236, 236, 230), DIM = rgb(150, 154, 150), PAPER = rgb(22, 25, 24),
               BAR = rgb(52, 60, 56), HOT = rgb(255, 196, 64);

const char* const grades[] = { "", "Platinum", "Gold", "Silver", "Bronze" };
void trophy_row(canvas& c, int i, int y)
{
    const tj_trophy& t = tj_trophies()[i];
    const uint64_t when = sceNpTrophyHostUnlockTime(t.id);
    const bool secret = t.hidden && !when;
    c.text(20, y, secret ? "Hidden trophy" : t.name.c_str(), when ? HOT : i == s_row ? INK : DIM);
    char v[40] = "locked";
    if (when > 1) {
        const time_t w = (time_t)when;
        struct tm d;
        if (localtime_r(&w, &d)) strftime(v, sizeof v, "%Y-%m-%d", &d);
    } else if (when) strcpy(v, "unlocked");
    char line[64]; snprintf(line, sizeof line, "%s  %10s", grades[t.grade], v);
    c.text(c.w - 20 - (int)strlen(line) * TJ_FONT_W, y, line, when ? INK : DIM);
}

void draw_menu()
{
    const int W = 720, row = 32, rows = 9;
    canvas c(W, 60 + rows * row + 84, PAPER);
    int x = 20;
    for (int i = 0; i < COUNT(pages); i++) {
        const int w = (int)strlen(pages[i].title) * TJ_FONT_W;
        c.text(x, 16, pages[i].title, i == s_page ? HOT : DIM);
        if (i == s_page) c.fill(x, 42, w, 3, HOT);
        x += w + 36;
    }
    const page& p = pages[s_page];
    const int first = s_row >= rows ? s_row - rows + 1 : 0;
    for (int i = first; i < p.count && i < first + rows; i++) {
        const int y = 60 + (i - first) * row;
        if (i == s_row) c.fill(8, y, W - 16, row, BAR);
        if (s_page == TROPHIES) { trophy_row(c, i, y + 4); continue; }
        const item& it = p.items[i];
        c.text(20, y + 4, it.label, i == s_row ? INK : DIM);
        char v[40]; snprintf(v, sizeof v, i == s_row ? "< %s >" : "%s", it.choices[it.sel].name);
        c.text(W - 20 - (int)strlen(v) * TJ_FONT_W, y + 4, v, it.sel && it.type != HOST ? HOT : i == s_row ? INK : DIM);
    }
    const int f = 60 + rows * row + 10;
    if (s_page != TROPHIES) c.text(20, f, p.items[s_row].help, INK);
    else if (!p.count) c.text(20, f, "The game's trophy pack was not found", INK);
    else {
        const tj_trophy& t = tj_trophies()[s_row];
        c.text(20, f, t.hidden && !sceNpTrophyHostUnlockTime(t.id) ? "" : t.detail.c_str(), INK);
    }
    static const char* prompts = getenv("TJ_PROMPTS");
    c.text(20, f + 36, prompts && !strcmp(prompts, "deck") ? "L1/R1 page   Left/Right change   B close"
                                                            : "L1/R1 page   Left/Right change   Circle close", DIM);
    c.show((1280 - W) / 2, (720 - c.h) / 2);
}

void draw_counter()
{
    char v[16]; snprintf(v, sizeof v, "%.0f", rsx_vkb_fps());
    canvas c(12 + (int)strlen(v) * TJ_FONT_W, TJ_FONT_H + 4, PAPER);
    c.text(6, 2, v, INK);
    c.show(1280 - c.w - 12, 12);
}

/* The pop-up for an unlocked trophy: its picture, name and grade. */
void draw_popup(const tj_trophy& t)
{
    enum { ICON = 80 };
    char line[64]; snprintf(line, sizeof line, "%s trophy", grades[t.grade]);
    const int chars = (int)(t.name.size() > strlen(line) ? t.name.size() : strlen(line));
    canvas c(ICON + 36 + chars * TJ_FONT_W, ICON + 16, PAPER);
    std::vector<uint32_t> icon;
    if (tj_trophy_icon(t.id, ICON, icon)) c.picture(8, 8, ICON, icon.data());
    c.text(ICON + 20, 20, t.name.c_str(), INK);
    c.text(ICON + 20, 52, line, HOT);
    c.show(1280 - c.w - 24, 24);
}
std::atomic<uint32_t> s_new_trophies[4];        /* set by the guest, shown by the pad thread */
#ifdef TJ_RECOMP_ACHIEVEMENTS
/* RecompLauncher keeps its own record of the trophies and shows its own pop-up. */
void on_unlock(int id)
{
    if (id < 0 || id >= 128) return;
    rl_ach_native((uint32_t)id);
    if (!rl_ach_quiet_toasts()) s_new_trophies[id / 32] |= 1u << (id % 32);
}
void achievements_casual(const char* why)
{
    static std::atomic<bool> told;
    if (!told.exchange(true)) rl_ach_casual(why);
}
void achievements_start()
{
    rl_ach_set_info("tokyojungle-linux", TJ_VERSION);
    const bool on = rl_ach_init("ps3", nullptr, nullptr) != 0;
    if (on) fprintf(stderr, "[TJ-TROPHY] connected to RecompLauncher\n");
    if (getenv("TJ_RNG_SEED") || getenv("TJ_POKE_CMD")) achievements_casual("debug");
}
/* The game's own table of best Survival scores, in its save data: 0xE8 bytes a board, the score
 * at +0x60, in use at +0x70. Boards 0-9 are best of the day, week, month and overall; 10 is the
 * best single player run, 11 the best with a partner, 12 + n the best with animal n (0-51). The game sent
 * them to the PSN rankings, long gone. Our boards: 1 single player, 2 with a partner, 3 + n animal n.
 * A score counts when a run sets it, not when a save brings it along. */
void leaderboards_frame()
{
    enum { TABLE = 0xBB21B8 + 0x2C00, SIZE = 0xE8, FIRST = 10, BOARDS = 2 + 52 };
    static uint32_t best[BOARDS];
    static unsigned loads, settle = 600;                    /* frames: 10 s after a save is read */
    const unsigned n = cellSaveDataHostReadCount();
    if (n != loads) { loads = n; settle = 600; }
    for (int i = 0; i < BOARDS; i++) {
        const uint32_t ea = TABLE + (FIRST + i) * SIZE;
        const uint32_t score = vm_read8(ea + 0x70) ? vm_read32(ea + 0x60) : 0;
        if (score > best[i] && !settle && score <= 0x7FFFFFFFu) {
            rl_ach_lboard((uint32_t)(1 + i), (int32_t)score);
            fprintf(stderr, "[TJ-SCORE] new best on board %d: %u\n", 1 + i, score);
        }
        best[i] = score;
    }
    if (settle) settle--;
}
void achievements_frame()
{
    static bool earlier; static unsigned loads;
    if (!earlier && sceNpTrophyHostReady()) {
        earlier = true;
        for (const tj_trophy& t : tj_trophies())
            if (sceNpTrophyHostUnlockTime(t.id)) rl_ach_native_earlier((uint32_t)t.id);
    }
    const unsigned n = cellSaveDataHostReadCount();
    if (n != loads) { loads = n; rl_ach_save_loaded(); }
    leaderboards_frame();
    rl_ach_frame();
}
#else
void on_unlock(int id) { if (id >= 0 && id < 128) s_new_trophies[id / 32] |= 1u << (id % 32); }
void achievements_casual(const char*) {}
void achievements_start() {}
void achievements_frame() {}
#endif
const tj_trophy* next_trophy()
{
    for (const tj_trophy& t : tj_trophies())
        if (t.id >= 0 && t.id < 128 && (s_new_trophies[t.id / 32].fetch_and(~(1u << (t.id % 32))) >> (t.id % 32) & 1)) return &t;
    return nullptr;
}

/* ---- settings ----------------------------------------------------------- */
void send_graphics()
{
    rsx_vkb_request_quality((uint32_t)graphics[G_SCALE].sel + 1u, graphics[G_FXAA].sel);
    cellGcmSetHostFrameRate((int)rates[graphics[G_RATE].sel].value);
}
void profile_from_parts()
{
    const int s = graphics[G_SCALE].sel, r = graphics[G_RATE].sel, a = graphics[G_FXAA].sel;
    graphics[G_PROFILE].sel = s == 2 && !r && !a ? 0 : s == 1 && !r && !a ? 1 : !s && r && a ? 2 : 3;
}
void change(int by)
{
    if (s_page == TROPHIES) return;
    item& it = pages[s_page].items[s_row];
    const bool profile = s_page == 0 && s_row == G_PROFILE;
    const int n = profile ? 3 : it.count;       /* Custom is only ever shown */
    it.sel = it.sel >= n ? (by > 0 ? 0 : n - 1) : (it.sel + by + n) % n;
    if (it.type != HOST && it.sel) achievements_casual("cheats");
    if (s_page || it.type != HOST) return;
    if (profile) {
        graphics[G_SCALE].sel = 2 - it.sel; graphics[G_RATE].sel = it.sel == 2; graphics[G_FXAA].sel = it.sel == 2;
    } else if (s_row == G_COUNTER) return;
    profile_from_parts();
    send_graphics();
}

/* ---- saved settings ------------------------------------------------------ */
int s_launch[3], s_saved[4];        /* scale, rate, FXAA as launched; the same and the counter as saved */
std::string settings_path()
{
    if (const char* p = getenv("TJ_MENU_FILE")) return p;
    const char* saves = getenv("PS3_SAVEDATA_ROOT");
    if (!saves || !*saves) return "";
    std::string s(saves);
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    const size_t cut = s.rfind('/');
    return (cut == std::string::npos ? std::string(".") : s.substr(0, cut)) + "/menu-settings.txt";
}
void current(int out[4])
{
    out[0] = graphics[G_SCALE].sel; out[1] = graphics[G_RATE].sel;
    out[2] = graphics[G_FXAA].sel;  out[3] = graphics[G_COUNTER].sel;
}
void save_settings()
{
    int v[4]; current(v);
    if (!memcmp(v, s_saved, sizeof v)) return;
    const std::string path = settings_path(), temp = path + ".tmp";
    FILE* f = path.empty() ? nullptr : fopen(temp.c_str(), "w");
    if (!f) return;
    const bool ok = fprintf(f, "launch %d %d %d\nscale %d\nfps60 %d\nfxaa %d\ncounter %d\n",
                            s_launch[0], s_launch[1], s_launch[2], v[0] + 1, v[1], v[2], v[3]) > 0;
    if (fclose(f) || !ok || rename(temp.c_str(), path.c_str())) remove(temp.c_str());
    else memcpy(s_saved, v, sizeof v);
}
/* Before the renderer starts: it and the frame pacing read these variables. */
void load_settings()
{
    FILE* f = fopen(settings_path().c_str(), "r");
    if (!f) return;
    int l[3], scale, rate, fxaa, counter;
    const int n = fscanf(f, "launch %d %d %d scale %d fps60 %d fxaa %d counter %d",
                         &l[0], &l[1], &l[2], &scale, &rate, &fxaa, &counter);
    fclose(f);
    if (n != 7 || scale < 1 || scale > 4) return;
    graphics[G_COUNTER].sel = counter != 0;
    if (memcmp(l, s_launch, sizeof l)) {
        fprintf(stderr, "[TJ-MENU] launch preset changed: saved graphics settings not used\n");
        return;
    }
    graphics[G_SCALE].sel = scale - 1; graphics[G_RATE].sel = rate != 0; graphics[G_FXAA].sel = fxaa != 0;
    char v[8]; snprintf(v, sizeof v, "%d", scale);
    setenv("PS3RECOMP_VK_RENDER_SCALE", v, 1);
    if (fxaa) setenv("PS3RECOMP_VK_POST_AA", "fxaa", 1); else unsetenv("PS3RECOMP_VK_POST_AA");
    if (rate) { unsetenv("TJ_FLIP_HOLD30"); setenv("TJ_FLIP_PROMOTE", "1", 1); setenv("TJ_FLIP30_LIMIT", "9", 1); }
    else { unsetenv("TJ_FLIP_PROMOTE"); setenv("TJ_FLIP_HOLD30", "1", 1); }
    fprintf(stderr, "[TJ-MENU] saved settings: %dx, %d fps, FXAA %s\n", scale, rate ? 60 : 30, fxaa ? "on" : "off");
}

int on_poll(unsigned b, int key)
{
    static unsigned prev; static int prev_key; static uint64_t repeat, counted, popup; static bool counter;
    const unsigned hit = b & ~prev;
    const bool toggle = ((b & (L3 | R3)) == (L3 | R3) && (prev & (L3 | R3)) != (L3 | R3)) || (key && !prev_key);
    prev = b; prev_key = key;
    const uint64_t t = now_ms();
    if (toggle || (s_open && (hit & CIRCLE))) {
        s_open = !s_open; s_drain = true;
        popup = 0;
        if (s_open) draw_menu(); else { rsx_vkb_overlay(nullptr, 0, 0, 0, 0); counter = false; save_settings(); }
    } else if (s_open) {
        unsigned act = hit;
        const unsigned dirs = b & (UP | DOWN | LEFT | RIGHT);
        if (hit & dirs) repeat = t + 400;
        else if (dirs && t >= repeat) { act |= dirs; repeat = t + 120; }
        const page& p = pages[s_page];
        if (p.count && (act & UP))   s_row = (s_row + p.count - 1) % p.count;
        if (p.count && (act & DOWN)) s_row = (s_row + 1) % p.count;
        if (act & LEFT) change(-1);
        if (act & (RIGHT | CROSS)) change(1);
        if (act & (L1 | R1)) { s_page = (s_page + ((act & R1) ? 1 : COUNT(pages) - 1)) % COUNT(pages); s_row = 0; }
        if (act & (UP | DOWN | LEFT | RIGHT | CROSS | L1 | R1)) draw_menu();
    }
    if (!s_open) {
        if (popup && t >= popup) { popup = 0; rsx_vkb_overlay(nullptr, 0, 0, 0, 0); counter = false; }
        if (!popup)
            if (const tj_trophy* won = next_trophy()) { draw_popup(*won); popup = t + 6000; }
        const bool want = graphics[G_COUNTER].sel != 0;
        if (popup) ;                                    /* the counter waits its turn */
        else if (want && (!counter || t - counted >= 500)) { draw_counter(); counted = t; }
        else if (!want && counter) rsx_vkb_overlay(nullptr, 0, 0, 0, 0);
        if (!popup) counter = want;
        if (s_drain && !b && !key) s_drain = false;     /* the closing press stays ours */
    }
    return s_open || s_drain;
}

uint32_t guest_get(const item& it) { return it.type == U8 ? vm_read8(it.ea) : vm_read32(it.ea); }
void guest_put(const item& it, uint32_t v) { if (it.type == U8) vm_write8(it.ea, (uint8_t)v); else vm_write32(it.ea, v); }

} // namespace

/* TJ_POKE_CMD=<file>: read and write guest variables from a test script. Each
 * line is "<addr> <u8|u32|f32> [value]" or "trophy <id>"; values read are logged. The file is
 * removed once done. Off unless the variable is set. */
static void poke_poll(void)
{
    static const char* path = getenv("TJ_POKE_CMD");
    static int wait;
    if (!path || ++wait < 10) return;
    wait = 0;
    FILE* f = fopen(path, "r");
    if (!f) return;
    char line[128], type[8], value[32];
    while (fgets(line, sizeof line, f)) {
        unsigned ea;
        int trophy;
        if (sscanf(line, "trophy %d", &trophy) == 1) {      /* a real unlock: set TJ_TROPHY_DIR in tests */
            fprintf(stderr, "[TJ-POKE] trophy %d = 0x%X\n", trophy, (unsigned)sceNpTrophyUnlockTrophy(0, 0, trophy, nullptr));
            continue;
        }
        const int n = sscanf(line, "%x %7s %31s", &ea, type, value);
        if (n < 2) continue;
        const bool byte = !strcmp(type, "u8"), real = !strcmp(type, "f32");
        uint32_t v = byte ? vm_read8(ea) : vm_read32(ea);
        float r;
        if (n == 3) {
            if (real) { r = strtof(value, nullptr); memcpy(&v, &r, 4); }
            else v = (uint32_t)strtoul(value, nullptr, 0);
            if (byte) vm_write8(ea, (uint8_t)v); else vm_write32(ea, v);
        }
        memcpy(&r, &v, 4);
        if (real) fprintf(stderr, "[TJ-POKE] %08X = %g\n", ea, r);
        else fprintf(stderr, "[TJ-POKE] %08X = 0x%X\n", ea, v);
    }
    fclose(f);
    remove(path);
}

/* Guest main thread, once a frame. */
void tj_menu_guest_frame(void)
{
    poke_poll();
    achievements_frame();
    for (page& p : pages)
        for (int i = 0; p.items && i < p.count; i++) {
            item& it = p.items[i];
            if (it.type == HOST) continue;
            const int sel = it.sel;
            if (it.type == FILL) {              /* player one's animal; maximum 8 bytes after the meter */
                const uint32_t pc = sel ? vm_read32(PLAYER) : 0;
                if (!pc) continue;
                const uint32_t top = vm_read32(pc + it.ea + 8), now = vm_read32(pc + it.ea);
                float most, have; memcpy(&most, &top, 4); memcpy(&have, &now, 4);
                if (have > 0.0f && have < most && most < 1e5f) vm_write32(pc + it.ea, top);
                continue;
            }
            if (!sel) {
                if (it.applied) { guest_put(it, it.original); it.applied = 0; }
                continue;
            }
            if (!it.applied) it.original = guest_get(it);
            it.applied = sel;
            uint32_t v;
            if (it.type == F32) memcpy(&v, &it.choices[sel].value, 4);
            else v = (uint32_t)it.choices[sel].value;
            guest_put(it, v);
        }
}

/* Before the pad is initialised. Starts from what the launcher asked for. */
void tj_menu_init(void)
{
    const char* off = getenv("TJ_MENU");
    if (off && !strcmp(off, "0")) return;
    const char* s = getenv("PS3RECOMP_VK_RENDER_SCALE");
    const int scale = s ? atoi(s) : 1;
    const char* aa = getenv("PS3RECOMP_VK_POST_AA");
    const char* hold = getenv("TJ_FLIP_HOLD30");
    graphics[G_SCALE].sel = scale >= 1 && scale <= 4 ? scale - 1 : 0;
    graphics[G_FXAA].sel = aa && !strcmp(aa, "fxaa");
    graphics[G_RATE].sel = !(hold && strcmp(hold, "0"));
    s_launch[0] = graphics[G_SCALE].sel; s_launch[1] = graphics[G_RATE].sel; s_launch[2] = graphics[G_FXAA].sel;
    load_settings();
    current(s_saved);
    profile_from_parts();
    pages[TROPHIES].count = (int)tj_trophies().size();
    achievements_start();
    sceNpTrophySetHostUnlockHook(on_unlock);
    cellPadSetHostMenu(on_poll);
    fprintf(stderr, "[TJ-MENU] ready: L3+R3 or F1\n");
}
