/* Controllers and racing wheels.
 *
 * Controller (any pad SDL knows): left stick steers, left trigger = gas, right trigger =
 * fire, right stick moves the crosshair, B / left bumper = brake, Start = start,
 * Back = coin.  A second controller plays Wild (player 2): right stick (or left stick)
 * aims, right trigger fires, Start = 2 player start, Back = coin.
 *
 * Racing wheel: any joystick.  A short setup (F1 > Set up racing wheel) learns which
 * axis is the wheel and which are the pedals, including combined or inverted pedals.
 */
#include "lw.h"
#include "input.h"
#include "devices.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>

dev_settings dcfg = {
    .aim_mode = 0, .aim_speed = 1.0, .stick_deadzone = 0.15,
    .wheel_sens = 1.0, .wheel_axis = -1, .gas_axis = -1, .brake_axis = -1,
    .wheel_start_btn = -1, .wheel_coin_btn = -1,
    .pad_map = { { PAD_LT, -1, -1 }, { SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_LEFTSHOULDER, -1 },
                 { PAD_RT, SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER }, { SDL_CONTROLLER_BUTTON_START, -1, -1 }, { SDL_CONTROLLER_BUTTON_BACK, -1, -1 } },
    .rumble = 1, .wheel_ffb = 2,
};
static const int pad_map_default[PA_COUNT][3] = { { PAD_LT, -1, -1 }, { SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_LEFTSHOULDER, -1 },
                 { PAD_RT, SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER }, { SDL_CONTROLLER_BUTTON_START, -1, -1 }, { SDL_CONTROLLER_BUTTON_BACK, -1, -1 } };
const char *pad_action_names[PA_COUNT] = { "Gas", "Brake", "Fire", "Start", "Coin" };

#define MAX_PADS 2
static SDL_GameController *pads[MAX_PADS];
static SDL_Joystick *wheel;
static char status[160];

static double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

const char *dev_status(void) { return status; }

static bool is_wheel_device(int device_index)
{
    if (!dcfg.wheel_guid[0]) return false;
    char g[40];
    SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(device_index), g, sizeof g);
    return strcmp(g, dcfg.wheel_guid) == 0;
}

static void open_device(int i, void (*osd)(const char *, ...))
{
    if (is_wheel_device(i)) {
        if (!wheel) {
            wheel = SDL_JoystickOpen(i);
            if (wheel && osd) osd("Racing wheel connected: %s", SDL_JoystickName(wheel));
        }
        return;
    }
    if (!SDL_IsGameController(i)) return;
    SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
    for (int p = 0; p < MAX_PADS; p++)
        if (pads[p] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[p])) == id) return;
    for (int p = 0; p < MAX_PADS; p++) if (!pads[p]) {
        pads[p] = SDL_GameControllerOpen(i);
        if (pads[p] && osd) osd("Controller %d connected: %s", p + 1, SDL_GameControllerName(pads[p]));
        return;
    }
}

void dev_init(void)
{
    for (int i = 0; i < SDL_NumJoysticks(); i++) open_device(i, NULL);
}

void dev_event(const SDL_Event *e, void (*osd)(const char *, ...))
{
    if (e->type == SDL_JOYDEVICEADDED) open_device(e->jdevice.which, osd);
    if (e->type == SDL_JOYDEVICEREMOVED) {
        SDL_JoystickID id = e->jdevice.which;
        for (int p = 0; p < MAX_PADS; p++)
            if (pads[p] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[p])) == id) {
                SDL_GameControllerClose(pads[p]); pads[p] = NULL;
                if (osd) osd("Controller %d disconnected", p + 1);
            }
        if (wheel && SDL_JoystickInstanceID(wheel) == id) {
            SDL_JoystickClose(wheel); wheel = NULL;
            if (osd) osd("Racing wheel disconnected");
        }
    }
}

int dev_pad_count(void) { int n = 0; for (int p = 0; p < MAX_PADS; p++) n += pads[p] != NULL; return n; }
bool dev_wheel_connected(void) { return wheel != NULL; }

/* ---------------- controllers ---------------- */
static double stick(SDL_GameController *g, SDL_GameControllerAxis a)
{
    return SDL_GameControllerGetAxis(g, a) / 32767.0;
}

