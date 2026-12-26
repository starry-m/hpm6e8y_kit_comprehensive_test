# HPM6E8Y KIT 综合测试工程

面向 **HPM6E8Y KIT HW V2**（HPM6E8YIGN1，板级目录 `hpm6e8y_kit`）的一体化测试固件，Core0 / Core1 双核分工：

| 核心 | 运行环境 | 功能 |
|---|---|---|
| **Core0** | 裸机 | 片内 ESC 的 EtherCAT 从站（ecat_io / SSC）、USB RNDIS + lwIP + Web 控制面板（含 OTA 固件升级）、8 路 CAN 对比测试、CH1115 OLED、32 MB SDRAM 测试、TSNS 内部温度读取 |
| **Core1** | FreeRTOS | CherryECAT EtherCAT 主站（ENET0 + RTL8211E RGMII）、CherrySH 串口 Shell |

两核通过非缓存共享内存 `src/app_shared.h`（0x012FC000）交换主站状态与命令。

## 版本信息

| 组件 | 版本 | 说明 |
|---|---|---|
| **HPM SDK** | **1.13.0** | 位于 `sdk_env_v1.11.0/hpm_sdk`（`VERSION`: 1.13.0） |
| 交叉工具链 | GNU RISC-V GCC 13.2.0 | `rv32imac_zicsr_zifencei_multilib_b_ext-win` |
| 板级目录 | `hpm6e8y_kit` | 基于 HPM6E80 SoC 支持，适配 HPM6E8YIGN1 |
| **CherryECAT** | **v3.0.0**（commit `7cd8915`） | 本地 `C:/MCU/CherryECAT`，已同步上游 `master`（2026-12-06），用于 Core1 主站与 CherrySH 命令 |
| CherryUSB | 1.6.1 | USB0 RNDIS 设备协议栈 |
| lwIP | 2.1.2 | Core0 裸机（NO_SYS）TCP/IP，RNDIS 网卡 DHCP/DNS/HTTP |
| FreeRTOS | V10.5.1 | Core1 内核 |
| CherrySH | 1.0.0 | Core1 串口 Shell（UART0/COM42） |
| HPM OTA | hpm_apps v1.12.0 精简移植 | `middleware/hpm_ota/`，全量升级（CRC32 校验，APP1/APP2 乒乓 + XPI REMAP） |
| EtherCAT SSC | SSC Tool 5.13 生成 | 配置文件 `HPM_ECAT_IO_Config.xml` 1.0.0.0，从站 `ecat_io`（VID `0x0048504D` / PID `1`） |
| 板级配置参考 | `hpm6e00sip` + `app_develop/port` | ESC 端口层；SSC 代码位于 `SSC/` |

## 硬件资源

- 主控：HPM6E8YIGN1，600 MHz 双核 RISC-V，BGA196
- 片内合封：4 MB Flash（XPI0 内部引脚）、2 路百兆 MII PHY（EtherCAT）
- 片外 SDRAM：U19 IS42S16160J-6BLI，32 MB，16 位，接 FEMC `DQ[15:0]`（低 16 位）
- 以太网：RTL8211E，RGMII（ENET0，用于 CherryECAT 主站）
- 8 路 MCAN：TCAN1044 收发器（STB 固定使能）
- 显示：CH1115 OLED，I2C2（PF02=SCL，PF03=SDA，0x3C），页地址模式 + 按页链式 DMA 异步刷新（单次事务 ≤255B）
- 调试：CherryUSB CMSIS-DAP，UART0 控制台（COM42，115200 8N1）
- EtherCAT 从站 IO：输入 PA02/PA03（BOOT0/BOOT1），输出 PE04/PE05

## SDRAM 注意点

- SDRAM 数据线接在 `FEMC.DQ[15:0]` / `DM[1:0]`，因此 `SDRCTRL0.HIGHBAND` 必须为 0（其他 HPM6E00 板卡常接高 16 位并置 1，不能照搬）。
- **不要把 PX07 复用为 `FEMC.DQS`**：HPM6E8Y 合封 Flash 占用 XPI0 CA 内部焊盘，`PX07 = XPI0.CA.D2`，改了会导致 Flash XIP 取指卡死。
- FEMC 使用内部 DQS 回环（`FEMC_DQS_INTERNAL`），并开启延迟单元（`delay_cell_value = 13`）对齐读采样；FEMC 时钟默认 166 MHz。
- 初始化在启动阶段由 `board.c:_init_ext_ram()` 完成（工程定义 `INIT_EXT_RAM_FOR_DATA`）。

