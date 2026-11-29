#include "hal/driver/x86/sim/sim_i2c.h"
#include "hal/driver/common/i2c/multiplex_i2c.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_ASSERT(__COND)                                                    \
    do {                                                                       \
        if (!(__COND)) {                                                       \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #__COND); \
            return 1;                                                          \
        }                                                                      \
    } while (0)

typedef struct test_irq_log_t {
    unsigned calls;
    vsf_i2c_irq_mask_t mask;
} test_irq_log_t;

static void __test_irq(void *target_ptr, vsf_i2c_t *i2c_ptr,
                       vsf_i2c_irq_mask_t irq_mask)
{
    test_irq_log_t *log_ptr = target_ptr;
    (void)i2c_ptr;
    log_ptr->calls++;
    log_ptr->mask |= irq_mask;
}

static int __init_i2c(vsf_sim_i2c_bus_t *bus_ptr, vsf_sim_i2c_t *i2c_ptr,
                      test_irq_log_t *log_ptr)
{
    vsf_i2c_cfg_t cfg = {
        .mode = VSF_I2C_MODE_MASTER | VSF_I2C_SPEED_STANDARD_MODE
              | VSF_I2C_ADDR_7_BITS,
        .clock_hz = 100000,
        .isr = {
            .handler_fn = __test_irq,
            .target_ptr = log_ptr,
        },
    };
    vsf_sim_i2c_construct(i2c_ptr, bus_ptr);
    TEST_ASSERT(vsf_i2c_init((vsf_i2c_t *)i2c_ptr, &cfg) == VSF_ERR_NONE);
    TEST_ASSERT(vsf_i2c_enable((vsf_i2c_t *)i2c_ptr) == fsm_rt_cpl);
    vsf_i2c_irq_enable((vsf_i2c_t *)i2c_ptr,
                       VSF_I2C_IRQ_MASK_MASTER_TRANSFER_COMPLETE
                     | VSF_I2C_IRQ_MASK_MASTER_ERR
                     | VSF_I2C_IRQ_MASK_MASTER_START_OR_RESTART_DETECT
                     | VSF_I2C_IRQ_MASK_MASTER_STOP_DETECT);
    return 0;
}

