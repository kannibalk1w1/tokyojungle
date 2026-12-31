#pragma once
/* Copies of the save, and getting one back: see tj_backup.cpp. */
#include <string>
#include <vector>
struct tj_backup { std::string name, label; };      /* folder; date and time as shown */
bool tj_backup_start(const char* saves, const char* cheats_mark);    /* before the game reads its save; true: a save was brought back */
void tj_backup_poll(bool busy);                     /* now and then: copies a save that changed */
std::vector<tj_backup> tj_backup_list();            /* newest first */
bool tj_backup_ask(const std::string& name);        /* bring it back at the next start; asked again: do not */
std::string tj_backup_asked();
