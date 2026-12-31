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
#include "tj_gpu_clock.h"
#include "tj_cheats.h"
#include "tj_photo.h"
#include "tj_backup.h"
#include "tj_daily.h"
#ifdef TJ_RECOMP_ACHIEVEMENTS
#include <rl_achievements.h>
#endif
#include <atomic>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <thread>
#include <time.h>
#include <vector>

extern "C" void cellPadSetHostMenu(int (*menu)(unsigned buttons, int key));
extern "C" void cellPadSetRumbleStrength(int percent, int sample);
extern "C" void cellPadSetRemap(const unsigned short* from);
extern "C" void cellGcmSetHostFrameRate(int fps);
extern "C" unsigned cellSaveDataHostReadCount(void);
extern "C" int cellSaveData_busy(void);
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

enum kind { HOST, U8, U32, F32, FILL, DO, NOCLIP, PHOTO, SAVES };   /* FILL: a player meter kept at its maximum; DO: done on Cross, ea = the deed */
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
const choice profiles[] = { { "Quality", 0 }, { "Balanced", 0 }, { "Sharp 60", 0 }, { "Performance", 0 }, { "Battery saver", 0 }, { "Custom", 0 } };
const choice scales[]   = { { "1x (720p)", 1 }, { "2x (1440p)", 2 }, { "3x (2160p)", 3 }, { "4x (2880p)", 4 } };
const choice rates[]    = { { "Locked 30 fps", 30 }, { "60 fps", 60 } };
const choice huds[]     = { { "Original", 0 }, { "Screen edges", 1 } };
const choice hudshows[] = { { "Always", 0 }, { "When needed", 1 }, { "Off", 2 } };
const choice hudsizes[] = { { "100%", 100 }, { "85%", 85 }, { "70%", 70 } };
const choice rumbles[]  = { { "Off", 0 }, { "Original", 100 }, { "Strong", 180 } };
/* Species by the game's number for the model (tj_mods.cpp); the first of each name. */
const choice species[] = {
    { "Aibo", 92 }, { "Alley Cat", 26 }, { "Archaeopteryx", 23 }, { "Axis deer", 7 }, { "Beagle", 45 }, { "Bear", 73 }, { "Black panther", 70 },
    { "Blackbuck", 5 }, { "Boar", 49 }, { "Buffalo", 77 }, { "Cheetah", 69 }, { "Chick", 60 }, { "Chicken", 56 }, { "Chimpanzee", 85 },
    { "Crane", 89 }, { "Crocodile", 71 }, { "Crow", 20 }, { "Dairy cow", 76 }, { "Deinonychus", 51 }, { "Dilophosaurus", 52 }, { "Elephant", 54 },
    { "ERC-003", 80 }, { "ERC-2000", 82 }, { "ERC-X", 83 }, { "Fat Cat", 33 }, { "Gazelle", 3 }, { "Giant moa", 25 }, { "Giraffe", 78 },
    { "Goat", 8 }, { "Golden retriever", 47 }, { "Hippopotamus", 72 }, { "Homo Erectus", 90 }, { "Hyena", 10 }, { "Jackal", 1 }, { "Kangaroo", 79 },
    { "Kurichan", 65 }, { "Lion", 13 }, { "Lion cub", 34 }, { "Lioness", 16 }, { "Lycaon", 2 }, { "Mammoth", 55 }, { "Meganeura", 19 },
    { "Office worker", 91 }, { "Ostrich", 24 }, { "Panda", 75 }, { "Pig", 50 }, { "Pigeon", 21 }, { "Polar bear", 74 }, { "Pomeranian", 35 },
    { "PomeranianB", 48 }, { "PomeranianW", 37 }, { "Porcupine", 53 }, { "Pteranodon", 87 }, { "Rabbit", 39 }, { "Sabre-Toothed tiger", 18 },
    { "Sheep", 9 }, { "Shirokishi", 67 }, { "Sika deer", 58 }, { "Silky terrier", 38 }, { "Thoroughbred", 64 }, { "Tiger", 17 }, { "Tosa", 61 },
    { "Tosa (Yokozuna)", 62 }, { "White Horse", 66 }, { "Wolf", 0 }, { "Zebra", 68 },
};
const choice goods[] = {
    { "Discount Pet Food", 0 }, { "Pet Food", 1 }, { "Primo Pet Food", 2 }, { "Water 100 ml", 3 }, { "Water 250 ml", 4 },
    { "Water 500 ml", 5 }, { "Unsavoury Jerky", 6 }, { "Stamina Jerky", 7 }, { "Primo Jerky", 8 }, { "Chicken Breast", 9 },
    { "Medicine S", 10 }, { "Medicine M", 11 }, { "Medicine L", 12 }, { "Pharmaceutical", 13 }, { "Flea Shampoo", 14 },
    { "Nail File", 15 }, { "Portable Bed", 16 },
};
const choice places[] = { { "Save this spot", TJ_SAVE_SPOT }, { "The saved spot", TJ_SAVED_SPOT }, { "10 m ahead", TJ_AHEAD_10 }, { "50 m ahead", TJ_AHEAD_50 } };
const choice photo[] = { { "Start", 0 } };
choice copies[24] = { { "None yet", 0 } };     /* filled by list_copies */
choice cities[2 + TJ_CITIES] = { { "New each time", 0 }, { "Daily challenge", TJ_CITY_DAILY } };     /* the numbers: tj_menu_init */
const choice wilds[] = { { "Original", 0 }, { "Shuffled", 1 }, { "Wild", 2 } };
const choice jumps[]    = { { "Game", 0 }, { "2x", 2 }, { "3x", 3 }, { "5x", 5 } };

#define SWITCH(label, help, ea) { label, help, U8, ea, off_on, 2, {0}, 0, 0 }
#define PICK(label, help, type, ea, list) { label, help, type, ea, list, COUNT(list), {0}, 0, 0 }

