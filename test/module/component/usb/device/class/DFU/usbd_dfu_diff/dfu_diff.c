#define __VSF_USBD_CLASS_INHERIT__
#define __VSF_USBD_DFU_CLASS_IMPLEMENT

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

#include "component/usb/vsf_usb_cfg.h"
#include "component/usb/device/vsf_usbd.h"
#include "component/usb/device/class/DFU/vsf_usbd_DFU.h"

#define TEST_TRANSFER_SIZE  16
#define TEST_UPLOAD_SIZE    24
#define MAX_GEN_SLOTS       32

typedef enum {
    CB_MODE_ASYNC_ACCEPT = 0,
    CB_MODE_SYNC_OK      = 1,
    CB_MODE_REJECT       = 2,
} cb_mode_t;

typedef struct {
    int call_count;
    uint64_t async_accept_count;
    uint64_t sync_ok_count;
    uint64_t reject_count;
    uint32_t last_addr;
    uint8_t *last_buf;
    uint16_t last_size;
    cb_mode_t mode;
} cb_log_t;

static cb_log_t g_cb;

vsf_err_t vsf_usbd_dfu_download(vk_usbd_dfu_t *dfu, uint32_t addr, uint8_t *buffer, uint16_t size)
{
    g_cb.call_count++;
    g_cb.last_addr = addr;
    g_cb.last_buf = buffer;
    g_cb.last_size = size;
    if (g_cb.mode == CB_MODE_REJECT) {
        g_cb.reject_count++;
        return VSF_ERR_FAIL;
    }
    if (g_cb.mode == CB_MODE_SYNC_OK) {
        g_cb.sync_ok_count++;
        vk_usbd_dfu_downloaded(dfu, VSF_ERR_NONE);
        return VSF_ERR_NONE;
    }
    g_cb.async_accept_count++;
    return VSF_ERR_NONE;
}

vsf_gint_state_t vsf_disable_interrupt(void)
{
    return 0;
}

vsf_gint_state_t vsf_set_interrupt(vsf_gint_state_t level)
{
    return level;
}

static uint64_t last_operation;
static uint8_t retained_download[MAX_GEN_SLOTS][TEST_TRANSFER_SIZE];
static unsigned int upload_calls;

static vsf_err_t test_token_download(vk_usbd_dfu_t *dfu, uint64_t operation, uint32_t addr,
                                     const uint8_t *buffer, uint16_t size)
{
    g_cb.call_count++;
    g_cb.last_addr = addr;
    g_cb.last_size = size;
    last_operation = operation;
    uint8_t *copy = retained_download[operation % MAX_GEN_SLOTS];
    assert(size <= TEST_TRANSFER_SIZE);
    if (g_cb.mode == CB_MODE_REJECT) {
        g_cb.reject_count++;
        return VSF_ERR_FAIL;
    }
    if (g_cb.mode == CB_MODE_SYNC_OK) {
        g_cb.sync_ok_count++;
        vk_usbd_dfu_download_completed(dfu, operation, VSF_ERR_NONE);
        return VSF_ERR_NONE;
    }
    g_cb.async_accept_count++;
    memcpy(copy, buffer, size);
    return VSF_ERR_NONE;
}

static const uint8_t upload_image[TEST_UPLOAD_SIZE] = {
    0x11, 0x37, 0x23, 0x81, 0x50, 0x67, 0x42, 0x09,
    0x15, 0x23, 0x98, 0x4B, 0x51, 0x66, 0x07, 0xFF,
    0x12, 0x13, 0x15, 0x18, 0x1B, 0x1F, 0x24, 0x2A,
};

static vsf_err_t test_upload(vk_usbd_dfu_t *dfu, uint32_t offset, uint8_t *buffer,
                             uint16_t capacity, uint16_t *size)
{
    upload_calls++;
    if (offset > sizeof(upload_image)) {
        return VSF_ERR_INVALID_PARAMETER;
    }
    size_t remaining = sizeof(upload_image) - offset;
    *size = remaining < capacity ? remaining : capacity;
    memcpy(buffer, upload_image + offset, *size);
    return VSF_ERR_NONE;
}

static vsf_err_t test_upload_error(vk_usbd_dfu_t *dfu, uint32_t offset, uint8_t *buffer,
                                   uint16_t capacity, uint16_t *size)
{
    return VSF_ERR_FAIL;
}

typedef struct {
    vk_usbd_dev_t dev;
    vk_usbd_ifs_t ifs;
    vk_usbd_dfu_t dfu;
    uint8_t *buf;
} dut_t;

static void dut_setup(dut_t *d, uint8_t protocol, uint8_t attr, uint8_t poison_status)
{
    memset(d, 0, sizeof(*d));
    d->buf = (uint8_t *)malloc(TEST_TRANSFER_SIZE);
    assert(d->buf != NULL);
    memset(d->buf, 0xA5, TEST_TRANSFER_SIZE);

    d->dfu.protocol = protocol;
    d->dfu.attribute = attr;
    d->dfu.transfer_size = TEST_TRANSFER_SIZE;
    d->dfu.transfer_buffer = d->buf;
    d->dfu.upload = test_upload;
    d->dfu.status.bStatus = poison_status;

    d->ifs.class_op = &vk_usbd_dfu;
    d->ifs.class_param = &d->dfu;

    g_cb.call_count = 0;
    g_cb.mode = CB_MODE_ASYNC_ACCEPT;

    vsf_err_t err = vk_usbd_dfu.init(&d->dev, &d->ifs);
    assert(err == VSF_ERR_NONE);
}

