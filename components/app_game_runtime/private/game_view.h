// SPDX-License-Identifier: MIT
#pragma once
#include "../../app_game/include/app_game.h"

/** Draw the controller from a state/layout snapshot; reads only, never mutates.
 * Call between BeginDrawing() and EndDrawing() on the render loop. */
void game_view_draw(const app_game_state_t *state, const app_game_layout_t *layout, int width, int height);