/* radial deadzone, rescaled so movement starts smoothly at the edge of it */
static void stick2(SDL_GameController *g, SDL_GameControllerAxis ax, SDL_GameControllerAxis ay, double *x, double *y)
{
    double sx = stick(g, ax), sy = stick(g, ay);
    double mag = sqrt(sx * sx + sy * sy);
    double dz = dcfg.stick_deadzone;
    if (mag < dz) { *x = *y = 0; return; }
    double k = (fmin(mag, 1.0) - dz) / (1.0 - dz) / mag;
    *x = sx * k; *y = sy * k;
}

static bool btn(SDL_GameController *g, SDL_GameControllerButton b) { return SDL_GameControllerGetButton(g, b) != 0; }

typedef struct { double x, y; bool used; } aim_state;
static aim_state aim[2] = { { 144, 110, false }, { 200, 110, false } };

static void pad_aim(int p, double dx, double dy, double dt, int ymin, int ymax, lw_gun_state *gun)
{
    aim_state *a = &aim[p];
    if (dcfg.aim_mode == 1) {
        /* absolute: stick position = crosshair position, centre at rest */
        if (dx != 0 || dy != 0 || a->used) {
            a->used = true;
            a->x = (LW_VIS_W - 1) * 0.5 * (1 + dx);
            a->y = (ymin + ymax) * 0.5 + (ymax - ymin) * 0.5 * dy;
        }
    } else if (dx != 0 || dy != 0) {
        /* relative: speed rises with deflection (squared for fine control near centre) */
        a->used = true;
        double sp = 320.0 * dcfg.aim_speed;
        double mx = dx * fabs(dx), my = dy * fabs(dy);
        a->x = clampd(a->x + mx * sp * dt, 0, LW_VIS_W - 1);
        a->y = clampd(a->y + my * sp * 0.8 * dt, ymin, ymax);
    }
    if (a->used) { gun->x = clampd(a->x, 0, LW_VIS_W - 1); gun->y = clampd(a->y, ymin, ymax); gun->valid = true; }
}

void dev_mouse_moved(void) { aim[0].used = false; }

/* ---------------- wheel ---------------- */
static double axis_norm(int v) { return v / 32767.0; }

static double pedal(int axis, int rest, int full)
{
    if (!wheel || axis < 0 || full == rest) return 0;
    int v = SDL_JoystickGetAxis(wheel, axis);
    double t = (double)(v - rest) / (full - rest);
    if (t < 0.04) return 0;             /* small deadzone at rest */
    return clampd((t - 0.04) / 0.96, 0, 1);
}

static double wheel_value(void)
{
    if (!wheel || dcfg.wheel_axis < 0) return 0;
    int v = SDL_JoystickGetAxis(wheel, dcfg.wheel_axis);
    double centre = dcfg.wheel_center;
    double half = (dcfg.wheel_max - dcfg.wheel_min) / 2.0;
    if (half < 1000) half = 32767;
    double s = (v - centre) / half * dcfg.wheel_sens;
    if (fabs(s) < 0.01) s = 0;
    return clampd(s, -1, 1);
}

/* value 0..1 of one mapped input */
static double input_value(SDL_GameController *g, int code)
{
    if (code == PAD_LT) return clampd(stick(g, SDL_CONTROLLER_AXIS_TRIGGERLEFT), 0, 1);
    if (code == PAD_RT) return clampd(stick(g, SDL_CONTROLLER_AXIS_TRIGGERRIGHT), 0, 1);
    if (code >= 0 && code < SDL_CONTROLLER_BUTTON_MAX) return btn(g, (SDL_GameControllerButton)code) ? 1 : 0;
    return 0;
}
static double pad_value(SDL_GameController *g, int action)
{
    return fmax(fmax(input_value(g, dcfg.pad_map[action][0]), input_value(g, dcfg.pad_map[action][1])), input_value(g, dcfg.pad_map[action][2]));
}