static int __test_eeprom(void)
{
    vsf_sim_i2c_bus_t bus;
    vsf_sim_i2c_t i2c;
    vsf_sim_i2c_eeprom_t eeprom;
    test_irq_log_t log = { 0 };
    uint8_t memory[256] = { 0 };
    uint8_t write_data[] = { 0x10, 0xA5, 0x5A, 0x3C };
    uint8_t page_data[] = { 0x1F, 0x11, 0x22, 0x33 };
    uint8_t busy_data[] = { 0x20, 0x99 };
    uint8_t pointer[] = { 0x10 };
    uint8_t read_data[3] = { 0 };

    vsf_sim_i2c_bus_init(&bus, VSF_SIM_I2C_DELIVERY_DETERMINISTIC, 1,
                         NULL, NULL);
    vsf_sim_i2c_eeprom_init(&eeprom, memory, sizeof(memory), 16, 1, 0);
    TEST_ASSERT(vsf_sim_i2c_bus_attach(&bus, 0x50, &vsf_sim_i2c_eeprom_op,
                                       &eeprom) == VSF_ERR_NONE);
    TEST_ASSERT(__init_i2c(&bus, &i2c, &log) == 0);

    TEST_ASSERT(vsf_i2c_master_request((vsf_i2c_t *)&i2c, 0x50,
        VSF_I2C_CMD_START | VSF_I2C_CMD_WRITE | VSF_I2C_CMD_STOP,
        sizeof(write_data), write_data) == VSF_ERR_NONE);
    TEST_ASSERT(vsf_i2c_status((vsf_i2c_t *)&i2c).is_busy);
    TEST_ASSERT(log.calls == 0);
    vsf_sim_i2c_advance(&bus, 1);
    TEST_ASSERT(log.calls == 1);
    TEST_ASSERT((log.mask & VSF_I2C_IRQ_MASK_MASTER_TRANSFER_COMPLETE) != 0);
    TEST_ASSERT((log.mask & VSF_I2C_IRQ_MASK_MASTER_ERR) == 0);
    TEST_ASSERT(!vsf_i2c_status((vsf_i2c_t *)&i2c).is_busy);
    TEST_ASSERT(vsf_i2c_master_get_transferred_count((vsf_i2c_t *)&i2c)
                == sizeof(write_data));
    TEST_ASSERT(memory[0x10] == 0xA5);
    TEST_ASSERT(memory[0x11] == 0x5A);
    TEST_ASSERT(memory[0x12] == 0x3C);

    log.calls = 0;
    log.mask = 0;
    TEST_ASSERT(vsf_i2c_master_request((vsf_i2c_t *)&i2c, 0x50,
        VSF_I2C_CMD_START | VSF_I2C_CMD_WRITE,
        sizeof(pointer), pointer) == VSF_ERR_NONE);
    vsf_sim_i2c_advance(&bus, 1);
    TEST_ASSERT(log.calls == 1);
    TEST_ASSERT(bus.active);

    log.calls = 0;
    log.mask = 0;
    TEST_ASSERT(vsf_i2c_master_request((vsf_i2c_t *)&i2c, 0x50,
        VSF_I2C_CMD_RESTART | VSF_I2C_CMD_READ | VSF_I2C_CMD_STOP,
        sizeof(read_data), read_data) == VSF_ERR_NONE);
    vsf_sim_i2c_advance(&bus, 1);
    TEST_ASSERT(log.calls == 1);
    TEST_ASSERT(memcmp(read_data, &memory[0x10], sizeof(read_data)) == 0);
    TEST_ASSERT(!bus.active);

    log.calls = 0;
    log.mask = 0;
    TEST_ASSERT(vsf_i2c_master_request((vsf_i2c_t *)&i2c, 0x50,
        VSF_I2C_CMD_START | VSF_I2C_CMD_WRITE | VSF_I2C_CMD_STOP,
        sizeof(page_data), page_data) == VSF_ERR_NONE);
    vsf_sim_i2c_advance(&bus, 1);
    TEST_ASSERT(log.calls == 1);
    TEST_ASSERT(memory[0x1F] == 0x11);
    TEST_ASSERT(memory[0x10] == 0x22);
    TEST_ASSERT(memory[0x11] == 0x33);

    eeprom.write_cycle_ticks = 3;
    log.calls = 0;
    log.mask = 0;
    TEST_ASSERT(vsf_i2c_master_request((vsf_i2c_t *)&i2c, 0x50,
        VSF_I2C_CMD_START | VSF_I2C_CMD_WRITE | VSF_I2C_CMD_STOP,
        sizeof(busy_data), busy_data) == VSF_ERR_NONE);
    vsf_sim_i2c_advance(&bus, 1);
    TEST_ASSERT(memory[0x20] == 0x99);
    log.calls = 0;
    log.mask = 0;
    TEST_ASSERT(vsf_i2c_master_request((vsf_i2c_t *)&i2c, 0x50,
        VSF_I2C_CMD_START | VSF_I2C_CMD_WRITE | VSF_I2C_CMD_STOP,
        sizeof(pointer), pointer) == VSF_ERR_NONE);
    vsf_sim_i2c_advance(&bus, 1);
    TEST_ASSERT(log.calls == 1);
    TEST_ASSERT((log.mask & VSF_I2C_IRQ_MASK_MASTER_ADDRESS_NACK) != 0);
    TEST_ASSERT((log.mask & VSF_I2C_IRQ_MASK_MASTER_TRANSFER_COMPLETE) == 0);
    puts("PASS eeprom roundtrip");
    return 0;
}

