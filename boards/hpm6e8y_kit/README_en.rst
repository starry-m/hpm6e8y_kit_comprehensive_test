.. _hpm6e8y_kit:

hpm6e8y_kit Board
=================

Overview
--------

This directory contains the board support for the **HPM6E8Y KIT**
(schematic title ``tiny_V2``, see ``hpm6e8y_kit_schematic.pdf``).
The MCU is **HPM6E8YIGN1** (BGA196, 600MHz dual-core RISC-V with
4MB in-package flash and EtherCAT PHYs). It shares the HPM6E80 SoC
support, so ``soc`` is ``HPM6E80`` in ``hpm6e8y_kit.yaml``.
The PCB silkscreen reads **HPM6E8Y KIT HW V2**.

.. image:: doc/hpm6e8y_kit_top.png
   :alt: hpm6e8y_kit top
   :align: center

.. image:: doc/hpm6e8y_kit_bottom.png
   :alt: hpm6e8y_kit bottom
   :align: center

Board resources
---------------

- 4MB in-package Quad SPI NOR flash (XPI0, 0x80000000)
- 32MB 16-bit SDRAM: U19 IS42S16160J-6BLI (FEMC, 0x40000000)
- 8x MCAN (TCAN1044, STB tied enabled)
- Ethernet RTL8211E (ENET0 RGMII), EtherCAT (PHYs inside the SiP)
- I2C2 OLED (PF02/PF03)
- Console UART0: PA00 (TXD) / PA01 (RXD), 115200 8N1

SDRAM
-----

- 32MB, 16-bit, 4 banks, 13 row / 9 column address bits, CAS latency 3.
- Data pins are wired to ``FEMC.DQ[15:0]`` / ``DM[1:0]`` (low half),
  so ``SDRCTRL0.HIGHBAND`` must be 0. Other HPM6E00 boards normally
  wire SDRAM to the high half and set this bit, do not copy that.
- Do **not** mux PX07 as ``FEMC.DQS``: on HPM6E8Y the in-package flash is
  connected to internal XPI0 CA pads and PX07 is ``XPI0.CA.D2``; changing
  it hangs flash XIP execution. FEMC uses internal DQS loopback
  (``config.dqs = FEMC_DQS_INTERNAL``) with the delay cell enabled
  (``delay_cell_value = 13``) to align read data capture.
- FEMC clock runs at the default 166MHz (IS42S16160J-6 is a 166MHz
  part). An optional 133MHz divider is left commented in
  ``board_init_femc_clock()``.
- Initialization is done at startup by ``_init_ext_ram()`` when the
  application defines ``INIT_EXT_RAM_FOR_DATA`` (the sdram sample
  defines it by default).

Debugging
---------

- Probe: CMSIS-DAP (CherryUSB CMSIS-DAP); ``openocd-probe: cmsis_dap``.
- OpenOCD board config: ``boards/openocd/boards/hpm6e8y_kit.cfg``
  with the 4MB in-package flash parameters (``0x7 0x1000``).

Example (inside the sdk_env prompt)::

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