/* ---------------- apply ---------------- */
void dev_apply(lw_controls *c, double dt, bool blocked, int ymin, int ymax)
{
    snprintf(status, sizeof status, "%d controller(s)%s", dev_pad_count(), wheel ? ", wheel" : "");
    if (blocked) return;
    for (int p = 0; p < MAX_PADS; p++) {
        SDL_GameController *g = pads[p];
        if (!g) continue;
        double lx, ly, rx, ry;
        stick2(g, SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_LEFTY, &lx, &ly);
        stick2(g, SDL_CONTROLLER_AXIS_RIGHTX, SDL_CONTROLLER_AXIS_RIGHTY, &rx, &ry);
        if (p == 0) {
            /* driver: Lucky */
            double sx = stick(g, SDL_CONTROLLER_AXIS_LEFTX);
            double dz = dcfg.stick_deadzone * 0.6;           /* steering uses only the X axis */
            if (fabs(sx) > dz) {
                c->analog_steer_active = true;
                c->analog_steer = clampd((fabs(sx) - dz) / (1 - dz), 0, 1) * (sx < 0 ? -1 : 1);
            }
            /* gas: analog when it is on a trigger */
            double gas = pad_value(g, PA_GAS);
            if (gas > 0.03) { c->analog_gas_active = true; c->analog_gas = clampd((gas - 0.03) / 0.97, 0, 1); }
            if (pad_value(g, PA_BRAKE) > 0.3) c->brake = true;
            if (btn(g, SDL_CONTROLLER_BUTTON_DPAD_LEFT)) c->steer_left = true;
            if (btn(g, SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) c->steer_right = true;
            if (btn(g, SDL_CONTROLLER_BUTTON_DPAD_UP)) c->gas = true;
            if (btn(g, SDL_CONTROLLER_BUTTON_DPAD_DOWN)) c->brake = true;
            pad_aim(0, rx, ry, dt, ymin, ymax, &c->gun[0]);
            if (pad_value(g, PA_FIRE) > 0.3) c->gun[0].trigger = true;
            if (pad_value(g, PA_START) > 0.3) c->start1 = true;
            if (pad_value(g, PA_COIN) > 0.3) c->coin1 = true;
        } else {
            /* second controller: Wild's gun (either stick aims) */
            double ax = fabs(rx) + fabs(ry) > 0 ? rx : lx, ay = fabs(rx) + fabs(ry) > 0 ? ry : ly;
            pad_aim(1, ax, ay, dt, ymin, ymax, &c->gun[1]);
            /* Wild only shoots: the gas input fires too */
            if (pad_value(g, PA_FIRE) > 0.3 || pad_value(g, PA_GAS) > 0.3) c->gun[1].trigger = true;
            if (pad_value(g, PA_START) > 0.3) c->start2 = true;
            if (pad_value(g, PA_COIN) > 0.3) c->coin2 = true;
        }
    }
    if (wheel && dcfg.wheel_axis >= 0) {
        c->analog_steer_active = true;
        c->analog_steer = wheel_value();
        if (dcfg.gas_axis >= 0) {
            double g = pedal(dcfg.gas_axis, dcfg.gas_rest, dcfg.gas_full);
            if (g > 0) { c->analog_gas = c->analog_gas_active ? fmax(g, c->analog_gas) : g; c->analog_gas_active = true; }
        }
        if (dcfg.brake_axis >= 0) {
            double b = pedal(dcfg.brake_axis, dcfg.brake_rest, dcfg.brake_full);
            if (b > 0) { c->analog_brake_active = true; c->analog_brake = b; }
        }
        if (dcfg.wheel_start_btn >= 0 && SDL_JoystickGetButton(wheel, dcfg.wheel_start_btn)) c->start1 = true;
        if (dcfg.wheel_coin_btn >= 0 && SDL_JoystickGetButton(wheel, dcfg.wheel_coin_btn)) c->coin1 = true;
    }
}

/* ---------------- rumble and force feedback ----------------
 * Controllers: a short kick for every shot (high-frequency motor) plus the game's
 * impacts and explosions (low-frequency motor, measured from the sound effects).
 * Wheels: a centring spring while driving and the same impacts as a rumble, through
 * SDL's haptic API when the wheel supports it. */
static SDL_Haptic *wheel_haptic; static int spring_id = -1; static bool haptic_tried;
static SDL_Joystick *haptic_for;

static void wheel_haptic_open(void)
{
    if (haptic_for != wheel) {
        if (wheel_haptic) SDL_HapticClose(wheel_haptic);
        wheel_haptic = NULL; spring_id = -1; haptic_tried = false; haptic_for = wheel;
    }
    if (!wheel || haptic_tried) return;
    haptic_tried = true;
    if (!SDL_WasInit(SDL_INIT_HAPTIC)) SDL_InitSubSystem(SDL_INIT_HAPTIC);
    if (!SDL_JoystickIsHaptic(wheel)) return;
    wheel_haptic = SDL_HapticOpenFromJoystick(wheel);
    if (!wheel_haptic) return;
    if (SDL_HapticRumbleSupported(wheel_haptic)) SDL_HapticRumbleInit(wheel_haptic);
    if (SDL_HapticQuery(wheel_haptic) & SDL_HAPTIC_SPRING) {
        SDL_HapticEffect e; memset(&e, 0, sizeof e);
        e.type = SDL_HAPTIC_SPRING;
        e.condition.length = SDL_HAPTIC_INFINITY;
        for (int a = 0; a < 3; a++) {
            e.condition.right_sat[a] = e.condition.left_sat[a] = 0xffff;
            e.condition.right_coeff[a] = e.condition.left_coeff[a] = 0x2000;
            e.condition.deadband[a] = 0x100;
        }
        spring_id = SDL_HapticNewEffect(wheel_haptic, &e);
    }
}

void dev_rumble(const lw_controls *c, float impact, bool active)
{
    static int shot_t[MAX_PADS];
    static const float str[3] = { 0, 0.55f, 1.0f };
    float k = str[dcfg.rumble < 0 ? 0 : dcfg.rumble > 2 ? 2 : dcfg.rumble];
    if (impact < 0.12f) impact = 0;               /* ignore the quiet background */
    for (int p = 0; p < MAX_PADS; p++) {
        SDL_GameController *g = pads[p];
        if (!g) continue;
        if (!active || k == 0) { SDL_GameControllerRumble(g, 0, 0, 0); shot_t[p] = 0; continue; }
        /* while the trigger is held the gun fires repeatedly: kick 3 frames in every 8 */
        bool trig = c->gun[p].trigger;
        shot_t[p] = trig ? shot_t[p] + 1 : 0;
        float shot = trig && ((shot_t[p] - 1) % 8) < 3 ? 0.45f : 0;
        float lo = impact * k, hi = fmaxf(shot * k, impact * k * 0.5f);
        SDL_GameControllerRumble(g, (Uint16)(lo * 65535), (Uint16)(hi * 65535), 60);
    }
    wheel_haptic_open();
    if (wheel) {
        float w = dcfg.wheel_ffb / 3.0f;
        if (wheel_haptic) {
            if (spring_id >= 0) {
                static int spring_on = -1;
                int want = active && w > 0;
                if (want != spring_on) {
                    if (want) {
                        SDL_HapticEffect e; memset(&e, 0, sizeof e);
                        e.type = SDL_HAPTIC_SPRING; e.condition.length = SDL_HAPTIC_INFINITY;
                        Sint16 co = (Sint16)(0x3800 * w);
                        for (int a = 0; a < 3; a++) {
                            e.condition.right_sat[a] = e.condition.left_sat[a] = 0xffff;
                            e.condition.right_coeff[a] = e.condition.left_coeff[a] = co;
                            e.condition.deadband[a] = 0x100;
                        }
                        SDL_HapticUpdateEffect(wheel_haptic, spring_id, &e);
                        SDL_HapticRunEffect(wheel_haptic, spring_id, 1);
                    } else SDL_HapticStopEffect(wheel_haptic, spring_id);
                    spring_on = want;
                }
            }
            if (active && w > 0 && impact > 0 && SDL_HapticRumbleSupported(wheel_haptic))
                SDL_HapticRumblePlay(wheel_haptic, impact * w, 80);
        } else {
            /* some wheels only offer simple rumble */
            float r = active ? impact * w : 0;
            SDL_JoystickRumble(wheel, (Uint16)(r * 65535), (Uint16)(r * 40000), 60);
        }
    }
}

void dev_rumble_stop(void)
{
    lw_controls none; memset(&none, 0, sizeof none);
    dev_rumble(&none, 0, false);
}

/* ---------------- controller button remapping ---------------- */
static int map_step = -1;              /* action being asked for, -1 = idle */
static int map_new[PA_COUNT];
static bool map_wait_release;
static Uint32 map_time;

bool map_active(void) { return map_step >= 0; }

static const char *input_name(int code)
{
    if (code == PAD_LT) return "Left trigger";
    if (code == PAD_RT) return "Right trigger";
    switch (code) {
    case SDL_CONTROLLER_BUTTON_A: return "A"; case SDL_CONTROLLER_BUTTON_B: return "B";
    case SDL_CONTROLLER_BUTTON_X: return "X"; case SDL_CONTROLLER_BUTTON_Y: return "Y";
    case SDL_CONTROLLER_BUTTON_BACK: return "Back"; case SDL_CONTROLLER_BUTTON_GUIDE: return "Guide";
    case SDL_CONTROLLER_BUTTON_START: return "Start";
    case SDL_CONTROLLER_BUTTON_LEFTSTICK: return "Left stick click"; case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return "Right stick click";
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return "Left bumper"; case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return "Right bumper";
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return "D-pad up"; case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return "D-pad down";
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return "D-pad left"; case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return "D-pad right";
    case SDL_CONTROLLER_BUTTON_MISC1: return "Share"; case SDL_CONTROLLER_BUTTON_PADDLE1: return "Paddle 1";
    case SDL_CONTROLLER_BUTTON_PADDLE2: return "Paddle 2"; case SDL_CONTROLLER_BUTTON_PADDLE3: return "Paddle 3";
    case SDL_CONTROLLER_BUTTON_PADDLE4: return "Paddle 4"; case SDL_CONTROLLER_BUTTON_TOUCHPAD: return "Touchpad";
    }
    return "?";
}

void pad_map_describe(int a, char *out, size_t n)
{
    out[0] = 0;
    for (int i = 0; i < 3; i++) if (dcfg.pad_map[a][i] >= 0) {
        size_t l = strlen(out);
        snprintf(out + l, n - l, "%s%s", l ? " / " : "", input_name(dcfg.pad_map[a][i]));
    }
    if (!out[0]) snprintf(out, n, "(none)");
}

/* any button or trigger down on any controller: its code, else -1 */
static int any_input(void)
{
    for (int p = 0; p < MAX_PADS; p++) {
        SDL_GameController *g = pads[p];
        if (!g) continue;
        if (stick(g, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 0.6) return PAD_LT;
        if (stick(g, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 0.6) return PAD_RT;
        for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++) {
            if (b == SDL_CONTROLLER_BUTTON_DPAD_LEFT || b == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) continue;  /* steering */
            if (btn(g, (SDL_GameControllerButton)b)) return b;
        }
    }
    return -1;
}

void map_start(void)
{
    map_step = dev_pad_count() ? 0 : -1;
    map_wait_release = true;
    map_time = SDL_GetTicks();
    if (map_step < 0) snprintf(status, sizeof status, "No controller connected");
}

void map_reset_defaults(void) { memcpy(dcfg.pad_map, pad_map_default, sizeof dcfg.pad_map); }

void map_update(int key)
{
    if (map_step < 0) return;
    if (key == 2) { map_step = -1; return; }
    if (SDL_GetTicks() - map_time > 15000) { map_step = -1; return; }   /* walked away */
    int in = any_input();
    if (map_wait_release) { if (in < 0) map_wait_release = false; return; }
    if (in < 0) return;
    for (int a = 0; a < map_step; a++) if (map_new[a] == in) return;   /* already used */
    map_new[map_step++] = in;
    map_wait_release = true;
    map_time = SDL_GetTicks();
    if (map_step == PA_COUNT) {
        for (int a = 0; a < PA_COUNT; a++) { dcfg.pad_map[a][0] = map_new[a]; dcfg.pad_map[a][1] = dcfg.pad_map[a][2] = -1; }
        map_step = -1;
    }
}

void map_text(char *l1, size_t n1, char *l2, size_t n2)
{
    if (map_step < 0) { l1[0] = l2[0] = 0; return; }
    snprintf(l1, n1, "Press the controller button for:  %s  (%d of %d)", pad_action_names[map_step], map_step + 1, PA_COUNT);
    snprintf(l2, n2, "Triggers work too. The D-pad left/right always steers.  Esc cancels.");
}

/* ---------------- wheel setup ---------------- */
enum { W_OFF, W_TURN, W_REST, W_GAS, W_BRAKE, W_START, W_COIN, W_DONE };
static int wstep;
static SDL_Joystick *wjoy[8]; static int nwjoy;
static int amin[8][16], amax[8][16], arest[8][16];
static int pick_dev = -1;
static Uint32 step_time;
static int btn_prev[8][32];

static void wiz_close_all(void)
{
    for (int i = 0; i < nwjoy; i++) if (wjoy[i] && wjoy[i] != wheel) SDL_JoystickClose(wjoy[i]);
    nwjoy = 0;
}

bool wiz_active(void) { return wstep != W_OFF; }

void wiz_start(void)
{
    wiz_close_all();
    for (int i = 0; i < SDL_NumJoysticks() && nwjoy < 8; i++) {
        SDL_Joystick *j = SDL_JoystickOpen(i);
        if (j) wjoy[nwjoy++] = j;
    }
    for (int d = 0; d < nwjoy; d++)
        for (int a = 0; a < 16 && a < SDL_JoystickNumAxes(wjoy[d]); a++)
            amin[d][a] = amax[d][a] = arest[d][a] = SDL_JoystickGetAxis(wjoy[d], a);
    pick_dev = -1;
    wstep = nwjoy ? W_TURN : W_DONE;
    if (!nwjoy) snprintf(status, sizeof status, "No wheel or joystick found");
    step_time = SDL_GetTicks();
}

static int naxes(int d) { int n = SDL_JoystickNumAxes(wjoy[d]); return n > 16 ? 16 : n; }

/* the axis (on the wheel device) that moved furthest from its rest value */
static int moved_axis(int d, int exclude, int *val)
{
    int best = -1, bd = 6000;
    for (int a = 0; a < naxes(d); a++) {
        if (a == exclude) continue;
        int v = SDL_JoystickGetAxis(wjoy[d], a);
        int dd = abs(v - arest[d][a]);
        if (dd > bd) { bd = dd; best = a; *val = v; }
    }
    return best;
}

static int pressed_button(int d)
{
    int n = SDL_JoystickNumButtons(wjoy[d]); if (n > 32) n = 32;
    int hit = -1;
    for (int b = 0; b < n; b++) {
        int s = SDL_JoystickGetButton(wjoy[d], b);
        if (s && !btn_prev[d][b]) hit = b;
        btn_prev[d][b] = s;
    }
    return hit;
}

static void wiz_finish(void)
{
    SDL_Joystick *j = wjoy[pick_dev];
    SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(j), dcfg.wheel_guid, sizeof dcfg.wheel_guid);
    snprintf(dcfg.wheel_name, sizeof dcfg.wheel_name, "%s", SDL_JoystickName(j) ? SDL_JoystickName(j) : "wheel");
    /* reopen as the wheel, release any controller handle on the same device */
    for (int p = 0; p < MAX_PADS; p++)
        if (pads[p] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[p])) == SDL_JoystickInstanceID(j)) {
            SDL_GameControllerClose(pads[p]); pads[p] = NULL;
        }
    if (wheel && wheel != j) SDL_JoystickClose(wheel);
    wheel = j;
    for (int i = 0; i < nwjoy; i++) if (wjoy[i] == j) wjoy[i] = NULL;
    wiz_close_all();
}

