/* Survival runs that others can play too: the daily challenge, one city a day for everyone, and cities
 * with a number. Either can have its animals shuffled (tj_mods.cpp).
 *
 * The game's random numbers start from the clock. Such a run starts them from the date (UTC) or the
 * city's number instead: on every step of loading, which decides the city, its animals and the plan of the
 * run, and then every quarter of a second of the run's own clock. That clock stands still in a pause and
 * does not depend on the frame rate, so a slow machine gets the same day as a fast one. What the player
 * does still changes what happens.
 *
 * The date is taken when the run starts: one that goes on past midnight stays on its day. A run continued
 * from a save, or one with cheats or mods, does not count.
 * With shuffled animals and no city chosen, one of the numbered cities is picked, so the run can be shared.
 * Results of the daily: one line a day, "2026-12-31 <best points> <seconds survived in that run> <runs
 * started>"; days with shuffled animals are kept apart: "2026-12-31/1" shuffled, "/2" wild.
 * TJ_DAILY_DATE=20261231 sets the date for tests. */
#include "tj_daily.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>

namespace {
struct result { uint32_t points = 0, seconds = 0, tries = 0; };
std::mutex s_lock;                              /* results, news: also read by the pad's thread */
std::map<uint32_t, result> s_days;              /* by date * 10 + animals */
std::string s_file, s_first, s_second;
std::atomic<int> s_city, s_animals;             /* asked for */
std::atomic<bool> s_running, s_was;
std::atomic<uint32_t> s_seed;                   /* the run's: a date, or a city's number */
std::atomic<int> s_how;                         /* the run's animals */
bool s_playing, s_ended, s_daily;                /* the guest's main thread only */
uint32_t s_last_mode = ~0u, s_wait;
float s_old, s_clock;                           /* time survived as the run before left it; this run's clock */

uint32_t today()
{
    if (const char* e = getenv("TJ_DAILY_DATE")) if (*e) return (uint32_t)strtoul(e, nullptr, 10);
    const time_t now = time(nullptr);
    struct tm d;
    return gmtime_r(&now, &d) ? (uint32_t)((d.tm_year + 1900) * 10000 + (d.tm_mon + 1) * 100 + d.tm_mday) : 0;
}

std::string number(uint32_t n)
{
    std::string s = std::to_string(n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, ",");
    return s;
}

void save()
{
    if (s_file.empty()) return;
    const std::string part = s_file + ".part";
    FILE* f = fopen(part.c_str(), "w");
    if (!f) return;
    bool ok = true;
    for (const auto& [day, r] : s_days)
    {
        const uint32_t d = day / 10;
        char how[4] = ""; if (day % 10) snprintf(how, sizeof how, "/%u", day % 10);
        ok &= fprintf(f, "%04u-%02u-%02u%s %u %u %u\n", d / 10000 % 10000, d / 100 % 100, d % 100, how, r.points, r.seconds, r.tries) > 0;
    }
    ok &= !fclose(f);
    if (!ok || rename(part.c_str(), s_file.c_str())) remove(part.c_str());
}

std::string title()
{
    const uint32_t d = s_seed;
    char s[40];
    if (s_daily) snprintf(s, sizeof s, "Daily challenge %04u-%02u-%02u", d / 10000 % 10000, d / 100 % 100, d % 100);
    else snprintf(s, sizeof s, "City %u", d);
    return std::string(s) + (s_how == 1 ? ", shuffled animals" : s_how == 2 ? ", wild animals" : "");
}

uint32_t key() { return s_seed * 10 + (uint32_t)s_how; }
void tell(const std::string& first, const std::string& second) { s_first = first; s_second = second; }
}

void tj_daily_start(const std::string& file)
{
    std::lock_guard<std::mutex> hold(s_lock);
    s_file = file;
    s_days.clear();
    FILE* f = fopen(file.c_str(), "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        unsigned y, m, d, how = 0; int at = 0; result r;
        if (sscanf(line, "%4u-%2u-%2u%n", &y, &m, &d, &at) != 3 || !at || m > 12 || d > 31) continue;
        if (line[at] == '/' && (how = (unsigned)(line[at + 1] - '0')) <= 2) at += 2;
        if (how <= 2 && sscanf(line + at, " %u %u %u", &r.points, &r.seconds, &r.tries) == 3) s_days[(y * 10000 + m * 100 + d) * 10 + how] = r;
    }
    fclose(f);
}

