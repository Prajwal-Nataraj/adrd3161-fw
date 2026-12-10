#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>
#include <stdint.h>
#include <cmsis_core.h>
#include "uart_update.h"

#define APP_START_ADDR  0x10008000U
#define APP_END_ADDR    0x1003C000U
#define RAM_START       0x20000000U
#define RAM_END         0x20014000U

typedef void (*app_entry_t)(void);

static const struct gpio_dt_spec boot_pin = GPIO_DT_SPEC_GET(DT_NODELABEL(boot_pin), gpios);

static bool application_present(void)
{
    uint32_t app_sp = *(volatile uint32_t *)APP_START_ADDR;         
    uint32_t app_reset = *(volatile uint32_t *)(APP_START_ADDR + 4);
    
    return (((app_sp >= RAM_START) && (app_sp <  RAM_END)) &&
            ((app_reset >= APP_START_ADDR) && (app_reset <  APP_END_ADDR)));
}

static void jump_to_application(void)
{
    uint32_t app_sp = *(volatile uint32_t *)APP_START_ADDR;         
    uint32_t app_reset = *(volatile uint32_t *)(APP_START_ADDR + 4);
 
 __disable_irq();

    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL  = 0;

    SCB->VTOR = APP_START_ADDR;

    __set_MSP(app_sp);

    ((app_entry_t)app_reset)();

    while (1)
    {
    }
}

int main(void)
{
    printk("=== Bootloader Started ===\r\n");

    if (!gpio_is_ready_dt(&boot_pin))
    {
        printk("Boot pin not ready\n");
        return 0;
    }

    gpio_pin_configure_dt(&boot_pin, GPIO_INPUT);

    bool boot_requested = (gpio_pin_get_dt(&boot_pin) == 1);

    if (boot_requested)
    {
        printk("Boot pin asserted\r\n");
        uart_update_mode();
    }
    else if (application_present())
    {
        printk("Jumping to application\r\n");
        jump_to_application();
    }
    else
    {
        printk("No application found\r\n");

        while (1)
        {
            k_sleep(K_SECONDS(1));
        }
    }
}