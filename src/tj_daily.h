/* Daily challenge, numbered cities, shuffled animals: see tj_daily.cpp. */
#pragma once
#include <cstdint>
#include <string>

void tj_daily_start(const std::string& file);       /* where the results are kept */
/* The menu's rows; they count from the next new run. city: 0 new each time, TJ_CITY_DAILY, or a number
 * that always gives the same one; animals: 0 the game's, 1 shuffled, 2 wild. */
enum { TJ_CITY_DAILY = -1, TJ_CITIES = 99 };
void tj_daily_want(int city, int animals);
void tj_daily_frame(uint32_t mode, uint32_t state, float clock, bool story, float survived, uint32_t points, bool cheated);
bool tj_daily_run();                                /* the run now, or the last one, was one of these */
int tj_daily_animals(uint32_t* seed);               /* how to shuffle the animals of the run now */
/* The seed to put into the game's generators now, or 0: leave them. */
uint32_t tj_daily_seed(uint32_t phase, float clock, uint32_t* n);
std::string tj_daily_line(int animals);             /* today's results in a few words */
bool tj_daily_news(std::string& first, std::string& second);    /* once after a run: what to tell the player */
