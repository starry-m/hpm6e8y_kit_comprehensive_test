/*
 * Full 32MB SDRAM read/write test on FEMC CS0 (IS42S16160J).
 * SDRAM itself is initialized at startup by board.c:_init_ext_ram()
 * (INIT_EXT_RAM_FOR_DATA is defined in CMakeLists.txt).
 */
#include "sdram_test.h"
#include "board.h"
#include "hpm_l1c_drv.h"
#include "hpm_mchtmr_drv.h"

#define TEST_SDRAM_BASE   (0x40000000UL)
#define TEST_SDRAM_SIZE   (32UL * 1024UL * 1024UL)

static sdram_test_result_t s_result;

static inline uint32_t test_pattern(uint32_t offset)
{
    return (offset * 2654435761UL) ^ 0xA5A55A5AUL;
}

const sdram_test_result_t *sdram_test_get_result(void)
{
    return &s_result;
}

bool sdram_test_run(void)
{
    uint64_t t0, t1;
    uint32_t i;
    bool pass = true;

    s_result.run_count++;
    s_result.first_error_addr = 0;
    s_result.expected = 0;
    s_result.actual = 0;

    printf("[sdram] test start: 0x%08x, %lu KB\n", TEST_SDRAM_BASE, (unsigned long) (TEST_SDRAM_SIZE >> 10));

    t0 = mchtmr_get_count(HPM_MCHTMR);
    for (i = 0; i < TEST_SDRAM_SIZE; i += 4U) {
        *(volatile uint32_t *) (TEST_SDRAM_BASE + i) = test_pattern(i);
    }
    if (l1c_dc_is_enabled()) {
        l1c_dc_flush(TEST_SDRAM_BASE, TEST_SDRAM_SIZE);
    }

    for (i = 0; i < TEST_SDRAM_SIZE; i += 4U) {
        uint32_t exp = test_pattern(i);
        uint32_t got = *(volatile uint32_t *) (TEST_SDRAM_BASE + i);
        if (got != exp) {
            pass = false;
            s_result.first_error_addr = TEST_SDRAM_BASE + i;
            s_result.expected = exp;
            s_result.actual = got;
            break;
        }
    }
    t1 = mchtmr_get_count(HPM_MCHTMR);

    {
        uint32_t mchtmr_freq = clock_get_frequency(clock_mchtmr0);
        uint64_t ticks = t1 - t0;
        uint32_t ms = (uint32_t) ((ticks * 1000ULL) / mchtmr_freq);
        if (ms == 0U) {
            ms = 1U;
        }
        s_result.elapsed_ms = ms;
        /* 2 passes (write + read) over 32MB, report single-pass throughput */
        s_result.kbytes_per_sec = (uint32_t) (((uint64_t) (TEST_SDRAM_SIZE >> 10) * 1000ULL) / ms);
    }
    s_result.pass = pass;
    s_result.valid = true;

    if (pass) {
        printf("[sdram] PASS: %lu KB in %lu ms (%lu KB/s write+read)\n",
               (unsigned long) (TEST_SDRAM_SIZE >> 10),
               (unsigned long) s_result.elapsed_ms,
               (unsigned long) s_result.kbytes_per_sec);
    } else {
        printf("[sdram] FAIL @ 0x%08x: expected 0x%08x, got 0x%08x\n",
               (unsigned) s_result.first_error_addr,
               (unsigned) s_result.expected,
               (unsigned) s_result.actual);
    }
    return pass;
}