enum { G_PROFILE, G_SCALE, G_RATE, G_FXAA, G_FSR, G_WIDE, G_HUDSHOW, G_HUD, G_HUDSIZE, G_RUMBLE, G_BLUR, G_PHOTO, G_INTRO, G_COUNTER, G_SAVES, G_CLOCK };
item graphics[] = {
    PICK("Profile", "3x/30, 2x/30, 2x/60, 1x/60 or, to save battery, 1x/30", HOST, 0, profiles),
    PICK("Render scale", "Higher is sharper and slower", HOST, 0, scales),
    PICK("Frame rate", "30 is steady and saves battery; 60 is smoother", HOST, 0, rates),
    PICK("Smooth edges (FXAA)", "Best at 1x; higher scales do without", HOST, 0, off_on),
    PICK("Sharper upscaling (FSR)", "For a 1080p or larger screen; costs about 8 fps on a Deck", HOST, 0, off_on),
    PICK("Fill the screen", "On a screen that is not 16:9: shows more of the city", HOST, 0, off_on),
    PICK("HUD", "When needed: slides away, back when hurt, hungry or on D-pad", HOST, 0, hudshows),
    PICK("HUD position", "Bars, time line and minimap, in play", HOST, 0, huds),
    PICK("HUD size", "Of the bars, time line and minimap", HOST, 0, hudsizes),
    PICK("Rumble", "Strong uses both motors, and longer", HOST, 0, rumbles),
    PICK("Blurred background", "As the camera sees it; off: sharp to the horizon", HOST, 0, off_on),
    PICK("Photo mode", "%s: start. The world stands still, the camera is yours", PHOTO, 0, photo),
    PICK("Skip the logos", "Start at the title screen, 50 seconds sooner", HOST, 0, off_on),
    PICK("Show frame rate", "", HOST, 0, off_on),
    { "Bring back a save", "%s: this copy, at the next start of the game", SAVES, 0, copies, 1, {0}, 0, 0 },
    PICK("Full speed in busy scenes", "Raises the graphics clock when needed; uses more battery", HOST, 0, off_on),    /* a Deck only */
};
/* What the game calls its actions (its Controls page) and the buttons they are on; only in play, menus keep theirs. */
const choice pads_ps3[]  = { { "Cross", 14 }, { "Circle", 13 }, { "Square", 15 }, { "Triangle", 12 }, { "L1", 10 }, { "R1", 11 }, { "L2", 8 }, { "R2", 9 }, { "L3", 1 }, { "R3", 2 } };
const choice pads_deck[] = { { "A", 14 }, { "B", 13 }, { "X", 15 }, { "Y", 12 }, { "LB", 10 }, { "RB", 11 }, { "LT", 8 }, { "RT", 9 }, { "L3", 1 }, { "R3", 2 } };
const choice layouts[]   = { { "Original", 0 }, { "Your own", 1 } };
item buttons[] = {
    PICK("Layout", "Left or Right: back to the original", HOST, 0, layouts),
    PICK("Jump", "A button that is taken swaps with this one", HOST, 0, pads_ps3),
    PICK("Attack", "A button that is taken swaps with this one", HOST, 0, pads_ps3),
    PICK("Clean kill", "A button that is taken swaps with this one", HOST, 0, pads_ps3),
    PICK("Actions, carry", "A button that is taken swaps with this one", HOST, 0, pads_ps3),
    PICK("Creep", "A button that is taken swaps with this one", HOST, 0, pads_ps3),
    PICK("Instruct the group", "A button that is taken swaps with this one", HOST, 0, pads_ps3),
    PICK("Roar", "A button that is taken swaps with this one", HOST, 0, pads_ps3),
};
const int usual[] = { 0, 0, 2, 5, 1, 4, 3, 9 };      /* rows of pads_ps3 */
item cheats[] = {
    { "Full life", "Life is topped up every frame", FILL, 0x108, off_on, 2, {0}, 0, 0 },
    { "Never hungry", "Hunger is topped up every frame", FILL, 0x188, off_on, 2, {0}, 0, 0 },
    SWITCH("Endless stamina", "", 0xC03FF6),
    SWITCH("Food never runs out", "Prey and plants do not shrink as you eat", 0xC03FF7),
    SWITCH("Strong", "The developers' strong mode", 0xC03FF5),
    SWITCH("Super bite", "The developers' super bite mode", 0xBCB952),
    SWITCH("Stealth", "The developers' stealth mode", 0xC03FD0),
    PICK("Jump height", "", F32, 0xB5D3C0, jumps),
    { "Walk through walls", "R2 up, L2 down; faster, too", NOCLIP, 0, off_on, 2, {0}, 0, 0 },
    PICK("Teleport", "%s: go. Ahead is the way you last walked", DO, TJ_TELEPORT, places),
    PICK("Spawn an animal", "%s: it appears near you", DO, TJ_SPAWN_ANIMAL, species),
    PICK("Give an item", "%s: into the bag", DO, TJ_GIVE_ITEM, goods),
};
item developer[] = {
    SWITCH("Performance bar", "The game's own frame time bar", 0xBCB94C),
    SWITCH("Collision boxes", "", 0xBCB94D),
    SWITCH("No lock-on effect", "", 0xC0408E),
    SWITCH("No chapter titles", "", 0xC0408F),
    SWITCH("Freeze populations", "Animal numbers stop changing", 0xC0408D),
};
item runs[] = {
    PICK("City", "", HOST, 0, cities),                    /* its help: run_help */
    PICK("Animals", "", HOST, 0, wilds),
};
struct page { const char* title; item* items; int count; };
page pages[] = {
    { "Settings", graphics, COUNT(graphics) },
    { "Runs", runs, COUNT(runs) },
    { "Buttons", buttons, COUNT(buttons) },
    { "Cheats", cheats, COUNT(cheats) },
    { "Developer", developer, COUNT(developer) },
    { "Trophies", nullptr, 0 },          /* rows come from the game's trophy pack */
};
enum { RUNS = 1, BUTTONS, CHEATS, DEVELOPER, TROPHIES };

