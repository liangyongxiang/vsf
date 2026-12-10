/*****************************************************************************
 *   Copyright(C)2009-2022 by VSF Team                                       *
 *                                                                           *
 *  Licensed under the Apache License, Version 2.0 (the "License");          *
 *  you may not use this file except in compliance with the License.         *
 *  You may obtain a copy of the License at                                  *
 *                                                                           *
 *     http://www.apache.org/licenses/LICENSE-2.0                            *
 *                                                                           *
 *  Unless required by applicable law or agreed to in writing, software      *
 *  distributed under the License is distributed on an "AS IS" BASIS,        *
 *  WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied. *
 *  See the License for the specific language governing permissions and      *
 *  limitations under the License.                                           *
 *                                                                           *
 ****************************************************************************/

/*============================ INCLUDES ======================================*/

#include "component/usb/vsf_usb_cfg.h"

#if VSF_USE_USB_DEVICE == ENABLED && VSF_USBD_USE_DFU == ENABLED && VSF_USBD_CFG_RAW_MODE != ENABLED

#define __VSF_EDA_CLASS_INHERIT__
#define __VSF_USBD_CLASS_INHERIT__
#define __VSF_USBD_DFU_CLASS_IMPLEMENT

#include "kernel/vsf_kernel.h"
#include "../../vsf_usbd.h"
#include "./vsf_usbd_DFU.h"

/*============================ MACROS ========================================*/

#define VSF_USBD_DFU_CAN_DOWNLOAD          0x01
#define VSF_USBD_DFU_CAN_UPLOAD            0x02
#define VSF_USBD_DFU_MANIFEST_TOLERANT     0x04

/*============================ MACROFIED FUNCTIONS ===========================*/
/*============================ TYPES =========================================*/
/*============================ PROTOTYPES ====================================*/

static vsf_err_t __vk_usbd_dfu_request_prepare(vk_usbd_dev_t *dev, vk_usbd_ifs_t *ifs);
static vsf_err_t __vk_usbd_dfu_request_process(vk_usbd_dev_t *dev, vk_usbd_ifs_t *ifs);
static vsf_err_t __vk_usbd_dfu_init(vk_usbd_dev_t *dev, vk_usbd_ifs_t *ifs);
static vsf_err_t __vk_usbd_dfu_fini(vk_usbd_dev_t *dev, vk_usbd_ifs_t *ifs);

/*============================ GLOBAL VARIABLES ==============================*/

const vk_usbd_class_op_t vk_usbd_dfu = {
    .request_prepare =  __vk_usbd_dfu_request_prepare,
    .request_process =  __vk_usbd_dfu_request_process,
    .init =             __vk_usbd_dfu_init,
    .fini =             __vk_usbd_dfu_fini,
};

/*============================ LOCAL VARIABLES ===============================*/
/*============================ IMPLEMENTATION ================================*/

static void __vk_usbd_dfu_reset_transfer(vk_usbd_dfu_t *dfu)
{
    dfu->download_pending = false;
    dfu->cur_size = 0;
    dfu->block_idx = 0;
    dfu->addr = 0;
    dfu->upload_block_idx = 0;
    dfu->upload_size = 0;
    dfu->upload_addr = 0;
}

VSF_CAL_WEAK(vsf_usbd_dfu_download)
vsf_err_t vsf_usbd_dfu_download(vk_usbd_dfu_t *dfu, uint32_t addr, uint8_t *buffer, uint16_t size)
{
    return VSF_ERR_NOT_SUPPORT;
}