static int __run_fault(vsf_sim_i2c_fault_t fault, uint_fast16_t fault_byte,
                       bool address_nak, vsf_i2c_irq_mask_t expected_irq,
                       uint_fast16_t expected_count,
                       vsf_sim_i2c_slave_result_t expected_result)
{
    vsf_sim_i2c_bus_t bus;
    vsf_sim_i2c_t i2c;
    vsf_sim_i2c_fault_device_t device;
    test_irq_log_t log = { 0 };
    uint8_t data[] = { 1, 2, 3 };
    bool found_result = false;
    bool found_stop = false;

    vsf_sim_i2c_bus_init(&bus, VSF_SIM_I2C_DELIVERY_DETERMINISTIC, 1,
                         NULL, NULL);
    vsf_sim_i2c_fault_device_init(&device, fault, fault_byte, address_nak,
                                  0xCC);
    TEST_ASSERT(vsf_sim_i2c_bus_attach(&bus, 0x42,
                    &vsf_sim_i2c_fault_device_op, &device) == VSF_ERR_NONE);
    TEST_ASSERT(__init_i2c(&bus, &i2c, &log) == 0);
    TEST_ASSERT(vsf_i2c_master_request((vsf_i2c_t *)&i2c, 0x42,
        VSF_I2C_CMD_START | VSF_I2C_CMD_WRITE | VSF_I2C_CMD_STOP,
        sizeof(data), data) == VSF_ERR_NONE);
    vsf_sim_i2c_advance(&bus, 1);
    TEST_ASSERT(log.calls == 1);
    TEST_ASSERT((log.mask & expected_irq) != 0);
    TEST_ASSERT((log.mask & VSF_I2C_IRQ_MASK_MASTER_TRANSFER_COMPLETE) == 0);
    TEST_ASSERT(vsf_i2c_master_get_transferred_count((vsf_i2c_t *)&i2c)
                == expected_count);
    for (uint_fast16_t i = 0; i < vsf_sim_i2c_trace_count(&bus); i++) {
        const vsf_sim_i2c_trace_t *trace_ptr = vsf_sim_i2c_trace_get(&bus, i);
        if ((trace_ptr->type == VSF_SIM_I2C_TRACE_ERROR)
        &&  (trace_ptr->result == expected_result)) {
            found_result = true;
        }
        if (trace_ptr->type == VSF_SIM_I2C_TRACE_STOP) {
            found_stop = true;
        }
    }
    TEST_ASSERT(found_result);
    TEST_ASSERT(!found_stop);
    return 0;
}

static int __test_errors(void)
{
    TEST_ASSERT(__run_fault(VSF_SIM_I2C_FAULT_NONE, 0, true,
                            VSF_I2C_IRQ_MASK_MASTER_ADDRESS_NACK, 0,
                            VSF_SIM_I2C_SLAVE_NAK) == 0);
    TEST_ASSERT(__run_fault(VSF_SIM_I2C_FAULT_NAK, 2, false,
                            VSF_I2C_IRQ_MASK_MASTER_TX_NACK_DETECT, 1,
                            VSF_SIM_I2C_SLAVE_NAK) == 0);
    TEST_ASSERT(__run_fault(VSF_SIM_I2C_FAULT_SDA_STUCK, 1, false,
                            VSF_I2C_IRQ_MASK_MASTER_TX_NACK_DETECT, 0,
                            VSF_SIM_I2C_SLAVE_SDA_STUCK) == 0);
    TEST_ASSERT(__run_fault(VSF_SIM_I2C_FAULT_ARBITRATION_LOST, 1, false,
                            VSF_I2C_IRQ_MASK_MASTER_ARBITRATION_LOST, 0,
                            VSF_SIM_I2C_SLAVE_ARBITRATION_LOST) == 0);
    puts("PASS error events exactly once");
    return 0;
}

static unsigned __trace_type_count(vsf_sim_i2c_bus_t *bus_ptr,
                                   vsf_sim_i2c_trace_type_t type)
{
    unsigned count = 0;
    for (uint_fast16_t i = 0; i < vsf_sim_i2c_trace_count(bus_ptr); i++) {
        if (vsf_sim_i2c_trace_get(bus_ptr, i)->type == type) {
            count++;
        }
    }
    return count;
}

