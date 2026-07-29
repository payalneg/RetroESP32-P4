/*
 * Quake Input shim for PSRAM App — replaces in_esp32.c.
 *
 * Routes gamepad input through app_services_t::input_gamepad_read()
 * instead of rg_input_read_gamepad().
 */
#include "psram_app.h"
#include <string.h>
#include <stdint.h>

#include "quakedef.h"

extern const app_services_t *_papp_svc;
extern volatile int papp_exit_requested;
extern void app_return_to_launcher(void);
extern void papp_overlay_show(void);

static int prev_vals[PAPP_INPUT_MAX] = {0};

void IN_Init(void)
{
}

void IN_Shutdown(void)
{
}

void IN_Commands(void)
{
    papp_gamepad_state_t state;
    _papp_svc->input_gamepad_read(&state);

    /* Check for exit request */
    if (papp_exit_requested) {
        Sys_Quit();
        return;
    }

    /* START+SELECT → in-game overlay (volume / brightness) — input layer
     * synthesises PAPP_INPUT_MENU and suppresses the single START/SELECT bits. */
    static int prev_menu = 0;
    if (state.values[PAPP_INPUT_MENU] && !prev_menu) {
        prev_menu = 1;
        papp_overlay_show();
        memset(prev_vals, 0, sizeof(prev_vals));
        return;
    }
    prev_menu = state.values[PAPP_INPUT_MENU];

    /* Directionals */
    if (state.values[PAPP_INPUT_UP] != prev_vals[PAPP_INPUT_UP])
        Key_Event(K_UPARROW, state.values[PAPP_INPUT_UP] != 0);
    if (state.values[PAPP_INPUT_DOWN] != prev_vals[PAPP_INPUT_DOWN])
        Key_Event(K_DOWNARROW, state.values[PAPP_INPUT_DOWN] != 0);
    if (state.values[PAPP_INPUT_LEFT] != prev_vals[PAPP_INPUT_LEFT])
        Key_Event(K_LEFTARROW, state.values[PAPP_INPUT_LEFT] != 0);
    if (state.values[PAPP_INPUT_RIGHT] != prev_vals[PAPP_INPUT_RIGHT])
        Key_Event(K_RIGHTARROW, state.values[PAPP_INPUT_RIGHT] != 0);

    /* Sega 6-button physical labels → PAPP_INPUT_* (see odroid_input.c:135-140):
     *   Sega A → PAPP_INPUT_X,  Sega B → PAPP_INPUT_A,  Sega C → PAPP_INPUT_B,
     *   Sega X → PAPP_INPUT_Y,  Sega Y → PAPP_INPUT_R,  Sega Z → PAPP_INPUT_L,
     *   START+SELECT → PAPP_INPUT_MENU (synthesised in input layer). */

    /* START — main menu (Escape) */
    if (state.values[PAPP_INPUT_START] != prev_vals[PAPP_INPUT_START])
        Key_Event(K_ESCAPE, state.values[PAPP_INPUT_START] != 0);

    /* Sega A (PAPP_X): Fire in game, Enter in menu */
    if (state.values[PAPP_INPUT_X] != prev_vals[PAPP_INPUT_X]) {
        int down = state.values[PAPP_INPUT_X] != 0;
        if (key_dest == key_game) {
            Key_Event(K_CTRL, down);
        } else {
            Key_Event(K_ENTER, down);
            if (down) {
                Key_Event('y', 1);
                Key_Event('y', 0);
            }
        }
    }

    /* Sega B (PAPP_A): Run/walk modifier */
    if (state.values[PAPP_INPUT_A] != prev_vals[PAPP_INPUT_A])
        Key_Event(K_SHIFT, state.values[PAPP_INPUT_A] != 0);

    /* Sega C (PAPP_B): Jump in game, Escape in menu */
    if (state.values[PAPP_INPUT_B] != prev_vals[PAPP_INPUT_B]) {
        int down = state.values[PAPP_INPUT_B] != 0;
        if (key_dest == key_game) {
            Key_Event(K_SPACE, down);
        } else {
            Key_Event(K_ESCAPE, down);
            if (down) {
                Key_Event('n', 1);
                Key_Event('n', 0);
            }
        }
    }

    /* Sega X (PAPP_Y): Swim down / movedown */
    if (state.values[PAPP_INPUT_Y] != prev_vals[PAPP_INPUT_Y])
        Key_Event('c', state.values[PAPP_INPUT_Y] != 0);

    /* Sega Y (PAPP_R): Weapon toggle */
    if (state.values[PAPP_INPUT_R] != prev_vals[PAPP_INPUT_R]) {
        if (state.values[PAPP_INPUT_R])
            Cbuf_AddText("impulse 10\n");
    }

    /* Update previous state */
    for (int i = 0; i < PAPP_INPUT_MAX; i++)
        prev_vals[i] = state.values[i];
}

void IN_Move(usercmd_t *cmd)
{
    papp_gamepad_state_t state;
    _papp_svc->input_gamepad_read(&state);

    if (state.values[PAPP_INPUT_UP])    cmd->forwardmove += 200;
    if (state.values[PAPP_INPUT_DOWN])  cmd->forwardmove -= 200;
    if (state.values[PAPP_INPUT_LEFT])  cmd->viewangles[YAW] += 1000;
    if (state.values[PAPP_INPUT_RIGHT]) cmd->viewangles[YAW] -= 1000;
}