/* called every frame while the setup is open; key: 1 = Enter/confirm, 2 = Esc/skip */
void wiz_update(int key)
{
    if (wstep == W_OFF) return;
    for (int d = 0; d < nwjoy; d++)
        for (int a = 0; a < naxes(d); a++) {
            int v = SDL_JoystickGetAxis(wjoy[d], a);
            if (v < amin[d][a]) amin[d][a] = v;
            if (v > amax[d][a]) amax[d][a] = v;
        }
    switch (wstep) {
    case W_TURN:
        if (key == 2) { wstep = W_OFF; wiz_close_all(); return; }
        if (key == 1) {
            int bd = -1, ba = -1, br = 20000;
            for (int d = 0; d < nwjoy; d++) for (int a = 0; a < naxes(d); a++) {
                int r = amax[d][a] - amin[d][a];
                if (r > br) { br = r; bd = d; ba = a; }
            }
            if (bd < 0) { snprintf(status, sizeof status, "No axis moved much - turn the wheel fully both ways"); return; }
            pick_dev = bd;
            dcfg.wheel_axis = ba; dcfg.wheel_min = amin[bd][ba]; dcfg.wheel_max = amax[bd][ba];
            wstep = W_REST; step_time = SDL_GetTicks();
        }
        break;
    case W_REST:
        if (key == 2) { wstep = W_OFF; wiz_close_all(); return; }
        if (key == 1) {
            for (int a = 0; a < naxes(pick_dev); a++) arest[pick_dev][a] = SDL_JoystickGetAxis(wjoy[pick_dev], a);
            dcfg.wheel_center = SDL_JoystickGetAxis(wjoy[pick_dev], dcfg.wheel_axis);
            wstep = W_GAS;
        }
        break;
    case W_GAS:
    case W_BRAKE: {
        bool gas = wstep == W_GAS;
        if (key == 2) {
            if (gas) dcfg.gas_axis = -1; else dcfg.brake_axis = -1;
            wstep = gas ? W_BRAKE : W_START; break;
        }
        if (key == 1) {
            int v = 0;
            int a = moved_axis(pick_dev, dcfg.wheel_axis, &v);
            if (a < 0) { snprintf(status, sizeof status, "Press the pedal all the way down while pressing Enter"); return; }
            if (gas) { dcfg.gas_axis = a; dcfg.gas_rest = arest[pick_dev][a]; dcfg.gas_full = v; wstep = W_BRAKE; }
            else { dcfg.brake_axis = a; dcfg.brake_rest = arest[pick_dev][a]; dcfg.brake_full = v; wstep = W_START; }
            for (int b = 0; b < 32; b++) btn_prev[pick_dev][b] = 1;   /* ignore buttons already held */
        }
        break;
    }
    case W_START:
    case W_COIN: {
        int b = pressed_button(pick_dev);
        if (key == 2) b = -1;
        if (b >= 0 || key == 2) {
            if (wstep == W_START) { dcfg.wheel_start_btn = b; wstep = W_COIN; }
            else { dcfg.wheel_coin_btn = b; wiz_finish(); wstep = W_DONE; step_time = SDL_GetTicks(); }
        }
        break;
    }
    case W_DONE:
        if (key || SDL_GetTicks() - step_time > 6000) wstep = W_OFF;
        break;
    }
}

