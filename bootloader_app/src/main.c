#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

#include <stdint.h>
#include <stdbool.h>
#include <cmsis_core.h>

#include "uart_update.h"
#include "flash_update.h"
#include "firmware_metadata.h"


/* Application flash region */
#define APP_START_ADDR  0x10008000U
#define APP_END_ADDR    0x1003A000U

/* RAM region */
#define RAM_START       0x20000000U
#define RAM_END         0x20014000U

#define TEST_FIRMWARE_SIZE  118384U
#define TEST_FIRMWARE_CRC   0x9AE503E7U

#define RUN_METADATA_WRITE_TEST         0
#define RUN_METADATA_COMMIT_TEST        0
#define RUN_METADATA_INVALIDATION_TEST  0


typedef void (*app_entry_t)(void);


/* Boot assert pin: P0.6, active LOW */
static const struct gpio_dt_spec boot_pin =
    GPIO_DT_SPEC_GET(DT_NODELABEL(boot_pin), gpios);


/*
 * Check whether an application is present.
 *
 * Currently validates only the vector table.
 * Full firmware CRC validation will be added later.
 */
static bool application_present(void)
{
    uint32_t app_sp =
        *(volatile uint32_t *)APP_START_ADDR;

    uint32_t app_reset =
        *(volatile uint32_t *)(APP_START_ADDR + 4U);

    bool stack_valid =
        (app_sp >= RAM_START) &&
        (app_sp <= RAM_END) &&
        ((app_sp & 0x7U) == 0U);

    bool reset_valid =
        ((app_reset & 0x1U) != 0U) &&
        ((app_reset & ~0x1U) >= APP_START_ADDR) &&
        ((app_reset & ~0x1U) < APP_END_ADDR);

    return stack_valid && reset_valid;
}


/*
 * Jump to the ADRD3161 application.
 *
 * This preserves the handoff implementation that
 * has already been tested on your hardware.
 */
static void jump_to_application(void)
{
    uint32_t app_sp =
        *(volatile uint32_t *)APP_START_ADDR;

    uint32_t app_reset =
        *(volatile uint32_t *)(APP_START_ADDR + 4U);

    __disable_irq();

    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL = 0;

    SCB->VTOR = APP_START_ADDR;

    __set_MSP(app_sp);

    ((app_entry_t)app_reset)();

    while (1)
    {
    }
}


/*
 * Read and inspect firmware metadata.
 *
 * Stage 4B.1:
 * Read-only operation.
 * Metadata validity does not affect boot decisions.
 */
static void check_firmware_metadata(void)
{
    firmware_metadata_t metadata;

    if (!firmware_metadata_init())
    {
        printk("METADATA: Initialization failed\r\n");
        return;
    }

    if (!firmware_metadata_read(&metadata))
    {
        printk("METADATA: Read failed\r\n");
        return;
    }

    if (firmware_metadata_is_valid(&metadata))
    {
        printk("METADATA: Valid record found\r\n");

        printk("METADATA: Firmware size = %u bytes\r\n",
               (unsigned int)metadata.firmware_size);

        printk("METADATA: Firmware CRC32 = 0x%08X\r\n",
               (unsigned int)metadata.firmware_crc);
    }
    else
    {
        printk("METADATA: No valid record found\r\n");
    }

    // Debug Start
    printk("METADATA: Magic = 0x%08X\r\n",
       (unsigned int)metadata.magic);

    printk("METADATA: Size = %u\r\n",
        (unsigned int)metadata.firmware_size);

    printk("METADATA: CRC = 0x%08X\r\n",
        (unsigned int)metadata.firmware_crc);

    printk("METADATA: Status = 0x%08X\r\n",
        (unsigned int)metadata.status);
    // Debug End
}


/*
 * Enter firmware update mode.
 *
 * Initializes application flash access,
 * checks metadata and starts UART communication.
 */
static void enter_update_mode(void)
{
    if (!flash_update_init())
    {
        printk("FLASH: Initialization failed\r\n");
        uart_update_mode();
        return;
    }

    flash_update_print_info();

    if (!firmware_metadata_init())
    {
        printk("METADATA: Initialization failed\r\n");
        uart_update_mode();
        return;
    }

#if RUN_METADATA_INVALIDATION_TEST

    printk("\r\n=== Metadata Invalidation Test ===\r\n");

    if (firmware_metadata_invalidate())
    {
        printk("METADATA INVALIDATION TEST: PASS\r\n");
    }
    else
    {
        printk("METADATA INVALIDATION TEST: FAIL\r\n");
    }

#endif

#if RUN_METADATA_COMMIT_TEST

    printk("\r\n=== Metadata Commit Test ===\r\n");

    if (firmware_metadata_commit(
            TEST_FIRMWARE_SIZE,
            TEST_FIRMWARE_CRC))
    {
        printk("METADATA COMMIT TEST: PASS\r\n");
    }
    else
    {
        printk("METADATA COMMIT TEST: FAIL\r\n");
    }

#endif

    if (firmware_image_is_valid())
    {
        printk("APPLICATION VALIDATION: PASS\r\n");
    }
    else
    {
        printk("APPLICATION VALIDATION: FAIL\r\n");
    }

    uart_update_mode();
}


/*
 * Bootloader entry point.
 */
int main(void)
{
    int ret;

    printk("=== Bootloader Started ===\r\n");

    /*
     * Initialize boot assert GPIO.
     */
    if (!gpio_is_ready_dt(&boot_pin))
    {
        printk("ERROR: Boot pin not ready\r\n");
        return 0;
    }

    ret = gpio_pin_configure_dt(&boot_pin, GPIO_INPUT);

    if (ret < 0)
    {
        printk("ERROR: Boot pin configuration failed (%d)\r\n",
               ret);
        return 0;
    }

    /*
     * P0.6 is configured as GPIO_ACTIVE_LOW.
     *
     * gpio_pin_get_dt() returns:
     *
     * 1 = P0.6 LOW  (asserted)
     * 0 = P0.6 HIGH (not asserted)
     */
    ret = gpio_pin_get_dt(&boot_pin);

    if (ret < 0)
    {
        printk("ERROR: Boot pin read failed (%d)\r\n",
               ret);
        return 0;
    }

    /*
     * Case 1: Boot pin asserted.
     */
    if (ret == 1)
    {
        printk("Boot pin asserted\r\n");
        printk("Entering firmware update mode\r\n");

        enter_update_mode();
    }

    /*
     * Case 2: Boot pin not asserted,
     * application is present.
     */
    else if (flash_update_init() && firmware_metadata_init() &&
         firmware_image_is_valid() && application_present())
    {
        printk("Jumping to verified application\r\n");
        jump_to_application();
    }

    /*
     * Case 3: Boot pin not asserted,
     * but application is missing.
     */
    else
    {
        printk("No application found\r\n");
        printk("Entering firmware update mode\r\n");

        enter_update_mode();
    }

    return 0;
}