static void dut_teardown(dut_t *d)
{
    vk_usbd_dfu.fini(&d->dev, &d->ifs);
    free(d->buf);
    d->buf = NULL;
}

typedef struct {
    vsf_err_t prep_err;
    vsf_err_t proc_err;
    uint32_t wire_size;
    uint8_t wire_data[64];
} ctrl_result_t;

static ctrl_result_t dut_ctrl_xfer(dut_t *d, uint8_t bmRequestType, uint8_t bRequest,
                                   uint16_t wValue, uint16_t wIndex, uint16_t wLength,
                                   const uint8_t *out_payload)
{
    ctrl_result_t r;
    memset(&r, 0, sizeof(r));

    struct usb_ctrlrequest_t *req = &d->dev.ctrl_handler.request;
    vk_usbd_trans_t *trans = &d->dev.ctrl_handler.trans;
    memset(req, 0, sizeof(*req));
    memset(trans, 0, sizeof(*trans));

    req->bRequestType = bmRequestType;
    req->bRequest = bRequest;
    req->wValue = wValue;
    req->wIndex = wIndex;
    req->wLength = wLength;

    r.prep_err = vk_usbd_dfu.request_prepare(&d->dev, &d->ifs);
    if (r.prep_err != VSF_ERR_NONE) {
        return r;
    }

    uint32_t xfer_len = trans->use_as__vsf_mem_t.size;
    if (xfer_len > wLength) {
        xfer_len = wLength;
    }
    r.wire_size = xfer_len;

    if ((bmRequestType & USB_DIR_MASK) == USB_DIR_OUT) {
        if (xfer_len > 0 && trans->use_as__vsf_mem_t.buffer != NULL && out_payload != NULL) {
            memcpy(trans->use_as__vsf_mem_t.buffer, out_payload, xfer_len);
        }
    } else {
        if (xfer_len > 0 && trans->use_as__vsf_mem_t.buffer != NULL) {
            uint32_t copy_n = xfer_len < sizeof(r.wire_data) ? xfer_len : (uint32_t)sizeof(r.wire_data);
            memcpy(r.wire_data, trans->use_as__vsf_mem_t.buffer, copy_n);
        }
    }

    r.proc_err = vk_usbd_dfu.request_process(&d->dev, &d->ifs);
    return r;
}

typedef enum {
    GEN_UNUSED    = 0,
    GEN_PENDING   = 1,
    GEN_COMPLETED = 2,
    GEN_FAILED    = 3,
    GEN_REJECTED  = 4,
    GEN_CANCELLED = 5,
} gen_status_t;

typedef struct {
    bool manifest_tolerant;
    bool can_dnload;
    bool can_upload;
    uint8_t bState;
    uint8_t bStatus;
    uint16_t block_idx;
    uint32_t addr;
    uint16_t cur_size;
    uint16_t upload_block_idx;
    uint32_t upload_addr;
    uint8_t op_pending;
    bool manifest_done;
    uint32_t next_gen;
    uint32_t active_op_gen;
    uint32_t in_flight_mask;
    uint8_t gen_kind[MAX_GEN_SLOTS];
    uint8_t gen_status[MAX_GEN_SLOTS];
} oracle_t;

static void oracle_cancel_active(oracle_t *o)
{
    if (o->active_op_gen > 0) {
        uint32_t slot = o->active_op_gen % MAX_GEN_SLOTS;
        o->gen_status[slot] = GEN_CANCELLED;
        o->active_op_gen = 0;
    }
    o->op_pending = 0;
}

static void oracle_clear_xfer(oracle_t *o)
{
    oracle_cancel_active(o);
    o->block_idx = 0;
    o->addr = 0;
    o->cur_size = 0;
    o->upload_block_idx = 0;
    o->upload_addr = 0;
    o->manifest_done = false;
}

static bool oracle_is_dfu(uint8_t st)
{
    return st >= DFU_dfuIDLE;
}

static void oracle_stall(oracle_t *o)
{
    if (oracle_is_dfu(o->bState)) {
        oracle_cancel_active(o);
        o->bState = DFU_dfuERROR;
        o->bStatus = DFU_errSTALLEDPKT;
        o->cur_size = 0;
        o->upload_block_idx = 0;
        o->upload_addr = 0;
        o->manifest_done = false;
    }
}

static void oracle_init(oracle_t *o, bool mt, bool cd, bool cu)
{
    memset(o, 0, sizeof(*o));
    o->manifest_tolerant = mt;
    o->can_dnload = cd;
    o->can_upload = cu;
    o->bState = DFU_dfuIDLE;
    o->bStatus = DFU_OK;
    o->next_gen = 1;
}

static void oracle_reset_keep_inflight(oracle_t *o)
{
    oracle_clear_xfer(o);
    o->bState = DFU_dfuIDLE;
    o->bStatus = DFU_OK;
}

typedef struct {
    uint64_t total_steps;
    uint64_t exact_matches;
    uint64_t div_uncategorized;
} diff_stats_t;

