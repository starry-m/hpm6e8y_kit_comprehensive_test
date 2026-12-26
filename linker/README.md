# Project-local linker scripts

- `boot_flash_xip.ld`: copied from `soc/HPM6E00/HPM6E80/toolchains/gcc/flash_xip.ld`.
  Bootloader starts at 0x80003000 with BootROM boot header at 0x80001000; flash region is limited to
  0x80000000..0x80042FFF so BOOTUSER stays inside its 256 KB partition.
- `app_flash_xip_ota.ld`: based on official HPM `hpm_apps` otav2 `user_app_flash_xip.ld` (HPM6E80, SDK 1.13.x).
  App is linked at APP1 0x80044000 with `.app_fw_header` (4 KB) at the start and entry `_start` at 0x80045000.
  App slot size is limited to 0xDE000 (888 KB) to stay clear of APP2 at 0x80122000 and ESC EEPROM at 0x80200000.

Partition map is in `middleware/hpm_ota/inc/hpm_dflashmap.h`.
