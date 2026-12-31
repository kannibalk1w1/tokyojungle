/* Daily challenge: see tj_daily.cpp. */
#pragma once
#include <cstdint>
#include <string>

void tj_daily_start(const std::string& file);       /* where the results are kept */
void tj_daily_want(bool on);                        /* the menu row; counts from the next new run */
void tj_daily_frame(uint32_t mode, uint32_t state, float clock, bool story, float survived, uint32_t points, bool cheated);
bool tj_daily_run();                                /* the run now, or the last one, was started as a daily challenge */
/* The seed to put into the game's generators now, or 0: leave them. */
uint32_t tj_daily_seed(uint32_t phase, float clock, uint32_t* n);
std::string tj_daily_line();                        /* today's results in a few words */
bool tj_daily_news(std::string& first, std::string& second);    /* once after a run: what to tell the player */
