/* 68000 execution through the Musashi core (MIT licence, Karl Stenerud).
 * Two CPUs share the single Musashi instance through context switching.
 * The static recompiler (tools/recomp68k.py -> build/gen/*.c) hooks in here:
 * when a recompiled block exists for the current PC it is run instead of
 * the interpreter, see cpu68k_recomp.c.
 */
#include "lw.h"
#include "m68k.h"
#include "m68kcpu.h"
#include <stdlib.h>
#include <string.h>

u16 lw_m68k_read16(int cpu, u32 a);
u8  lw_m68k_read8(int cpu, u32 a);
void lw_m68k_write16(int cpu, u32 a, u16 d);
void lw_m68k_write8(int cpu, u32 a, u8 d);
void lw_irq_acked(int cpu, int level);
int  lw_irq_level(int cpu);

static int running = -1;     /* cpu whose context is live in Musashi, -1 none */
static int loaded = -1;

#ifdef LW_FAST_FETCH
const unsigned char *lw_fetch_base; static u8 *fr; static u32 frn;      /* the live CPU's program ROM, work RAM and its size */
#endif
static void ctx_switch(int cpu)
{
    if (loaded == cpu) return;
    if (loaded >= 0) m68k_get_context(g_lw->m68k_ctx[loaded]);
    m68k_set_context(g_lw->m68k_ctx[cpu]);
    loaded = cpu;
#ifdef LW_FAST_FETCH
    lw_fetch_base = cpu ? g_lw->rom->slave : g_lw->rom->master; fr = cpu ? g_lw->ram_slave : g_lw->ram_master; frn = cpu ? 0x40000 : 0x10000;
#endif
}

#ifdef LW_FAST_FETCH
#define FASTR(n, e) { u32 o = (a & 0xffffff) - 0x100000; if (o < frn - (n)) { const u8 *q = fr + o; return e; } }
#define FASTW(n, e) { u32 o = (a & 0xffffff) - 0x100000; if (o < frn - (n)) { u8 *q = fr + o; e; return; } }
#else
#define FASTR(n, e)
#define FASTW(n, e)
#endif
unsigned int m68k_read_memory_8(unsigned int a)  { FASTR(0, q[0]) return lw_m68k_read8(running < 0 ? loaded : running, a); }
unsigned int m68k_read_memory_16(unsigned int a) { a &= ~1u; FASTR(1, (u32)q[0] << 8 | q[1]) return lw_m68k_read16(running < 0 ? loaded : running, a); }
unsigned int m68k_read_memory_32(unsigned int a)
{
    a &= ~1u; FASTR(3, (u32)q[0] << 24 | (u32)q[1] << 16 | (u32)q[2] << 8 | q[3])
    int c = running < 0 ? loaded : running;
    return ((u32)lw_m68k_read16(c, a) << 16) | lw_m68k_read16(c, a + 2);
}
void m68k_write_memory_8(unsigned int a, unsigned int d)  { FASTW(0, q[0] = (u8)d) lw_m68k_write8(running < 0 ? loaded : running, a, (u8)d); }
void m68k_write_memory_16(unsigned int a, unsigned int d) { a &= ~1u; FASTW(1, (q[0] = (u8)(d >> 8), q[1] = (u8)d)) lw_m68k_write16(running < 0 ? loaded : running, a, (u16)d); }
void m68k_write_memory_32(unsigned int a, unsigned int d)
{
    a &= ~1u; FASTW(3, (q[0] = (u8)(d >> 24), q[1] = (u8)(d >> 16), q[2] = (u8)(d >> 8), q[3] = (u8)d))
    int c = running < 0 ? loaded : running;
    lw_m68k_write16(c, a, (u16)(d >> 16));
    lw_m68k_write16(c, a + 2, (u16)d);
}
unsigned int m68k_read_disassembler_8(unsigned int a)  { return m68k_read_memory_8(a); }
unsigned int m68k_read_disassembler_16(unsigned int a) { return m68k_read_memory_16(a); }
unsigned int m68k_read_disassembler_32(unsigned int a) { return m68k_read_memory_32(a); }

