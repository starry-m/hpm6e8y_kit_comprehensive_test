/*
 * HPM6E8Y KIT 4 MB in-package flash partition map for OTA (bootuser + APP1/APP2).
 *
 * Layout (offsets from 0x80000000):
 *   0x000000 - 0x000FFF  EXIP info / NOR option / BootROM config (fixed 12 KB)
 *   0x003000 - 0x042FFF  BOOTUSER  (256 KB, second-stage bootloader)
 *   0x043000 - 0x043FFF  USERKEY   (4 KB, reserved, unused)
 *   0x044000 - 0x121FFF  APP1      (888 KB = 0xDE000, normal app slot A)
 *   0x122000 - 0x1FFFFF  APP2      (888 KB = 0xDE000, normal app slot B)
 *   0x200000 - 0x20FFFF  EEPROM    (64 KB, ESC EEPROM emulation, keep in sync with board.h)
 *   0x210000 - 0x3FFFFF  USER      (1.9 MB, reserved)
 *
 * Linker script linker/app_flash_xip_ota.ld uses BOOT_USER_OFFSET = 0x44000.
 */
#ifndef __HPM_DFLASHMAP_H
#define __HPM_DFLASHMAP_H

#define FLASH_SECTOR_SIZE        (0x1000)

#define FLASH_ADDR_BASE          (0x80000000)
#define FLASH_START_ADDR         (0)
#define FLASH_MAX_SIZE           (0x400000)

#define FLASH_EXIP_INFO_ADDR     (FLASH_START_ADDR)
#define FLASH_EXIP_INFO_SIZE     (0x400)

#define FLASH_NORCFG_OPTION_ADDR (FLASH_EXIP_INFO_ADDR + FLASH_EXIP_INFO_SIZE)
#define FLASH_NORCFG_OPTION_SIZE (0xC00)

#define FLASH_BOOT_HEADER_ADDR   (FLASH_NORCFG_OPTION_ADDR + FLASH_NORCFG_OPTION_SIZE)
#define FLASH_BOOT_HEADER_SIZE   (0x2000)

#define FLASH_BOOT_USER_ADDR     (FLASH_BOOT_HEADER_ADDR + FLASH_BOOT_HEADER_SIZE)
#define FLASH_BOOT_USER_SIZE     (0x40000)

#define FLASH_USER_KEY_ADDR      (FLASH_BOOT_USER_ADDR + FLASH_BOOT_USER_SIZE)
#define FLASH_USER_KEY_SIZE      (0x1000)

#define FLASH_USER_APP1_ADDR     (FLASH_USER_KEY_ADDR + FLASH_USER_KEY_SIZE)
#define FLASH_USER_APP1_SIZE     (0xDE000)

#define FLASH_USER_APP2_ADDR     (FLASH_USER_APP1_ADDR + FLASH_USER_APP1_SIZE)
#define FLASH_USER_APP2_SIZE     (0xDE000)

/* Differential / compressed image disabled (partition reserved size = 0) */
#define FLASH_DIFF_APP_ADDR      (FLASH_USER_APP2_ADDR + FLASH_USER_APP2_SIZE)
#define FLASH_DIFF_APP_SIZE      (0)

/* Keep in sync with BOARD_ECAT_FLASH_EMULATE_EEPROM_ADDR in boards/hpm6e8y_kit/board.h */
#define FLASH_EEPROM_ADDR        (0x200000)
#define FLASH_EEPROM_SIZE        (0x10000)

#define FLASH_USER_COMMON_ADDR   (FLASH_EEPROM_ADDR + FLASH_EEPROM_SIZE)
#define FLASH_USER_COMMON_SIZE   (FLASH_MAX_SIZE - FLASH_USER_COMMON_ADDR)

#if ((FLASH_USER_COMMON_ADDR + FLASH_USER_COMMON_SIZE) > FLASH_MAX_SIZE)
#error ("flash map error!\r\n")
#endif

#endif /* __HPM_DFLASHMAP_H */