/* text for the setup overlay */
int wiz_lines(const char **out, char bufs[6][160])
{
    int n = 0;
    switch (wstep) {
    case W_TURN:
        snprintf(bufs[n], 160, "RACING WHEEL SETUP  (1/5)"); out[n] = bufs[n]; n++;
        snprintf(bufs[n], 160, "Turn the wheel all the way left, then all the way right."); out[n] = bufs[n]; n++;
        snprintf(bufs[n], 160, "Then centre it and press Enter.   (Esc cancels)"); out[n] = bufs[n]; n++;
        break;
    case W_REST:
        snprintf(bufs[n], 160, "RACING WHEEL SETUP  (2/5)"); out[n] = bufs[n]; n++;
        snprintf(bufs[n], 160, "Leave the wheel centred and both pedals up, then press Enter."); out[n] = bufs[n]; n++;
        break;
    case W_GAS:
        snprintf(bufs[n], 160, "RACING WHEEL SETUP  (3/5)"); out[n] = bufs[n]; n++;
        snprintf(bufs[n], 160, "Hold the GAS pedal all the way down and press Enter."); out[n] = bufs[n]; n++;
        snprintf(bufs[n], 160, "(Esc if you have no pedals)"); out[n] = bufs[n]; n++;
        break;
    case W_BRAKE:
        snprintf(bufs[n], 160, "RACING WHEEL SETUP  (4/5)"); out[n] = bufs[n]; n++;
        snprintf(bufs[n], 160, "Release the gas. Hold the BRAKE pedal down and press Enter."); out[n] = bufs[n]; n++;
        snprintf(bufs[n], 160, "(Esc to skip the brake)"); out[n] = bufs[n]; n++;
        break;
    case W_START:
        snprintf(bufs[n], 160, "RACING WHEEL SETUP  (5/5)"); out[n] = bufs[n]; n++;
        snprintf(bufs[n], 160, "Press the wheel button you want for START  (Esc to skip)"); out[n] = bufs[n]; n++;
        break;
    case W_COIN:
        snprintf(bufs[n], 160, "RACING WHEEL SETUP  (5/5)"); out[n] = bufs[n]; n++;
        snprintf(bufs[n], 160, "Press the wheel button you want for COIN  (Esc to skip)"); out[n] = bufs[n]; n++;
        break;
    case W_DONE:
        if (pick_dev < 0 && !dcfg.wheel_guid[0]) { snprintf(bufs[n], 160, "No wheel or joystick was found."); out[n] = bufs[n]; n++; break; }
        snprintf(bufs[n], 160, "Wheel ready: %s", dcfg.wheel_name); out[n] = bufs[n]; n++;
        snprintf(bufs[n], 160, "Wheel axis %d, gas axis %d, brake axis %d", dcfg.wheel_axis, dcfg.gas_axis, dcfg.brake_axis); out[n] = bufs[n]; n++;
        snprintf(bufs[n], 160, "Change \"Wheel sensitivity\" in F1 if the car turns too much or too little."); out[n] = bufs[n]; n++;
        break;
    }
    if (status[0] && wstep != W_DONE && strstr(status, "No ") == status) { out[n] = status; n++; }
    return n;
}

