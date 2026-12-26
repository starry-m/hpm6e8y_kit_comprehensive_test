#ifndef SDRAM_TEST_H
#define SDRAM_TEST_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool valid;
    bool pass;
    uint32_t first_error_addr;
    uint32_t expected;
    uint32_t actual;
    uint32_t elapsed_ms;
    uint32_t kbytes_per_sec;
    uint32_t run_count;
} sdram_test_result_t;

bool sdram_test_run(void);
const sdram_test_result_t *sdram_test_get_result(void);

#endif /* SDRAM_TEST_H */
