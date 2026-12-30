#pragma once
/* Full graphics clock in busy scenes, on a Steam Deck only: see tj_gpu_clock.cpp. */
#define TJ_GPU_CLOCK_DRAWS 300        /* scenes with fewer draws a frame never ask for it (menus, films) */
bool tj_gpu_clock_supported();
void tj_gpu_clock_start(const char* marker, bool on);   /* marker: a file that exists while the clock is up */
void tj_gpu_clock_set(bool on);
int  tj_gpu_clock_target();           /* 30 or 60, from the menu */
