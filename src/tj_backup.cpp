/* Save backups. The save folder is copied to "savedata-backups" beside it at
 * every start and after every save, unless the newest copy is the same. Kept:
 * the newest ten, and the newest of each of the last seven days played.
 *
 * Getting one back happens at the next start, before the game reads anything:
 * a running game would write its own state over it. What was there is copied
 * first. Every folder is complete before it gets its name, and the request is
 * removed last, so a crash or a full disk leaves the old save or the new one.
 *
 * The mark "cheats were used in this run" (tj_menu.cpp) is set after bringing a
 * save back: a run continued from a copy could be tried again and again, so it
 * does not count for scores. New runs do. */
#include "tj_backup.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
namespace fs = std::filesystem;

namespace {
enum { NEWEST = 10, DAYS = 7 };
fs::path s_saves, s_store;
std::string s_mark;
typedef std::map<std::string, std::string> files;       /* path below the save folder -> contents */

bool is_ours(const std::string& n)                      /* 2026-12-31_18-20-05, perhaps with -2 */
{
    if (n.size() < 19 || n.size() > 22) return false;
    for (size_t i = 0; i < 19; i++)
        if (i == 4 || i == 7 || i == 13 || i == 16 ? n[i] != '-' : i == 10 ? n[i] != '_' : n[i] < '0' || n[i] > '9') return false;
    return n.size() == 19 || (n[19] == '-' && n.find_first_not_of("0123456789", 20) == std::string::npos && n.size() > 20);
}
bool read_all(const fs::path& root, files& out)          /* false: something could not be read */
{
    std::error_code e;
    out.clear();
    if (!fs::is_directory(root, e)) return false;
    for (fs::recursive_directory_iterator i(root, e), end; !e && i != end; i.increment(e)) {
        const std::string rel = i->path().lexically_relative(root).generic_string();
        if (rel[0] == '.') { if (i->is_directory(e)) i.disable_recursion_pending(); continue; }     /* our own unfinished work */
        if (i->is_symlink(e) || !i->is_regular_file(e)) continue;
        const auto size = i->file_size(e);
        if (e || size > 64u << 20) return false;
        std::ifstream f(i->path(), std::ios::binary);
        std::string s((std::istreambuf_iterator<char>(f)), {});
        if (!f || s.size() != size) return false;
        out[rel] = std::move(s);
    }
    return !e;
}
bool worth_it(const files& f)                           /* a save cut off while writing is not */
{
    for (const auto& [name, data] : f) if (name.size() >= 8 && !name.compare(name.size() - 8, 8, "SYS-DATA") && !data.empty()) return true;
    return false;
}
bool write_all(const fs::path& root, const files& f)
{
    std::error_code e;
    for (const auto& [name, data] : f) {
        fs::create_directories((root / name).parent_path(), e);
        if (e) return false;
        std::ofstream o(root / name, std::ios::binary | std::ios::trunc);
        o.write(data.data(), (std::streamsize)data.size());
        o.close();
        if (!o) return false;
    }
    return true;
}
std::vector<std::string> names()                        /* newest first */
{
    std::vector<std::string> v; std::error_code e;
    if (s_store.empty()) return v;
    for (fs::directory_iterator i(s_store, e), end; !e && i != end; i.increment(e)) {
        const std::string n = i->path().filename().string();
        if (is_ours(n) && i->is_directory(e) && !i->is_symlink(e)) v.push_back(n);
    }
    std::sort(v.rbegin(), v.rend());
    return v;
}
void prune()
{
    const std::string asked = tj_backup_asked();
    std::set<std::string> days; int n = 0;
    for (const std::string& b : names()) {
        const bool first = days.insert(b.substr(0, 10)).second;
        if (n++ < NEWEST || (first && days.size() <= DAYS) || b == asked) continue;
        std::error_code e; fs::remove_all(s_store / b, e);
    }
}
bool copy_now()
{
    files now, last;
    if (!read_all(s_saves, now) || !worth_it(now)) return false;
    const std::vector<std::string> have = names();
    if (!have.empty() && read_all(s_store / have[0], last) && last == now) return true;
    char stamp[32]; const time_t t = time(nullptr); struct tm d;
    if (!localtime_r(&t, &d) || !strftime(stamp, sizeof stamp, "%Y-%m-%d_%H-%M-%S", &d)) return false;
    std::string name = stamp; std::error_code e;
    for (int i = 2; fs::exists(s_store / name, e) && i < 100; i++) name = std::string(stamp) + "-" + std::to_string(i);
    const fs::path part = s_store / ".unfinished";
    fs::remove_all(part, e);
    fs::create_directories(part, e);
    bool ok = !e && write_all(part, now);
    if (ok) { fs::rename(part, s_store / name, e); ok = !e; }
    if (!ok) { fs::remove_all(part, e); fprintf(stderr, "[TJ-BACKUP] could not write to %s\n", s_store.c_str()); return false; }
    fprintf(stderr, "[TJ-BACKUP] save copied: %s\n", name.c_str());
    prune();
    return true;
}
bool bring_back(const std::string& name)
{
    files f; std::error_code e;
    if (!is_ours(name) || !read_all(s_store / name, f) || !worth_it(f)) return false;
    const fs::path fresh = s_saves / ".restore-new", old = s_saves / ".restore-old";
    fs::remove_all(fresh, e);
    fs::remove_all(old, e);
    if (!write_all(fresh, f)) { fs::remove_all(fresh, e); return false; }
    std::set<std::string> tops;
    for (const auto& x : f) tops.insert(x.first.substr(0, x.first.find('/')));
    fs::create_directories(old, e);
    for (const std::string& top : tops) {
        if (fs::exists(s_saves / top, e)) { fs::rename(s_saves / top, old / top, e); if (e) return false; }
        fs::rename(fresh / top, s_saves / top, e);
        if (e) { std::error_code x; fs::rename(old / top, s_saves / top, x); return false; }
    }
    fs::remove_all(fresh, e);
    fs::remove_all(old, e);
    return true;
}
fs::file_time_type newest_change()
{
    fs::file_time_type t = fs::file_time_type::min(); std::error_code e;
    for (fs::recursive_directory_iterator i(s_saves, e), end; !e && i != end; i.increment(e)) {
        std::error_code x; const auto w = i->last_write_time(x);
        if (!x) t = std::max(t, w);
    }
    return t;
}
fs::file_time_type s_seen;
} // namespace