void tj_daily_want(int city, int animals) { s_city = city; s_animals = animals; }
int tj_daily_animals(uint32_t* seed) { *seed = s_seed; return s_running ? (int)s_how : 0; }
bool tj_daily_run() { return s_was; }

uint32_t tj_daily_seed(uint32_t phase, float clock, uint32_t* n)
{
    static uint32_t last = ~0u, step = 0;
    if (!s_running) { last = ~0u; return 0; }
    uint32_t now = 0;
    if (s_playing) {                            /* one phase, whatever the scene's state is called */
        phase = 0xFFFFF;
        now = clock > 0.0f && clock < 1e6f ? (uint32_t)(clock * 4.0f) + 1u : 0u;
    }
    if (phase == last && now == step) return 0;
    last = phase; step = now;
    *n = now;
    return s_seed;
}

/* Once a frame, before the generators are asked for anything. mode 0: menus, 2: the city (loading, then
 * state 0); points and survived are the game's, filled in when a run ends. */
void tj_daily_frame(uint32_t mode, uint32_t state, float clock, bool story, float survived, uint32_t points, bool cheated)
{
    if (mode == 2 && s_last_mode != 2) {
        const int city = s_city;
        s_how = s_animals.load();
        s_daily = city == TJ_CITY_DAILY;
        s_seed = s_daily ? today() : city ? (uint32_t)city : s_how ? (uint32_t)(time(nullptr) * 2654435761ull >> 8) % TJ_CITIES + 1 : 0;
        s_was = s_running = s_seed != 0;
        s_playing = false;
        s_ended = false;
        if (s_running) fprintf(stderr, "[TJ-DAILY] %s\n", title().c_str());
    }
    s_last_mode = mode;
    if (!s_running) return;
    if (mode == 2) {
        s_clock = clock;
        if (state != 0 || s_playing) return;
        s_playing = true;                       /* the first frame of play */
        std::lock_guard<std::mutex> hold(s_lock);
        if (story) { s_was = s_running = false; return; }
        if (clock > 10.0f) {
            s_was = s_running = false;
            tell(title(), "A continued run does not count");
            return;
        }
        s_old = survived;
        if (s_daily) { s_days[key()].tries++; save(); }
        tell(title(), s_daily ? "The same city and luck for everyone" : "The same number gives the same city again");
        return;
    }
    if (!s_playing) { s_running = false; return; }
    if (!s_ended) { s_ended = true; s_wait = 0; }
    if (survived <= 0.0f || survived == s_old) { if (++s_wait > 60) s_running = false; return; }     /* left, not played to the end */
    s_running = false;
    std::lock_guard<std::mutex> hold(s_lock);
    fprintf(stderr, "[TJ-DAILY] %s: %u points, %.0f s%s\n", title().c_str(), points, survived, cheated ? ", cheats or mods: not counted" : "");
    if (survived > s_clock + 5.0f) { tell(title(), "A continued run does not count"); return; }
    if (cheated) { tell(title(), "Cheats or mods were on: not counted"); return; }
    if (!s_daily) { tell(title(), number(points) + " points"); return; }
    result& r = s_days[key()];
    const bool best = points > r.points;
    if (best) { r.points = points; r.seconds = (uint32_t)survived; save(); }
    tell(title(), number(points) + (best ? " points: your best today" : " points. Your best: " + number(r.points)));
}

std::string tj_daily_line(int animals)
{
    std::lock_guard<std::mutex> hold(s_lock);
    const auto it = s_days.find(today() * 10 + (uint32_t)animals);
    if (it == s_days.end() || !it->second.tries) return "Next new run: today's city and luck, the same for all";
    const result& r = it->second;
    return "Today: best " + number(r.points) + " points, " + std::to_string(r.tries) + (r.tries == 1 ? " try" : " tries");
}

bool tj_daily_news(std::string& first, std::string& second)
{
    std::lock_guard<std::mutex> hold(s_lock);
    if (s_first.empty()) return false;
    first = s_first; second = s_second;
    s_first.clear();
    return true;
}
