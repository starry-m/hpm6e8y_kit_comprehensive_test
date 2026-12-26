.. _hpm6e8y_kit:

hpm6e8y_kit 开发板
==================

概述
----

本目录为 **HPM6E8Y KIT**（原理图标题 ``tiny_V2``，见同目录
``hpm6e8y_kit_schematic.pdf``）的板级配置。主控为 **HPM6E8YIGN1**
（BGA196，600MHz 双核 RISC-V，合封 4MB Flash、EtherCAT PHY 等），
SDK 中复用 HPM6E80 的 SoC 支持，因此 ``hpm6e8y_kit.yaml`` 中
``soc`` 为 ``HPM6E80``。板面丝印为 **HPM6E8Y KIT HW V2**。

.. image:: doc/hpm6e8y_kit_top.png
   :alt: hpm6e8y_kit top
   :align: center

.. image:: doc/hpm6e8y_kit_bottom.png
   :alt: hpm6e8y_kit bottom
   :align: center

板上主要资源
------------

- 4MB 片内合封 Quad SPI NOR Flash（XPI0，0x80000000）
- 32MB 16 位 SDRAM：U19 IS42S16160J-6BLI（FEMC，0x40000000）
- 8 路 MCAN（TCAN1044，STB 固定使能）及 CAN0~CAN7 总线
- 以太网 RTL8211E（ENET0 RGMII）
- EtherCAT（SiP 内置 PHY）
- I2C2 OLED（PF02/PF03）
- 调试串口 UART0：PA00（TXD）/ PA01（RXD），115200 8N1

SDRAM 说明
----------

- 容量 32MB，16 位，4 bank，13 行 / 9 列地址，CAS latency 3。
- 数据线接在 ``FEMC.DQ[15:0]`` / ``DM[1:0]``（低 16 位），
  因此 ``SDRCTRL0.HIGHBAND`` 必须为 0；其他 HPM6E00 板卡一般把
  SDRAM 接在高 16 位并置 1，不能照搬。
- **不要**把 PX07 复用为 ``FEMC.DQS``：HPM6E8Y 合封 Flash 接在 XPI0 CA
  的内部焊盘上，其中 PX07 是 ``XPI0.CA.D2``，改了会导致 Flash XIP 取指卡死。
  FEMC 改用内部 DQS 回环（``config.dqs = FEMC_DQS_INTERNAL``），并开启
  延迟单元（``delay_cell_value = 13``）对齐读数据采样。
- FEMC 时钟使用默认 166MHz（IS42S16160J-6 为 166MHz 等级）；
  如遇时序余量问题可将 ``board_init_femc_clock()`` 中注释掉的
  133MHz 分频打开。
- 初始化在启动阶段由 ``_init_ext_ram()`` 完成（需要示例工程定义
  ``INIT_EXT_RAM_FOR_DATA``，SDRAM 示例默认已定义）。

调试与下载
----------

- 调试器：CMSIS-DAP（CherryUSB CMSIS-DAP），板级 yaml 中
  ``openocd-probe: cmsis_dap``。
- OpenOCD 板级配置：``boards/openocd/boards/hpm6e8y_kit.cfg``，
  Flash 参数为片内 4MB（``0x7 0x1000``）。

命令示例（在 sdk_env 的 sdk prompt 中执行）::

   cd /d %HPM_SDK_BASE%
   cd samples\drivers\femc\sdram
   mkdir build_ram
   cd build_ram
   cmake -GNinja -DBOARD=hpm6e8y_kit -DCMAKE_BUILD_TYPE=debug ..
   ninja
   cd /d %HPM_SDK_BASE%

   openocd -s boards/openocd -s ../tools/openocd/tcl ^
           -f probes/cmsis_dap.cfg ^
           -f soc/hpm6e80-single-core.cfg ^
           -c "init" -c "reset halt" ^
           -c "load_image samples/drivers/femc/sdram/build_ram/output/demo.elf" ^
           -c "resume 0x0" -c "shutdown"
