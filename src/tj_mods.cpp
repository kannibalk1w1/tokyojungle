/* Mod recipes: mods/<mod name>/mod.txt, one rule a line.
 *
 *   Pomeranian: size x3, life 600, attack x2      an animal's stats; "all:" for every animal
 *   spawn Wolf, Jackal = Deinonychus              which animals live in the city
 *   spawn all = Chick, Rabbit                     ... shared out evenly
 *   spawn Crow size 3                             how big they are
 *   colour data/edge/em_pome*.tex hue 120         also saturation, brightness, tint #ff8800
 *   text "Pomeranian" = "Dogzilla"                in every language that has the text
 *   replace data/snd/a.sgd = data/snd/b.sgd       play or show another of the game's files
 *
 * A recipe holds nothing of the game, so it can be shared. The files it makes from the player's
 * copy go to mods/.built, new at every start; vfs_mods.c reads them after the mod's own files.
 * Mods that change how the game plays turn the scores off, like the cheats. */
#ifndef _WIN32
#include "ppu_memory.h"
#include "tj_daily.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fnmatch.h>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

namespace fs = std::filesystem;
extern "C" int (*ps3_vfs_host_file)(const char* key, char* host_path, size_t cap);     /* vfs_mods.c */
void tj_menu_scores_off(void);          /* tj_menu.cpp */

