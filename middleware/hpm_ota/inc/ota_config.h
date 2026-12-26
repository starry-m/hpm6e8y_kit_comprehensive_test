/*
 * Project OTA configuration for HPM6E8Y KIT.
 */
#ifndef OTA_CONFIG_H
#define OTA_CONFIG_H

#include <stdio.h>
#include <stdlib.h>
#include "hpm_soc.h"

/* Version embedded in a raw (debugger-flashed) application image */
#define HEADER_INIT_VERSION     (1U)

#define ota_malloc(...)         malloc(__VA_ARGS__)
#define ota_free(p)             free(p)

#define HPM_BOOT_FLAG_ADDR      ((uint32_t) HPM_PGPR0)
#define HPM_OTA_INFO_RAM_ADDR   (HPM_BOOT_FLAG_ADDR + 4u)
#define HPM_OTA_USER_EXIP_INDEX (3)
#define HPM_OTA_RETRY_COUNT     (3)

#define CONFIG_HPM_PRINTF(...)  printf(__VA_ARGS__)
#ifndef CONFIG_HPM_DBG_LEVEL
#define CONFIG_HPM_DBG_LEVEL    HPM_DBG_WARNING
#endif
#define CONFIG_HPM_PRINTF_COLOR_ENABLE

#endif /* OTA_CONFIG_H */