## Web 控制面板

1. 用 USB 线连接 PC 与板子 **USB0**，PC 会枚举出 RNDIS 网卡并自动通过 DHCP 获取 `192.168.7.2`（DHCP/DNS 由板子提供）。
2. 浏览器打开 <http://192.168.7.1/> 或 <http://rndis.hpm/>。
3. 面板采用 Fluent 2 风格（支持右上角深/浅色切换），包含 5 个页面：
   - **设备概览**：主站 / ESC 从站 / SDRAM / CAN / 芯片温度读数，系统实时状态与硬件资源
   - **EtherCAT 主站**：链路/扫描/相位状态、WC 进度、PDO 输入输出、超时/损坏统计，Start / Stop / Rescan 与 PDO 下发
   - **ESC 从站**：AL 状态、PDO 尺寸、0x6000 输入 / 0x7010 输出及位指示
   - **板载外设**：SDRAM 测试结果与触发按钮、CAN 通道选择与测试、OLED 说明
   - **固件升级 OTA**：当前运行分区/版本、上传 `.upd` 升级包、进度条与一键重启

页面源码在 `src/web_ui.html`，修改后运行 `python scripts/gen_web_ui.py` 重新生成 `src/web_ui.h`。

## 固件升级 OTA

工程内置二级 Bootloader（BOOTUSER）+ APP1/APP2 双分区乒乓升级，升级在 APP 运行过程中后台写入备用分区，完成后校验 CRC32 并自动重启，由 Bootloader 通过 XPI REMAP 启动新版本（同一份 APP 链接地址同时适配两个分区）。

Flash 分区（`middleware/hpm_ota/inc/hpm_dflashmap.h`，4 MB）：

| 区域 | 偏移 | 大小 | 说明 |
|---|---|---|---|
| BOOTHEADER | 0x000000 | 12 KB | BootROM NOR 配置 + 启动头 |
| BOOTUSER | 0x003000 | 256 KB | 二级 Bootloader（`bootloader/`） |
| USERKEY | 0x043000 | 4 KB | 预留 |
| APP1 | 0x044000 | 888 KB | 应用槽 A（链接地址 0x80044000，入口 0x80045000） |
| APP2 | 0x122000 | 888 KB | 应用槽 B（XPI REMAP 映射到 0x80044000 执行） |
| EEPROM | 0x200000 | 64 KB | ESC EEPROM 仿真（与 `board.h` 保持一致） |
| USER | 0x210000 | 1.9 MB | 预留 |

链接脚本已从 SDK/官方参考复制到工程 `linker/` 下修改（不修改 SDK 原文件）：

- `linker/boot_flash_xip.ld`：基于 SDK `flash_xip.ld`，保留 0x400 NOR 配置、0x1000 启动头、0x3000 入口，FLASH 长度限制到 BOOTUSER 分区末尾。
- `linker/app_flash_xip_ota.ld`：基于官方 hpm_apps otav2 `user_app_flash_xip.ld`，APP 链接到 0x80044000，开头 4 KB 为 `.app_fw_header`，`_start` 位于 0x80045000，APP 槽大小限制 0xDE000。

制作升级包（在工程根目录执行）：

```bat
:: 先正常编译 APP，生成 flash_xip_debug\output\demo.bin
python scripts\pack_ota.py flash_xip_debug\output\demo.bin -o flash_xip_debug\output\demo.upd -v 2
```

- `.upd` = 4 KB `hpm_app_header_t`（magic、版本、长度、CRC32、hash 使能）+ APP body。
- `-v/--version` 必须大于当前运行版本（不传则默认取当前 Unix 时间戳；调试器直接烧录的初始 APP 版本为 1）。
- 当前支持全量升级（不含差分/压缩/加密）。

升级步骤：

1. 打开网页「固件升级 OTA」，选择 `.upd` 文件点击「开始升级」；
2. 设备后台接收并写入备用分区，进度条显示上传与写入状态；
3. 校验通过后设备自动重启，Bootloader 选择版本号更高的有效分区启动；
4. 页面刷新后可在「运行分区 / 当前版本」确认已切换到 APP2（或切回 APP1）。

