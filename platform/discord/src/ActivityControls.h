#pragma once

// The Discord Activity's keys: one player on each computer, at the keyboard: WASD to move, Space to
// jump, Shift to run, E for the powerup, Enter and Esc; the menus on WASD too. The arrows work as
// WASD (in a match up jumps, as Space).

#include "CmdArgs.h"
#include "GameValues.h"
#include "input.h"

#include <SDL3/SDL.h>

namespace discord {

/// After the settings are read: the keys above for player 1, none for the others; the Discord name
/// the page found (--net-name) as the online name
inline void setUpControls()
{
    const SDL_Keycode game[NUM_KEYS] = {SDLK_A, SDLK_D, SDLK_SPACE, SDLK_S, SDLK_LSHIFT, SDLK_E, SDLK_RETURN, SDLK_ESCAPE};
    const SDL_Keycode menu[NUM_KEYS] = {SDLK_W, SDLK_S, SDLK_A, SDLK_D, SDLK_RETURN, SDLK_ESCAPE, SDLK_UNKNOWN, SDLK_LSHIFT};
    for (int k = 0; k < NUM_KEYS; k++) {
        game_values.inputConfiguration[0][0].inputGameControls[0].keys[k] = game[k];
        game_values.inputConfiguration[0][0].inputGameControls[1].keys[k] = menu[k];
        for (int player = 1; player < 4; player++)
            for (int state = 0; state < 2; state++)
                game_values.inputConfiguration[player][0].inputGameControls[state].keys[k] = SDLK_UNKNOWN;
    }
    game_values.inputConfiguration[0][0].iDevice = DEVICE_KEYBOARD_ID;
    game_values.playerInput.inputControls[0] = &game_values.inputConfiguration[0][0];
    if (!cmd::g_net.name.empty())
        game_values.onlinename = cmd::g_net.name;
}

/// A key's event as the keys above see it: the arrows as WASD (`gameState` 0: a match, up as Space)
inline void remapKey(SDL_Event& event, short gameState)
{
    if (event.type != SDL_EVENT_KEY_DOWN && event.type != SDL_EVENT_KEY_UP)
        return;
    switch (event.key.key) {
        case SDLK_LEFT: event.key.key = SDLK_A; break;
        case SDLK_RIGHT: event.key.key = SDLK_D; break;
        case SDLK_DOWN: event.key.key = SDLK_S; break;
        case SDLK_UP: event.key.key = gameState == 0 ? SDLK_SPACE : SDLK_W; break;
        default: break;
    }
}

} // namespace discord
