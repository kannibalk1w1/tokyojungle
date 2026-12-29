/* The game's own trophy set, read from TROPDIR/<id>/TROPHY.TRP. */
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

struct tj_trophy { int id; int grade; bool hidden; std::string name, detail; };  /* grade: 1 platinum .. 4 bronze */

/* Read on first use; empty if the pack is missing. */
const std::vector<tj_trophy>& tj_trophies();
/* The trophy's picture scaled to size x size, 0xAABBGGRR. */
bool tj_trophy_icon(int id, int size, std::vector<uint32_t>& out);

/* ps3recomp, libs/network/sceNpTrophy.c */
extern "C" void sceNpTrophySetHostUnlockHook(void (*hook)(int id));
extern "C" uint64_t sceNpTrophyHostUnlockTime(int id);
extern "C" int sceNpTrophyHostReady(void);
extern "C" int32_t sceNpTrophyUnlockTrophy(int32_t context, int32_t handle, int32_t id, int32_t* platinum);