static int __test_trace(void)
{
    vsf_sim_i2c_bus_t bus;
    vsf_sim_i2c_t i2c;
    vsf_sim_i2c_fault_device_t device;
    test_irq_log_t log = { 0 };
    uint8_t data = 0x77;

    vsf_sim_i2c_bus_init(&bus, VSF_SIM_I2C_DELIVERY_DETERMINISTIC, 1,
                         NULL, NULL);
    vsf_sim_i2c_fault_device_init(&device, VSF_SIM_I2C_FAULT_NONE, 0,
                                  false, 0x11);
    TEST_ASSERT(vsf_sim_i2c_bus_attach(&bus, 0x20,
                    &vsf_sim_i2c_fault_device_op, &device) == VSF_ERR_NONE);
    TEST_ASSERT(__init_i2c(&bus, &i2c, &log) == 0);

    TEST_ASSERT(vsf_i2c_master_request((vsf_i2c_t *)&i2c, 0x20,
        VSF_I2C_CMD_START | VSF_I2C_CMD_WRITE,
        1, &data) == VSF_ERR_NONE);
    vsf_sim_i2c_advance(&bus, 1);
    TEST_ASSERT(__trace_type_count(&bus, VSF_SIM_I2C_TRACE_START) == 1);
    TEST_ASSERT(__trace_type_count(&bus, VSF_SIM_I2C_TRACE_RESTART) == 0);
    TEST_ASSERT(__trace_type_count(&bus, VSF_SIM_I2C_TRACE_STOP) == 0);

    vsf_sim_i2c_trace_clear(&bus);
    TEST_ASSERT(vsf_i2c_master_request((vsf_i2c_t *)&i2c, 0x20,
        VSF_I2C_CMD_RESTART | VSF_I2C_CMD_WRITE,
        1, &data) == VSF_ERR_NONE);
    vsf_sim_i2c_advance(&bus, 1);
    TEST_ASSERT(__trace_type_count(&bus, VSF_SIM_I2C_TRACE_START) == 0);
    TEST_ASSERT(__trace_type_count(&bus, VSF_SIM_I2C_TRACE_RESTART) == 1);
    TEST_ASSERT(__trace_type_count(&bus, VSF_SIM_I2C_TRACE_STOP) == 0);

    vsf_sim_i2c_trace_clear(&bus);
    TEST_ASSERT(vsf_i2c_master_request((vsf_i2c_t *)&i2c, 0x20,
        VSF_I2C_CMD_WRITE | VSF_I2C_CMD_STOP,
        1, &data) == VSF_ERR_NONE);
    vsf_sim_i2c_advance(&bus, 1);
    TEST_ASSERT(__trace_type_count(&bus, VSF_SIM_I2C_TRACE_START) == 0);
    TEST_ASSERT(__trace_type_count(&bus, VSF_SIM_I2C_TRACE_RESTART) == 0);
    TEST_ASSERT(__trace_type_count(&bus, VSF_SIM_I2C_TRACE_STOP) == 1);
    puts("PASS strict START RESTART STOP trace semantics");
    return 0;
}

typedef struct schedule_log_t {
    unsigned calls;
    uint64_t due_tick;
} schedule_log_t;

static void __schedule_irq_thread(void *target_ptr,
                                  vsf_sim_i2c_bus_t *bus_ptr,
                                  uint64_t due_tick)
{
    schedule_log_t *log_ptr = target_ptr;
    (void)bus_ptr;
    log_ptr->calls++;
    log_ptr->due_tick = due_tick;
}

static int __test_irq_thread_hook(void)
{
    vsf_sim_i2c_bus_t bus;
    vsf_sim_i2c_t i2c;
    vsf_sim_i2c_fault_device_t device;
    test_irq_log_t irq_log = { 0 };
    schedule_log_t schedule_log = { 0 };
    uint8_t data = 0;

    vsf_sim_i2c_bus_init(&bus, VSF_SIM_I2C_DELIVERY_IRQ_THREAD, 3,
                         __schedule_irq_thread, &schedule_log);
    vsf_sim_i2c_fault_device_init(&device, VSF_SIM_I2C_FAULT_NONE, 0,
                                  false, 0x6D);
    TEST_ASSERT(vsf_sim_i2c_bus_attach(&bus, 0x30,
                    &vsf_sim_i2c_fault_device_op, &device) == VSF_ERR_NONE);
    TEST_ASSERT(__init_i2c(&bus, &i2c, &irq_log) == 0);
    TEST_ASSERT(vsf_i2c_master_request((vsf_i2c_t *)&i2c, 0x30,
        VSF_I2C_CMD_START | VSF_I2C_CMD_READ | VSF_I2C_CMD_STOP,
        1, &data) == VSF_ERR_NONE);
    TEST_ASSERT(schedule_log.calls == 1);
    TEST_ASSERT(schedule_log.due_tick == 3);
    TEST_ASSERT(irq_log.calls == 0);
    vsf_sim_i2c_advance(&bus, 3);
    TEST_ASSERT(irq_log.calls == 1);
    TEST_ASSERT(data == 0x6D);
    puts("PASS irq-thread scheduling hook");
    return 0;
}