static void __vk_usbd_dfu_complete_download(vk_usbd_dfu_t *dfu, vsf_err_t result)
{
    bool is_data = dfu->cur_size != 0;
    dfu->download_pending = false;
    if (result != VSF_ERR_NONE) {
        dfu->status.bState = DFU_dfuERROR;
        dfu->status.bStatus = is_data ? DFU_errPROG : DFU_errFIRMWARE;
    } else if (is_data) {
        dfu->addr += dfu->cur_size;
        dfu->block_idx++;
        dfu->status.bState = DFU_dfuDNLOAD_SYNC;
        dfu->status.bStatus = DFU_OK;
    } else {
        dfu->status.bStatus = DFU_OK;
        if (dfu->status.bState == DFU_dfuMANIFEST) {
            if (dfu->attribute & VSF_USBD_DFU_MANIFEST_TOLERANT) {
                dfu->status.bState = DFU_dfuMANIFEST_SYNC;
            } else {
                __vk_usbd_dfu_reset_transfer(dfu);
                dfu->status.bState = DFU_dfuMANIFEST_WAIT_RESET;
            }
        }
    }
    dfu->cur_size = 0;
}

void vk_usbd_dfu_downloaded(vk_usbd_dfu_t *dfu, vsf_err_t result)
{
    vsf_gint_state_t interrupt_state = vsf_disable_interrupt();
    if (dfu->download_buffer_owned) {
        dfu->download_buffer_owned = false;
        if (dfu->download_pending) {
            __vk_usbd_dfu_complete_download(dfu, result);
        }
    }
    vsf_set_interrupt(interrupt_state);
}

void vk_usbd_dfu_download_completed(vk_usbd_dfu_t *dfu, uint64_t operation, vsf_err_t result)
{
    vsf_gint_state_t interrupt_state = vsf_disable_interrupt();
    if (dfu->download_pending && !dfu->download_buffer_owned
            && operation != 0 && operation == dfu->download_operation) {
        __vk_usbd_dfu_complete_download(dfu, result);
    }
    vsf_set_interrupt(interrupt_state);
}

static vsf_err_t __vk_usbd_dfu_init(vk_usbd_dev_t *dev, vk_usbd_ifs_t *ifs)
{
    vk_usbd_dfu_t *dfu = ifs->class_param;

    dfu->ifs = ifs;
    dfu->dev = dev;
    vsf_gint_state_t interrupt_state = vsf_disable_interrupt();
    __vk_usbd_dfu_reset_transfer(dfu);
    memset(&dfu->status, 0, sizeof(dfu->status));
    dfu->status.bState = DFU_dfuIDLE;
    vsf_set_interrupt(interrupt_state);
    return VSF_ERR_NONE;
}

static vsf_err_t __vk_usbd_dfu_fini(vk_usbd_dev_t *dev, vk_usbd_ifs_t *ifs)
{
    vk_usbd_dfu_t *dfu = ifs->class_param;
    vsf_gint_state_t interrupt_state = vsf_disable_interrupt();
    __vk_usbd_dfu_reset_transfer(dfu);
    vsf_set_interrupt(interrupt_state);
    return VSF_ERR_NONE;
}