/* live values for the overlay while setting up */
void wiz_live(char *buf, size_t n)
{
    buf[0] = 0;
    if (wstep == W_OFF || wstep == W_DONE) return;
    int d = pick_dev >= 0 ? pick_dev : 0;
    if (!nwjoy || !wjoy[d]) return;
    size_t o = 0;
    o += snprintf(buf + o, n - o, "%s: ", SDL_JoystickName(wjoy[d]) ? SDL_JoystickName(wjoy[d]) : "device");
    for (int a = 0; a < naxes(d) && a < 6 && o < n; a++) o += snprintf(buf + o, n - o, "a%d=%+6d ", a, SDL_JoystickGetAxis(wjoy[d], a));
}

void wiz_clear(void)
{
    dcfg.wheel_guid[0] = 0; dcfg.wheel_name[0] = 0; dcfg.wheel_axis = dcfg.gas_axis = dcfg.brake_axis = -1;
    dcfg.wheel_start_btn = dcfg.wheel_coin_btn = -1;
    if (wheel) { SDL_JoystickClose(wheel); wheel = NULL; }
    dev_init();
}

/* ---------------- settings ---------------- */
void dev_load_kv(const char *k, const char *v)
{
#define I(name) if (!strcmp(k, #name)) dcfg.name = atoi(v);
#define D(name) if (!strcmp(k, #name)) dcfg.name = atof(v);
    I(aim_mode) D(aim_speed) D(stick_deadzone) D(wheel_sens)
    I(wheel_axis) I(wheel_min) I(wheel_max) I(wheel_center)
    I(gas_axis) I(gas_rest) I(gas_full) I(brake_axis) I(brake_rest) I(brake_full)
    I(wheel_start_btn) I(wheel_coin_btn) I(rumble) I(wheel_ffb)
    for (int a = 0; a < PA_COUNT; a++) {
        char key[32]; snprintf(key, sizeof key, "pad_%s", pad_action_names[a]);
        for (char *q = key; *q; q++) *q = (char)tolower((unsigned char)*q);
        if (!strcmp(k, key)) { int x = -1, y = -1, z = -1; if (sscanf(v, "%d,%d,%d", &x, &y, &z) >= 1) { dcfg.pad_map[a][0] = x; dcfg.pad_map[a][1] = y; dcfg.pad_map[a][2] = z; } }
    }
#undef I
#undef D
    if (!strcmp(k, "wheel_guid")) snprintf(dcfg.wheel_guid, sizeof dcfg.wheel_guid, "%s", v);
    if (!strcmp(k, "wheel_name")) snprintf(dcfg.wheel_name, sizeof dcfg.wheel_name, "%s", v);
}

