/* Dispatcher for the statically recompiled 68000 code (build/gen/rc_*.c, made by
 * tools/recomp68k.py from the user's ROM).  It mirrors Musashi's m68k_execute loop
 * exactly: interrupts are checked at the start of a time slice, then instructions run
 * until the slice's cycles are used up.  Recompiled code runs whenever the program
 * counter is at a known instruction; any other address is interpreted, so the game
 * never stops on code the recompiler did not see.  Those addresses are recorded. */
#include "lw.h"
#include "m68k.h"
#include "m68kcpu.h"
#include "m68kops.h"
#include <stdio.h>
#include <string.h>

int lw_interp_execute(int cycles);
extern int m68ki_initial_cycles;

#ifdef LW_RECOMP
extern int (*const lw_rc_master_chunks[0x40000 >> 12])(void);
extern int (*const lw_rc_slave_chunks[0x40000 >> 12])(void);
#endif

int lw_recomp_enabled = 1;

/* Wait loops the recompiler marked (tools/recomp68k.py IDLE): skip whole rounds at once, leaving every register, flag
   and RAM word as the rounds would have. Exact because only an interrupt or the other CPU ends them, and neither can
   happen inside a slice. */
int lw_idle_on = 3;
u16 lw_key_noise(void);
void lw_idle(int cpu, unsigned pc)
{
#ifdef LW_IDLE_SKIP
    if (!lw_idle_on || CPU_INT_LEVEL > FLAG_INT_MASK) return;
    lw_machine *m = g_lw; int left = GET_CYCLES();
    if (lw_game == GAME_SGUNNER2 || lw_game == GAME_SGUNNER) {
        u16 *v = m->v.c123_vram;
        if (cpu == 0 && pc == 0x1288 && (lw_idle_on & 1)) {          /* read the key chip, count, until the frame interrupt sets $409000 */
            if (v[0x9000 >> 1]) return;
            int k = (left - 1) / 62; if (k <= 0) return;
            u16 r = 0; for (int i = 0; i < k; i++) r = lw_key_noise();
            REG_D[0] = (REG_D[0] & 0xffff0000u) | r;
            u16 c = v[0xd634 >> 1] += (u16)k; FLAG_X = c ? 0 : XFLAG_SET;
            USE_CYCLES(k * 62);
        } else if (cpu == 1 && pc == 0x1082 && (lw_idle_on & 2)) {   /* step a random number ($409006 = 5x + 1), count, until $409002 is set */
            if (v[0x9002 >> 1]) return;
            int k = (left - 1) / 140; if (k <= 0) return;
            u16 x = v[0x9006 >> 1]; for (int i = 0; i < k; i++) x = (u16)(x * 5 + 1);
            v[0x9006 >> 1] = x; REG_D[0] = (REG_D[0] & 0xffff0000u) | x;
            u16 c = v[0xd636 >> 1] += (u16)k; FLAG_X = c ? 0 : XFLAG_SET;
            m68ki_write_32(REG_A[7] - 4, 0x1086);
            USE_CYCLES(k * 140);
        }
    }
    if (lw_game == GAME_SGUNNER) {      /* both CPUs: jsr to x = 5x + 1 in the C123 RAM, nop, tst.w $100000, bne: 124 cycles */
        unsigned head = cpu ? 0x108a : 0x33c8, at = cpu ? 0x9004 >> 1 : 0x9002 >> 1;
        if (pc != head || !(lw_idle_on & (1 << cpu)) || !m68ki_read_16(0x100000)) return;
        int k = (left - 1) / 124; if (k <= 0) return;
        u16 *v = m->v.c123_vram, x = v[at]; for (int i = 0; i < k; i++) x = (u16)(x * 5 + 1);
        v[at] = x; REG_D[0] = (REG_D[0] & 0xffff0000u) | x; FLAG_X = x ? 0 : XFLAG_SET;
        m68ki_write_32(REG_A[7] - 4, head + 4);
        USE_CYCLES(k * 124);
    }
    if (lw_game == GAME_BURNFORC) {     /* master tst.w $100000 / slave move.w $100000,d0, then bne: 26 cycles a round */
        if (pc != (cpu ? 0x148eu : 0x3cb0u) || !(lw_idle_on & (1 << cpu)) || !m68ki_read_16(0x100000)) return;
        int k = (left - 1) / 26; if (k <= 0) return;
        USE_CYCLES(k * 26);
    }
#else
    (void)cpu; (void)pc;
#endif
}
u64 lw_recomp_interp_count[2];
static u8 miss_seen[2][0x40000 / 2];
static u32 miss_list[2][4096];
static int miss_n[2];

int lw_recomp_available(void)
{
#ifdef LW_RECOMP
    return 1;
#else
    return 0;
#endif
}