static bool state_fields_equal(const vk_usbd_dfu_t *dfu, const oracle_t *o)
{
    return dfu->status.bState == o->bState
        && dfu->status.bStatus == o->bStatus
        && dfu->block_idx == o->block_idx
        && dfu->addr == o->addr
        && dfu->cur_size == o->cur_size
        && dfu->upload_block_idx == o->upload_block_idx
        && dfu->upload_addr == o->upload_addr
        && dfu->download_pending == (o->op_pending != 0);
}

static void classify_getstatus_step(diff_stats_t *st, const oracle_t *pre, const oracle_t *post,
                                    const ctrl_result_t *r, const usb_dfu_status_t *wire_st,
                                    const vk_usbd_dfu_t *dfu, uint32_t seed, int step)
{
    if (r->prep_err == VSF_ERR_NONE && r->proc_err == VSF_ERR_NONE
        && r->wire_size == sizeof(usb_dfu_status_t) && wire_st->bState == post->bState
        && wire_st->bStatus == post->bStatus && state_fields_equal(dfu, post)) {
        st->exact_matches++;
        return;
    }

    st->div_uncategorized++;
    printf("[UNCATEGORIZED GETSTATUS] seed=%u step=%d pre_state=%u "
           "wire=(%u,%u) exp_wire=(%u,%u) dut=(%u,%u,%u,%u) exp=(%u,%u,%u,%u)\n",
           seed, step, pre->bState,
           wire_st->bState, wire_st->bStatus, post->bState, post->bStatus,
           dfu->status.bState, dfu->status.bStatus, dfu->block_idx, (unsigned)dfu->addr,
           post->bState, post->bStatus, post->block_idx, (unsigned)post->addr);
}

