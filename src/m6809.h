#ifndef M6809_H
#define M6809_H
#include "lw.h"

typedef struct m6809 {
    u16 pc, x, y, u, s;
    u8 a, b, dp, cc;
    bool irq_line, firq_line, nmi_pending, nmi_armed;
    bool cwai, sync;
    int icount;
    void *user;
    u8 (*rd)(void *user, u16 a);
    void (*wr)(void *user, u16 a, u8 v);
    void (*irq_ack)(void *user);
    void (*firq_ack)(void *user);
} m6809;

void m6809_reset(m6809 *c);
int  m6809_run(m6809 *c, int cycles);

#endif
