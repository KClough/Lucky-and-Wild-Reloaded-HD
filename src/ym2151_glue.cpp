// YM2151 through ymfm (BSD-3-Clause, Aaron Giles)
#include "ymfm_opm.h"
#include <cstdint>
#include <vector>
#include <cstring>
extern "C" {
#include "lw.h"
}

namespace {
class lw_ym_interface : public ymfm::ymfm_interface {
public:
    // timers are not wired to an interrupt on Namco System 2; keep their status bits honest anyway
    void ymfm_set_timer(uint32_t tnum, int32_t duration_in_clocks) override {
        timer[tnum] = duration_in_clocks;
    }
    int32_t timer[2] = { -1, -1 };
    void expire(int t) { m_engine->engine_timer_expired(t); }
};
lw_ym_interface g_if;
ymfm::ym2151 *g_chip;
}

extern "C" {

void lw_ym_init(void)
{
    if (!g_chip) g_chip = new ymfm::ym2151(g_if);
    g_chip->reset();
}

void lw_ym_write(int offset, uint8_t data) { g_chip->write(offset & 1, data); }
uint8_t lw_ym_read(int offset) { return g_chip->read(offset & 1); }

/* one output sample at clock/64 (55.93 kHz) */
void lw_ym_generate(int32_t *l, int32_t *r)
{
    ymfm::ym2151::output_data out;
    g_chip->generate(&out, 1);
    *l = out.data[0];
    *r = out.data[1];
    // advance timers by one sample (64 clocks)
    for (int t = 0; t < 2; t++) {
        if (g_if.timer[t] > 0) {
            g_if.timer[t] -= 64;
            if (g_if.timer[t] <= 0) { g_if.timer[t] = -1; g_if.expire(t); }
        }
    }
}


void lw_ym_state(lw_ser *s)
{
    std::vector<uint8_t> buf;
    uint32_t n = 0;
    if (s->saving) {
        ymfm::ymfm_saved_state st(buf, true);
        g_chip->save_restore(st);
        n = (uint32_t)buf.size();
    }
    LW_SER(s, n);
    if (!s->saving) buf.resize(n);
    if (n) lw_ser_bytes(s, buf.data(), n);
    LW_SER(s, g_if.timer);
    if (!s->saving && !s->error) {
        ymfm::ymfm_saved_state st(buf, false);
        g_chip->save_restore(st);
    }
}

}
