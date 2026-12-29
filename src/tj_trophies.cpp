/* Trophy names, descriptions and pictures from the game's TROPHY.TRP: a header,
 * a table of 64-byte entries (name, offset, size), then the files. TROP.SFM is
 * the default-language XML, TROPnnn.PNG the pictures. */
#include "tj_trophies.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" unsigned char* stbi_load_from_memory(const unsigned char* data, int len, int* w, int* h, int* n, int want);
extern "C" void stbi_image_free(void* p);

namespace {

std::vector<uint8_t> s_pack;

uint64_t be(const uint8_t* p, int n) { uint64_t v = 0; while (n--) v = v << 8 | *p++; return v; }

bool load_pack()
{
    const char* root = getenv("PS3_VFS_ROOT");
    const std::string dir = std::string(root && *root ? root : ".") + "/TROPDIR";
    DIR* d = opendir(dir.c_str());
    if (!d) return false;
    FILE* f = nullptr;
    while (dirent* e = f ? nullptr : readdir(d))
        if (e->d_name[0] != '.') f = fopen((dir + "/" + e->d_name + "/TROPHY.TRP").c_str(), "rb");
    closedir(d);
    if (!f) return false;
    uint8_t part[65536];
    for (size_t n; s_pack.size() < (64u << 20) && (n = fread(part, 1, sizeof part, f)) > 0;)
        s_pack.insert(s_pack.end(), part, part + n);
    fclose(f);
    return s_pack.size() > 64 && be(s_pack.data(), 4) == 0xDCA24D00u;
}

const uint8_t* find_file(const char* name, size_t& size)
{
    if (s_pack.size() < 64) return nullptr;
    const uint64_t count = be(&s_pack[16], 4), step = be(&s_pack[20], 4);
    if (step < 48) return nullptr;
    for (uint64_t i = 0, at = 64; i < count && at + step <= s_pack.size(); i++, at += step) {
        if (strncmp((const char*)&s_pack[at], name, 32)) continue;
        const uint64_t off = be(&s_pack[at + 32], 8), len = be(&s_pack[at + 40], 8);
        if (off > s_pack.size() || len > s_pack.size() - off) return nullptr;
        size = (size_t)len;
        return &s_pack[off];
    }
    return nullptr;
}

/* What is between a and b, with entities and line ends undone. */
std::string between(const std::string& s, const char* a, const char* b)
{
    size_t i = s.find(a);
    if (i == std::string::npos) return "";
    i += strlen(a);
    const size_t e = s.find(b, i);
    std::string out;
    for (; e != std::string::npos && i < e; i++) {
        if (s[i] != '&') { out += s[i] == '\n' || s[i] == '\r' ? ' ' : s[i]; continue; }
        const size_t end = s.find(';', i);
        if (end == std::string::npos || end >= e) break;
        const std::string n = s.substr(i + 1, end - i - 1);
        out += n == "amp" ? '&' : n == "lt" ? '<' : n == "gt" ? '>' : n == "quot" ? '"' : n == "apos" ? '\'' : ' ';
        i = end;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::vector<tj_trophy> read_trophies()
{
    std::vector<tj_trophy> list;
    size_t size = 0;
    const uint8_t* xml = load_pack() ? find_file("TROP.SFM", size) : nullptr;
    if (!xml) { fprintf(stderr, "[TJ-TROPHY] no trophy pack found\n"); return list; }
    const std::string s((const char*)xml, size);
    for (size_t i = 0; (i = s.find("<trophy id=\"", i)) != std::string::npos;) {
        const size_t end = s.find("</trophy>", i);
        if (end == std::string::npos) break;
        const std::string t = s.substr(i, end - i);
        const std::string g = between(t, "ttype=\"", "\"");
        list.push_back({ atoi(between(t, "id=\"", "\"").c_str()), g == "P" ? 1 : g == "G" ? 2 : g == "S" ? 3 : 4,
                         between(t, "hidden=\"", "\"") == "yes", between(t, "<name>", "</name>"),
                         between(t, "<detail>", "</detail>") });
        i = end;
    }
    fprintf(stderr, "[TJ-TROPHY] %zu trophies\n", list.size());
    return list;
}

} // namespace

const std::vector<tj_trophy>& tj_trophies()
{
    static const std::vector<tj_trophy> list = read_trophies();
    return list;
}

bool tj_trophy_icon(int id, int size, std::vector<uint32_t>& out)
{
    char name[32]; snprintf(name, sizeof name, "TROP%03d.PNG", id);
    size_t len = 0;
    const uint8_t* png = find_file(name, len);
    int w = 0, h = 0, n = 0;
    unsigned char* px = png ? stbi_load_from_memory(png, (int)len, &w, &h, &n, 4) : nullptr;
    if (!px) return false;
    out.assign((size_t)size * size, 0);
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            const int x0 = x * w / size, y0 = y * h / size;
            int x1 = (x + 1) * w / size, y1 = (y + 1) * h / size;
            if (x1 <= x0) x1 = x0 + 1;
            if (y1 <= y0) y1 = y0 + 1;
            uint32_t sum[3] = {}, count = 0;
            for (int j = y0; j < y1; j++)
                for (int i = x0; i < x1; i++, count++)
                    for (int k = 0; k < 3; k++) sum[k] += px[((size_t)j * w + i) * 4 + k];
            out[(size_t)y * size + x] = 0xFF000000u | sum[2] / count << 16 | sum[1] / count << 8 | sum[0] / count;
        }
    stbi_image_free(px);
    return true;
}
