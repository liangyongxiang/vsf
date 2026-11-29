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

#ifndef __HAL_DRIVER_X86_SIM_I2C_H__
#define __HAL_DRIVER_X86_SIM_I2C_H__

#include "hal/driver/common/template/vsf_template_i2c.h"

#if VSF_HAL_USE_I2C == ENABLED

#ifdef __cplusplus
extern "C" {
#endif

#ifndef VSF_SIM_I2C_CFG_MAX_DEVICES
#   define VSF_SIM_I2C_CFG_MAX_DEVICES                 16
#endif
#ifndef VSF_SIM_I2C_CFG_MAX_CONTROLLERS
#   define VSF_SIM_I2C_CFG_MAX_CONTROLLERS             8
#endif
#ifndef VSF_SIM_I2C_CFG_TRACE_DEPTH
#   define VSF_SIM_I2C_CFG_TRACE_DEPTH                 512
#endif
#ifndef VSF_SIM_I2C_EEPROM_CFG_MAX_PAGE_SIZE
#   define VSF_SIM_I2C_EEPROM_CFG_MAX_PAGE_SIZE        256
#endif

typedef struct vsf_sim_i2c_bus_t vsf_sim_i2c_bus_t;
typedef struct vsf_sim_i2c_t vsf_sim_i2c_t;

typedef enum vsf_sim_i2c_slave_result_t {
    VSF_SIM_I2C_SLAVE_ACK,
    VSF_SIM_I2C_SLAVE_NAK,
    VSF_SIM_I2C_SLAVE_SDA_STUCK,
    VSF_SIM_I2C_SLAVE_ARBITRATION_LOST,
} vsf_sim_i2c_slave_result_t;

typedef struct vsf_sim_i2c_slave_op_t {
    vsf_sim_i2c_slave_result_t (*start)(void *target_ptr,
                                        vsf_sim_i2c_bus_t *bus_ptr,
                                        bool is_restart);
    vsf_sim_i2c_slave_result_t (*address)(void *target_ptr,
                                          vsf_sim_i2c_bus_t *bus_ptr,
                                          bool is_read);
    vsf_sim_i2c_slave_result_t (*write_byte)(void *target_ptr,
                                             vsf_sim_i2c_bus_t *bus_ptr,
                                             uint8_t data);
    vsf_sim_i2c_slave_result_t (*read_byte)(void *target_ptr,
                                            vsf_sim_i2c_bus_t *bus_ptr,
                                            uint8_t *data_ptr);
    void (*stop)(void *target_ptr, vsf_sim_i2c_bus_t *bus_ptr);
} vsf_sim_i2c_slave_op_t;

typedef struct vsf_sim_i2c_slave_t {
    uint16_t address;
    const vsf_sim_i2c_slave_op_t *op;
    void *target_ptr;
} vsf_sim_i2c_slave_t;

typedef enum vsf_sim_i2c_trace_type_t {
    VSF_SIM_I2C_TRACE_START,
    VSF_SIM_I2C_TRACE_RESTART,
    VSF_SIM_I2C_TRACE_ADDRESS,
    VSF_SIM_I2C_TRACE_WRITE,
    VSF_SIM_I2C_TRACE_READ,
    VSF_SIM_I2C_TRACE_ACK,
    VSF_SIM_I2C_TRACE_NAK,
    VSF_SIM_I2C_TRACE_STOP,
    VSF_SIM_I2C_TRACE_ERROR,
} vsf_sim_i2c_trace_type_t;

typedef struct vsf_sim_i2c_trace_t {
    uint64_t tick;
    vsf_sim_i2c_trace_type_t type;
    vsf_sim_i2c_slave_result_t result;
    uint16_t address;
    uint8_t data;
    bool is_read;
} vsf_sim_i2c_trace_t;

typedef enum vsf_sim_i2c_delivery_t {
    VSF_SIM_I2C_DELIVERY_DETERMINISTIC,
    VSF_SIM_I2C_DELIVERY_IRQ_THREAD,
} vsf_sim_i2c_delivery_t;

typedef void (*vsf_sim_i2c_schedule_fn_t)(void *target_ptr,
                                           vsf_sim_i2c_bus_t *bus_ptr,
                                           uint64_t due_tick);

struct vsf_sim_i2c_bus_t {
    vsf_sim_i2c_slave_t devices[VSF_SIM_I2C_CFG_MAX_DEVICES];
    vsf_sim_i2c_t *controllers[VSF_SIM_I2C_CFG_MAX_CONTROLLERS];
    vsf_sim_i2c_trace_t trace[VSF_SIM_I2C_CFG_TRACE_DEPTH];
    uint_fast16_t device_count;
    uint_fast16_t controller_count;
    uint_fast16_t trace_count;
    uint64_t tick;
    uint64_t latency;
    vsf_sim_i2c_delivery_t delivery;
    vsf_sim_i2c_schedule_fn_t schedule_fn;
    void *schedule_target_ptr;
    vsf_sim_i2c_slave_t *selected;
    uint16_t selected_address;
    bool selected_read;
    bool active;
};

struct vsf_sim_i2c_t {
#if VSF_I2C_CFG_MULTI_CLASS == ENABLED
    vsf_i2c_t use_as__vsf_i2c_t;
#endif
    vsf_sim_i2c_bus_t *bus_ptr;
    vsf_i2c_cfg_t cfg;
    vsf_i2c_irq_mask_t irq_mask;
    struct {
        uint16_t address;
        vsf_i2c_cmd_t cmd;
        uint_fast16_t count;
        uint8_t *buffer_ptr;
        uint64_t due_tick;
    } request;
    uint_fast16_t transferred_count;
    bool is_inited;
    bool is_enabled;
    bool is_busy;
};

typedef struct vsf_sim_i2c_eeprom_t {
    uint8_t *memory;
    uint_fast16_t size;
    uint_fast16_t page_size;
    uint_fast8_t address_bytes;
    uint64_t write_cycle_ticks;
    uint64_t busy_until;
    uint_fast16_t pointer;
    uint_fast16_t address_value;
    uint_fast8_t address_count;
    uint_fast16_t page_base;
    uint_fast16_t page_offset;
    uint8_t page_data[VSF_SIM_I2C_EEPROM_CFG_MAX_PAGE_SIZE];
    bool page_valid[VSF_SIM_I2C_EEPROM_CFG_MAX_PAGE_SIZE];
    bool is_read;
    bool has_page_data;
} vsf_sim_i2c_eeprom_t;

typedef enum vsf_sim_i2c_fault_t {
    VSF_SIM_I2C_FAULT_NONE,
    VSF_SIM_I2C_FAULT_NAK,
    VSF_SIM_I2C_FAULT_SDA_STUCK,
    VSF_SIM_I2C_FAULT_ARBITRATION_LOST,
} vsf_sim_i2c_fault_t;

typedef struct vsf_sim_i2c_fault_device_t {
    vsf_sim_i2c_fault_t fault;
    uint_fast16_t fault_byte;
    bool address_nak;
    uint8_t read_value;
    uint_fast16_t byte_index;
} vsf_sim_i2c_fault_device_t;

extern const vsf_i2c_op_t vsf_sim_i2c_op;
extern const vsf_sim_i2c_slave_op_t vsf_sim_i2c_eeprom_op;
extern const vsf_sim_i2c_slave_op_t vsf_sim_i2c_fault_device_op;

extern void vsf_sim_i2c_bus_init(vsf_sim_i2c_bus_t *bus_ptr,
                                 vsf_sim_i2c_delivery_t delivery,
                                 uint64_t latency,
                                 vsf_sim_i2c_schedule_fn_t schedule_fn,
                                 void *schedule_target_ptr);
extern vsf_err_t vsf_sim_i2c_bus_attach(vsf_sim_i2c_bus_t *bus_ptr,
                                        uint16_t address,
                                        const vsf_sim_i2c_slave_op_t *op,
                                        void *target_ptr);
extern void vsf_sim_i2c_bus_detach_all(vsf_sim_i2c_bus_t *bus_ptr);
extern void vsf_sim_i2c_advance(vsf_sim_i2c_bus_t *bus_ptr, uint64_t ticks);
extern uint64_t vsf_sim_i2c_now(vsf_sim_i2c_bus_t *bus_ptr);
extern void vsf_sim_i2c_trace_clear(vsf_sim_i2c_bus_t *bus_ptr);
extern uint_fast16_t vsf_sim_i2c_trace_count(vsf_sim_i2c_bus_t *bus_ptr);
extern const vsf_sim_i2c_trace_t *vsf_sim_i2c_trace_get(vsf_sim_i2c_bus_t *bus_ptr,
                                                        uint_fast16_t index);

extern void vsf_sim_i2c_construct(vsf_sim_i2c_t *i2c_ptr,
                                  vsf_sim_i2c_bus_t *bus_ptr);
extern void vsf_sim_i2c_eeprom_init(vsf_sim_i2c_eeprom_t *eeprom_ptr,
                                    uint8_t *memory,
                                    uint_fast16_t size,
                                    uint_fast16_t page_size,
                                    uint_fast8_t address_bytes,
                                    uint64_t write_cycle_ticks);
extern void vsf_sim_i2c_fault_device_init(vsf_sim_i2c_fault_device_t *device_ptr,
                                          vsf_sim_i2c_fault_t fault,
                                          uint_fast16_t fault_byte,
                                          bool address_nak,
                                          uint8_t read_value);

#ifdef __cplusplus
}
#endif

#endif
#endif
