cmake_minimum_required(VERSION 3.16)
project(vsf_sim_i2c_test C)

enable_testing()

get_filename_component(VSF_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(VSF_SIM_I2C_MULTIPLEX_SOURCE
    "${VSF_ROOT}/source/hal/driver/common/i2c/multiplex_i2c.c"
    CACHE FILEPATH "multiplex_i2c.c used by the regression test")

add_executable(vsf_sim_i2c_test
    sim_i2c_test.c
    sim_i2c_test_arch.c
    "${VSF_ROOT}/source/hal/driver/x86/sim/sim_i2c.c"
    "${VSF_ROOT}/source/hal/driver/common/i2c/i2c_common.c"
    "${VSF_SIM_I2C_MULTIPLEX_SOURCE}"
    "${VSF_ROOT}/source/utilities/template/vsf_list.c"
)

target_include_directories(vsf_sim_i2c_test PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}"
    "${VSF_ROOT}/source"
)
target_compile_features(vsf_sim_i2c_test PRIVATE c_std_11)
target_compile_definitions(vsf_sim_i2c_test PRIVATE
    VSF_DRIVER_HEADER="sim_i2c_test_driver.h"
    __CPU_X64__
)
if(WIN32)
    target_compile_definitions(vsf_sim_i2c_test PRIVATE __WIN__)
else()
    target_compile_definitions(vsf_sim_i2c_test PRIVATE __LINUX__)
endif()
if(NOT MSVC)
    target_compile_options(vsf_sim_i2c_test PRIVATE -fms-extensions)
endif()

add_test(NAME sim_i2c_eeprom COMMAND vsf_sim_i2c_test eeprom)
add_test(NAME sim_i2c_errors COMMAND vsf_sim_i2c_test errors)
add_test(NAME sim_i2c_trace COMMAND vsf_sim_i2c_test trace)
add_test(NAME sim_i2c_irq_thread_hook COMMAND vsf_sim_i2c_test irq_thread_hook)
add_test(NAME sim_i2c_multiplex_reconfigured_holder_nak
         COMMAND vsf_sim_i2c_test multiplex_reconfigured_holder)
add_test(NAME sim_i2c_multiplex_first_holder_nak
         COMMAND vsf_sim_i2c_test multiplex_first_holder)
