// SPDX-License-Identifier: MIT
#pragma once
#include "../../app_game/include/app_game.h"

typedef struct {
    const char *label;   /**< Link label for the status bar, never NULL. */
    bool ready;          /**< The radio accepts packets. */
    bool degraded;       /**< Sends failed over the last second with none succeeding. */
    uint32_t sent;       /**< Packets the radio confirmed; drives the activity pulse. */
} game_view_link_t;

/** Draw the controller from a state/layout snapshot; reads only, never mutates.
 * Call between BeginDrawing() and EndDrawing() on the render loop. */
void game_view_draw(const app_game_state_t *state, const app_game_layout_t *layout, const game_view_link_t *link,
                    int width, int height);
