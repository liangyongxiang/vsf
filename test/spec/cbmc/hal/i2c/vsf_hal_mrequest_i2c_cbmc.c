/* Direct-link CBMC proof for real VSF HAL mrequest_i2c wrapper:
 *   - hal/driver/common/i2c/mrequest_i2c.c
 *   - hal/driver/common/i2c/i2c_common.c
 *
 * Verifies vsf_mrequest_i2c_enable / vsf_mrequest_i2c_disable preserve the
 * exact fsm_rt_t status ({fsm_rt_err, fsm_rt_cpl, fsm_rt_on_going}) rather than
 * collapsing error/on_going into boolean 1, and only clear busy/pending
 * state and internal IRQs when disable completes with fsm_rt_cpl. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VSF_I2C_CFG_FUNCTION_RENAME DISABLED
#define __VSF_I2C_MERGER_REQUEST_CLASS_IMPLEMENT
#include "hal/vsf_hal.h"
#include "hal/driver/common/i2c/mrequest_i2c.h"

typedef struct mock_hw_i2c_t {
    vsf_i2c_t use_as__vsf_i2c_t;
    vsf_i2c_cfg_t cfg;
    vsf_i2c_irq_mask_t irq_en;
    bool req_active;
    fsm_rt_t next_enable_rt;
    fsm_rt_t next_disable_rt;
    vsf_err_t next_req_err;
} mock_hw_i2c_t;

static uint8_t __nondet_u8(void)
{
    uint8_t v;
    __CPROVER_havoc_object(&v);
    return v;
}

static fsm_rt_t __nondet_fsm_rt(void)
{
    uint8_t sel = __nondet_u8();
    __CPROVER_assume(sel <= 2u);
    if (sel == 0u) {
        return fsm_rt_err;
    }
    if (sel == 1u) {
        return fsm_rt_cpl;
    }
    return fsm_rt_on_going;
}

static vsf_err_t __hw_i2c_init(vsf_i2c_t *p, vsf_i2c_cfg_t *cfg)
{
    mock_hw_i2c_t *m = (mock_hw_i2c_t *)p;
    m->cfg = *cfg;
    m->irq_en = 0;
    m->req_active = false;
    return VSF_ERR_NONE;
}

static void __hw_i2c_fini(vsf_i2c_t *p)
{
    mock_hw_i2c_t *m = (mock_hw_i2c_t *)p;
    m->req_active = false;
    m->irq_en = 0;
}

static vsf_err_t __hw_i2c_get_cfg(vsf_i2c_t *p, vsf_i2c_cfg_t *cfg)
{
    *cfg = ((mock_hw_i2c_t *)p)->cfg;
    return VSF_ERR_NONE;
}

static fsm_rt_t __hw_i2c_enable(vsf_i2c_t *p)
{
    return ((mock_hw_i2c_t *)p)->next_enable_rt;
}

static fsm_rt_t __hw_i2c_disable(vsf_i2c_t *p)
{
    return ((mock_hw_i2c_t *)p)->next_disable_rt;
}

static void __hw_i2c_irq_enable(vsf_i2c_t *p, vsf_i2c_irq_mask_t mask)
{
    ((mock_hw_i2c_t *)p)->irq_en |= mask;
}

static void __hw_i2c_irq_disable(vsf_i2c_t *p, vsf_i2c_irq_mask_t mask)
{
    ((mock_hw_i2c_t *)p)->irq_en &= ~mask;
}

static vsf_i2c_status_t __hw_i2c_status(vsf_i2c_t *p)
{
    vsf_i2c_status_t st = { 0 };
    st.use_as__vsf_peripheral_status_t.is_busy = ((mock_hw_i2c_t *)p)->req_active;
    return st;
}

static vsf_i2c_capability_t __hw_i2c_cap(vsf_i2c_t *p)
{
    (void)p;
    vsf_i2c_capability_t cap = { 0 };
    return cap;
}

static vsf_err_t __hw_i2c_master_req(vsf_i2c_t *p, uint16_t addr, vsf_i2c_cmd_t cmd,
                                     uint_fast16_t cnt, uint8_t *buf)
{
    (void)addr;
    (void)cmd;
    (void)cnt;
    (void)buf;
    mock_hw_i2c_t *m = (mock_hw_i2c_t *)p;
    if (m->next_req_err != VSF_ERR_NONE) {
        return m->next_req_err;
    }
    m->req_active = true;
    return VSF_ERR_NONE;
}

static const vsf_i2c_op_t __hw_i2c_op = {
    .init = __hw_i2c_init,
    .fini = __hw_i2c_fini,
    .get_configuration = __hw_i2c_get_cfg,
    .enable = __hw_i2c_enable,
    .disable = __hw_i2c_disable,
    .irq_enable = __hw_i2c_irq_enable,
    .irq_disable = __hw_i2c_irq_disable,
    .status = __hw_i2c_status,
    .capability = __hw_i2c_cap,
    .master_request = __hw_i2c_master_req,
};

static uint32_t __user_isr_cnt = 0u;
static void __user_isr_cb(void *target, vsf_i2c_t *i2c_ptr, vsf_i2c_irq_mask_t mask)
{
    (void)target;
    (void)i2c_ptr;
    (void)mask;
    __user_isr_cnt++;
}

int main(void)
{
    mock_hw_i2c_t hw = { .use_as__vsf_i2c_t.op = &__hw_i2c_op };
    vsf_mrequest_i2c_t mreq = {
        .use_as__vsf_i2c_t.op = &vsf_mrequest_i2c_op,
        .i2c_ptr = &hw.use_as__vsf_i2c_t,
    };
    vsf_i2c_cfg_t cfg = {
        .mode = VSF_I2C_MODE_MASTER,
        .clock_hz = 100000u,
        .isr = { __user_isr_cb, NULL },
    };

    __CPROVER_assert(VSF_ERR_NONE == vsf_i2c_init(&mreq.use_as__vsf_i2c_t, &cfg), "mrequest init succeeds");

    /* 1. Enable returns exact fsm_rt_t across {fsm_rt_err, fsm_rt_cpl, fsm_rt_on_going}. */
    fsm_rt_t expected_en = __nondet_fsm_rt();
    hw.next_enable_rt = expected_en;
    fsm_rt_t got_en = vsf_i2c_enable(&mreq.use_as__vsf_i2c_t);
    __CPROVER_assert(got_en == expected_en, "vsf_mrequest_i2c_enable forwards exact fsm_rt_t");

    /* 2. Start a transfer, mask MASTER_TRANSFER_COMPLETE while busy, then test disable. */
    vsf_i2c_irq_enable(&mreq.use_as__vsf_i2c_t, VSF_I2C_IRQ_MASK_MASTER_TRANSFER_COMPLETE);
    uint8_t tx_byte = 0xA5u;
    __CPROVER_assert(VSF_ERR_NONE == vsf_i2c_master_request(&mreq.use_as__vsf_i2c_t, 0x50u,
                     VSF_I2C_CMD_WRITE | VSF_I2C_CMD_START | VSF_I2C_CMD_STOP, 1u, &tx_byte),
                     "single transfer starts cleanly");
    vsf_i2c_irq_disable(&mreq.use_as__vsf_i2c_t, VSF_I2C_IRQ_MASK_MASTER_TRANSFER_COMPLETE);
    __CPROVER_assert(mreq.is_busy && ((hw.irq_en & VSF_I2C_IRQ_MASK_MASTER_TRANSFER_COMPLETE) != 0),
                     "hw cpl irq kept enabled while busy");

    fsm_rt_t expected_dis = __nondet_fsm_rt();
    hw.next_disable_rt = expected_dis;
    fsm_rt_t got_dis = vsf_i2c_disable(&mreq.use_as__vsf_i2c_t);
    __CPROVER_assert(got_dis == expected_dis, "vsf_mrequest_i2c_disable forwards exact fsm_rt_t");

    if (expected_dis == fsm_rt_cpl) {
        __CPROVER_assert(!mreq.is_busy && (mreq.request.count == 0u),
                         "disable fsm_rt_cpl clears busy and pending request");
        __CPROVER_assert((hw.irq_en & VSF_I2C_IRQ_MASK_MASTER_TRANSFER_COMPLETE) == 0,
                         "disable fsm_rt_cpl disables unmasked internal cpl irq");
    } else {
        __CPROVER_assert(mreq.is_busy && ((hw.irq_en & VSF_I2C_IRQ_MASK_MASTER_TRANSFER_COMPLETE) != 0),
                         "non-cpl disable preserves busy and internal cpl irq");
    }

    vsf_i2c_fini(&mreq.use_as__vsf_i2c_t);
    return 0;
}