static vsf_err_t __vk_usbd_dfu_request_prepare(vk_usbd_dev_t *dev, vk_usbd_ifs_t *ifs)
{
    vk_usbd_dfu_t *dfu = ifs->class_param;
    vk_usbd_ctrl_handler_t *ctrl_handler = &dev->ctrl_handler;
    struct usb_ctrlrequest_t *request = &ctrl_handler->request;
    if ((request->bRequestType & (USB_TYPE_MASK | USB_RECIP_MASK)) != (USB_TYPE_CLASS | USB_RECIP_INTERFACE)) {
        return VSF_ERR_FAIL;
    }
    vsf_gint_state_t interrupt_state = vsf_disable_interrupt();
    uint8_t state = dfu->status.bState;
    bool buffer_free = !dfu->download_buffer_owned;
    bool out = (request->bRequestType & USB_DIR_MASK) == USB_DIR_OUT;
    bool in = !out;
    vsf_err_t result = VSF_ERR_FAIL;
    uint8_t failure_status = DFU_errSTALLEDPKT;
    ctrl_handler->trans.buffer = NULL;
    ctrl_handler->trans.size = 0;

    switch (request->bRequest) {
    case USB_DFUREQ_DNLOAD:
        if (out && buffer_free && (dfu->attribute & VSF_USBD_DFU_CAN_DOWNLOAD)
                && request->wValue == dfu->block_idx && request->wLength <= dfu->transfer_size
                && (state == DFU_dfuDNLOAD_IDLE
                    || (state == DFU_dfuIDLE && request->wLength != 0))
                && dfu->transfer_buffer != NULL
                && (dfu->download == NULL || dfu->download_operation < UINT64_MAX)) {
            ctrl_handler->trans.buffer = dfu->transfer_buffer;
            ctrl_handler->trans.size = request->wLength;
            result = VSF_ERR_NONE;
        }
        break;
    case USB_DFUREQ_UPLOAD:
        if (in && buffer_free && (dfu->attribute & VSF_USBD_DFU_CAN_UPLOAD)
                && (state == DFU_dfuIDLE || state == DFU_dfuUPLOAD_IDLE)
                && request->wValue == dfu->upload_block_idx && request->wLength > 0
                && request->wLength <= dfu->transfer_size && dfu->transfer_buffer != NULL
                && dfu->upload != NULL) {
            uint16_t size = 0;
            vsf_set_interrupt(interrupt_state);
            vsf_err_t upload_result = dfu->upload(dfu, dfu->upload_addr, dfu->transfer_buffer,
                                                 request->wLength, &size);
            interrupt_state = vsf_disable_interrupt();
            if (upload_result == VSF_ERR_NONE && size <= request->wLength
                    && (size < request->wLength || dfu->upload_block_idx < UINT16_MAX)) {
                dfu->upload_size = size;
                ctrl_handler->trans.buffer = dfu->transfer_buffer;
                ctrl_handler->trans.size = size;
                result = VSF_ERR_NONE;
            } else {
                failure_status = DFU_errFILE;
            }
        }
        break;
    case USB_DFUREQ_GETSTATUS:
        if (in && request->wValue == 0 && request->wLength == sizeof(dfu->status)) {
            dfu->status_reply = dfu->status;
            if (state == DFU_dfuDNLOAD_SYNC) {
                dfu->status_reply.bState = dfu->download_pending ? DFU_dfuDNBUSY : DFU_dfuDNLOAD_IDLE;
            } else if (state == DFU_dfuMANIFEST_SYNC) {
                if (dfu->download_pending) {
                    dfu->status_reply.bState = DFU_dfuMANIFEST;
                } else if (dfu->attribute & VSF_USBD_DFU_MANIFEST_TOLERANT) {
                    dfu->status_reply.bState = DFU_dfuIDLE;
                } else {
                    dfu->status_reply.bState = DFU_dfuMANIFEST_WAIT_RESET;
                }
            }
            ctrl_handler->trans.buffer = (uint8_t *)&dfu->status_reply;
            ctrl_handler->trans.size = sizeof(dfu->status_reply);
            result = VSF_ERR_NONE;
        }
        break;
    case USB_DFUREQ_GETSTATE:
        if (in && state != DFU_dfuDNBUSY && state != DFU_dfuMANIFEST
                && state != DFU_dfuMANIFEST_WAIT_RESET && request->wValue == 0 && request->wLength == 1) {
            dfu->status_reply.bState = state;
            ctrl_handler->trans.buffer = &dfu->status_reply.bState;
            ctrl_handler->trans.size = sizeof(dfu->status_reply.bState);
            result = VSF_ERR_NONE;
        }
        break;
    case USB_DFUREQ_ABORT:
        if (out && request->wValue == 0 && request->wLength == 0
                && (state == DFU_dfuIDLE || state == DFU_dfuDNLOAD_SYNC
                    || state == DFU_dfuDNLOAD_IDLE || state == DFU_dfuMANIFEST_SYNC
                    || state == DFU_dfuUPLOAD_IDLE)) {
            result = VSF_ERR_NONE;
        }
        break;
    case USB_DFUREQ_CLRSTATUS:
        if (out && request->wValue == 0 && request->wLength == 0 && state == DFU_dfuERROR) {
            result = VSF_ERR_NONE;
        }
        break;
    }

    if (result != VSF_ERR_NONE) {
        dfu->download_pending = false;
        dfu->cur_size = 0;
        dfu->status.bState = DFU_dfuERROR;
        dfu->upload_block_idx = 0;
        dfu->upload_size = 0;
        dfu->upload_addr = 0;
        dfu->status.bStatus = failure_status;
    }
    vsf_set_interrupt(interrupt_state);
    return result;
}

