#ifndef TEMP_SERVICE_H
#define TEMP_SERVICE_H

#include <stdbool.h>
#include <stdint.h>

void temp_service_init(void);
void temp_service_update(void);
bool temp_service_is_valid(void);
int32_t temp_service_get_x10(void); /* temperature in 0.1 degC */
float temp_service_get_celsius(void);

#endif /* TEMP_SERVICE_H */