const uint32_t PLAYER = 0x3D0920;     /* pointer to player one's animal */

bool s_open, s_drain;
int s_page, s_row;
std::atomic<bool> s_cheated, s_modded; /* a cheat or developer option was on since the game started */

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

std::string run_help()
{
    const int city = runs[0].sel, animals = runs[1].sel;
    if (s_row == 1) return !animals ? "The animals live where the game puts them" : animals == 1 ? "Swapped with others of their kind, another way in every city" : "Anything can live anywhere. Good luck";
    return city == 1 ? tj_daily_line(animals) : city ? "The same number, the same city: play it again or share it" : "Left and Right: a daily challenge, or one of 99 cities";
}
void draw_menu(const char* answer = nullptr)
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
    const int shown = s_page == CHEATS || s_page == DEVELOPER ? rows - 1 : rows;     /* the line about scores is the last there */
    const int first = s_row >= shown ? s_row - shown + 1 : 0;
    for (int i = first; i < p.count && i < first + shown; i++) {
        const int y = 60 + (i - first) * row;
        if (i == s_row) c.fill(8, y, W - 16, row, BAR);
        if (s_page == TROPHIES) { trophy_row(c, i, y + 4); continue; }
        const item& it = p.items[i];
        c.text(20, y + 4, it.label, i == s_row ? INK : DIM);
        char v[40]; snprintf(v, sizeof v, i == s_row ? "< %s >" : "%s", it.choices[it.sel].name);
        c.text(W - 20 - (int)strlen(v) * TJ_FONT_W, y + 4, v, it.sel && it.type != HOST && it.type != DO && it.type != SAVES ? HOT : i == s_row ? INK : DIM);
    }
    const int f = 60 + rows * row + 10;
    static const char* prompts = getenv("TJ_PROMPTS");
    const bool deck = prompts && !strcmp(prompts, "deck");
    if (s_page != TROPHIES) {
        char help[96]; snprintf(help, sizeof help, p.items[s_row].help, deck ? "A" : "Cross");     /* only rows of DO have a %s */
        const std::string run = s_page == RUNS ? run_help() : help;
        c.text(20, f, answer ? answer : run.c_str(), answer ? HOT : INK);
    }
    else if (!p.count) c.text(20, f, "The game's trophy pack was not found", INK);
    else {
        const tj_trophy& t = tj_trophies()[s_row];
        c.text(20, f, t.hidden && !sceNpTrophyHostUnlockTime(t.id) ? "" : t.detail.c_str(), INK);
    }
    if (s_page == RUNS) c.text(20, 60 + 3 * row + 4, "From the next new Survival run. Kept off the all-time rankings", DIM);
    if (s_page == CHEATS || s_page == DEVELOPER)
        c.text(20, 60 + (rows - 1) * row + 4, s_modded ? "Scores do not count with the mods you use now"
                                                  : s_cheated ? "New scores do not count until you restart the game"
                                                  : "Scores do not count once one of these was used", s_cheated ? HOT : DIM);
    c.text(20, f + 36, deck ? "L1/R1 page   Left/Right change   B close"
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

void draw_photo_hint()
{
    static const char* prompts = getenv("TJ_PROMPTS");
    const bool deck = prompts && !strcmp(prompts, "deck");
    char line[120]; snprintf(line, sizeof line, "Sticks move and look   L2/R2 down, up   L1/R1 zoom   %s fast   %s leave", deck ? "X" : "Square", deck ? "B" : "Circle");
    canvas c(24 + (int)strlen(line) * TJ_FONT_W, TJ_FONT_H + 16, PAPER);
    c.text(12, 8, line, INK);
    c.show((1280 - c.w) / 2, 720 - c.h - 24);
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
void draw_news(const std::string& first, const std::string& second)
{
    canvas c(24 + (int)(first.size() > second.size() ? first.size() : second.size()) * TJ_FONT_W, 72, PAPER);
    c.text(12, 10, first.c_str(), INK);
    c.text(12, 38, second.c_str(), HOT);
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
    /* Their site knows a game's own list only from the game. They turn gamerscore into 5/10/25/50 points: gold 50, silver 25,
     * bronze 10. World Debut needs PSN, so nobody could finish a list with it. Before rl_ach_init, so it goes out once. */
    for (const tj_trophy& t : tj_trophies())
        if (t.id != 10 && t.grade != 1)
            rl_ach_native_define((uint32_t)t.id, t.name.c_str(), t.detail.c_str(), t.grade == 2 ? 100 : t.grade == 3 ? 50 : 20);
    const bool on = rl_ach_init("ps3", nullptr, nullptr) != 0;
    if (on) fprintf(stderr, "[TJ-TROPHY] connected to RecompLauncher\n");
    if (getenv("TJ_RNG_SEED") || getenv("TJ_POKE_CMD")) achievements_casual("debug");
    if (s_cheated) achievements_casual("mods");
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
    rl_ach_frame();
}
#else
void on_unlock(int id) { if (id >= 0 && id < 128) s_new_trophies[id / 32] |= 1u << (id % 32); }
void achievements_casual(const char*) {}
void achievements_start() {}
void achievements_frame() {}
void rl_ach_lboard(uint32_t, int32_t) {}
#endif

/* The game's best Survival scores, 64 boards: 0-9 are best of the day, week, month and overall; 10 is
 * the best single player run, 11 the best with a partner, 12 + n the best with animal n (0-51).
 * func_001A36F0 records a run in two places: a table (0xE8 bytes a board: score +0x60, date +0x68,
 * not sent yet +0x70) that the game sent to the PSN rankings, long gone, and the block that is saved.
 * The table decides what is a best score, but the game fills it from the save only when signed in to
 * PSN (func_001A3B48): offline, the first run after a start replaced better records. We fill it too.
 * Only a score equal to the points of the run just played is new. A new one goes to RecompLauncher as board 1 single player, 2 with a partner, 3 + n
 * animal n. Once a cheat was used it goes nowhere, and the game's records are put back.
 * A run can be saved and continued after a restart: a file next to the settings remembers that
 * cheats were used, and then a continued run does not count either. The run's time tells them
 * apart: a continued run survived longer than it was played since Survival started. */
std::string settings_path();
std::string cheats_mark() { const std::string p = settings_path(); return p.empty() ? p : p + ".cheated"; }
bool have_mark()
{
    FILE* f = fopen(cheats_mark().c_str(), "r");
    return f && !fclose(f);
}
uint64_t s_run_start;                 /* when this run started or was continued */
void scores_frame(uint32_t mode)
{
    enum { TABLE = 0xBB21B8 + 0x2C00, SIZE = 0xE8, BOARDS = 64, SINGLE = 10, RUN = 0xA92FF0,
           SAVED = 0xBCC1E0, WORDS = SIZE / 4, SAVED_WORDS = 0x64 / 4 };
    struct record { uint32_t table[WORDS], saved[SAVED_WORDS], date[2]; uint8_t used; };
    static record before[BOARDS];
    static bool mark = have_mark(), menus = true;
    if (s_cheated && !mark) {
        mark = true;
        if (FILE* f = fopen(cheats_mark().c_str(), "w")) fclose(f);
    }
    if (mode == 0) menus = true;                            /* title, animal choice, RESULT */
    else if (mode == 2 && menus) { menus = false; s_run_start = now_ms(); }
    const uint32_t bits = vm_read32(RUN + 0x187C);
    float survived; memcpy(&survived, &bits, 4);
    const float played = (float)(now_ms() - s_run_start) / 1000.0f;
    /* A chosen city can be learnt by trying again, and other animals make another game: not ranked either. */
    if (tj_daily_run() && !mark) { mark = true; if (FILE* f = fopen(cheats_mark().c_str(), "w")) fclose(f); }     /* nor when continued later */
    const bool refuse = s_cheated || tj_daily_run() || (mark && survived > played + 5.0f);
    bool refused = false;
    const uint32_t points = vm_read32(RUN + 0x1878);
    for (uint32_t i = 0; i < BOARDS; i++) {
        const uint32_t table = TABLE + i * SIZE, saved = SAVED + 0x1AC + i * 0x64,
                       date = SAVED + 0x1AB0 + i * 8, used = SAVED + 0x1CB0 + i;
        record now;
        for (uint32_t k = 0; k < WORDS; k++) now.table[k] = vm_read32(table + k * 4);
        for (uint32_t k = 0; k < SAVED_WORDS; k++) now.saved[k] = vm_read32(saved + k * 4);
        for (uint32_t k = 0; k < 2; k++) now.date[k] = vm_read32(date + k * 4);
        now.used = vm_read8(used);
        if (now.saved[0x60 / 4] && !now.table[0x60 / 4] && !(now.table[0x70 / 4] >> 24)) {
            memcpy(now.table, now.saved, sizeof now.saved);
            memcpy(now.table + 0x68 / 4, now.date, sizeof now.date);
            now.table[0x70 / 4] |= (uint32_t)now.used << 24;
            for (uint32_t k = 0; k < WORDS; k++) vm_write32(table + k * 4, now.table[k]);
            before[i] = now;
            continue;
        }
        record& old = before[i];
        const uint32_t score = now.table[0x60 / 4];
        const bool fresh = points && score == points && now.table[0x70 / 4] >> 24 &&
                           memcmp(now.table + 0x60 / 4, old.table + 0x60 / 4, 0x14);
        if (fresh && refuse) {
            refused = true;
            for (uint32_t k = 0; k < WORDS; k++) vm_write32(table + k * 4, old.table[k]);
            for (uint32_t k = 0; k < SAVED_WORDS; k++) vm_write32(saved + k * 4, old.saved[k]);
            for (uint32_t k = 0; k < 2; k++) vm_write32(date + k * 4, old.date[k]);
            vm_write8(used, old.used);
            fprintf(stderr, "[TJ-SCORE] cheats, a chosen city or other animals: %u not kept on the game's board %u (survived %.0f s, played %.0f s)\n", score, i, survived, played);
            continue;
        }
        if (fresh && i >= SINGLE && score <= 0x7FFFFFFFu) {
            rl_ach_lboard(1 + i - SINGLE, (int32_t)score);
            fprintf(stderr, "[TJ-SCORE] new best on board %u: %u (survived %.0f s, played %.0f s)\n", 1 + i - SINGLE, score, survived, played);
        }
        old = now;
    }
    if (refused && !s_cheated) {            /* the saved run is over */
        mark = false;
        remove(cheats_mark().c_str());
    }
}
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
enum { PROFILES = 5 };
const int parts[PROFILES][3] = { { 2, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 0, 1, 1 }, { 0, 0, 1 } };      /* scale, rate, FXAA, as in the rows */
void profile_from_parts()
{
    int i = 0;
    while (i < PROFILES && (graphics[G_SCALE].sel != parts[i][0] || graphics[G_RATE].sel != parts[i][1] || graphics[G_FXAA].sel != parts[i][2])) i++;
    graphics[G_PROFILE].sel = i;
}
void send_hud()
{
    rsx_vkb_request_hud(graphics[G_HUD].sel, (int)hudsizes[graphics[G_HUDSIZE].sel].value);
}
bool own_layout() { for (int i = 1; i < COUNT(buttons); i++) if (buttons[i].sel != usual[i]) return true; return false; }
void set_layout(int packed)            /* four bits a row; -1: the original */
{
    int used = 0;
    for (int i = 1; i < COUNT(buttons); i++) if (packed >= 0) used |= 1 << (packed >> 4 * (i - 1) & 15);
    const bool ok = packed >= 0 && used < 1 << COUNT(pads_ps3) && __builtin_popcount((unsigned)used) == COUNT(buttons) - 1;
    for (int i = 1; i < COUNT(buttons); i++) buttons[i].sel = ok ? packed >> 4 * (i - 1) & 15 : usual[i];
    buttons[0].sel = own_layout();
}
int get_layout() { int v = 0; for (int i = 1; i < COUNT(buttons); i++) v |= buttons[i].sel << 4 * (i - 1); return v; }
void send_layout(bool playing)
{
    unsigned short from[16];
    if (!playing || !own_layout()) { cellPadSetRemap(nullptr); return; }
    for (int i = 0; i < 16; i++) from[i] = (unsigned short)(1u << i);
    for (const choice& b : pads_ps3) from[(int)b.value] = 0;     /* a button without an action does nothing */
    for (int i = 1; i < COUNT(buttons); i++) from[(int)pads_ps3[usual[i]].value] = (unsigned short)(1u << (int)pads_ps3[buttons[i].sel].value);
    cellPadSetRemap(from);
}

int s_before[COUNT(buttons)], s_before_row;     /* the layout as the row was entered; 0: not taken */
void change(int by)
{
    if (s_page == TROPHIES) return;
    item& it = pages[s_page].items[s_row];
    if (s_page == BUTTONS) {
        if (!s_row) { set_layout(-1); s_before_row = 0; return; }
        /* Swaps with the button it stops at, not with those on the way there. */
        const int now = (it.sel + by + it.count) % it.count;
        if (s_before_row != s_row) { s_before_row = s_row; for (int i = 1; i < COUNT(buttons); i++) s_before[i] = buttons[i].sel; }
        for (int i = 1; i < COUNT(buttons); i++) buttons[i].sel = i != s_row && s_before[i] == now ? s_before[s_row] : s_before[i];
        it.sel = now;
        buttons[0].sel = own_layout();
        return;
    }
    const bool profile = s_page == 0 && s_row == G_PROFILE;
    const int n = profile ? PROFILES : it.count;       /* Custom is only ever shown */
    if (it.type == DO || it.type == PHOTO || it.type == SAVES) { it.sel = (it.sel + by + n) % n; return; }
    it.sel = it.sel >= n ? (by > 0 ? 0 : n - 1) : (it.sel + by + n) % n;
    if (it.type != HOST && it.sel) { s_cheated = true; achievements_casual("cheats"); }
    if (it.type == NOCLIP) tj_cheat_noclip(it.sel);
    if (s_page || it.type != HOST) return;
    if (profile) {
        for (int i = 0; i < 3; i++) graphics[G_SCALE + i].sel = parts[it.sel][i];
    } else if (s_row == G_FSR) { rsx_vkb_request_fsr(it.sel); return; }
    else if (s_row == G_WIDE) { rsx_vkb_request_wide(it.sel); return; }
    else if (s_row == G_HUD || s_row == G_HUDSIZE) { send_hud(); return; }
    else if (s_row == G_BLUR) { tj_photo_blur(it.sel); return; }
    else if (s_row == G_RUMBLE) { cellPadSetRumbleStrength((int)rumbles[it.sel].value, 1); return; }
    else if (s_row == G_CLOCK) { tj_gpu_clock_set(it.sel); return; }
    else if (s_row == G_COUNTER || s_row == G_INTRO || s_row == G_HUDSHOW) return;
    profile_from_parts();
    send_graphics();
}

/* The copies of the save (tj_backup.cpp), newest first; the row starts at the one already asked for. */
std::vector<tj_backup> s_copies;
void list_copies()
{
    item& it = graphics[G_SAVES];
    s_copies = tj_backup_list();
    if (s_copies.size() > COUNT(copies)) s_copies.resize(COUNT(copies));
    const std::string asked = tj_backup_asked();
    it.sel = 0;
    copies[0].name = "None yet";
    for (size_t i = 0; i < s_copies.size(); i++) {
        copies[i].name = s_copies[i].label.c_str();
        if (s_copies[i].name == asked) it.sel = (int)i;
    }
    it.count = s_copies.empty() ? 1 : (int)s_copies.size();
}
const char* ask_copy()
{
    const size_t i = (size_t)graphics[G_SAVES].sel;
    if (i >= s_copies.size()) return "The first copy is made when the game has saved";
    if (tj_backup_ask(s_copies[i].name)) return "It comes back when you restart the game. Again: undo";
    return tj_backup_asked().empty() ? "Not brought back: your save stays as it is" : "That did not work";
}

/* Cross on a row that does something once. */
bool do_it()
{
    if (s_page == TROPHIES || pages[s_page].items[s_row].type != DO) return false;
    const item& it = pages[s_page].items[s_row];
    const int value = (int)it.choices[it.sel].value;
    if (it.ea != TJ_TELEPORT || value != TJ_SAVE_SPOT) { s_cheated = true; achievements_casual("cheats"); }
    tj_cheat_do((tj_deed)it.ea, value);
    return true;
}

/* ---- saved settings ------------------------------------------------------ */
int s_launch[3], s_saved[14];       /* scale, rate, FXAA as launched; the same, the counter, FSR, fill, clock, HUD, rumble, logos and showing the HUD as saved */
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
void current(int out[14])
{
    out[0] = graphics[G_SCALE].sel; out[1] = graphics[G_RATE].sel;
    out[2] = graphics[G_FXAA].sel;  out[3] = graphics[G_COUNTER].sel;
    out[4] = graphics[G_FSR].sel;     out[5] = graphics[G_WIDE].sel;
    out[6] = graphics[G_CLOCK].sel;
    out[7] = graphics[G_HUD].sel;     out[8] = graphics[G_HUDSIZE].sel;
    out[9] = graphics[G_RUMBLE].sel;  out[10] = graphics[G_INTRO].sel;  out[11] = graphics[G_HUDSHOW].sel;
    out[12] = graphics[G_BLUR].sel;  out[13] = get_layout();
}
void save_settings()
{
    int v[14]; current(v);
    if (!memcmp(v, s_saved, sizeof v)) return;
    const std::string path = settings_path(), temp = path + ".tmp";
    FILE* f = path.empty() ? nullptr : fopen(temp.c_str(), "w");
    if (!f) return;
    const bool ok = fprintf(f, "launch %d %d %d\nscale %d\nfps60 %d\nfxaa %d\ncounter %d\nfsr %d\nfill %d\nclock %d\nhud %d %d\nrumble %d\nskiplogos %d\nhudshow %d\nblur %d\nbuttons %d\n",
                            s_launch[0], s_launch[1], s_launch[2], v[0] + 1, v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11], v[12], v[13]) > 0;
    if (fclose(f) || !ok || rename(temp.c_str(), path.c_str())) remove(temp.c_str());
    else memcpy(s_saved, v, sizeof v);
}
/* Before the renderer starts: it and the frame pacing read these variables. */
void load_settings()
{
    FILE* f = fopen(settings_path().c_str(), "r");
    if (!f) return;
    int l[3], scale, rate, fxaa, counter, fsr = graphics[G_FSR].sel, fill = graphics[G_WIDE].sel,    /* not in files from before 0.1.2 */
        hud = 0, hudsize = 0,    /* 0.1.8 */
        rumble = graphics[G_RUMBLE].sel,    /* 0.1.9 */
        logos = graphics[G_INTRO].sel, show = graphics[G_HUDSHOW].sel, blur = graphics[G_BLUR].sel, layout = -1,
        clock = graphics[G_CLOCK].sel;                                                                                    /* 0.1.6 */
    const int n = fscanf(f, "launch %d %d %d scale %d fps60 %d fxaa %d counter %d fsr %d fill %d clock %d hud %d %d rumble %d skiplogos %d hudshow %d blur %d buttons %d",
                         &l[0], &l[1], &l[2], &scale, &rate, &fxaa, &counter, &fsr, &fill, &clock, &hud, &hudsize, &rumble, &logos, &show, &blur, &layout);
    fclose(f);
    if (n < 7 || scale < 1 || scale > 4) return;
    graphics[G_COUNTER].sel = counter != 0;
    graphics[G_CLOCK].sel = clock != 0;
    if (n >= 17) set_layout(layout);
    if (n >= 16) graphics[G_BLUR].sel = blur != 0;
    if (n >= 15 && show >= 0 && show < COUNT(hudshows)) graphics[G_HUDSHOW].sel = show;
    if (n >= 14) graphics[G_INTRO].sel = logos != 0;
    if (n >= 13 && rumble >= 0 && rumble < COUNT(rumbles)) graphics[G_RUMBLE].sel = rumble;
    if (n >= 12) {
        graphics[G_HUD].sel = hud != 0;
        graphics[G_HUDSIZE].sel = hudsize >= 0 && hudsize < COUNT(hudsizes) ? hudsize : 0;
        send_hud();
    }
    graphics[G_FSR].sel = fsr != 0;
    setenv("PS3RECOMP_VK_FSR", fsr ? "1" : "0", 1);
    graphics[G_WIDE].sel = fill != 0;
    setenv("PS3RECOMP_VK_WIDE", fill ? "1" : "0", 1);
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

std::atomic<unsigned> s_buttons;       /* held now, for the guest's thread */
int on_poll(unsigned b, int key)
{
    static unsigned prev; static int prev_key; static uint64_t repeat, counted, popup; static bool counter;
    const unsigned hit = b & ~prev;
    s_buttons = b;
    static bool photo_was; static uint64_t hint;
    if (tj_photo_on()) {                /* the game gets nothing; Circle leaves; the hint goes after five seconds */
        const uint64_t t = now_ms();
        prev = b; prev_key = key;
        if (!photo_was) { photo_was = true; hint = t + 5000; draw_photo_hint(); }
        if (hint && t >= hint) { hint = 0; rsx_vkb_overlay(nullptr, 0, 0, 0, 0); }
        if (s_drain) { if (!b && !key) s_drain = false; }
        else if (hit & CIRCLE) { tj_photo_ask(false); s_drain = true; }
        return 1;
    }
    if (photo_was) { photo_was = false; if (hint) rsx_vkb_overlay(nullptr, 0, 0, 0, 0); hint = 0; }
    const bool toggle = ((b & (L3 | R3)) == (L3 | R3) && (prev & (L3 | R3)) != (L3 | R3)) || (key && !prev_key);
    prev = b; prev_key = key;
    const uint64_t t = now_ms();
    if (toggle || (s_open && (hit & CIRCLE))) {
        s_open = !s_open; s_drain = true;
        popup = 0;
        if (s_open) { list_copies(); draw_menu(); } else { rsx_vkb_overlay(nullptr, 0, 0, 0, 0); counter = false; save_settings(); }
    } else if (s_open) {
        unsigned act = hit;
        const unsigned dirs = b & (UP | DOWN | LEFT | RIGHT);
        if (hit & dirs) repeat = t + 400;
        else if (dirs && t >= repeat) { act |= dirs; repeat = t + 120; }
        const page& p = pages[s_page];
        if (act & (UP | DOWN)) s_before_row = 0;
        if (p.count && (act & UP))   s_row = (s_row + p.count - 1) % p.count;
        if (p.count && (act & DOWN)) s_row = (s_row + 1) % p.count;
        if (act & LEFT) change(-1);
        if ((act & CROSS) && s_page != TROPHIES && p.items[s_row].type == PHOTO) {
            s_open = false; s_drain = true; counter = false; save_settings();
            rsx_vkb_overlay(nullptr, 0, 0, 0, 0);
            tj_photo_ask(true);
            return 1;
        }
        const char* told = nullptr;
        if ((act & CROSS) && s_page != TROPHIES && p.items[s_row].type == SAVES) { told = ask_copy(); act &= ~CROSS; }
        if ((act & CROSS) && do_it()) act &= ~CROSS;
        if (act & (RIGHT | CROSS)) change(1);
        if (act & (L1 | R1)) { s_page = (s_page + ((act & R1) ? 1 : COUNT(pages) - 1)) % COUNT(pages); s_row = 0; }
        const char* answer = told ? told : tj_cheat_answer();
        if (answer || (act & (UP | DOWN | LEFT | RIGHT | CROSS | L1 | R1))) draw_menu(answer);
    }
    if (!s_open) {
        if (popup && t >= popup) { popup = 0; rsx_vkb_overlay(nullptr, 0, 0, 0, 0); counter = false; }
        if (!popup)
            if (const tj_trophy* won = next_trophy()) { draw_popup(*won); popup = t + 6000; }
        std::string first, second;
        if (!popup && tj_daily_news(first, second)) { draw_news(first, second); popup = t + 10000; }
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

extern "C" uint64_t ppu_guest_call_ct(uint32_t code, uint32_t toc, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);

/* TJ_POKE_CMD=<file>: read and write guest variables from a test script. Each
 * line is "<addr> <u8|u32|f32> [value]", "trophy <id>", "dump <addr> <bytes> <file>",
 * "call <addr> [r3 r4 r5]" (hex) or "resume"; values read are logged. The file is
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
        if (!strncmp(line, "resume", 6)) { s_run_start = now_ms(); continue; }      /* as if continued just now */
        if (sscanf(line, "trophy %d", &trophy) == 1) {      /* a real unlock: set TJ_TROPHY_DIR in tests */
            fprintf(stderr, "[TJ-POKE] trophy %d = 0x%X\n", trophy, (unsigned)sceNpTrophyUnlockTrophy(0, 0, trophy, nullptr));
            continue;
        }
        unsigned at, bytes, args[3] = { 0, 0, 0 };
        char file[96];
        if (sscanf(line, "dump %x %u %95s", &at, &bytes, file) == 3) {      /* guest memory to a file */
            if (FILE* o = fopen(file, "wb")) { fwrite(vm_base + at, 1, bytes, o); fclose(o); }
            continue;
        }
        if (sscanf(line, "call %x %x %x %x", &at, &args[0], &args[1], &args[2]) >= 1) {   /* a game function, here and now */
            ppu_guest_call_ct(at, vm_read32(0x003428F4), args[0], args[1], args[2], 0, 0, 0, 0, 0);
            fprintf(stderr, "[TJ-POKE] called %08X\n", at);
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

/* TJ_POKE_BOOT="<addr>=<number>,...": constants changed before the game starts, for tests. */
void tj_menu_boot_pokes(void)
{
    const char* p = getenv("TJ_POKE_BOOT");
    unsigned ea; float r; int n = 0;
    for (; p && sscanf(p, "%x=%f%n", &ea, &r, &n) == 2; p += n + (p[n] == ',')) {
        uint32_t v; memcpy(&v, &r, 4);
        fprintf(stderr, "[TJ-POKE] boot %08X = %g\n", ea, r);
        vm_write32(ea, v);
    }
}

static float guest_float(uint32_t ea) { const uint32_t v = vm_read32(ea); float f; memcpy(&f, &v, 4); return f; }

/* The bars, time line and minimap slide off the screen when they are not wanted. "When needed" brings them back for
 * a few seconds: at the start, when life is lost or a meal or medicine helps, on the D-pad, and for as long as
 * life or hunger is below a third. */
static void hud_frame(uint32_t mode)
{
    static uint64_t shown, last; static float life, food; static uint32_t who; static float away;
    const int how = graphics[G_HUDSHOW].sel;
    const uint64_t t = now_ms();
    bool want = how == 0;
    if (how == 1) {
        const uint32_t pc = mode == 2 ? vm_read32(PLAYER) : 0;
        if (!pc) shown = t;
        else {
            const float l = guest_float(pc + 0x108), f = guest_float(pc + 0x188);
            if (pc != who || l < life - 0.01f || l > life + 1 || f > food + 0.5f || l < guest_float(pc + 0x110) / 3 ||
                f < guest_float(pc + 0x190) / 3 || (s_buttons & (UP | DOWN | LEFT | RIGHT | SELECT)))
                shown = t;
            who = pc; life = l; food = f;
        }
        want = t - shown < 6000;
    }
    const float step = last && t - last < 100 ? (float)(t - last) / 350 : 1;
    last = t;
    away += want ? -step : step;
    away = away < 0 ? 0 : away > 1 ? 1 : away;
    rsx_vkb_request_hud_away((int)(away * away * 1000));
}

/* Guest main thread, once a frame. */
void tj_menu_guest_frame(uint32_t mode)
{
    poke_poll();
    achievements_frame();
    scores_frame(mode);
    {
        const uint32_t clock = vm_read32(0xA6ED2C), survived = vm_read32(0xA92FF0 + 0x187C);
        float at, lived; memcpy(&at, &clock, 4); memcpy(&lived, &survived, 4);
        tj_daily_want((int)cities[runs[0].sel].value, runs[1].sel);
        tj_daily_frame(mode, vm_read32(0xBCB738), at, vm_read32(0xA6ED20) != 0, lived, vm_read32(0xA92FF0 + 0x1878), s_cheated);
    }
    hud_frame(mode);
    tj_cheats_frame(mode);
    tj_photo_update(mode);
    send_layout(mode == 2 && !vm_read32(0xA6ED20) && !s_open);
    /* Screens that lay 3D out to fit flat pictures stay 16:9: the animal choice
     * (mode 0) and the pause screens (map, Dress Up). */
    rsx_vkb_hold_shape(mode == 0 || vm_read32(0xBB2164) == 3);
    for (page& p : pages)
        for (int i = 0; p.items && i < p.count; i++) {
            item& it = p.items[i];
            if (it.type == HOST || it.type == DO || it.type == NOCLIP || it.type == PHOTO) continue;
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

unsigned tj_menu_held() { return s_open || s_drain ? 0 : s_buttons.load(); }
unsigned tj_menu_buttons() { return s_open || s_drain ? 0 : s_buttons.load(); }
int tj_gpu_clock_target() { return (int)rates[graphics[G_RATE].sel].value; }

bool tj_menu_skip_intro() { return graphics[G_INTRO].sel != 0; }

/* A mod changes how the game plays (tj_mods.cpp). */
void tj_menu_scores_off(void) { s_cheated = s_modded = true; }

/* Before the pad is initialised. Starts from what the launcher asked for. */
void tj_menu_init(void)
{
    /* First of all, menu or not: a save that was asked for is brought back before the game reads it. */
    const std::string cheated = cheats_mark();
    tj_backup_start(getenv("PS3_SAVEDATA_ROOT"), cheated.c_str());
    std::thread([] { for (;;) { std::this_thread::sleep_for(std::chrono::seconds(5)); tj_backup_poll(cellSaveData_busy() != 0); } }).detach();
    if (const std::string own = settings_path(); !own.empty()) tj_daily_start(own.substr(0, own.rfind('/') + 1) + "daily-scores.txt");
    static char numbers[TJ_CITIES][4];
    for (int i = 0; i < TJ_CITIES; i++) { snprintf(numbers[i], sizeof numbers[i], "%d", i + 1); cities[2 + i] = { numbers[i], (float)(i + 1) }; }
    if (const char* city = getenv("TJ_CITY")) { const int n = atoi(city); runs[0].sel = !strcmp(city, "daily") ? 1 : n >= 1 && n <= TJ_CITIES ? n + 1 : 0; }
    if (const char* how = getenv("TJ_ANIMALS")) { const int n = atoi(how); runs[1].sel = n >= 0 && n <= 2 ? n : 0; }
    const char* off = getenv("TJ_MENU");
    if (off && !strcmp(off, "0")) return;
    const char* s = getenv("PS3RECOMP_VK_RENDER_SCALE");
    const int scale = s ? atoi(s) : 1;
    const char* aa = getenv("PS3RECOMP_VK_POST_AA");
    const char* hold = getenv("TJ_FLIP_HOLD30");
    graphics[G_SCALE].sel = scale >= 1 && scale <= 4 ? scale - 1 : 0;
    graphics[G_FXAA].sel = aa && !strcmp(aa, "fxaa");
    graphics[G_RATE].sel = !(hold && strcmp(hold, "0"));
    const char* fsr = getenv("PS3RECOMP_VK_FSR");
    graphics[G_FSR].sel = fsr && !strcmp(fsr, "1");
    const char* wide = getenv("PS3RECOMP_VK_WIDE");
    graphics[G_WIDE].sel = wide && !strcmp(wide, "1");
    const char* show = getenv("TJ_HUD_SHOW");
    for (int i = 0; show && i < COUNT(hudshows); i++) if (atoi(show) == i) graphics[G_HUDSHOW].sel = i;
    const char* edges = getenv("PS3RECOMP_VK_HUD_EDGES");
    graphics[G_HUD].sel = edges && !strcmp(edges, "1");
    const char* size = getenv("PS3RECOMP_VK_HUD_SIZE");
    for (int i = 0; size && i < COUNT(hudsizes); i++) if (atoi(size) == (int)hudsizes[i].value) graphics[G_HUDSIZE].sel = i;
    const char* rumble = getenv("PS3RECOMP_PAD_RUMBLE");
    graphics[G_RUMBLE].sel = 1;
    for (int i = 0; rumble && i < COUNT(rumbles); i++) if (atoi(rumble) == (int)rumbles[i].value) graphics[G_RUMBLE].sel = i;
    const char* prompts = getenv("TJ_PROMPTS");
    if (prompts && !strcmp(prompts, "deck")) for (int i = 1; i < COUNT(buttons); i++) buttons[i].choices = pads_deck;
    set_layout(-1);
    const char* blur = getenv("TJ_BLUR");
    graphics[G_BLUR].sel = !blur || strcmp(blur, "0");
    const char* logos = getenv("TJ_SKIP_LOGOS");
    graphics[G_INTRO].sel = !logos || strcmp(logos, "0");
    const char* clock = getenv("TJ_GPU_CLOCK");
    graphics[G_CLOCK].sel = clock && !strcmp(clock, "1");
    if (!tj_gpu_clock_supported()) pages[0].count = G_CLOCK;       /* its row is the last */
    s_launch[0] = graphics[G_SCALE].sel; s_launch[1] = graphics[G_RATE].sel; s_launch[2] = graphics[G_FXAA].sel;
    load_settings();
    cellPadSetRumbleStrength((int)rumbles[graphics[G_RUMBLE].sel].value, 0);
    tj_photo_blur(graphics[G_BLUR].sel);
    current(s_saved);
    profile_from_parts();
    const std::string settings = settings_path();
    if (!settings.empty()) tj_gpu_clock_start((settings + ".clock-is-up").c_str(), graphics[G_CLOCK].sel != 0);
    pages[TROPHIES].count = (int)tj_trophies().size();
    achievements_start();
    sceNpTrophySetHostUnlockHook(on_unlock);
    cellPadSetHostMenu(on_poll);
    fprintf(stderr, "[TJ-MENU] ready: L3+R3 or F1\n");
}