static uint32_t xorshift32(uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void test_directed_backend_outcomes(void)
{
    dut_t d;
    uint8_t payload[TEST_TRANSFER_SIZE];
    memset(payload, 0x5A, sizeof(payload));

    dut_setup(&d, USB_DFU_PROTOCOL_DFU, 0x07, DFU_OK);
    g_cb.mode = CB_MODE_REJECT;
    ctrl_result_t r = dut_ctrl_xfer(&d, USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE,
                                    USB_DFUREQ_DNLOAD, 0, 0, 8, payload);
    assert(r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
    assert(g_cb.call_count == 1);
    assert(d.dfu.status.bState == DFU_dfuERROR && d.dfu.status.bStatus == DFU_errPROG);
    assert(d.dfu.block_idx == 0 && d.dfu.addr == 0);
    dut_teardown(&d);

    dut_setup(&d, USB_DFU_PROTOCOL_DFU, 0x07, DFU_OK);
    g_cb.mode = CB_MODE_SYNC_OK;
    r = dut_ctrl_xfer(&d, USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE,
                      USB_DFUREQ_DNLOAD, 0, 0, 8, payload);
    assert(r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
    assert(g_cb.call_count == 1 && g_cb.last_size == 8 && g_cb.last_addr == 0 && g_cb.last_buf == d.buf);
    assert(d.dfu.status.bState == DFU_dfuDNLOAD_SYNC && d.dfu.block_idx == 1 && d.dfu.addr == 8);
    dut_teardown(&d);

    dut_setup(&d, USB_DFU_PROTOCOL_DFU, 0x07, DFU_OK);
    g_cb.mode = CB_MODE_ASYNC_ACCEPT;
    r = dut_ctrl_xfer(&d, USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE,
                      USB_DFUREQ_DNLOAD, 0, 0, 8, payload);
    assert(r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
    assert(g_cb.call_count == 1);
    assert(d.dfu.status.bState == DFU_dfuDNLOAD_SYNC && d.dfu.block_idx == 0 && d.dfu.addr == 0);
    printf("[DIRECTED BACKEND ASYNC_ACCEPT] conforms=1 dut_state=%u block=%u addr=%u\n",
           d.dfu.status.bState, d.dfu.block_idx, (unsigned)d.dfu.addr);
    dut_teardown(&d);
}

static void assert_wire_status(dut_t *d, uint8_t state, uint8_t status)
{
    ctrl_result_t r = dut_ctrl_xfer(d, USB_DIR_IN | USB_TYPE_CLASS | USB_RECIP_INTERFACE,
                                   USB_DFUREQ_GETSTATUS, 0, 0, sizeof(usb_dfu_status_t), NULL);
    assert(r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
    assert(r.wire_size == sizeof(usb_dfu_status_t));
    usb_dfu_status_t wire_status;
    memcpy(&wire_status, r.wire_data, sizeof(wire_status));
    assert(wire_status.bState == state && wire_status.bStatus == status);
    assert(d->dfu.status.bState == state && d->dfu.status.bStatus == status);
}

static void test_directed_manifestation(void)
{
    const uint8_t out = USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE;
    uint8_t payload[TEST_TRANSFER_SIZE] = { 0 };

    for (int tolerant = 0; tolerant <= 1; tolerant++) {
        for (int async = 0; async <= 1; async++) {
            dut_t d;
            dut_setup(&d, USB_DFU_PROTOCOL_DFU, tolerant ? 0x05 : 0x09, DFU_errUNKNOWN);
            d.dev.ctrl_handler.request.bRequestType = USB_DIR_OUT | USB_TYPE_STANDARD | USB_RECIP_INTERFACE;
            d.dev.ctrl_handler.request.bRequest = USB_REQ_SET_INTERFACE;
            d.dev.ctrl_handler.trans.use_as__vsf_mem_t.buffer = payload;
            d.dev.ctrl_handler.trans.use_as__vsf_mem_t.size = sizeof(payload);
            vk_usbd_dfu.request_prepare(&d.dev, &d.ifs);
            vk_usbd_dfu.request_process(&d.dev, &d.ifs);
            assert(d.dev.ctrl_handler.trans.use_as__vsf_mem_t.buffer == payload);
            assert(d.dev.ctrl_handler.trans.use_as__vsf_mem_t.size == sizeof(payload));
            assert(d.dfu.status.bState == DFU_dfuIDLE && d.dfu.status.bStatus == DFU_OK);

            ctrl_result_t r = dut_ctrl_xfer(&d, out, USB_DFUREQ_DNLOAD, 0, 0, sizeof(payload), payload);
            assert(r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
            assert_wire_status(&d, DFU_dfuDNBUSY, DFU_OK);
            assert_wire_status(&d, DFU_dfuDNBUSY, DFU_OK);
            vk_usbd_dfu_downloaded(&d.dfu, VSF_ERR_NONE);
            assert_wire_status(&d, DFU_dfuDNLOAD_IDLE, DFU_OK);
            assert(d.dfu.block_idx == 1 && d.dfu.addr == sizeof(payload));

            g_cb.mode = async ? CB_MODE_ASYNC_ACCEPT : CB_MODE_SYNC_OK;
            r = dut_ctrl_xfer(&d, out, USB_DFUREQ_DNLOAD, 1, 0, 0, NULL);
            assert(r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
            assert(g_cb.call_count == 2 && g_cb.last_size == 0 && g_cb.last_addr == sizeof(payload));
            if (async) {
                assert_wire_status(&d, DFU_dfuMANIFEST, DFU_OK);
                assert_wire_status(&d, DFU_dfuMANIFEST, DFU_OK);
                vk_usbd_dfu_downloaded(&d.dfu, VSF_ERR_NONE);
            }
            assert_wire_status(&d, tolerant ? DFU_dfuIDLE : DFU_dfuMANIFEST_WAIT_RESET, DFU_OK);
            assert(d.dfu.block_idx == 0 && d.dfu.addr == 0);
            dut_teardown(&d);
        }
    }
    printf("[DIRECTED WIRE STATUS] synchronous/asynchronous, tolerant/non-tolerant manifestation PASS\n");
}

static void test_directed_op_generations(void)
{
    const uint8_t out = USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE;
    const uint8_t in = USB_DIR_IN | USB_TYPE_CLASS | USB_RECIP_INTERFACE;
    uint8_t first[TEST_TRANSFER_SIZE];
    uint8_t second[TEST_TRANSFER_SIZE];
    memset(first, 0x33, sizeof(first));
    memset(second, 0x99, sizeof(second));

    for (int token_backend = 0; token_backend <= 1; token_backend++) {
        for (int reset = 0; reset <= 1; reset++) {
            dut_t d;
            dut_setup(&d, USB_DFU_PROTOCOL_DFU, 0x07, DFU_OK);
            if (token_backend) {
                d.dfu.download = test_token_download;
            }
            ctrl_result_t r = dut_ctrl_xfer(&d, out, USB_DFUREQ_DNLOAD, 0, 0, 4, first);
            assert(r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
            uint64_t old = last_operation;
            if (reset) {
                assert(vk_usbd_dfu.fini(&d.dev, &d.ifs) == VSF_ERR_NONE);
                assert(vk_usbd_dfu.init(&d.dev, &d.ifs) == VSF_ERR_NONE);
            } else {
                r = dut_ctrl_xfer(&d, out, USB_DFUREQ_ABORT, 0, 0, 0, NULL);
                assert(r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
            }

            if (!token_backend) {
                r = dut_ctrl_xfer(&d, in, USB_DFUREQ_UPLOAD, 0, 0, 8, NULL);
                assert(r.prep_err == VSF_ERR_FAIL && r.wire_size == 0);
                r = dut_ctrl_xfer(&d, out, USB_DFUREQ_CLRSTATUS, 0, 0, 0, NULL);
                assert(r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
                r = dut_ctrl_xfer(&d, out, USB_DFUREQ_DNLOAD, 0, 0, 8, second);
                assert(r.prep_err == VSF_ERR_FAIL && r.wire_size == 0 && g_cb.call_count == 1);
                assert(memcmp(d.buf, first, 4) == 0);
                r = dut_ctrl_xfer(&d, out, USB_DFUREQ_CLRSTATUS, 0, 0, 0, NULL);
                assert(r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
                vk_usbd_dfu_downloaded(&d.dfu, reset ? VSF_ERR_NONE : VSF_ERR_FAIL);
                assert_wire_status(&d, DFU_dfuIDLE, DFU_OK);
            }

            r = dut_ctrl_xfer(&d, out, USB_DFUREQ_DNLOAD, 0, 0, 8, second);
            assert(r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
            assert(g_cb.call_count == 2);
            if (token_backend) {
                uint64_t current = last_operation;
                assert(old != 0 && current != old);
                assert(memcmp(retained_download[old % MAX_GEN_SLOTS], first, 4) == 0);
                assert(memcmp(retained_download[current % MAX_GEN_SLOTS], second, 8) == 0);
                vk_usbd_dfu_download_completed(&d.dfu, old, VSF_ERR_NONE);
                vk_usbd_dfu_download_completed(&d.dfu, old, VSF_ERR_FAIL);
                assert_wire_status(&d, DFU_dfuDNBUSY, DFU_OK);
                assert(d.dfu.block_idx == 0 && d.dfu.addr == 0);
                vk_usbd_dfu_download_completed(&d.dfu, current, VSF_ERR_NONE);
            } else {
                vk_usbd_dfu_downloaded(&d.dfu, VSF_ERR_NONE);
            }
            assert_wire_status(&d, DFU_dfuDNLOAD_IDLE, DFU_OK);
            assert(d.dfu.block_idx == 1 && d.dfu.addr == 8);
            dut_teardown(&d);
        }
    }
    puts("[DIRECTED BACKEND GENERATIONS] legacy buffer drain and token isolation after ABORT and reset PASS");
}

static void test_directed_upload(void)
{
    const uint8_t in = USB_DIR_IN | USB_TYPE_CLASS | USB_RECIP_INTERFACE;
    dut_t d;

    for (int length = 8; length <= TEST_TRANSFER_SIZE; length += 8) {
        dut_setup(&d, USB_DFU_PROTOCOL_DFU, 0x02, DFU_OK);
        size_t offset = 0;
        for (uint16_t block = 0; ; block++) {
            ctrl_result_t r = dut_ctrl_xfer(&d, in, USB_DFUREQ_UPLOAD, block, 0, length, NULL);
            assert(r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
            size_t remaining = sizeof(upload_image) - offset;
            size_t expected = remaining < (size_t)length ? remaining : (size_t)length;
            assert(r.wire_size == expected && memcmp(r.wire_data, upload_image + offset, expected) == 0);
            if (expected < (size_t)length) {
                assert_wire_status(&d, DFU_dfuIDLE, DFU_OK);
                break;
            }
            assert_wire_status(&d, DFU_dfuUPLOAD_IDLE, DFU_OK);
            offset += expected;
        }
        dut_teardown(&d);
    }

    for (int scenario = 0; scenario < 3; scenario++) {
        upload_calls = 0;
        dut_setup(&d, USB_DFU_PROTOCOL_DFU, scenario == 0 ? 0 : 0x02, DFU_OK);
        if (scenario == 1) {
            d.dfu.upload = NULL;
        } else if (scenario == 2) {
            d.dfu.upload = test_upload_error;
        }
        ctrl_result_t r = dut_ctrl_xfer(&d, in, USB_DFUREQ_UPLOAD, 0, 0, 8, NULL);
        assert(r.prep_err == VSF_ERR_FAIL && r.wire_size == 0);
        assert(upload_calls == 0);
        assert_wire_status(&d, DFU_dfuERROR, scenario == 2 ? DFU_errFILE : DFU_errSTALLEDPKT);
        dut_teardown(&d);
    }
    puts("[DIRECTED UPLOAD] exact image bytes, short and zero termination, missing permission/backend, backend error PASS");
}

static void test_mut_getstatus_single_field(void)
{
    dut_t d;
    oracle_t pre, post;
    diff_stats_t st;

    dut_setup(&d, USB_DFU_PROTOCOL_DFU, 0x07, DFU_OK);
    oracle_init(&pre, true, true, true);
    post = pre;

    ctrl_result_t r = dut_ctrl_xfer(&d, USB_DIR_IN | USB_TYPE_CLASS | USB_RECIP_INTERFACE,
                                    USB_DFUREQ_GETSTATUS, 0, 0, sizeof(usb_dfu_status_t), NULL);
    assert(r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
    assert(r.wire_size == sizeof(usb_dfu_status_t));
    usb_dfu_status_t wire_st;
    memcpy(&wire_st, r.wire_data, sizeof(wire_st));

    memset(&st, 0, sizeof(st));
    wire_st.bStatus = DFU_errTARGET;
    classify_getstatus_step(&st, &pre, &post, &r, &wire_st, &d.dfu, 0, 1);
    assert(st.div_uncategorized == 1);

    memcpy(&wire_st, r.wire_data, sizeof(wire_st));
    memset(&st, 0, sizeof(st));
    wire_st.bState = DFU_dfuERROR;
    classify_getstatus_step(&st, &pre, &post, &r, &wire_st, &d.dfu, 0, 2);
    assert(st.div_uncategorized == 1);

    printf("[SELF-TEST GETSTATUS MUT] single-field wire.bStatus & wire.bState mutations -> uncategorized=1 (PASS)\n");
    dut_teardown(&d);
}

static void run_random_diff(diff_stats_t *st, bool mut_getstatus_field)
{
    memset(st, 0, sizeof(*st));
    uint8_t payload[TEST_TRANSFER_SIZE + 8];
    memset(payload, 0x3C, sizeof(payload));
    bool injected_mut = false;

    for (uint32_t seed = 1; seed <= 200; seed++) {
        uint32_t rng = seed * 0x9E3779B9u + 1u;
        bool mt = (xorshift32(&rng) & 1u) != 0;
        uint8_t attr = 0x03 | (mt ? 0x04 : 0x00);

        dut_t d;
        oracle_t o;
        dut_setup(&d, USB_DFU_PROTOCOL_DFU, attr, DFU_OK);
        oracle_init(&o, mt, true, true);
        d.dfu.download = test_token_download;

        for (int step = 0; step < 100; step++) {
            st->total_steps++;
            oracle_t pre = o;
            g_cb.call_count = 0;
            uint32_t op = xorshift32(&rng) % 9;

            if (op == 0) {
                uint16_t wValue = (xorshift32(&rng) % 3 == 0) ? (uint16_t)(pre.block_idx + 1) : pre.block_idx;
                uint16_t wLength;
                uint32_t lk = xorshift32(&rng) % 4;
                if (lk == 0) wLength = 0;
                else if (lk == 1) wLength = 4;
                else if (lk == 2) wLength = TEST_TRANSFER_SIZE;
                else wLength = TEST_TRANSFER_SIZE + 4;

                uint32_t mk = xorshift32(&rng) % 3;
                cb_mode_t cb_mode = (mk == 0) ? CB_MODE_ASYNC_ACCEPT : (mk == 1 ? CB_MODE_SYNC_OK : CB_MODE_REJECT);
                g_cb.mode = cb_mode;

                bool is_data_req = (pre.bState == DFU_dfuIDLE || pre.bState == DFU_dfuDNLOAD_IDLE)
                    && pre.can_dnload && wLength > 0 && wLength <= TEST_TRANSFER_SIZE && wValue == pre.block_idx;
                bool is_manifest_req = (pre.bState == DFU_dfuDNLOAD_IDLE)
                    && pre.can_dnload && wLength == 0 && wValue == pre.block_idx;
                bool o_ok = is_data_req || is_manifest_req;

                if (o_ok) {
                    uint32_t gen = o.next_gen++;
                    uint32_t slot = gen % MAX_GEN_SLOTS;
                    uint8_t kind = is_data_req ? 1 : 2;
                    o.gen_kind[slot] = kind;
                    if (cb_mode == CB_MODE_ASYNC_ACCEPT) {
                        o.gen_status[slot] = GEN_PENDING;
                        o.active_op_gen = gen;
                        o.in_flight_mask |= (1u << slot);
                        o.op_pending = kind;
                        o.cur_size = wLength;
                        o.bState = is_data_req ? DFU_dfuDNLOAD_SYNC : DFU_dfuMANIFEST_SYNC;
                        if (is_manifest_req) {
                            o.manifest_done = false;
                        }
                    } else if (cb_mode == CB_MODE_SYNC_OK) {
                        o.gen_status[slot] = GEN_COMPLETED;
                        o.active_op_gen = 0;
                        o.op_pending = 0;
                        o.cur_size = 0;
                        o.bStatus = DFU_OK;
                        if (is_data_req) {
                            o.addr += wLength;
                            o.block_idx++;
                            o.bState = DFU_dfuDNLOAD_SYNC;
                        } else {
                            o.manifest_done = true;
                            o.bState = DFU_dfuMANIFEST_SYNC;
                        }
                    } else {
                        o.gen_status[slot] = GEN_REJECTED;
                        o.active_op_gen = 0;
                        o.op_pending = 0;
                        o.cur_size = 0;
                        o.manifest_done = false;
                        o.bState = DFU_dfuERROR;
                        o.bStatus = is_data_req ? DFU_errPROG : DFU_errFIRMWARE;
                    }
                } else {
                    oracle_stall(&o);
                }

                ctrl_result_t r = dut_ctrl_xfer(&d, USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE,
                                                USB_DFUREQ_DNLOAD, wValue, 0, wLength, payload);
                bool d_ok = (r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
                if (d_ok == o_ok && state_fields_equal(&d.dfu, &o)) {
                    st->exact_matches++;
                } else {
                    st->div_uncategorized++;
                    printf("[UNCATEGORIZED DNLOAD] seed=%u step=%d pre=%u wv=%u wl=%u mode=%d\n",
                           seed, step, pre.bState, wValue, wLength, (int)cb_mode);
                }
            } else if (op == 1) {
                uint16_t wValue = pre.upload_block_idx;
                uint16_t wLength = (xorshift32(&rng) & 1u) ? 8 : TEST_TRANSFER_SIZE;
                bool o_ok = (pre.bState == DFU_dfuIDLE || pre.bState == DFU_dfuUPLOAD_IDLE)
                    && pre.can_upload && wLength > 0 && wLength <= TEST_TRANSFER_SIZE && wValue == pre.upload_block_idx;
                uint32_t wire_size = 0;
                if (o_ok) {
                    uint32_t remaining = TEST_UPLOAD_SIZE - o.upload_addr;
                    wire_size = remaining < wLength ? remaining : wLength;
                    if (wire_size == wLength) {
                        o.bState = DFU_dfuUPLOAD_IDLE;
                        o.upload_addr += wLength;
                        o.upload_block_idx++;
                    } else {
                        o.bState = DFU_dfuIDLE;
                        o.upload_addr = 0;
                        o.upload_block_idx = 0;
                    }
                } else {
                    oracle_stall(&o);
                }

                ctrl_result_t r = dut_ctrl_xfer(&d, USB_DIR_IN | USB_TYPE_CLASS | USB_RECIP_INTERFACE,
                                                USB_DFUREQ_UPLOAD, wValue, 0, wLength, NULL);
                bool d_ok = (r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
                if (d_ok == o_ok && r.wire_size == wire_size
                    && memcmp(r.wire_data, upload_image + pre.upload_addr, wire_size) == 0
                    && state_fields_equal(&d.dfu, &o)) {
                    st->exact_matches++;
                } else {
                    st->div_uncategorized++;
                    printf("[UNCATEGORIZED UPLOAD] seed=%u step=%d pre=%u o_ok=%d\n",
                           seed, step, pre.bState, (int)o_ok);
                }
            } else if (op == 2) {
                if (o.bState == DFU_dfuDNLOAD_SYNC) {
                    o.bState = o.op_pending == 1 ? DFU_dfuDNBUSY : DFU_dfuDNLOAD_IDLE;
                } else if (o.bState == DFU_dfuMANIFEST_SYNC) {
                    if (o.op_pending == 2) {
                        o.bState = DFU_dfuMANIFEST;
                    } else {
                        oracle_clear_xfer(&o);
                        o.bState = o.manifest_tolerant ? DFU_dfuIDLE : DFU_dfuMANIFEST_WAIT_RESET;
                    }
                }

                ctrl_result_t r = dut_ctrl_xfer(&d, USB_DIR_IN | USB_TYPE_CLASS | USB_RECIP_INTERFACE,
                                                USB_DFUREQ_GETSTATUS, 0, 0, sizeof(usb_dfu_status_t), NULL);
                usb_dfu_status_t wire_st;
                memset(&wire_st, 0, sizeof(wire_st));
                if (r.prep_err == VSF_ERR_NONE && r.wire_size == sizeof(wire_st)) {
                    memcpy(&wire_st, r.wire_data, sizeof(wire_st));
                }
                if (mut_getstatus_field && !injected_mut && pre.bState == DFU_dfuIDLE) {
                    wire_st.bStatus ^= 1;
                    injected_mut = true;
                }
                classify_getstatus_step(st, &pre, &o,
                                        &r, &wire_st, &d.dfu, seed, step);
            } else if (op == 3) {
                bool o_ok = (pre.bState != DFU_dfuDNBUSY && pre.bState != DFU_dfuMANIFEST
                             && pre.bState != DFU_dfuMANIFEST_WAIT_RESET);
                if (!o_ok) {
                    oracle_stall(&o);
                }
                ctrl_result_t r = dut_ctrl_xfer(&d, USB_DIR_IN | USB_TYPE_CLASS | USB_RECIP_INTERFACE,
                                                USB_DFUREQ_GETSTATE, 0, 0, 1, NULL);
                bool d_ok = (r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
                if (d_ok == o_ok && (!o_ok || (r.wire_size == 1 && r.wire_data[0] == pre.bState))
                    && state_fields_equal(&d.dfu, &o)) {
                    st->exact_matches++;
                } else {
                    st->div_uncategorized++;
                    printf("[UNCATEGORIZED GETSTATE] seed=%u step=%d pre=%u o_ok=%d\n",
                           seed, step, pre.bState, (int)o_ok);
                }
            } else if (op == 4) {
                bool o_ok = (pre.bState == DFU_dfuERROR);
                if (o_ok) {
                    oracle_clear_xfer(&o);
                    o.bState = DFU_dfuIDLE;
                    o.bStatus = DFU_OK;
                } else {
                    oracle_stall(&o);
                }
                ctrl_result_t r = dut_ctrl_xfer(&d, USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE,
                                                USB_DFUREQ_CLRSTATUS, 0, 0, 0, NULL);
                bool d_ok = (r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
                if (d_ok == o_ok && state_fields_equal(&d.dfu, &o)) {
                    st->exact_matches++;
                } else {
                    st->div_uncategorized++;
                    printf("[UNCATEGORIZED CLRSTATUS] seed=%u step=%d pre=%u o_ok=%d\n",
                           seed, step, pre.bState, (int)o_ok);
                }
            } else if (op == 5) {
                bool o_ok = (pre.bState == DFU_dfuIDLE || pre.bState == DFU_dfuDNLOAD_SYNC
                             || pre.bState == DFU_dfuDNLOAD_IDLE || pre.bState == DFU_dfuMANIFEST_SYNC
                             || pre.bState == DFU_dfuUPLOAD_IDLE);
                if (o_ok) {
                    oracle_clear_xfer(&o);
                    o.bState = DFU_dfuIDLE;
                    o.bStatus = DFU_OK;
                } else {
                    oracle_stall(&o);
                }
                ctrl_result_t r = dut_ctrl_xfer(&d, USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE,
                                                USB_DFUREQ_ABORT, 0, 0, 0, NULL);
                bool d_ok = (r.prep_err == VSF_ERR_NONE && r.proc_err == VSF_ERR_NONE);
                if (d_ok == o_ok && state_fields_equal(&d.dfu, &o)) {
                    st->exact_matches++;
                } else {
                    st->div_uncategorized++;
                    printf("[UNCATEGORIZED ABORT] seed=%u step=%d pre=%u o_ok=%d\n",
                           seed, step, pre.bState, (int)o_ok);
                }
            } else if (op == 6) {
                oracle_stall(&o);
                ctrl_result_t r = dut_ctrl_xfer(&d, USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE,
                                                USB_DFUREQ_DETACH, 0, 0, 0, NULL);
                if (r.prep_err == VSF_ERR_FAIL && state_fields_equal(&d.dfu, &o)) {
                    st->exact_matches++;
                } else {
                    st->div_uncategorized++;
                    printf("[UNCATEGORIZED DETACH] seed=%u step=%d pre=%u\n",
                           seed, step, pre.bState);
                }
            } else if (op == 7) {
                bool ok = (xorshift32(&rng) % 4) != 0;
                uint32_t stale_mask = o.in_flight_mask;
                if (o.active_op_gen > 0) {
                    stale_mask &= ~(1u << (o.active_op_gen % MAX_GEN_SLOTS));
                }
                bool fire_stale = (stale_mask != 0) && ((xorshift32(&rng) & 1u) != 0);
                uint64_t operation = 0;

                if (fire_stale) {
                    for (uint32_t slot = 0; slot < MAX_GEN_SLOTS; slot++) {
                        if ((stale_mask & (1u << slot)) != 0) {
                            o.in_flight_mask &= ~(1u << slot);
                            operation = o.next_gen - 1 - ((o.next_gen - 1 - slot) % MAX_GEN_SLOTS);
                            break;
                        }
                    }
                } else if (o.active_op_gen > 0 && o.op_pending == 1
                           && (o.bState == DFU_dfuDNLOAD_SYNC || o.bState == DFU_dfuDNBUSY)) {
                    uint32_t slot = o.active_op_gen % MAX_GEN_SLOTS;
                    operation = o.active_op_gen;
                    o.in_flight_mask &= ~(1u << slot);
                    o.active_op_gen = 0;
                    o.op_pending = 0;
                    if (ok) {
                        o.gen_status[slot] = GEN_COMPLETED;
                        o.addr += o.cur_size;
                        o.block_idx++;
                        o.cur_size = 0;
                        o.bState = DFU_dfuDNLOAD_SYNC;
                        o.bStatus = DFU_OK;
                    } else {
                        o.gen_status[slot] = GEN_FAILED;
                        o.cur_size = 0;
                        o.bState = DFU_dfuERROR;
                        o.bStatus = DFU_errPROG;
                    }
                } else if (o.active_op_gen > 0 && o.op_pending == 2
                           && (o.bState == DFU_dfuMANIFEST_SYNC || o.bState == DFU_dfuMANIFEST)) {
                    uint32_t slot = o.active_op_gen % MAX_GEN_SLOTS;
                    operation = o.active_op_gen;
                    o.in_flight_mask &= ~(1u << slot);
                    o.active_op_gen = 0;
                    o.op_pending = 0;
                    if (ok) {
                        o.gen_status[slot] = GEN_COMPLETED;
                        o.bStatus = DFU_OK;
                        if (o.bState == DFU_dfuMANIFEST) {
                            if (o.manifest_tolerant) {
                                o.bState = DFU_dfuMANIFEST_SYNC;
                                o.manifest_done = true;
                            } else {
                                oracle_clear_xfer(&o);
                                o.bState = DFU_dfuMANIFEST_WAIT_RESET;
                            }
                        } else {
                            o.manifest_done = true;
                        }
                    } else {
                        o.gen_status[slot] = GEN_FAILED;
                        o.manifest_done = false;
                        o.bState = DFU_dfuERROR;
                        o.bStatus = DFU_errFIRMWARE;
                    }
                }

                vk_usbd_dfu_download_completed(&d.dfu, operation, ok ? VSF_ERR_NONE : VSF_ERR_FAIL);
                if (state_fields_equal(&d.dfu, &o)) {
                    st->exact_matches++;
                } else {
                    st->div_uncategorized++;
                    printf("[UNCATEGORIZED COMPLETE] seed=%u step=%d pre=%u active=%d ok=%d\n",
                           seed, step, pre.bState, operation != 0, (int)ok);
                }
            } else {
                vk_usbd_dfu.fini(&d.dev, &d.ifs);
                vk_usbd_dfu.init(&d.dev, &d.ifs);
                oracle_reset_keep_inflight(&o);
                if (state_fields_equal(&d.dfu, &o)) {
                    st->exact_matches++;
                } else {
                    st->div_uncategorized++;
                    printf("[UNCATEGORIZED RESET] seed=%u step=%d pre_status=%u\n",
                           seed, step, pre.bStatus);
                }
            }
        }
        dut_teardown(&d);
    }
}

int main(int argc, char **argv)
{
    bool mut_getstatus_field = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--mut-getstatus-field") == 0) {
            mut_getstatus_field = true;
        } else if (strcmp(argv[i], "--strict-contract") != 0) {
            fprintf(stderr, "Unknown argument %s\n", argv[i]);
            return 2;
        }
    }

    memset(&g_cb, 0, sizeof(g_cb));
    test_directed_backend_outcomes();
    test_directed_manifestation();
    test_directed_op_generations();
    test_directed_upload();
    test_mut_getstatus_single_field();

    diff_stats_t st;
    run_random_diff(&st, mut_getstatus_field);
    printf("[BACKEND STUB COUNTS] async_accept=%llu sync_ok=%llu reject=%llu\n",
           (unsigned long long)g_cb.async_accept_count,
           (unsigned long long)g_cb.sync_ok_count,
           (unsigned long long)g_cb.reject_count);
    printf("[RANDOM DIFF] steps=%llu exact=%llu uncategorized=%llu\n",
           (unsigned long long)st.total_steps,
           (unsigned long long)st.exact_matches,
           (unsigned long long)st.div_uncategorized);
    printf("[CONTRACT-CONFORMANCE] %s\n", st.div_uncategorized == 0 ? "PASS" : "FAIL");
    return st.div_uncategorized != 0;
}
