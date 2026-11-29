#include "hal/arch/vsf_arch.h"

vsf_gint_state_t vsf_set_interrupt(vsf_gint_state_t level)
{
    return level;
}

vsf_gint_state_t vsf_disable_interrupt(void)
{
    return true;
}

int_fast8_t vsf_ffz32(uint_fast32_t value)
{
    for (int_fast8_t i = 0; i < 32; i++) {
        if ((value & ((uint_fast32_t)1 << i)) == 0) {
            return i;
        }
    }
    return -1;
}
