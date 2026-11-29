/*****************************************************************************
 *   Copyright(C)2009-2026 by VSF Team                                       *
 *                                                                           *
 *  Licensed under the Apache License, Version 2.0 (the "License");          *
 *  you may not use this file except in compliance with the License.          *
 *  You may obtain a copy of the License at                                   *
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

#include "hal/vsf_hal_cfg.h"

#if VSF_HAL_USE_I2C == ENABLED

#include "hal/driver/x86/sim/sim_i2c.h"

#include <limits.h>
#include <string.h>

static void __vsf_sim_i2c_trace(vsf_sim_i2c_bus_t *bus_ptr,
                                vsf_sim_i2c_trace_type_t type,
                                uint16_t address, uint8_t data, bool is_read,
                                vsf_sim_i2c_slave_result_t result)
{
    if (bus_ptr->trace_count < VSF_SIM_I2C_CFG_TRACE_DEPTH) {
        vsf_sim_i2c_trace_t *trace_ptr = &bus_ptr->trace[bus_ptr->trace_count++];
        trace_ptr->tick = bus_ptr->tick;
        trace_ptr->type = type;
        trace_ptr->result = result;
        trace_ptr->address = address;
        trace_ptr->data = data;
        trace_ptr->is_read = is_read;
    }
}

static vsf_sim_i2c_slave_t *__vsf_sim_i2c_find_device(vsf_sim_i2c_bus_t *bus_ptr,
                                                       uint16_t address)
{
    for (uint_fast16_t i = 0; i < bus_ptr->device_count; i++) {
        if (bus_ptr->devices[i].address == address) {
            return &bus_ptr->devices[i];
        }
    }
    return NULL;
}

static vsf_i2c_irq_mask_t __vsf_sim_i2c_error_irq(
    vsf_sim_i2c_slave_result_t result, bool is_address)
{
    if (result == VSF_SIM_I2C_SLAVE_ARBITRATION_LOST) {
        return VSF_I2C_IRQ_MASK_MASTER_ARBITRATION_LOST;
    }
    if (is_address) {
        return VSF_I2C_IRQ_MASK_MASTER_ADDRESS_NACK;
    }
    return VSF_I2C_IRQ_MASK_MASTER_TX_NACK_DETECT;
}

static void __vsf_sim_i2c_finish(vsf_sim_i2c_t *i2c_ptr,
                                 vsf_i2c_irq_mask_t irq_mask)
{
    vsf_i2c_isr_t isr = i2c_ptr->cfg.isr;
    vsf_i2c_irq_mask_t enabled_irq_mask = irq_mask & i2c_ptr->irq_mask;

    i2c_ptr->is_busy = false;
    if ((enabled_irq_mask != 0) && (isr.handler_fn != NULL)) {
        isr.handler_fn(isr.target_ptr,
                       (vsf_i2c_t *)&i2c_ptr->use_as__vsf_i2c_t,
                       enabled_irq_mask);
    }
}

static vsf_sim_i2c_slave_result_t __vsf_sim_i2c_start(
    vsf_sim_i2c_bus_t *bus_ptr, bool is_restart)
{
    vsf_sim_i2c_slave_result_t result = VSF_SIM_I2C_SLAVE_ACK;

    __vsf_sim_i2c_trace(bus_ptr,
                        is_restart ? VSF_SIM_I2C_TRACE_RESTART
                                   : VSF_SIM_I2C_TRACE_START,
                        0, 0, false, VSF_SIM_I2C_SLAVE_ACK);
    for (uint_fast16_t i = 0; i < bus_ptr->device_count; i++) {
        const vsf_sim_i2c_slave_op_t *op = bus_ptr->devices[i].op;
        if ((op != NULL) && (op->start != NULL)) {
            result = op->start(bus_ptr->devices[i].target_ptr, bus_ptr,
                               is_restart);
            if (result != VSF_SIM_I2C_SLAVE_ACK) {
                break;
            }
        }
    }
    bus_ptr->active = true;
    bus_ptr->selected = NULL;
    return result;
}

static void __vsf_sim_i2c_stop(vsf_sim_i2c_bus_t *bus_ptr)
{
    __vsf_sim_i2c_trace(bus_ptr, VSF_SIM_I2C_TRACE_STOP, 0, 0, false,
                        VSF_SIM_I2C_SLAVE_ACK);
    for (uint_fast16_t i = 0; i < bus_ptr->device_count; i++) {
        const vsf_sim_i2c_slave_op_t *op = bus_ptr->devices[i].op;
        if ((op != NULL) && (op->stop != NULL)) {
            op->stop(bus_ptr->devices[i].target_ptr, bus_ptr);
        }
    }
    bus_ptr->active = false;
    bus_ptr->selected = NULL;
}

static void __vsf_sim_i2c_execute(vsf_sim_i2c_t *i2c_ptr)
{
    vsf_sim_i2c_bus_t *bus_ptr = i2c_ptr->bus_ptr;
    vsf_i2c_cmd_t cmd = i2c_ptr->request.cmd;
    uint16_t address = i2c_ptr->request.address;
    bool is_read = (cmd & VSF_I2C_CMD_READ) != 0;
    bool has_address = false;
    vsf_sim_i2c_slave_result_t result = VSF_SIM_I2C_SLAVE_ACK;

    i2c_ptr->transferred_count = 0;
    if ((cmd & VSF_I2C_CMD_START) != 0) {
        result = __vsf_sim_i2c_start(bus_ptr, false);
        has_address = true;
    }
    if ((result == VSF_SIM_I2C_SLAVE_ACK)
    &&  ((cmd & VSF_I2C_CMD_RESTART) != 0)) {
        result = __vsf_sim_i2c_start(bus_ptr, true);
        has_address = true;
    }

    if ((result == VSF_SIM_I2C_SLAVE_ACK) && has_address) {
        bus_ptr->selected = __vsf_sim_i2c_find_device(bus_ptr, address);
        bus_ptr->selected_address = address;
        bus_ptr->selected_read = is_read;
        __vsf_sim_i2c_trace(bus_ptr, VSF_SIM_I2C_TRACE_ADDRESS, address, 0,
                            is_read, VSF_SIM_I2C_SLAVE_ACK);
        if (bus_ptr->selected == NULL) {
            result = VSF_SIM_I2C_SLAVE_NAK;
        } else if ((bus_ptr->selected->op != NULL)
               &&  (bus_ptr->selected->op->address != NULL)) {
            result = bus_ptr->selected->op->address(
                bus_ptr->selected->target_ptr, bus_ptr, is_read);
        }
        if (result == VSF_SIM_I2C_SLAVE_ACK) {
            __vsf_sim_i2c_trace(bus_ptr, VSF_SIM_I2C_TRACE_ACK, address, 0,
                                is_read, result);
        } else if (result == VSF_SIM_I2C_SLAVE_NAK) {
            __vsf_sim_i2c_trace(bus_ptr, VSF_SIM_I2C_TRACE_NAK, address, 0,
                                is_read, result);
        }
    } else if ((result == VSF_SIM_I2C_SLAVE_ACK) && !has_address) {
        if (!bus_ptr->active || (bus_ptr->selected == NULL)
        ||  (bus_ptr->selected_address != address)
        ||  (bus_ptr->selected_read != is_read)) {
            result = VSF_SIM_I2C_SLAVE_NAK;
            has_address = true;
        }
    }

    if (result != VSF_SIM_I2C_SLAVE_ACK) {
        __vsf_sim_i2c_trace(bus_ptr, VSF_SIM_I2C_TRACE_ERROR, address, 0,
                            is_read, result);
        bus_ptr->active = false;
        bus_ptr->selected = NULL;
        __vsf_sim_i2c_finish(i2c_ptr,
            __vsf_sim_i2c_error_irq(result, has_address));
        return;
    }

    for (uint_fast16_t i = 0; i < i2c_ptr->request.count; i++) {
        uint8_t data = i2c_ptr->request.buffer_ptr[i];
        const vsf_sim_i2c_slave_op_t *op = bus_ptr->selected->op;

        if (is_read) {
            result = ((op != NULL) && (op->read_byte != NULL))
                   ? op->read_byte(bus_ptr->selected->target_ptr, bus_ptr, &data)
                   : VSF_SIM_I2C_SLAVE_NAK;
            if (result == VSF_SIM_I2C_SLAVE_ACK) {
                i2c_ptr->request.buffer_ptr[i] = data;
                __vsf_sim_i2c_trace(bus_ptr, VSF_SIM_I2C_TRACE_READ, address,
                                    data, true, result);
            }
        } else {
            __vsf_sim_i2c_trace(bus_ptr, VSF_SIM_I2C_TRACE_WRITE, address,
                                data, false, VSF_SIM_I2C_SLAVE_ACK);
            result = ((op != NULL) && (op->write_byte != NULL))
                   ? op->write_byte(bus_ptr->selected->target_ptr, bus_ptr, data)
                   : VSF_SIM_I2C_SLAVE_NAK;
        }

        if (result == VSF_SIM_I2C_SLAVE_ACK) {
            i2c_ptr->transferred_count++;
            __vsf_sim_i2c_trace(bus_ptr, VSF_SIM_I2C_TRACE_ACK, address, data,
                                is_read, result);
        } else {
            if (result == VSF_SIM_I2C_SLAVE_NAK) {
                __vsf_sim_i2c_trace(bus_ptr, VSF_SIM_I2C_TRACE_NAK, address,
                                    data, is_read, result);
            }
            __vsf_sim_i2c_trace(bus_ptr, VSF_SIM_I2C_TRACE_ERROR, address,
                                data, is_read, result);
            bus_ptr->active = false;
            bus_ptr->selected = NULL;
            __vsf_sim_i2c_finish(i2c_ptr,
                __vsf_sim_i2c_error_irq(result, false));
            return;
        }
    }

    vsf_i2c_irq_mask_t irq_mask = VSF_I2C_IRQ_MASK_MASTER_TRANSFER_COMPLETE;
    if (((cmd & VSF_I2C_CMD_START) != 0)
    ||  ((cmd & VSF_I2C_CMD_RESTART) != 0)) {
        irq_mask |= VSF_I2C_IRQ_MASK_MASTER_START_OR_RESTART_DETECT;
    }
    if ((cmd & VSF_I2C_CMD_STOP) != 0) {
        __vsf_sim_i2c_stop(bus_ptr);
        irq_mask |= VSF_I2C_IRQ_MASK_MASTER_STOP_DETECT;
    }
    __vsf_sim_i2c_finish(i2c_ptr, irq_mask);
}

void vsf_sim_i2c_bus_init(vsf_sim_i2c_bus_t *bus_ptr,
                          vsf_sim_i2c_delivery_t delivery,
                          uint64_t latency,
                          vsf_sim_i2c_schedule_fn_t schedule_fn,
                          void *schedule_target_ptr)
{
    VSF_HAL_ASSERT(bus_ptr != NULL);
    memset(bus_ptr, 0, sizeof(*bus_ptr));
    bus_ptr->delivery = delivery;
    bus_ptr->latency = latency;
    bus_ptr->schedule_fn = schedule_fn;
    bus_ptr->schedule_target_ptr = schedule_target_ptr;
}

vsf_err_t vsf_sim_i2c_bus_attach(vsf_sim_i2c_bus_t *bus_ptr,
                                 uint16_t address,
                                 const vsf_sim_i2c_slave_op_t *op,
                                 void *target_ptr)
{
    VSF_HAL_ASSERT(bus_ptr != NULL);
    VSF_HAL_ASSERT(op != NULL);

    if (__vsf_sim_i2c_find_device(bus_ptr, address) != NULL) {
        return VSF_ERR_ALREADY_EXISTS;
    }
    if (bus_ptr->device_count >= VSF_SIM_I2C_CFG_MAX_DEVICES) {
        return VSF_ERR_NOT_ENOUGH_RESOURCES;
    }
    vsf_sim_i2c_slave_t *device_ptr = &bus_ptr->devices[bus_ptr->device_count++];
    device_ptr->address = address;
    device_ptr->op = op;
    device_ptr->target_ptr = target_ptr;
    return VSF_ERR_NONE;
}

void vsf_sim_i2c_bus_detach_all(vsf_sim_i2c_bus_t *bus_ptr)
{
    VSF_HAL_ASSERT(bus_ptr != NULL);
    bus_ptr->device_count = 0;
    bus_ptr->selected = NULL;
    bus_ptr->active = false;
}

void vsf_sim_i2c_advance(vsf_sim_i2c_bus_t *bus_ptr, uint64_t ticks)
{
    VSF_HAL_ASSERT(bus_ptr != NULL);
    uint64_t target_tick = bus_ptr->tick + ticks;

    while (true) {
        vsf_sim_i2c_t *next_ptr = NULL;
        uint64_t next_tick = UINT64_MAX;
        for (uint_fast16_t i = 0; i < bus_ptr->controller_count; i++) {
            vsf_sim_i2c_t *i2c_ptr = bus_ptr->controllers[i];
            if (i2c_ptr->is_busy && (i2c_ptr->request.due_tick <= target_tick)
            &&  (i2c_ptr->request.due_tick < next_tick)) {
                next_ptr = i2c_ptr;
                next_tick = i2c_ptr->request.due_tick;
            }
        }
        if (next_ptr == NULL) {
            break;
        }
        bus_ptr->tick = next_tick;
        __vsf_sim_i2c_execute(next_ptr);
    }
    bus_ptr->tick = target_tick;
}

uint64_t vsf_sim_i2c_now(vsf_sim_i2c_bus_t *bus_ptr)
{
    VSF_HAL_ASSERT(bus_ptr != NULL);
    return bus_ptr->tick;
}

void vsf_sim_i2c_trace_clear(vsf_sim_i2c_bus_t *bus_ptr)
{
    VSF_HAL_ASSERT(bus_ptr != NULL);
    bus_ptr->trace_count = 0;
}

uint_fast16_t vsf_sim_i2c_trace_count(vsf_sim_i2c_bus_t *bus_ptr)
{
    VSF_HAL_ASSERT(bus_ptr != NULL);
    return bus_ptr->trace_count;
}

const vsf_sim_i2c_trace_t *vsf_sim_i2c_trace_get(vsf_sim_i2c_bus_t *bus_ptr,
                                                 uint_fast16_t index)
{
    VSF_HAL_ASSERT(bus_ptr != NULL);
    if (index >= bus_ptr->trace_count) {
        return NULL;
    }
    return &bus_ptr->trace[index];
}

void vsf_sim_i2c_construct(vsf_sim_i2c_t *i2c_ptr,
                           vsf_sim_i2c_bus_t *bus_ptr)
{
    VSF_HAL_ASSERT(i2c_ptr != NULL);
    VSF_HAL_ASSERT(bus_ptr != NULL);
    VSF_HAL_ASSERT(bus_ptr->controller_count < VSF_SIM_I2C_CFG_MAX_CONTROLLERS);

    memset(i2c_ptr, 0, sizeof(*i2c_ptr));
#if VSF_I2C_CFG_MULTI_CLASS == ENABLED
    i2c_ptr->use_as__vsf_i2c_t.op = &vsf_sim_i2c_op;
#endif
    i2c_ptr->bus_ptr = bus_ptr;
    bus_ptr->controllers[bus_ptr->controller_count++] = i2c_ptr;
}

static vsf_err_t __vsf_sim_i2c_init(vsf_i2c_t *base_ptr,
                                    vsf_i2c_cfg_t *cfg_ptr)
{
    vsf_sim_i2c_t *i2c_ptr = (vsf_sim_i2c_t *)base_ptr;
    VSF_HAL_ASSERT(i2c_ptr != NULL);
    VSF_HAL_ASSERT(cfg_ptr != NULL);
    i2c_ptr->cfg = *cfg_ptr;
    i2c_ptr->irq_mask = 0;
    i2c_ptr->transferred_count = 0;
    i2c_ptr->is_busy = false;
    i2c_ptr->is_enabled = false;
    i2c_ptr->is_inited = true;
    return VSF_ERR_NONE;
}

static void __vsf_sim_i2c_fini(vsf_i2c_t *base_ptr)
{
    vsf_sim_i2c_t *i2c_ptr = (vsf_sim_i2c_t *)base_ptr;
    VSF_HAL_ASSERT(i2c_ptr != NULL);
    i2c_ptr->is_busy = false;
    i2c_ptr->is_enabled = false;
    i2c_ptr->is_inited = false;
}

static vsf_err_t __vsf_sim_i2c_get_configuration(vsf_i2c_t *base_ptr,
                                                  vsf_i2c_cfg_t *cfg_ptr)
{
    vsf_sim_i2c_t *i2c_ptr = (vsf_sim_i2c_t *)base_ptr;
    VSF_HAL_ASSERT(i2c_ptr != NULL);
    VSF_HAL_ASSERT(cfg_ptr != NULL);
    if (!i2c_ptr->is_inited) {
        return VSF_ERR_NOT_READY;
    }
    *cfg_ptr = i2c_ptr->cfg;
    return VSF_ERR_NONE;
}

static fsm_rt_t __vsf_sim_i2c_enable(vsf_i2c_t *base_ptr)
{
    vsf_sim_i2c_t *i2c_ptr = (vsf_sim_i2c_t *)base_ptr;
    VSF_HAL_ASSERT(i2c_ptr != NULL);
    if (!i2c_ptr->is_inited) {
        return fsm_rt_err;
    }
    i2c_ptr->is_enabled = true;
    return fsm_rt_cpl;
}

static fsm_rt_t __vsf_sim_i2c_disable(vsf_i2c_t *base_ptr)
{
    vsf_sim_i2c_t *i2c_ptr = (vsf_sim_i2c_t *)base_ptr;
    VSF_HAL_ASSERT(i2c_ptr != NULL);
    i2c_ptr->is_enabled = false;
    i2c_ptr->is_busy = false;
    return fsm_rt_cpl;
}

static void __vsf_sim_i2c_irq_enable(vsf_i2c_t *base_ptr,
                                     vsf_i2c_irq_mask_t irq_mask)
{
    vsf_sim_i2c_t *i2c_ptr = (vsf_sim_i2c_t *)base_ptr;
    VSF_HAL_ASSERT(i2c_ptr != NULL);
    i2c_ptr->irq_mask |= irq_mask;
}

static void __vsf_sim_i2c_irq_disable(vsf_i2c_t *base_ptr,
                                      vsf_i2c_irq_mask_t irq_mask)
{
    vsf_sim_i2c_t *i2c_ptr = (vsf_sim_i2c_t *)base_ptr;
    VSF_HAL_ASSERT(i2c_ptr != NULL);
    i2c_ptr->irq_mask &= ~irq_mask;
}

static vsf_i2c_status_t __vsf_sim_i2c_status(vsf_i2c_t *base_ptr)
{
    vsf_sim_i2c_t *i2c_ptr = (vsf_sim_i2c_t *)base_ptr;
    VSF_HAL_ASSERT(i2c_ptr != NULL);
    vsf_i2c_status_t status = { 0 };
    status.is_busy = i2c_ptr->is_busy;
    return status;
}

static vsf_i2c_capability_t __vsf_sim_i2c_capability(vsf_i2c_t *base_ptr)
{
    VSF_HAL_ASSERT(base_ptr != NULL);
    vsf_i2c_capability_t capability = { 0 };
    capability.irq_mask = VSF_I2C_IRQ_MASK_MASTER_TRANSFER_COMPLETE
                        | VSF_I2C_IRQ_MASK_MASTER_ERR
                        | VSF_I2C_IRQ_MASK_MASTER_START_OR_RESTART_DETECT
                        | VSF_I2C_IRQ_MASK_MASTER_STOP_DETECT;
    capability.support_no_start = 1;
    capability.support_no_stop = 1;
    capability.support_restart = 1;
    capability.max_transfer_size = UINT16_MAX;
    capability.min_transfer_size = 0;
    return capability;
}

static fsm_rt_t __vsf_sim_i2c_master_fifo_transfer(
    vsf_i2c_t *base_ptr, uint16_t address, vsf_i2c_cmd_t cmd,
    uint_fast16_t count, uint8_t *buffer_ptr, vsf_i2c_cmd_t *cur_cmd_ptr,
    uint_fast16_t *offset_ptr)
{
    (void)base_ptr;
    (void)address;
    (void)cmd;
    (void)count;
    (void)buffer_ptr;
    (void)cur_cmd_ptr;
    (void)offset_ptr;
    return fsm_rt_err;
}

static vsf_err_t __vsf_sim_i2c_master_request(
    vsf_i2c_t *base_ptr, uint16_t address, vsf_i2c_cmd_t cmd,
    uint_fast16_t count, uint8_t *buffer_ptr)
{
    vsf_sim_i2c_t *i2c_ptr = (vsf_sim_i2c_t *)base_ptr;
    VSF_HAL_ASSERT(i2c_ptr != NULL);
    if (!i2c_ptr->is_inited || !i2c_ptr->is_enabled) {
        return VSF_ERR_NOT_READY;
    }
    if (i2c_ptr->is_busy) {
        return VSF_ERR_BUSY;
    }
    if ((count != 0) && (buffer_ptr == NULL)) {
        return VSF_ERR_INVALID_PTR;
    }
    if ((cmd & ~VSF_I2C_CMD_ALL_BITS_MASK) != 0) {
        return VSF_ERR_INVALID_PARAMETER;
    }
    if ((i2c_ptr->bus_ptr->delivery == VSF_SIM_I2C_DELIVERY_IRQ_THREAD)
    &&  (i2c_ptr->bus_ptr->schedule_fn == NULL)) {
        return VSF_ERR_NOT_READY;
    }

    i2c_ptr->request.address = address;
    i2c_ptr->request.cmd = cmd;
    i2c_ptr->request.count = count;
    i2c_ptr->request.buffer_ptr = buffer_ptr;
    i2c_ptr->request.due_tick = i2c_ptr->bus_ptr->tick
                              + i2c_ptr->bus_ptr->latency;
    i2c_ptr->transferred_count = 0;
    i2c_ptr->is_busy = true;
    if (i2c_ptr->bus_ptr->delivery == VSF_SIM_I2C_DELIVERY_IRQ_THREAD) {
        i2c_ptr->bus_ptr->schedule_fn(
            i2c_ptr->bus_ptr->schedule_target_ptr, i2c_ptr->bus_ptr,
            i2c_ptr->request.due_tick);
    }
    return VSF_ERR_NONE;
}

static uint_fast16_t __vsf_sim_i2c_master_get_transferred_count(
    vsf_i2c_t *base_ptr)
{
    vsf_sim_i2c_t *i2c_ptr = (vsf_sim_i2c_t *)base_ptr;
    VSF_HAL_ASSERT(i2c_ptr != NULL);
    return i2c_ptr->transferred_count;
}

static uint_fast16_t __vsf_sim_i2c_slave_fifo_transfer(
    vsf_i2c_t *base_ptr, bool transmit_or_receive, uint_fast16_t count,
    uint8_t *buffer_ptr)
{
    (void)base_ptr;
    (void)transmit_or_receive;
    (void)count;
    (void)buffer_ptr;
    return 0;
}

static vsf_err_t __vsf_sim_i2c_slave_request(
    vsf_i2c_t *base_ptr, bool transmit_or_receive, uint_fast16_t count,
    uint8_t *buffer_ptr)
{
    (void)base_ptr;
    (void)transmit_or_receive;
    (void)count;
    (void)buffer_ptr;
    return VSF_ERR_NOT_SUPPORT;
}

static uint_fast16_t __vsf_sim_i2c_slave_get_transferred_count(
    vsf_i2c_t *base_ptr)
{
    (void)base_ptr;
    return 0;
}

static vsf_err_t __vsf_sim_i2c_ctrl(vsf_i2c_t *base_ptr,
                                    vsf_i2c_ctrl_t ctrl, void *param)
{
    (void)base_ptr;
    (void)ctrl;
    (void)param;
    return VSF_ERR_NOT_SUPPORT;
}

static vsf_i2c_irq_mask_t __vsf_sim_i2c_irq_clear(
    vsf_i2c_t *base_ptr, vsf_i2c_irq_mask_t irq_mask)
{
    (void)base_ptr;
    (void)irq_mask;
    return 0;
}

const vsf_i2c_op_t vsf_sim_i2c_op = {
    .init = __vsf_sim_i2c_init,
    .fini = __vsf_sim_i2c_fini,
    .get_configuration = __vsf_sim_i2c_get_configuration,
    .enable = __vsf_sim_i2c_enable,
    .disable = __vsf_sim_i2c_disable,
    .irq_enable = __vsf_sim_i2c_irq_enable,
    .irq_disable = __vsf_sim_i2c_irq_disable,
    .status = __vsf_sim_i2c_status,
    .capability = __vsf_sim_i2c_capability,
    .master_fifo_transfer = __vsf_sim_i2c_master_fifo_transfer,
    .master_request = __vsf_sim_i2c_master_request,
    .master_get_transferred_count = __vsf_sim_i2c_master_get_transferred_count,
    .slave_fifo_transfer = __vsf_sim_i2c_slave_fifo_transfer,
    .slave_request = __vsf_sim_i2c_slave_request,
    .slave_get_transferred_count = __vsf_sim_i2c_slave_get_transferred_count,
    .ctrl = __vsf_sim_i2c_ctrl,
    .irq_clear = __vsf_sim_i2c_irq_clear,
};

static vsf_sim_i2c_slave_result_t __vsf_sim_i2c_eeprom_start(
    void *target_ptr, vsf_sim_i2c_bus_t *bus_ptr, bool is_restart)
{
    (void)target_ptr;
    (void)bus_ptr;
    (void)is_restart;
    return VSF_SIM_I2C_SLAVE_ACK;
}

static vsf_sim_i2c_slave_result_t __vsf_sim_i2c_eeprom_address(
    void *target_ptr, vsf_sim_i2c_bus_t *bus_ptr, bool is_read)
{
    vsf_sim_i2c_eeprom_t *eeprom_ptr = target_ptr;
    if (bus_ptr->tick < eeprom_ptr->busy_until) {
        return VSF_SIM_I2C_SLAVE_NAK;
    }
    eeprom_ptr->is_read = is_read;
    if (!is_read) {
        eeprom_ptr->address_value = 0;
        eeprom_ptr->address_count = 0;
        eeprom_ptr->has_page_data = false;
        memset(eeprom_ptr->page_valid, 0, sizeof(eeprom_ptr->page_valid));
    }
    return VSF_SIM_I2C_SLAVE_ACK;
}

static vsf_sim_i2c_slave_result_t __vsf_sim_i2c_eeprom_write_byte(
    void *target_ptr, vsf_sim_i2c_bus_t *bus_ptr, uint8_t data)
{
    vsf_sim_i2c_eeprom_t *eeprom_ptr = target_ptr;
    (void)bus_ptr;
    if (eeprom_ptr->address_count < eeprom_ptr->address_bytes) {
        eeprom_ptr->address_value = (eeprom_ptr->address_value << 8) | data;
        eeprom_ptr->address_count++;
        if (eeprom_ptr->address_count == eeprom_ptr->address_bytes) {
            eeprom_ptr->pointer = eeprom_ptr->address_value % eeprom_ptr->size;
            eeprom_ptr->page_base = eeprom_ptr->pointer
                                   - (eeprom_ptr->pointer % eeprom_ptr->page_size);
            eeprom_ptr->page_offset = eeprom_ptr->pointer % eeprom_ptr->page_size;
        }
        return VSF_SIM_I2C_SLAVE_ACK;
    }

    uint_fast16_t page_slot = eeprom_ptr->page_offset % eeprom_ptr->page_size;
    eeprom_ptr->page_data[page_slot] = data;
    eeprom_ptr->page_valid[page_slot] = true;
    eeprom_ptr->has_page_data = true;
    eeprom_ptr->page_offset = (page_slot + 1) % eeprom_ptr->page_size;
    eeprom_ptr->pointer = (eeprom_ptr->page_base + eeprom_ptr->page_offset)
                        % eeprom_ptr->size;
    return VSF_SIM_I2C_SLAVE_ACK;
}

static vsf_sim_i2c_slave_result_t __vsf_sim_i2c_eeprom_read_byte(
    void *target_ptr, vsf_sim_i2c_bus_t *bus_ptr, uint8_t *data_ptr)
{
    vsf_sim_i2c_eeprom_t *eeprom_ptr = target_ptr;
    (void)bus_ptr;
    *data_ptr = eeprom_ptr->memory[eeprom_ptr->pointer];
    eeprom_ptr->pointer = (eeprom_ptr->pointer + 1) % eeprom_ptr->size;
    return VSF_SIM_I2C_SLAVE_ACK;
}

static void __vsf_sim_i2c_eeprom_stop(void *target_ptr,
                                      vsf_sim_i2c_bus_t *bus_ptr)
{
    vsf_sim_i2c_eeprom_t *eeprom_ptr = target_ptr;
    if (eeprom_ptr->has_page_data) {
        for (uint_fast16_t i = 0; i < eeprom_ptr->page_size; i++) {
            if (eeprom_ptr->page_valid[i]) {
                uint_fast16_t address = (eeprom_ptr->page_base + i)
                                      % eeprom_ptr->size;
                eeprom_ptr->memory[address] = eeprom_ptr->page_data[i];
            }
        }
        eeprom_ptr->busy_until = bus_ptr->tick + eeprom_ptr->write_cycle_ticks;
        eeprom_ptr->has_page_data = false;
    }
}

const vsf_sim_i2c_slave_op_t vsf_sim_i2c_eeprom_op = {
    .start = __vsf_sim_i2c_eeprom_start,
    .address = __vsf_sim_i2c_eeprom_address,
    .write_byte = __vsf_sim_i2c_eeprom_write_byte,
    .read_byte = __vsf_sim_i2c_eeprom_read_byte,
    .stop = __vsf_sim_i2c_eeprom_stop,
};

void vsf_sim_i2c_eeprom_init(vsf_sim_i2c_eeprom_t *eeprom_ptr,
                             uint8_t *memory, uint_fast16_t size,
                             uint_fast16_t page_size,
                             uint_fast8_t address_bytes,
                             uint64_t write_cycle_ticks)
{
    VSF_HAL_ASSERT(eeprom_ptr != NULL);
    VSF_HAL_ASSERT(memory != NULL);
    VSF_HAL_ASSERT(size > 0);
    VSF_HAL_ASSERT((page_size > 0)
                && (page_size <= VSF_SIM_I2C_EEPROM_CFG_MAX_PAGE_SIZE));
    VSF_HAL_ASSERT((address_bytes == 1) || (address_bytes == 2));
    memset(eeprom_ptr, 0, sizeof(*eeprom_ptr));
    eeprom_ptr->memory = memory;
    eeprom_ptr->size = size;
    eeprom_ptr->page_size = page_size;
    eeprom_ptr->address_bytes = address_bytes;
    eeprom_ptr->write_cycle_ticks = write_cycle_ticks;
}

static vsf_sim_i2c_slave_result_t __vsf_sim_i2c_fault_result(
    vsf_sim_i2c_fault_device_t *device_ptr)
{
    switch (device_ptr->fault) {
    case VSF_SIM_I2C_FAULT_NAK:
        return VSF_SIM_I2C_SLAVE_NAK;
    case VSF_SIM_I2C_FAULT_SDA_STUCK:
        return VSF_SIM_I2C_SLAVE_SDA_STUCK;
    case VSF_SIM_I2C_FAULT_ARBITRATION_LOST:
        return VSF_SIM_I2C_SLAVE_ARBITRATION_LOST;
    default:
        return VSF_SIM_I2C_SLAVE_ACK;
    }
}

static vsf_sim_i2c_slave_result_t __vsf_sim_i2c_fault_start(
    void *target_ptr, vsf_sim_i2c_bus_t *bus_ptr, bool is_restart)
{
    (void)target_ptr;
    (void)bus_ptr;
    (void)is_restart;
    return VSF_SIM_I2C_SLAVE_ACK;
}

static vsf_sim_i2c_slave_result_t __vsf_sim_i2c_fault_address(
    void *target_ptr, vsf_sim_i2c_bus_t *bus_ptr, bool is_read)
{
    vsf_sim_i2c_fault_device_t *device_ptr = target_ptr;
    (void)bus_ptr;
    (void)is_read;
    device_ptr->byte_index = 0;
    if (device_ptr->address_nak) {
        return VSF_SIM_I2C_SLAVE_NAK;
    }
    if ((device_ptr->fault != VSF_SIM_I2C_FAULT_NONE)
    &&  (device_ptr->fault_byte == 0)) {
        return __vsf_sim_i2c_fault_result(device_ptr);
    }
    return VSF_SIM_I2C_SLAVE_ACK;
}

static vsf_sim_i2c_slave_result_t __vsf_sim_i2c_fault_byte(
    vsf_sim_i2c_fault_device_t *device_ptr)
{
    device_ptr->byte_index++;
    if ((device_ptr->fault != VSF_SIM_I2C_FAULT_NONE)
    &&  (device_ptr->fault_byte == device_ptr->byte_index)) {
        return __vsf_sim_i2c_fault_result(device_ptr);
    }
    return VSF_SIM_I2C_SLAVE_ACK;
}

static vsf_sim_i2c_slave_result_t __vsf_sim_i2c_fault_write_byte(
    void *target_ptr, vsf_sim_i2c_bus_t *bus_ptr, uint8_t data)
{
    (void)bus_ptr;
    (void)data;
    return __vsf_sim_i2c_fault_byte(target_ptr);
}

static vsf_sim_i2c_slave_result_t __vsf_sim_i2c_fault_read_byte(
    void *target_ptr, vsf_sim_i2c_bus_t *bus_ptr, uint8_t *data_ptr)
{
    vsf_sim_i2c_fault_device_t *device_ptr = target_ptr;
    (void)bus_ptr;
    vsf_sim_i2c_slave_result_t result = __vsf_sim_i2c_fault_byte(device_ptr);
    if (result == VSF_SIM_I2C_SLAVE_ACK) {
        *data_ptr = device_ptr->read_value;
    }
    return result;
}

static void __vsf_sim_i2c_fault_stop(void *target_ptr,
                                     vsf_sim_i2c_bus_t *bus_ptr)
{
    (void)target_ptr;
    (void)bus_ptr;
}

const vsf_sim_i2c_slave_op_t vsf_sim_i2c_fault_device_op = {
    .start = __vsf_sim_i2c_fault_start,
    .address = __vsf_sim_i2c_fault_address,
    .write_byte = __vsf_sim_i2c_fault_write_byte,
    .read_byte = __vsf_sim_i2c_fault_read_byte,
    .stop = __vsf_sim_i2c_fault_stop,
};

void vsf_sim_i2c_fault_device_init(vsf_sim_i2c_fault_device_t *device_ptr,
                                   vsf_sim_i2c_fault_t fault,
                                   uint_fast16_t fault_byte,
                                   bool address_nak, uint8_t read_value)
{
    VSF_HAL_ASSERT(device_ptr != NULL);
    memset(device_ptr, 0, sizeof(*device_ptr));
    device_ptr->fault = fault;
    device_ptr->fault_byte = fault_byte;
    device_ptr->address_nak = address_nak;
    device_ptr->read_value = read_value;
}

#endif
