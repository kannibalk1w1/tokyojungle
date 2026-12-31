#!/usr/bin/env python3
"""tj_daily.cpp: when a run is a daily one, its seeds, and what is kept."""
import os,subprocess,tempfile
here=os.path.dirname(os.path.abspath(__file__)); tmp=tempfile.TemporaryDirectory()
open(tmp.name+"/t.cpp","w").write(r'''#include "tj_daily.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
static int checks, bad;
#define CHECK(x, what) do { checks++; if (!(x)) { bad++; printf("FAIL %s\n", what); } } while (0)
static std::string a, b;
static float clk; static std::vector<uint32_t> seeds;
static void frame(uint32_t mode, uint32_t state, float survived = 0, uint32_t points = 0, bool story = false, bool cheated = false)
{
    tj_daily_frame(mode, state, clk, story, survived, points, cheated);
    uint32_t n = 0; if (const uint32_t s = tj_daily_seed(state, clk, &n)) { seeds.push_back(s); seeds.push_back(n); }
}
/* loading of `slow` frames a step, then `secs` of play at `fps` with a pause */
static void run(int slow, float secs, int fps, float old = 0, uint32_t oldpts = 0, bool story = false, float from = 0)
{
    clk = 0; seeds.clear();
    for (uint32_t st = 1; st < 17; st++) for (int i = 0; i < slow; i++) frame(2, st, old, oldpts, story);
    for (int i = 0; i < (int)(secs * fps); i++) { clk = from + (float)i / fps; frame(2, 0, old, oldpts, story); if (i == fps) for (int k = 0; k < 50; k++) frame(2, 0, old, oldpts, story); }
}
static void end(float survived, uint32_t points, bool cheated = false) { frame(2, 0, survived, points); for (int i = 0; i < 100; i++) frame(0, 0, survived, points, false, cheated); }
static bool news() { a.clear(); b.clear(); return tj_daily_news(a, b); }
int main(int, char** v)
{
    setenv("TJ_DAILY_DATE", "20261231", 1);
    tj_daily_start(v[1]);
    run(3, 5, 60); CHECK(seeds.empty() && !news() && !tj_daily_run(), "off: nothing is seeded");
    end(4, 9);
    tj_daily_want(TJ_CITY_DAILY, 0);
    frame(0, 0); run(3, 5, 60); auto one = seeds;
    CHECK(one.size() > 2 * 16 && one[0] == 20261231, "seeded in loading and in play");
    CHECK(news() && a == "Daily challenge 2026-12-31" && tj_daily_run(), "the start is told");
    end(4, 1500); CHECK(news() && b == "1,500 points: your best today", "a best score");
    CHECK(!news(), "told once"); CHECK(tj_daily_run(), "still the last run");
    run(9, 5, 30, 4, 1500); CHECK(seeds == one, "a slower machine gets the same seeds"); news();
    end(4, 1500); CHECK(!news(), "left early: the old run's score is not taken");
    CHECK(tj_daily_line(0) == "Today: best 1,500 points, 2 tries", "the line");
    run(1, 5, 60, 4, 1500); news(); end(3, 200); CHECK(news() && b == "200 points. Your best: 1,500", "a worse score");
    run(1, 5, 60); news(); end(3, 9999, true); CHECK(news() && b.find("not counted") != std::string::npos, "cheats");
    run(1, 5, 60); news(); end(300, 9999); CHECK(news() && b.find("continued") != std::string::npos, "a continued run, by its time");
    run(1, 5, 60, 0, 0, false, 100); CHECK(news() && b.find("continued") != std::string::npos && !tj_daily_run(), "a continued run, by its clock");
    run(1, 5, 60, 0, 0, true); CHECK(!news() && !tj_daily_run(), "story missions are left alone");
    frame(0, 0); run(1, 5, 60); tj_daily_want(0, 0); news(); setenv("TJ_DAILY_DATE", "20270101", 1);
    end(3, 5000); CHECK(news() && a == "Daily challenge 2026-12-31" && b == "5,000 points: your best today", "switched off and past midnight: the run keeps its day");
    CHECK(tj_daily_line(0).find("Next new run") == 0, "a new day has no results");
    run(1, 5, 60); CHECK(seeds.empty() && !tj_daily_run(), "off again"); end(3, 7);
    tj_daily_want(TJ_CITY_DAILY, 0); run(3, 5, 60); CHECK(seeds != one && seeds[0] == 20270101, "another day, other seeds"); news(); end(3, 0);
    CHECK(news() && b == "0 points. Your best: 0", "no points");
    tj_daily_start(v[1]); CHECK(tj_daily_line(0) == "Today: best 0 points, 1 try", "read back");
    uint32_t n = 0;
    CHECK(!tj_daily_animals(&n) || tj_daily_animals(&n) == 0, "original animals");
    tj_daily_want(TJ_CITY_DAILY, 2); run(1, 5, 60); CHECK(tj_daily_animals(&n) == 2 && n == 20270101, "the daily's animals");
    CHECK(news() && a == "Daily challenge 2027-01-01, wild animals", "their name"); end(3, 70); news();
    CHECK(tj_daily_line(0) == "Today: best 0 points, 1 try" && tj_daily_line(2) == "Today: best 70 points, 1 try", "kept apart");
    tj_daily_start(v[1]); CHECK(tj_daily_line(0) == "Today: best 0 points, 1 try" && tj_daily_line(2) == "Today: best 70 points, 1 try", "and read back apart");
    tj_daily_want(57, 1); run(1, 5, 60); auto city = seeds; CHECK(seeds[0] == 57 && news() && a == "City 57, shuffled animals", "a numbered city");
    end(3, 1234567); CHECK(news() && b == "1,234,567 points", "its score"); CHECK(tj_daily_animals(&n) == 0, "over: the lists are the game's again");
    run(2, 5, 30); CHECK(seeds == city, "the same again"); end(3, 1);
    tj_daily_want(0, 1); run(1, 5, 60); CHECK(seeds[0] >= 1 && seeds[0] <= 99 && tj_daily_run(), "shuffled without a city: one is picked"); end(3, 1);
    tj_daily_want(0, 0); run(1, 5, 60); CHECK(seeds.empty() && !tj_daily_run(), "all off"); 
    printf("%d checks, %d failed\n", checks, bad); return bad != 0;
}''')
subprocess.run(["g++","-std=c++20","-Wall","-Wextra","-Werror","-I",here+"/../src",tmp.name+"/t.cpp",here+"/../src/tj_daily.cpp","-o",tmp.name+"/t"],check=True)
f=tmp.name+"/daily-scores.txt"
r=subprocess.run([tmp.name+"/t",f],stderr=subprocess.DEVNULL).returncode
print(open(f).read(),end=""); assert not r and os.listdir(tmp.name).count("daily-scores.txt.part")==0