也可用命令行测试：

```bat
curl -X POST --data-binary @flash_xip_debug\output\demo.upd -H "Content-Type: application/octet-stream" http://192.168.7.1/api/ota
```

## CherryECAT Shell（COM42）

Core1 开启了 CherrySH（UART0，115200 8N1，无密码登录），提示符 `cherry@hpm6e8y_kit:/$`：

```text
help                        # 命令列表（ethercat 在 /bin 下）
ethercat master             # 主站状态 / 链路 / 帧率
ethercat slaves             # 从站列表与 AL 状态
ethercat slaves -v          # 从站详细信息（含端口链路）
ethercat slaves -p 0 -v     # 指定从站详细信息
ethercat pdos               # PDO 映射
ethercat pdo_read -p 0      # 读取当前 PDO 数据
ethercat stop               # 停止主站
ethercat start 1000 0       # 启动主站，周期 1000 us
ethercat rescan             # 重新扫描总线
```

说明：

- 上电发现从站后主站会自动启动一次（与网页一致）；shell `stop` 后不会被自动重启，可用 shell `start` 或网页 `Start` 重新启动。
- shell 与网页操作同一个主站实例，网页状态同步显示。
- Core0 与 Core1 共用 UART0/COM42，网页触发 SDRAM/CAN 测试时 Core0 日志会与 shell 提示符交错，属正常现象。

## 主从自环测试

板上有 1 个千兆 ETH 口（ENET0/RTL8211E）和 2 个 EtherCAT 口（片内 ESC + 内置 PHY）。用网线连接 **ETH 口**与任意 **ECAT 口**：

1. 上电后 PC 获取 `192.168.7.2`，打开网页确认 `master_link` 为 UP；
2. 主站自动扫描（`slave_count=1`）并自动启动，从站 `AL state` 进入 8（OP），`WC=3/3`，`timeouts=0`；
3. 网页 `PDO 输出值` 下发 32 位数据，主站 RxPDO 与从站输出寄存器同步变化，并驱动输出 LED；
4. 网页或 shell `stop` → 从站退回 PRE-OP；`start` 恢复 OP。

也可将 ECAT 口接外部 EtherCAT 主站（如 TwinCAT）单独测试从站。

## CAN 测试

将要测试的两路 CAN 的 CANH-CANH、CANL-CANL 相连，总线两端各加 120 Ω 终端电阻，然后在网页选择通道 A/B 点击运行。未接线时会在第一帧超时并报告 FAIL。

## 内部温度

通过片内 TSNS 读取芯片温度（原始值 1/256 °C），每 500 ms 更新一次，在网页概览与 OLED 第 8 行显示。

## 编译与烧录

依赖：

- `HPM_SDK_BASE` 指向 `C:/MCU/sdk_env_v1.11.0/hpm_sdk`
- `GNURISCV_TOOLCHAIN_PATH` 指向 `C:/MCU/sdk_env_v1.11.0/toolchains/rv32imac_zicsr_zifencei_multilib_b_ext-win`
- CherryECAT v3.0.0（`C:/MCU/CherryECAT`，已同步上游 master；如路径不同可通过 `-DCHERRYECAT_PATH=<path>` 指定）
- 板级配置已内置在工程 `boards/hpm6e8y_kit/`（通过 `BOARD_SEARCH_PATH` 使用，无需再拷到 SDK）
- ESC 端口层已内置在工程 `port/` 下；OTA 中间件已内置在 `middleware/hpm_ota/` 下

编译 Bootloader（BOOTUSER，首次烧录或 Bootloader 变更时）：

```bat
cd /d C:\MCU\app_develop\hpm6e8y_kit_comprehensive_test
mkdir bootloader\flash_xip_debug
cd bootloader\flash_xip_debug
cmake -GNinja -DBOARD=hpm6e8y_kit ^
      -DBOARD_SEARCH_PATH=C:/MCU/app_develop/hpm6e8y_kit_comprehensive_test/boards ^
      -DHPM_BUILD_TYPE=flash_xip -DCMAKE_BUILD_TYPE=debug ..
ninja
cd ..\..
```

编译 APP（链接在 APP1 0x80044000，使用 `linker/app_flash_xip_ota.ld`）：