namespace {
typedef std::vector<uint8_t> bytes;

/* The game's models in its own order: the numbers its spawn lists and stats table use. */
const char* const animals[95] = {
    "Wolf", "Jackal", "Lycaon", "Gazelle", "Gazelle", "Blackbuck",
    "Blackbuck", "Axis deer", "Goat", "Sheep", "Hyena", "Hyena",
    "Hyena", "Lion", "Lion", "Lion", "Lioness", "Tiger",
    "Sabre-Toothed tiger", "Meganeura", "Crow", "Pigeon", "Anaconda", "Archaeopteryx",
    "Ostrich", "Giant moa", "Alley Cat", "Alley Cat", "Alley Cat", "Alley Cat",
    "Alley Cat", "Alley Cat", "Alley Cat", "Fat Cat", "Lion cub", "Pomeranian",
    "Pomeranian", "PomeranianW", "Silky terrier", "Rabbit", "Rabbit", "Rabbit",
    "Rabbit", "Rabbit", "Rabbit", "Beagle", "Beagle", "Golden retriever",
    "PomeranianB", "Boar", "Pig", "Deinonychus", "Dilophosaurus", "Porcupine",
    "Elephant", "Mammoth", "Chicken", "Chicken", "Sika deer", "Sika deer",
    "Chick", "Tosa", "Tosa (Yokozuna)", "Tosa", "Thoroughbred", "Kurichan",
    "White Horse", "Shirokishi", "Zebra", "Cheetah", "Black panther", "Crocodile",
    "Hippopotamus", "Bear", "Polar bear", "Panda", "Dairy cow", "Buffalo",
    "Giraffe", "Kangaroo", "ERC-003", "ERC-003", "ERC-2000", "ERC-X",
    "ERC-X", "Chimpanzee", "Chimpanzee", "Pteranodon", "Pteranodon", "Crane",
    "Homo Erectus", "Office worker", "Aibo", "ERC-X", "ERC-X"
};

/* The stats table: a record of 0x3B8 bytes a model, which starts with the model's number. */
enum { STATS = 0x3B8, MODELS = 95 };
struct stat { const char* name; uint32_t at; bool integer; uint32_t also[3]; };
const stat stats[] = {                   /* "also": fields that keep their ratio to the first */
    { "life", 0x1A4, false, { 0 } }, { "stamina", 0x1A8, false, { 0 } }, { "hunger", 0x1AC, false, { 0 } },
    { "attack", 0x208, false, { 0x214, 0x220 } }, { "defence", 0x28C, true, { 0 } },
    { "speed", 0xE4, false, { 0xF4, 0x370 } }, { "size", 0x18, false, { 0x1C } }, { "food", 0x5C, false, { 0 } },
};
struct stat_rule { std::vector<int> models; const stat* what; float value; bool times; };
std::vector<stat_rule> s_stats;

std::string lower(std::string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; }
std::string trim(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
std::vector<std::string> split(const std::string& s, char at)
{
    std::vector<std::string> out; std::stringstream in(s); std::string part;
    while (std::getline(in, part, at)) if (!(part = trim(part)).empty()) out.push_back(part);
    return out;
}
struct bad { std::string why; };

std::vector<int> find_animals(const std::string& list)
{
    std::vector<int> out;
    for (const std::string& name : split(list, ',')) {
        const std::string want = lower(name);
        const size_t before = out.size();
        for (int i = 0; i < MODELS; i++) if (*animals[i] && (want == "all" || want == lower(animals[i]))) out.push_back(i);
        if (out.size() == before) throw bad{ "no animal is called \"" + name + "\"" };
    }
    if (out.empty()) throw bad{ "an animal's name is missing" };
    return out;
}
float number(const std::string& s)
{
    char* end; const float v = strtof(s.c_str(), &end);
    if (end == s.c_str() || *end || !std::isfinite(v)) throw bad{ "\"" + s + "\" is not a number" };
    return v;
}

uint32_t get32(const bytes& d, size_t o) { return o + 4 <= d.size() ? d[o] << 24 | d[o + 1] << 16 | d[o + 2] << 8 | d[o + 3] : 0; }
void put32(bytes& d, size_t o, uint32_t v) { for (int i = 0; i < 4; i++) d[o + i] = (uint8_t)(v >> (24 - 8 * i)); }

/* ---- the files of one mod ---- */
struct mod {
    fs::path game, root;                 /* the game's USRDIR; the mods folder */
    std::string name; std::vector<std::string> earlier;     /* this mod last */
    std::map<std::string, bytes> made;
    bool gameplay = false;

    bytes& open(const std::string& file)
    {
        const auto have = made.find(file);
        if (have != made.end()) return have->second;
        std::vector<fs::path> places;
        for (size_t i = earlier.size(); i-- > 0;) { places.push_back(root / ".built" / earlier[i] / file); places.push_back(root / earlier[i] / file); }
        places.push_back(game / file);
        for (const fs::path& p : places) {
            std::ifstream in(p, std::ios::binary);
            if (in && fs::is_regular_file(p)) return made[file] = bytes(std::istreambuf_iterator<char>(in), {});
        }
        throw bad{ "the game has no file " + file };
    }
    std::vector<std::string> match(const std::string& pattern)
    {
        if (pattern.find("..") != std::string::npos || pattern.compare(0, 5, "data/")) throw bad{ "file names start with data/" };
        const fs::path dir = fs::path(pattern).parent_path();
        std::vector<std::string> out; std::error_code e;
        for (const auto& f : fs::directory_iterator(game / dir, e)) {
            const std::string n = f.path().filename().string();
            if (!fnmatch(fs::path(pattern).filename().c_str(), n.c_str(), FNM_CASEFOLD)) out.push_back((dir / n).string());
        }
        if (out.empty()) throw bad{ "the game has no file " + pattern };
        std::sort(out.begin(), out.end());
        return out;
    }
};

/* Runs fn(group) for every animal group of the Survival spawn lists: 0xA0 bytes, the model at +4
 * and the size at +0x18. A POPINFO block holds areas of 0x70 bytes, then the groups. The kind is at
 * +0: 0 animals, 3 the special ones of events; 1, 2 and 4 are not animals (1 only has the numbers 0-3). */
enum { ANIMALS = 0, SPECIAL = 3 };
template <class F> void each_group_of(bytes& d, F fn)
{
    const uint32_t blocks = std::min(get32(d, 0x10), 256u);
    for (uint32_t i = 0; i < blocks; i++) {
        const uint32_t o = get32(d, 0x14 + 4 * i);
        if (!o || o + 0x20ull > d.size() || memcmp(&d[o], "POPINFO", 7)) continue;
        const uint64_t first = o + 0x20ull + get32(d, o + 0x14) * 0x70ull, n = get32(d, o + 0x18);
        for (uint64_t k = 0; k < n && first + (k + 1) * 0xA0 <= d.size(); k++) {
            const size_t g = (size_t)(first + k * 0xA0);
            const uint32_t kind = get32(d, g);
            if (kind == ANIMALS || kind == SPECIAL) fn(d, g, kind);
        }
    }
}
template <class F> void each_group(mod& m, F fn)
{
    for (const std::string& file : m.match("data/sv_*.pac")) each_group_of(m.open(file), [&](bytes& d, size_t g, uint32_t) { fn(d, g); });
    m.gameplay = true;
}

/* ---- colours: only the two end colours of each compressed 4x4 block change ---- */
struct recolour { float hue = 0, saturation = 1, brightness = 1; bool tint = false; float rgb[3] = { 1, 1, 1 }; };
uint16_t recolour565(uint16_t c, const recolour& r)
{
    float v[3] = { (c >> 11) / 31.0f, (c >> 5 & 63) / 63.0f, (c & 31) / 31.0f };
    const float grey = 0.299f * v[0] + 0.587f * v[1] + 0.114f * v[2];
    if (r.tint) for (int i = 0; i < 3; i++) v[i] = grey * r.rgb[i];
    if (r.hue != 0) {
        const float a = r.hue * 3.14159265f / 180, co = cosf(a), k = (1 - co) / 3, s = sinf(a) * 0.57735027f;
        const float x = v[0], y = v[1], z = v[2];
        v[0] = x * (co + k) + y * (k - s) + z * (k + s);
        v[1] = x * (k + s) + y * (co + k) + z * (k - s);
        v[2] = x * (k - s) + y * (k + s) + z * (co + k);
    }
    const float g = 0.299f * v[0] + 0.587f * v[1] + 0.114f * v[2];
    for (float& x : v) x = std::clamp((g + (x - g) * r.saturation) * r.brightness, 0.0f, 1.0f);
    return (uint16_t)(lroundf(v[0] * 31) << 11 | lroundf(v[1] * 63) << 5 | lroundf(v[2] * 31));
}
void recolour_file(bytes& d, const std::string& file, const recolour& r)
{
    size_t at = 0, block = 16;                                      /* .tex: DXT5 from the first byte */
    if (lower(file).ends_with(".gtf")) {
        const uint8_t format = d.size() > 0x80 ? d[0x18] & 0x9F : 0;
        if (format != 0x86 && format != 0x87 && format != 0x88) throw bad{ file + " has a picture format that cannot be coloured" };
        at = 0x80; block = format == 0x86 ? 8 : 16;
    } else if (!lower(file).ends_with(".tex")) throw bad{ "only .tex and .gtf files can be coloured" };
    for (; at + block <= d.size(); at += block) {
        uint8_t* p = &d[at + block - 8];
        const uint16_t a = p[0] | p[1] << 8, b = p[2] | p[3] << 8;
        uint16_t x = recolour565(a, r), y = recolour565(b, r);
        if (block == 8 && (a > b) != (x > y)) {                     /* DXT1: the order chooses the block's mode */
            if (x == y) { if (a > b) { if (x < 0xFFFF) x++; else y--; } }
            else {
                std::swap(x, y);
                for (int i = 4; i < 8; i++)                         /* swap the ends: 0 and 1, and 2 and 3 with four colours */
                    p[i] ^= a > b ? 0x55 : (uint8_t)(0x55 & ~(p[i] >> 1));
            }
        }
        p[0] = (uint8_t)x; p[1] = (uint8_t)(x >> 8); p[2] = (uint8_t)y; p[3] = (uint8_t)(y >> 8);
    }
}

/* ---- the rules ---- */
std::string quoted(const std::string& s, size_t& at)
{
    const size_t a = s.find('"', at), b = a == std::string::npos ? a : s.find('"', a + 1);
    if (b == std::string::npos) throw bad{ "write it as: text \"old\" = \"new\"" };
    at = b + 1;
    return s.substr(a + 1, b - a - 1);
}
void rule(mod& m, const std::string& line)
{
    const size_t space = line.find_first_of(" \t");
    const std::string word = lower(line.substr(0, space)), rest = space == std::string::npos ? "" : trim(line.substr(space));
    const size_t equals = rest.find('=');
    if (word == "spawn") {
        if (equals != std::string::npos) {
            const std::vector<int> from = find_animals(rest.substr(0, equals));
            std::vector<int> to;                                    /* the first model of each name: the usual one */
            for (const std::string& n : split(rest.substr(equals + 1), ',')) to.push_back(find_animals(n)[0]);
            if (to.empty()) throw bad{ "an animal's name is missing after =" };
            size_t next = 0;
            each_group(m, [&](bytes& d, size_t g) {
                if (std::find(from.begin(), from.end(), (int)get32(d, g + 4)) != from.end()) put32(d, g + 4, (uint32_t)to[next++ % to.size()]);
            });
            return;
        }
        const size_t at = lower(rest).rfind(" size ");
        if (at == std::string::npos) throw bad{ "write it as: spawn Wolf = Rabbit, or: spawn Wolf size 2" };
        const std::vector<int> who = find_animals(rest.substr(0, at));
        const float by = number(trim(rest.substr(at + 6)));
        if (by < 0.1f || by > 10) throw bad{ "a size is from 0.1 to 10" };
        each_group(m, [&](bytes& d, size_t g) {
            if (std::find(who.begin(), who.end(), (int)get32(d, g + 4)) == who.end()) return;
            const uint32_t old = get32(d, g + 0x18); float f; memcpy(&f, &old, 4);
            f *= by; uint32_t v; memcpy(&v, &f, 4); put32(d, g + 0x18, v);
        });
    } else if (word == "colour" || word == "color") {
        std::stringstream in(rest); std::string pattern, what, value; recolour r;
        in >> pattern;
        while (in >> what) {
            if (!(in >> value)) throw bad{ "a value is missing after " + what };
            what = lower(what);
            if (what == "hue") r.hue = number(value);
            else if (what == "saturation") r.saturation = number(value);
            else if (what == "brightness") r.brightness = number(value);
            else if (what == "tint") {
                unsigned c; char more;
                if (value.size() != 7 || sscanf(value.c_str(), "#%x%c", &c, &more) != 1) throw bad{ "write a colour as #ff8800" };
                r.tint = true; for (int i = 0; i < 3; i++) r.rgb[i] = (float)(c >> (16 - 8 * i) & 255) / 255.0f;
            } else throw bad{ "\"" + what + "\" is not hue, saturation, brightness or tint" };
        }
        for (const std::string& f : m.match(pattern)) recolour_file(m.open(f), f, r);
    } else if (word == "text") {
        size_t at = 0; const std::string from = quoted(rest, at), to = quoted(rest, at);
        if (from.empty()) throw bad{ "the old text is empty" };
        int found = 0; std::error_code e;
        for (const auto& dir : fs::directory_iterator(m.game / "data/lang", e)) {
            const std::string code = dir.path().filename().string(), file = "data/lang/" + code + "/strData_" + code + ".pac";
            if (!fs::exists(m.game / file)) continue;
            const bool had = m.made.count(file);
            const bytes& now = m.open(file);
            std::string want("\0", 1); want += from; want += '\0';  /* whole texts only */
            std::vector<size_t> places;
            for (auto p = now.begin(); (p = std::search(p, now.end(), want.begin(), want.end())) != now.end(); ++p) places.push_back((size_t)(p - now.begin()) + 1);
            if (places.empty()) { if (!had) m.made.erase(file); continue; }
            const size_t room = from.size() / 4 * 4 + 3;            /* texts are padded to four bytes */
            if (to.size() > room) throw bad{ "\"" + to + "\" is too long: " + std::to_string(room) + " letters fit" };
            bytes& d = m.open(file);
            for (size_t p : places) { std::fill_n(d.begin() + p, room, 0); std::copy(to.begin(), to.end(), d.begin() + p); found++; }
        }
        if (!found) throw bad{ "the game has no text \"" + from + "\"" };
    } else if (word == "replace") {
        if (equals == std::string::npos) throw bad{ "write it as: replace data/one = data/other" };
        const std::vector<std::string> source = m.match(trim(rest.substr(equals + 1)));
        const bool had = m.made.count(source[0]);
        const bytes d = m.open(source[0]);
        if (!had) m.made.erase(source[0]);
        for (const std::string& f : m.match(trim(rest.substr(0, equals)))) m.made[f] = d;
    } else {
        const size_t colon = line.find(':');
        if (colon == std::string::npos) throw bad{ "not a rule" };
        const std::vector<int> who = find_animals(line.substr(0, colon));
        std::vector<stat_rule> out;
        for (const std::string& part : split(line.substr(colon + 1), ',')) {
            std::stringstream in(part); std::string name, value, more;
            in >> name >> value;
            const stat* what = nullptr;
            for (const stat& s : stats) if (lower(name) == s.name) what = &s;
            if (!what) throw bad{ "\"" + name + "\" is not life, stamina, hunger, attack, defence, speed, size or food" };
            const bool times = !value.empty() && (value[0] == 'x' || value[0] == 'X');
            if (in >> more) throw bad{ "put a comma between the stats" };
            const float v = number(times ? value.substr(1) : value);
            if (v < 0 || v > 100000) throw bad{ "\"" + value + "\" is out of range" };
            out.push_back({ who, what, v, times || !strcmp(what->name, "size") });      /* a size is always a factor */
        }
        if (out.empty()) throw bad{ "the stats are missing after the colon" };
        s_stats.insert(s_stats.end(), out.begin(), out.end());
        m.gameplay = true;
    }
}

/* ---- the randomiser ----
 * Swaps the animals of the Survival spawn lists by name, one for one, so no part of the city gets
 * more kinds than it had: only some fit in memory at once. The special ones of events stay. */
const char* const kin[] = {              /* "shuffled" swaps only within a line */
    "Crow, Pigeon, Archaeopteryx",
    "Rabbit, Chick, Chicken, Sika deer, Sheep, Pig, Gazelle, Blackbuck, Goat, Axis deer, Porcupine",
    "Alley Cat, Silky terrier, Pomeranian, Beagle, Fat Cat, Lion cub, Chimpanzee, Golden retriever, Boar, Tosa, Jackal, Wolf, Lycaon, Hyena",
    "Dairy cow, Ostrich, Thoroughbred, Zebra, Giant moa, Kangaroo, Panda, Buffalo, White Horse",
    "Cheetah, Deinonychus, Black panther, Dilophosaurus, Lioness, Lion, Tiger, Sabre-Toothed tiger, Bear, Crocodile, Polar bear",
    "Giraffe, Hippopotamus, Elephant, Mammoth, ERC-2000, Homo Erectus",
};
void shuffle(bytes& d, uint32_t seed, bool wild)
{
    uint64_t x = (uint64_t)seed << 8 | (wild ? 2 : 1);
    auto next = [&x](uint32_t n) {       /* splitmix64: the same on every machine */
        uint64_t z = (x += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull; z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return (uint32_t)((z ^ (z >> 31)) % n);
    };
    int to[MODELS];
    for (int i = 0; i < MODELS; i++) to[i] = i;
    auto swap_around = [&](const std::vector<std::vector<int>>& names) {       /* the models of each name */
        std::vector<size_t> order(names.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = i;
        for (size_t i = order.size(); i > 1; i--) std::swap(order[i - 1], order[next((uint32_t)i)]);
        for (size_t i = 0; i < names.size(); i++) for (int m : names[i]) to[m] = order[i] == i ? m : names[order[i]][0];
    };
    std::vector<std::vector<int>> all;
    for (const char* line : kin) {
        std::vector<std::vector<int>> names;
        for (const std::string& n : split(line, ',')) names.push_back(find_animals(n));
        if (!wild || line == kin[0]) swap_around(names);         /* birds stay birds: they need the air */
        else all.insert(all.end(), names.begin(), names.end());
    }
    if (wild) swap_around(all);
    each_group_of(d, [&](bytes& b, size_t g, uint32_t kind) {
        const uint32_t m = get32(b, g + 4);
        if (kind == ANIMALS && m < MODELS) put32(b, g + 4, (uint32_t)to[m]);
    });
}
fs::path s_made;                         /* where the changed lists go */
/* The game reads its lists again for every run (ps3_vfs_host_file). */
int host_file(const char* key, char* path, size_t cap)
{
    uint32_t seed; const int how = tj_daily_animals(&seed);
    if (!how || fnmatch("data/sv_*.pac", key, 0)) return 0;
    std::ifstream in(path, std::ios::binary);
    bytes d(std::istreambuf_iterator<char>(in), {});
    if (d.size() < 0x20) return 0;
    try { shuffle(d, seed, how == 2); } catch (const bad&) { return 0; }
    std::error_code e;
    fs::create_directories(s_made, e);
    const fs::path file = s_made / fs::path(key).filename(), part = file.string() + ".part";
    std::ofstream out(part, std::ios::binary);
    out.write((const char*)d.data(), (std::streamsize)d.size());
    out.close();
    if (out) fs::rename(part, file, e);
    if (!out || e || file.string().size() >= cap) { fprintf(stderr, "[TJ-RANDOM] cannot write %s: the animals stay as they are\n", file.c_str()); return 0; }
    strcpy(path, file.c_str());
    fprintf(stderr, "[TJ-RANDOM] %s: %s animals, number %u\n", key, how == 2 ? "wild" : "shuffled", seed);
    return 1;
}

/* Looks, sounds and texts are free; other files of the game may change how it plays. */
bool plays_different(const fs::path& mod_dir)
{
    std::error_code e;
    for (fs::recursive_directory_iterator i(mod_dir, e), end; !e && i != end; i.increment(e)) {
        const std::string p = lower(i->path().string()), x = lower(i->path().extension().string());
        if ((x == ".pac" || x == ".dat" || x == ".bin" || x == ".pad" || x == ".bd" || x == ".hit") && p.find("/lang/") == std::string::npos &&
            p.find("/data/") != std::string::npos) return true;
    }
    return false;
}
} // namespace

/* Before the game opens a file. */
void tj_mods_init(void)
{
    if (const char* saves = getenv("PS3_SAVEDATA_ROOT"); saves && *saves) {
        s_made = fs::path(saves).lexically_normal();
        if (!s_made.has_filename()) s_made = s_made.parent_path();
        s_made = s_made.parent_path() / ".animals";
        ps3_vfs_host_file = host_file;
    }
    const char* root = getenv("PS3_MODS_ROOT"); const char* game = getenv("PS3_VFS_ROOT");
    if (!root || !*root || !game) return;
    std::error_code e;
    const fs::path mods = root, built = mods / ".built";
    fs::remove_all(built, e);
    std::vector<std::string> names;
    for (const auto& d : fs::directory_iterator(mods, e)) {
        const std::string n = d.path().filename().string();
        if (d.is_directory(e) && n[0] != '.' && n[0] != '_') names.push_back(n);
    }
    std::sort(names.begin(), names.end());
    bool gameplay = false;
    for (size_t i = 0; i < names.size(); i++) {
        gameplay |= plays_different(mods / names[i]);
        std::ifstream in(mods / names[i] / "mod.txt");
        if (!in) continue;
        mod m{ fs::path(game) / "USRDIR", mods, names[i], { names.begin(), names.begin() + i + 1 }, {}, false };
        std::string line; int number = 0, good = 0;
        while (std::getline(in, line)) {
            number++;
            line = trim(line);
            if (line.empty() || line[0] == '#') continue;
            try { rule(m, line); good++; }
            catch (const bad& b) { fprintf(stderr, "[mods] %s/mod.txt line %d: %s\n", names[i].c_str(), number, b.why.c_str()); }
        }
        for (const auto& [file, data] : m.made) {
            const fs::path to = built / names[i] / file;
            fs::create_directories(to.parent_path(), e);
            std::ofstream out(to, std::ios::binary);
            out.write((const char*)data.data(), (std::streamsize)data.size());
            if (!out.flush()) fprintf(stderr, "[mods] cannot write %s\n", to.c_str());
        }
        fprintf(stderr, "[mods] %s: %d rules, %zu files made\n", names[i].c_str(), good, m.made.size());
        gameplay |= m.gameplay;
    }
    if (gameplay) tj_menu_scores_off();
}

/* After the program is in guest memory. The table's address differs between the releases. */
void tj_mods_apply_stats(void)
{
    if (s_stats.empty()) return;
    uint32_t table = 0;
    for (uint32_t a = 0x240000; a < 0x290000 && !table; a += 4) {
        uint32_t good = 0;                  /* a few records carry another number; their place counts */
        for (uint32_t k = 0; k < MODELS && good + 20 > k; k++) good += vm_read32(a + k * STATS) == k;
        if (good >= 75) table = a;
    }
    if (!table) { fprintf(stderr, "[mods] the stats table was not found\n"); return; }
    for (const stat_rule& r : s_stats)
        for (int model : r.models) {
            const uint32_t rec = table + (uint32_t)model * STATS;
            const auto get = [&](uint32_t at) { const uint32_t v = vm_read32(rec + at); float f; memcpy(&f, &v, 4); return r.what->integer ? (float)(int32_t)v : f; };
            const auto put = [&](uint32_t at, float f) { uint32_t v; memcpy(&v, &f, 4); vm_write32(rec + at, r.what->integer ? (uint32_t)lroundf(f) : v); };
            const float old = get(r.what->at), now = r.times ? old * r.value : r.value;
            put(r.what->at, now);
            for (uint32_t at : r.what->also) if (at) put(at, old > 0 ? get(at) * now / old : now);
        }
    fprintf(stderr, "[mods] stats: %zu changes at 0x%X\n", s_stats.size(), table);
}
#endif