static void note_miss(int cpu, u32 pc)
{
    lw_recomp_interp_count[cpu]++;
    if (pc < 0x40000 && !miss_seen[cpu][pc >> 1]) {
        miss_seen[cpu][pc >> 1] = 1;
        if (miss_n[cpu] < 4096) miss_list[cpu][miss_n[cpu]++] = pc;
    }
}

/* addresses that had to be interpreted (for re-running the recompiler) */
int lw_recomp_misses(int cpu, const u32 **list) { *list = miss_list[cpu]; return miss_n[cpu]; }

/* Lucky & Wild's waiting loops, skipped at the start of a slice */
static int lw_skip(int cpu, int num_cycles)
{
#ifdef LW_IDLE_SKIP
    /* Skip whole periods of the two wait loops. Exact: nothing but an interrupt or the other
       CPU can end them, neither happens inside a slice, and the state repeats every period. */
    if (lw_game == GAME_LUCKYWLD && !CPU_STOPPED && CPU_INT_LEVEL <= FLAG_INT_MASK) {
        uint pc0 = REG_PC;
        if (cpu == 0 && pc0 == 0x41f4 && REG_A[6] == 0x108000 && !(g_lw->ram_master[0x7010] | g_lw->ram_master[0x7011])) {
            num_cycles = (num_cycles - 1) % 22 + 1;
        } else if (cpu == 1 && (pc0 == 0x12fa || pc0 == 0x1300 || pc0 == 0x1306 || pc0 == 0x130a || pc0 == 0x1310) &&
                   !g_lw->v.c123_vram[0x9010 >> 1] && !g_lw->v.c123_vram[0xd404 >> 1]) {
            int k = (num_cycles - 1) / 70, d = REG_D[0] & 0xffff;   /* D0 counts the rounds down */
            if (k > d - 2) k = d - 2;
            if (k > 0) { REG_D[0] = (REG_D[0] & 0xffff0000u) | (u16)(d - k); num_cycles -= k * 70; }
        }
    }
#else
    (void)cpu;
#endif
    return num_cycles;
}

int lw_recomp_execute(int cpu, int num_cycles)
{
#if !defined(LW_RECOMP) && defined(LW_IDLE_SKIP)
    /* interpreter only: Musashi's loop, with the same waiting-loop skips as the recompiled code */
    uint h0 = ~0u;
    if (lw_game == GAME_SGUNNER) h0 = cpu ? 0x108a : 0x33c8;
    else if (lw_game == GAME_SGUNNER2) h0 = cpu ? 0x1082 : 0x1288;
    else if (lw_game == GAME_BURNFORC) h0 = cpu ? 0x148e : 0x3cb0;
    if (RESET_CYCLES) { int rc = RESET_CYCLES; RESET_CYCLES = 0; num_cycles -= rc; if (num_cycles <= 0) return rc; }
    num_cycles = lw_skip(cpu, num_cycles);
    SET_CYCLES(num_cycles);
    m68ki_initial_cycles = num_cycles;
    m68ki_check_interrupts();
    if (!CPU_STOPPED) {
        do {
            if (REG_PC == h0) lw_idle(cpu, h0);
            REG_PPC = REG_PC;
            REG_IR = m68ki_read_imm_16();
            m68ki_instruction_jump_table[REG_IR]();
            USE_CYCLES(CYC_INSTRUCTION[REG_IR]);
        } while (GET_CYCLES() > 0);
        REG_PPC = REG_PC;
    } else
        SET_CYCLES(0);
    return m68ki_initial_cycles - GET_CYCLES();
#elif !defined(LW_RECOMP)
    (void)cpu;
    return lw_interp_execute(num_cycles);
#else
    if (!lw_recomp_enabled) return lw_interp_execute(num_cycles);
    int (*const *tab)(void) = cpu ? lw_rc_slave_chunks : lw_rc_master_chunks;

    if (RESET_CYCLES) {
        int rc = RESET_CYCLES;
        RESET_CYCLES = 0;
        num_cycles -= rc;
        if (num_cycles <= 0) return rc;
    }
    num_cycles = lw_skip(cpu, num_cycles);
    SET_CYCLES(num_cycles);
    m68ki_initial_cycles = num_cycles;
    m68ki_check_interrupts();
    if (!CPU_STOPPED) {
        do {
            uint pc = REG_PC;
            int (*fn)(void) = pc < 0x40000 ? tab[pc >> 12] : NULL;
            int before = GET_CYCLES();
            if (fn) fn();
            if (!fn || (REG_PC == pc && GET_CYCLES() == before)) {
                /* not recompiled: one instruction exactly as m68k_execute does it */
                note_miss(cpu, pc);
                REG_PPC = REG_PC;
                REG_IR = m68ki_read_imm_16();
                m68ki_instruction_jump_table[REG_IR]();
                USE_CYCLES(CYC_INSTRUCTION[REG_IR]);
            }
        } while (GET_CYCLES() > 0);
        REG_PPC = REG_PC;
    } else
        SET_CYCLES(0);
    return m68ki_initial_cycles - GET_CYCLES();
#endif
}
