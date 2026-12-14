#pragma once
#include "platform.h"
bool game_init();
void game_frame(float dt, uint32_t buttons, const PTouch &touch);
void game_render();
void game_seed(uint32_t s);
void game_debug(char *out, int n);
int game_scene();