std::vector<tj_backup> tj_backup_list()
{
    std::vector<tj_backup> v;
    for (const std::string& n : names()) {
        static const char* const months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
        const int m = atoi(n.substr(5, 2).c_str());
        v.push_back({ n, n.substr(8, 2) + " " + months[m >= 1 && m <= 12 ? m - 1 : 0] + " " + n.substr(11, 2) + ":" + n.substr(14, 2) + ":" + n.substr(17, 2) });
    }
    return v;
}
std::string tj_backup_asked()
{
    std::string n;
    if (s_store.empty()) return n;
    std::ifstream f(s_store / "bring-back.txt");
    std::getline(f, n);
    return is_ours(n) ? n : "";
}
bool tj_backup_ask(const std::string& name)
{
    std::error_code e;
    if (s_store.empty()) return false;
    const fs::path file = s_store / "bring-back.txt";
    if (name == tj_backup_asked()) { fs::remove(file, e); return false; }
    std::ofstream f(file, std::ios::trunc);
    f << name << "\n"; f.close();
    return (bool)f;
}
bool tj_backup_start(const char* saves, const char* cheats_mark)
{
    if (!saves || !*saves) return false;
    std::error_code e;
    s_saves = fs::path(saves);
    if (!s_saves.has_filename()) s_saves = s_saves.parent_path();
    s_store = s_saves.parent_path() / (s_saves.filename().string() + "-backups");
    s_mark = cheats_mark ? cheats_mark : "";
    /* Stopped halfway through bringing a save back: what had been moved away belongs there, unless its place is taken. */
    for (fs::directory_iterator i(s_saves / ".restore-old", e), end; !e && i != end; i.increment(e)) {
        std::error_code x; const fs::path home = s_saves / i->path().filename();
        if (!fs::exists(home, x)) fs::rename(i->path(), home, x);
    }
    const std::string asked = tj_backup_asked();
    bool back = false;
    const bool copied = copy_now();
    if (!asked.empty()) {
        files now;                      /* no copy of a save that is there: leave it alone */
        const bool safe = copied || (read_all(s_saves, now) && !worth_it(now)) || !fs::exists(s_saves, e);
        back = safe && bring_back(asked);
        fprintf(stderr, "[TJ-BACKUP] %s %s\n", back ? "brought back" : "could not bring back", asked.c_str());
        if (back && !s_mark.empty()) std::ofstream(s_mark, std::ios::app).close();
        fs::remove(s_store / "bring-back.txt", e);
    }
    s_seen = newest_change();
    return back;
}
void tj_backup_poll(bool busy)
{
    if (s_store.empty() || busy) return;
    const auto t = newest_change();
    if (t == s_seen) return;
    static fs::file_time_type waiting;
    if (t != waiting) { waiting = t; return; }          /* wait for one quiet turn */
    s_seen = t;
    copy_now();
}
