/*
 * On-chip temperature sensor (TSNS) on HPM6E00.
 * Raw register T is signed 1/256 degC.
 */
#include "temp_service.h"
#include "board.h"
#include "hpm_clock_drv.h"
#include "hpm_tsns_drv.h"

static bool s_valid;
static int32_t s_temp_x10;

void temp_service_init(void)
{
    clock_add_to_group(clock_tsns, 0);
    tsns_enable_continuous_mode(HPM_TSNS);
    tsns_enable(HPM_TSNS);
}

void temp_service_update(void)
{
    if (tsns_temperature_is_valid(HPM_TSNS)) {
        int32_t raw = (int32_t) TSNS_T_T_GET(HPM_TSNS->T);
        /* raw / 256 = degC; convert to 0.1 degC with rounding */
        s_temp_x10 = (int32_t) (((int64_t) raw * 10 + (raw >= 0 ? 128 : -128)) / 256);
        s_valid = true;
    }
}

bool temp_service_is_valid(void)
{
    return s_valid;
}

int32_t temp_service_get_x10(void)
{
    return s_temp_x10;
}

float temp_service_get_celsius(void)
{
    return (float) s_temp_x10 / 10.0f;
}
