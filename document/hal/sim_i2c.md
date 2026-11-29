# x86 I2C 仿真驱动

`source/hal/driver/x86/sim/` 提供 Windows 与 Linux 共用的可移植 I2C 主机仿真。驱动实现 `vsf_i2c_op_t`，上层仍通过 `vsf_i2c_init()`、`vsf_i2c_master_request()` 等标准 API 访问。

## 结构

- `vsf_sim_i2c_bus_t`：虚拟总线、从设备表、虚拟时间和轨迹。
- `vsf_sim_i2c_t`：I2C 主机实例；用 `vsf_sim_i2c_construct()` 绑定总线。
- `vsf_sim_i2c_slave_op_t`：从设备的 `start`、`address`、`write_byte`、`read_byte`、`stop` 回调。
- `vsf_sim_i2c_eeprom_t`：24Cxx 风格 EEPROM，支持 1/2 字节存储地址、页写回绕、地址自增和可选写周期 NAK。
- `vsf_sim_i2c_fault_device_t`：可注入地址 NAK、第 N 数据字节 NAK、SDA 卡死和仲裁丢失。

总线轨迹通过 `vsf_sim_i2c_trace_count()` 和 `vsf_sim_i2c_trace_get()` 读取，事件包括 `START`、`RESTART`、地址、读写数据、ACK/NAK、`STOP` 和错误。

## 确定性模式

```c
vsf_sim_i2c_bus_t bus;
vsf_sim_i2c_t i2c;

vsf_sim_i2c_bus_init(&bus, VSF_SIM_I2C_DELIVERY_DETERMINISTIC,
                     1, NULL, NULL);
vsf_sim_i2c_construct(&i2c, &bus);

vsf_i2c_master_request((vsf_i2c_t *)&i2c, address, cmd, count, buffer);
vsf_sim_i2c_advance(&bus, 1);
```

请求在到期前保持 busy。`vsf_sim_i2c_advance()` 在调用者上下文执行总线操作并同步投递已使能的中断回调；相同初始状态、请求和推进序列会产生相同结果与轨迹。

`VSF_SIM_I2C_DELIVERY_IRQ_THREAD` 使用同一执行路径，但请求到来时调用 `schedule_fn`。host 适配层可在该回调中唤醒现有 `vsf_arch_irq_thread_t`，由 IRQ thread 到期后调用 `vsf_sim_i2c_advance()`，并用 `__vsf_arch_irq_start()` / `__vsf_arch_irq_end()` 包围投递窗口。

## 添加从设备

实现一个 `vsf_sim_i2c_slave_op_t`，保存模型状态，并调用：

```c
vsf_sim_i2c_bus_attach(&bus, 0x50, &my_device_op, &my_device);
```

回调返回 `VSF_SIM_I2C_SLAVE_ACK`、`VSF_SIM_I2C_SLAVE_NAK`、`VSF_SIM_I2C_SLAVE_SDA_STUCK` 或 `VSF_SIM_I2C_SLAVE_ARBITRATION_LOST`。模型不应自行调用主机 ISR；事件过滤、完成计数和回调投递由主机驱动统一处理。

## 测试

```sh
cmake -S test/hal/sim_i2c -B test/hal/sim_i2c/build -G Ninja
cmake --build test/hal/sim_i2c/build
ctest --test-dir test/hal/sim_i2c/build --output-on-failure
```

该测试只需要初始化 `source/utilities/3rd-party/PLOOC/raw` 子模块。
