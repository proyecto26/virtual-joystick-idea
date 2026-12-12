// SPDX-License-Identifier: Apache-2.0
#pragma once

#define GAME_NAME "virtual_joystick"
#define GAME_TITLE "Virtual Joystick"
/* Viewport dimensions in pixels; fixed update frequency in Hz. */
enum { GAME_WIDTH = 480, GAME_HEIGHT = 480, GAME_TICK_HZ = 30 };
/* Simultaneous contacts the ESP-Mosaico touch Board reports (stick + one button). */
enum { GAME_MAX_POINTERS = 2 };
enum { GAME_ACTION_PAUSE = 3, GAME_ACTION_RESET = 4 };
