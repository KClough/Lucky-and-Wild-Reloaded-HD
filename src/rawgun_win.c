/* Two-gun support for Windows: Sinden guns (and other absolute pointing devices) are
 * read separately through Raw Input, so each gun gets its own crosshair. */
#ifdef _WIN32
#include <windows.h>
#include <stdbool.h>
#include <string.h>

#define MAX_DEV 8
typedef struct { HANDLE h; int x, y; bool trig; bool absolute; } rawdev;
static rawdev devs[MAX_DEV];
static int ndevs;
static HANDLE assigned[2];

static rawdev *dev_for(HANDLE h)
{
    for (int i = 0; i < ndevs; i++) if (devs[i].h == h) return &devs[i];
    if (ndevs == MAX_DEV) return NULL;
    memset(&devs[ndevs], 0, sizeof devs[ndevs]);
    devs[ndevs].h = h;
    return &devs[ndevs++];
}

void rawgun_init(void *hwnd)
{
    RAWINPUTDEVICE rid;
    rid.usUsagePage = 0x01; rid.usUsage = 0x02; rid.dwFlags = RIDEV_INPUTSINK; rid.hwndTarget = (HWND)hwnd;
    RegisterRawInputDevices(&rid, 1, sizeof rid);
}

void rawgun_message(void *hwnd, unsigned msg, unsigned long long wp, long long lp)
{
    (void)hwnd; (void)msg; (void)wp;
    RAWINPUT ri; UINT sz = sizeof ri;
    if (GetRawInputData((HRAWINPUT)lp, RID_INPUT, &ri, &sz, sizeof(RAWINPUTHEADER)) == (UINT)-1) return;
    if (ri.header.dwType != RIM_TYPEMOUSE) return;
    rawdev *d = dev_for(ri.header.hDevice);
    if (!d) return;
    RAWMOUSE *m = &ri.data.mouse;
    if (m->usFlags & MOUSE_MOVE_ABSOLUTE) {
        d->absolute = true;
        int left, top, w, hgt;
        if (m->usFlags & MOUSE_VIRTUAL_DESKTOP) {
            left = GetSystemMetrics(SM_XVIRTUALSCREEN); top = GetSystemMetrics(SM_YVIRTUALSCREEN);
            w = GetSystemMetrics(SM_CXVIRTUALSCREEN); hgt = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        } else { left = 0; top = 0; w = GetSystemMetrics(SM_CXSCREEN); hgt = GetSystemMetrics(SM_CYSCREEN); }
        d->x = left + (int)((long long)m->lLastX * w / 65536);
        d->y = top + (int)((long long)m->lLastY * hgt / 65536);
    }
    USHORT bf = m->usButtonFlags;
    if (bf & RI_MOUSE_LEFT_BUTTON_DOWN) {
        d->trig = true;
        if (d->absolute && assigned[0] != d->h && assigned[1] != d->h) {
            if (!assigned[0]) assigned[0] = d->h; else if (!assigned[1]) assigned[1] = d->h;
        }
    }
    if (bf & RI_MOUSE_LEFT_BUTTON_UP) d->trig = false;
}

int rawgun_get(int player, int *sx, int *sy, bool *trigger)
{
    if (!assigned[player]) return 0;
    for (int i = 0; i < ndevs; i++) if (devs[i].h == assigned[player]) {
        *sx = devs[i].x; *sy = devs[i].y; *trigger = devs[i].trig; return 1;
    }
    return 0;
}

void rawgun_reset_assignments(void) { assigned[0] = assigned[1] = NULL; }
int rawgun_count(void) { int n = 0; for (int i = 0; i < ndevs; i++) if (devs[i].absolute) n++; return n; }
#endif
