#ifndef LW_INPUT_H
#define LW_INPUT_H
#include "lw.h"

typedef struct {
    bool valid;          /* has a position */
    double x, y;         /* native screen pixels (0..287, 0..223) */
    bool trigger;
} lw_gun_state;

typedef struct {
    /* digital driving */
    bool steer_left, steer_right, gas, brake;
    /* analog driving (controller) */
    bool analog_steer_active, analog_gas_active, analog_brake_active;
    double analog_steer;   /* -1..1 */
    double analog_gas, analog_brake;  /* 0..1 */
    double steer_speed;    /* keyboard wheel speed, full lock per second */
    /* internal smoothing state */
    double wheel, gas_pos, brake_pos;
    lw_gun_state gun[2];
    bool missile[2];
    bool up, down, left, right, button[3];   /* Burning Force: stick and buttons, player 1 */     /* Steel Gunner: second button */
    bool start1, start2, coin1, coin2, service_coin, test_mode;
    bool drugs_message;
    bool free_play;      /* keep two credits topped up automatically */
    int fp_phase;        /* free-play coin pulse state (frames) */
} lw_controls;

void lw_input_apply(lw_machine *m, lw_controls *c, double dt);
int  lw_credits(lw_machine *m);
void lw_gun_screen_range(int *ymin, int *ymax);

#endif
