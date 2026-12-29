#pragma once
/* TJ_DEDICATED_CORES=1: see tj_cores.cpp. Call from the thread that runs the
 * main PPU thread, before it starts others. */
void tj_cores_start(void);
/* The calling thread is the renderer. */
void tj_cores_renderer_thread(void);
