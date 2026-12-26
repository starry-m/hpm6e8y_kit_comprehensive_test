#ifndef CAN_SERVICE_H
#define CAN_SERVICE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool valid;
    bool pass;
    uint8_t a;
    uint8_t b;
    uint32_t passed;
    uint32_t total;
} can_status_t;

void can_service_init(void);
bool can_service_run_pair(uint8_t a, uint8_t b);
const can_status_t *can_service_get_status(void);

#endif /* CAN_SERVICE_H */