void dev_save(FILE *f)
{
    fprintf(f, "[controllers]\n; aim_mode: 0 = right stick moves the crosshair, 1 = stick position is the crosshair position\n");
    fprintf(f, "aim_mode=%d\naim_speed=%.2f\nstick_deadzone=%.2f\n", dcfg.aim_mode, dcfg.aim_speed, dcfg.stick_deadzone);
    fprintf(f, "; rumble: 0 off, 1 light, 2 strong.  pad_*: up to three inputs each, SDL button numbers, 100 = left trigger, 101 = right trigger, -1 = none\n");
    fprintf(f, "rumble=%d\n", dcfg.rumble);
    for (int a = 0; a < PA_COUNT; a++) {
        char key[32]; snprintf(key, sizeof key, "pad_%s", pad_action_names[a]);
        for (char *q = key; *q; q++) *q = (char)tolower((unsigned char)*q);
        fprintf(f, "%s=%d,%d,%d\n", key, dcfg.pad_map[a][0], dcfg.pad_map[a][1], dcfg.pad_map[a][2]);
    }
    fprintf(f, "[wheel]\n; set up from F1 > Set up racing wheel\nwheel_guid=%s\nwheel_name=%s\nwheel_sens=%.2f\n", dcfg.wheel_guid, dcfg.wheel_name, dcfg.wheel_sens);
    fprintf(f, "wheel_axis=%d\nwheel_min=%d\nwheel_max=%d\nwheel_center=%d\n", dcfg.wheel_axis, dcfg.wheel_min, dcfg.wheel_max, dcfg.wheel_center);
    fprintf(f, "gas_axis=%d\ngas_rest=%d\ngas_full=%d\nbrake_axis=%d\nbrake_rest=%d\nbrake_full=%d\n",
            dcfg.gas_axis, dcfg.gas_rest, dcfg.gas_full, dcfg.brake_axis, dcfg.brake_rest, dcfg.brake_full);
    fprintf(f, "wheel_start_btn=%d\nwheel_coin_btn=%d\n; wheel_ffb: force feedback strength 0-3\nwheel_ffb=%d\n", dcfg.wheel_start_btn, dcfg.wheel_coin_btn, dcfg.wheel_ffb);
}
