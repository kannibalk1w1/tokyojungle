#pragma once
#include <stdint.h>
/* The cheats that do something once, or move the player: see tj_cheats.cpp. */
enum tj_deed { TJ_GIVE_ITEM, TJ_SPAWN_ANIMAL, TJ_TELEPORT };
enum tj_place { TJ_SAVE_SPOT, TJ_SAVED_SPOT, TJ_AHEAD_10, TJ_AHEAD_50 };
void tj_cheat_do(tj_deed what, int value);      /* from any thread: done in the next frame of play */
const char* tj_cheat_answer();                  /* what came of it, once; null = nothing new */
void tj_cheats_frame(uint32_t mode);            /* guest main thread, once a frame */
void tj_cheat_noclip(bool on);
unsigned tj_menu_buttons();                     /* tj_menu.cpp: what is held, 0 while the menu is open */