int lw_m68k_int_ack(int level)
{
    int c = running < 0 ? loaded : running;
    lw_irq_acked(c, level);
    CPU_INT_LEVEL = (u32)lw_irq_level(c) << 8;
    return M68K_INT_ACK_AUTOVECTOR;
}

void lw_cpu68k_irq_changed(int cpu)
{
    if (cpu == running) {
        m68k_set_irq((unsigned)lw_irq_level(cpu));
    }
}

void lw_cpu68k_init(void)
{
    m68k_init();
    m68k_set_cpu_type(M68K_CPU_TYPE_68000);
    for (int i = 0; i < 2; i++) {
        g_lw->m68k_ctx[i] = calloc(1, m68k_context_size());
        m68k_get_context(g_lw->m68k_ctx[i]);
    }
    loaded = -1;
}

void lw_cpu68k_reset(int cpu)
{
    int prev_running = running;
    int prev_loaded = loaded;
    ctx_switch(cpu);
    running = cpu;
    m68k_pulse_reset();
    running = prev_running;
    if (prev_running >= 0 && prev_running != cpu) ctx_switch(prev_running);
    else if (prev_loaded >= 0 && prev_running < 0) { /* leave the reset cpu loaded */ }
}

extern int lw_recomp_execute(int cpu, int cycles);   /* cpu68k_recomp.c */

int lw_cpu68k_run(int cpu, int cycles)
{
    ctx_switch(cpu);
    running = cpu;
    g_lw->cur_cpu = cpu;
    m68k_set_irq((unsigned)lw_irq_level(cpu));
    g_lw->end_slice_req = false;
    int done = lw_recomp_execute(cpu, cycles);
    running = -1;
    return done;
}

u32 lw_cpu68k_pc(int cpu)
{
    ctx_switch(cpu);
    return m68k_get_reg(NULL, M68K_REG_PC);
}

/* plain interpreter path, used when no recompiled code covers the PC */
int lw_interp_execute(int cycles)
{
    return m68k_execute(cycles);
}

void lw_cpu68k_yield(void)
{
    if (running >= 0) m68k_end_timeslice();
}

#include <stdio.h>
void lw_cpu68k_dump(int cpu)
{
    ctx_switch(cpu);
    printf("cpu%d PC=%06x SR=%04x D0-7:", cpu, m68k_get_reg(NULL, M68K_REG_PC), m68k_get_reg(NULL, M68K_REG_SR));
    for (int i = 0; i < 8; i++) printf(" %08x", m68k_get_reg(NULL, M68K_REG_D0 + i));
    printf("\n      A0-7:");
    for (int i = 0; i < 8; i++) printf(" %08x", m68k_get_reg(NULL, M68K_REG_A0 + i));
    printf("\n");
}

/* PC, SR and a checksum of D0-D7/A0-A7 for state comparisons */
void lw_cpu68k_regs(int cpu, u32 *out)
{
    ctx_switch(cpu);
    out[0] = m68k_get_reg(NULL, M68K_REG_PC);
    u32 h = m68k_get_reg(NULL, M68K_REG_SR);
    for (int i = 0; i < 16; i++) h = h * 31 + m68k_get_reg(NULL, M68K_REG_D0 + i);
    out[1] = h;
    out[2] = 0;
}

/* save states: the register file part of each Musashi context (the tail of the
   struct holds host pointers, which are never saved) */
#include <stddef.h>
void lw_cpu68k_state(lw_ser *s)
{
    if (loaded >= 0) m68k_get_context(g_lw->m68k_ctx[loaded]);
    size_t n = offsetof(m68ki_cpu_core, cyc_instruction);
    for (int c = 0; c < 2; c++) lw_ser_bytes(s, g_lw->m68k_ctx[c], n);
    if (!s->saving && loaded >= 0) m68k_set_context(g_lw->m68k_ctx[loaded]);
}
