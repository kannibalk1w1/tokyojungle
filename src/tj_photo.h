#pragma once
#include <stdint.h>
/* Photo mode and the blurred background: see tj_photo.cpp. */
void  tj_photo_ask(bool on);
bool  tj_photo_on();
void  tj_photo_update(uint32_t mode);   /* guest main thread, once a frame */
float tj_photo_zoom();                  /* tj_camera.cpp */
void  tj_photo_blur(bool on);
unsigned tj_menu_held();                /* tj_menu.cpp: the buttons, also while the game does not get them */
