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

int lw_recomp_execute(int cpu, int num_cycles)
{
#ifndef LW_RECOMP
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