```bat
cd /d C:\MCU\app_develop\hpm6e8y_kit_comprehensive_test
mkdir flash_xip_debug
cd flash_xip_debug
cmake -GNinja -DBOARD=hpm6e8y_kit ^
      -DBOARD_SEARCH_PATH=C:/MCU/app_develop/hpm6e8y_kit_comprehensive_test/boards ^
      -DHPM_BUILD_TYPE=flash_xip -DCMAKE_BUILD_TYPE=debug ..
ninja
```

配置阶段会通过 `app.yaml` 的 `linked_project` 自动编译 `core1/` 并生成 `src/sec_core_img.c`，Core0 启动后把 Core1 镜像拷贝到其 ILM 并释放 Core1。

烧录（板载 4 MB 片内 Flash，首次需要同时烧录 Bootloader 和 APP）：

```bat
cd /d C:\MCU\app_develop\hpm6e8y_kit_comprehensive_test
openocd -s "%HPM_SDK_BASE%\boards\openocd" -s "%HPM_SDK_BASE%\..\tools\openocd\tcl" -s . ^
        -f probes/cmsis_dap.cfg ^
        -f soc/hpm6e80-single-core.cfg ^
        -f boards/hpm6e8y_kit/hpm6e8y_kit.cfg ^
        -c "adapter speed 200" ^
        -c "init" -c "reset halt" ^
        -c "program bootloader/flash_xip_debug/output/demo.elf verify" ^
        -c "program flash_xip_debug/output/demo.elf verify reset exit"
```

> 本板 CMSIS-DAP 在高速下偶发校验/擦除失败，烧录建议 `adapter speed 200`，若 verify 失败重试一次即可。

板级目录内容：

```text
boards/hpm6e8y_kit/
  hpm6e8y_kit.yaml          板级描述（SDRAM 32M / 片内 Flash 4M / CMSIS-DAP / 特性）
  board.c / board.h         板级初始化（SDRAM 内部 DQS + 延迟单元 13、时钟、外设）
  pinmux.c / pinmux.h       引脚复用（不含 PX07 FEMC DQS）
  clock.c / clock.h         时钟组配置
  hpm6e8y_kit.cfg           OpenOCD 烧录配置（4MB 片内 Flash）
  hpm6e8y_kit_schematic.pdf 原理图
  doc/                      板卡实物图
```

其他 SDK 示例若要使用这块板，可在 cmake 时加
`-DBOARD=hpm6e8y_kit -DBOARD_SEARCH_PATH=C:/MCU/app_develop/hpm6e8y_kit_comprehensive_test/boards`。

> 本板 CMSIS-DAP 在高速下偶发握手失败，烧录建议 `adapter speed 200`。

## 目录结构

```text
CMakeLists.txt        Core0 工程（OTA APP，链接 APP1）
app.yaml              esc 依赖 + core1 linked_project
bootloader/           OTA 二级 Bootloader 工程（BOOTUSER）
boards/hpm6e8y_kit/   板级配置（yaml / board / pinmux / openocd cfg / 原理图）
linker/               工程内链接脚本（boot_flash_xip.ld / app_flash_xip_ota.ld）
middleware/hpm_ota/   官方 hpm_ota 精简移植（flash / hash / header / timer）
ecat_config.h / user_config.h / SSC/ / application/digital_io.c
                      从站 ecat_io 协议栈（SSC 由 SSC Tool 生成）
core1/                Core1 工程（FreeRTOS + CherryECAT master + CherrySH）
port/                 ESC 端口层（hpm_ecat_hw / phy / e2p_emulation）
src/main.c            Core0 主程序
src/web_server.c      lwIP raw TCP HTTP 服务（含 POST /api/ota 流式上传）
src/ota_service.c     OTA 下载/写 Flash/校验/重启服务
src/web_ui.html       网页源码（生成 src/web_ui.h 内嵌到固件）
src/web_ui.h          scripts/gen_web_ui.py 生成
src/sdram_test.c      32 MB SDRAM 读写测试
src/can_service.c     8 路 CAN 对测
src/oled_app.c        CH1115 OLED 动画仪表盘（I2C2 + HDMA 链式描述符异步刷新）
src/temp_service.c    TSNS 内部温度读取
src/app_shared.h      Core0/Core1 共享内存协议
scripts/gen_web_ui.py web_ui.html -> web_ui.h 生成脚本
scripts/pack_ota.py   APP demo.bin -> OTA 全量升级包 .upd 打包脚本
```