static vsf_err_t __vk_usbd_dfu_request_process(vk_usbd_dev_t *dev, vk_usbd_ifs_t *ifs)
{
    vk_usbd_dfu_t *dfu = ifs->class_param;
    vk_usbd_ctrl_handler_t *ctrl_handler = &dev->ctrl_handler;
    struct usb_ctrlrequest_t *request = &ctrl_handler->request;
    if ((request->bRequestType & (USB_TYPE_MASK | USB_RECIP_MASK)) != (USB_TYPE_CLASS | USB_RECIP_INTERFACE)) {
        return VSF_ERR_FAIL;
    }

    vsf_gint_state_t interrupt_state = vsf_disable_interrupt();
    switch (request->bRequest) {
    case USB_DFUREQ_DNLOAD: {
        uint16_t size = request->wLength;
        uint32_t addr = dfu->addr;
        dfu->cur_size = size;
        dfu->download_pending = true;
        dfu->status.bState = size != 0 ? DFU_dfuDNLOAD_SYNC : DFU_dfuMANIFEST_SYNC;
        if (dfu->download != NULL) {
            uint64_t operation = ++dfu->download_operation;
            vsf_set_interrupt(interrupt_state);
            vsf_err_t result = dfu->download(dfu, operation, addr, dfu->transfer_buffer, size);
            if (result != VSF_ERR_NONE) {
                vk_usbd_dfu_download_completed(dfu, operation, result);
            }
        } else {
            dfu->download_buffer_owned = true;
            vsf_set_interrupt(interrupt_state);
            vsf_err_t result = vsf_usbd_dfu_download(dfu, addr, dfu->transfer_buffer, size);
            if (result != VSF_ERR_NONE) {
                vk_usbd_dfu_downloaded(dfu, result);
            }
        }
        return VSF_ERR_NONE;
    }
    case USB_DFUREQ_UPLOAD:
        if (dfu->upload_size == request->wLength) {
            dfu->upload_addr += dfu->upload_size;
            dfu->upload_block_idx++;
            dfu->status.bState = DFU_dfuUPLOAD_IDLE;
        } else {
            dfu->upload_addr = 0;
            dfu->upload_block_idx = 0;
            dfu->status.bState = DFU_dfuIDLE;
        }
        dfu->upload_size = 0;
        break;
    case USB_DFUREQ_GETSTATUS:
        switch (dfu->status_reply.bState) {
        case DFU_dfuDNBUSY:
        case DFU_dfuMANIFEST:
            if (dfu->download_pending) {
                dfu->status.bState = dfu->status_reply.bState;
            }
            break;
        case DFU_dfuDNLOAD_IDLE:
            dfu->status.bState = DFU_dfuDNLOAD_IDLE;
            break;
        case DFU_dfuIDLE:
        case DFU_dfuMANIFEST_WAIT_RESET:
            if (dfu->status.bState == DFU_dfuMANIFEST_SYNC) {
                __vk_usbd_dfu_reset_transfer(dfu);
                dfu->status.bState = dfu->status_reply.bState;
            }
            break;
        }
        break;
    case USB_DFUREQ_GETSTATE:
        break;
    case USB_DFUREQ_CLRSTATUS:
    case USB_DFUREQ_ABORT:
        __vk_usbd_dfu_reset_transfer(dfu);
        dfu->status.bStatus = DFU_OK;
        dfu->status.bState = DFU_dfuIDLE;
        break;
    default:
        vsf_set_interrupt(interrupt_state);
        return VSF_ERR_FAIL;
    }

    vsf_set_interrupt(interrupt_state);
    return VSF_ERR_NONE;
}

#endif      // VSF_USE_USB_DEVICE && VSF_USBD_USE_DFU