static int __test_multiplex(bool is_first_holder)
{
    vsf_sim_i2c_bus_t bus;
    vsf_sim_i2c_t physical_i2c;
    vsf_sim_i2c_fault_device_t nak_device;
    vsf_sim_i2c_fault_device_t ok_device;
    test_irq_log_t first_log = { 0 };
    test_irq_log_t second_log = { 0 };
    uint8_t first_data = 0x10;
    uint8_t second_data = 0x20;
    vsf_i2c_cfg_t first_cfg = {
        .mode = VSF_I2C_MODE_MASTER,
        .clock_hz = 100000,
        .isr = { .handler_fn = __test_irq, .target_ptr = &first_log },
    };
    vsf_i2c_cfg_t second_cfg = {
        .mode = VSF_I2C_MODE_MASTER,
        .clock_hz = 100000,
        .isr = { .handler_fn = __test_irq, .target_ptr = &second_log },
    };

    vsf_sim_i2c_bus_init(&bus, VSF_SIM_I2C_DELIVERY_DETERMINISTIC, 1,
                         NULL, NULL);
    vsf_sim_i2c_construct(&physical_i2c, &bus);
    vsf_sim_i2c_fault_device_init(&nak_device, VSF_SIM_I2C_FAULT_NAK, 1,
                                  false, 0);
    vsf_sim_i2c_fault_device_init(&ok_device, VSF_SIM_I2C_FAULT_NONE, 0,
                                  false, 0);
    TEST_ASSERT(vsf_sim_i2c_bus_attach(&bus, 0x40,
                    &vsf_sim_i2c_fault_device_op, &nak_device) == VSF_ERR_NONE);
    TEST_ASSERT(vsf_sim_i2c_bus_attach(&bus, 0x41,
                    &vsf_sim_i2c_fault_device_op, &ok_device) == VSF_ERR_NONE);

    describe_multiplexer_i2c(multiplexer, (vsf_i2c_t *)&physical_i2c,
                             first, second);
    TEST_ASSERT(vsf_i2c_init((vsf_i2c_t *)&first, &first_cfg) == VSF_ERR_NONE);
    TEST_ASSERT(vsf_i2c_init((vsf_i2c_t *)&second, &second_cfg) == VSF_ERR_NONE);
    TEST_ASSERT(vsf_i2c_enable((vsf_i2c_t *)&first) == fsm_rt_cpl);
    TEST_ASSERT(vsf_i2c_enable((vsf_i2c_t *)&second) == fsm_rt_cpl);

    vsf_i2c_t *holder_ptr = is_first_holder ? (vsf_i2c_t *)&first
                                            : (vsf_i2c_t *)&second;
    vsf_i2c_t *queued_ptr = is_first_holder ? (vsf_i2c_t *)&second
                                            : (vsf_i2c_t *)&first;
    test_irq_log_t *holder_log_ptr = is_first_holder ? &first_log : &second_log;
    test_irq_log_t *queued_log_ptr = is_first_holder ? &second_log : &first_log;

    vsf_i2c_irq_enable(queued_ptr,
                       VSF_I2C_IRQ_MASK_MASTER_TRANSFER_COMPLETE);

    TEST_ASSERT(vsf_i2c_master_request(holder_ptr, 0x40,
        VSF_I2C_CMD_START | VSF_I2C_CMD_WRITE | VSF_I2C_CMD_STOP,
        1, &first_data) == VSF_ERR_NONE);
    TEST_ASSERT(vsf_i2c_master_request(queued_ptr, 0x41,
        VSF_I2C_CMD_START | VSF_I2C_CMD_WRITE | VSF_I2C_CMD_STOP,
        1, &second_data) == VSF_ERR_NONE);
    vsf_sim_i2c_advance(&bus, 10);

    if (queued_log_ptr->calls != 1) {
        fprintf(stderr,
                "FAIL multiplex %s: queued request completion count=%u "
                "(expected 1); holder was not released after NAK\n",
                is_first_holder ? "first-holder" : "reconfigured-holder",
                queued_log_ptr->calls);
        return 1;
    }
    TEST_ASSERT((queued_log_ptr->mask
               & VSF_I2C_IRQ_MASK_MASTER_TRANSFER_COMPLETE) != 0);
    TEST_ASSERT(holder_log_ptr->calls == 0);
    printf("PASS multiplex %s releases NAK holder and completes queued request\n",
           is_first_holder ? "first-holder" : "reconfigured-holder");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr,
                "usage: %s <eeprom|errors|trace|irq_thread_hook|"
                "multiplex_reconfigured_holder|multiplex_first_holder>\n",
                argv[0]);
        return 2;
    }
    if (strcmp(argv[1], "eeprom") == 0) {
        return __test_eeprom();
    }
    if (strcmp(argv[1], "errors") == 0) {
        return __test_errors();
    }
    if (strcmp(argv[1], "trace") == 0) {
        return __test_trace();
    }
    if (strcmp(argv[1], "irq_thread_hook") == 0) {
        return __test_irq_thread_hook();
    }
    if (strcmp(argv[1], "multiplex_reconfigured_holder") == 0) {
        return __test_multiplex(false);
    }
    if (strcmp(argv[1], "multiplex_first_holder") == 0) {
        return __test_multiplex(true);
    }
    fprintf(stderr, "unknown test: %s\n", argv[1]);
    return 2;
}
