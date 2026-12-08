#include "board.h"
#include "clock.h"
#include "command_cycle.h"
#include "i2c_console.h"
#include "spi_console.h"
#include <stdio.h>
#include <string.h>

static char body[4096];
static char json[4096];
static uint32_t sent[32];
static uint32_t sent_count;
static uint32_t transfer_us = 100U;
static bool fail;
static bool uart_busy;
static bool uart_enabled = true;
static uint32_t uart_minimum = 100U;

#define CHECK(value)                                                                               \
    do                                                                                             \
    {                                                                                              \
        if (!(value))                                                                              \
        {                                                                                          \
            return __LINE__;                                                                       \
        }                                                                                          \
    } while (0)

bool board_spi_console(const spi_command_t *command, uint8_t rx[256])
{
    sent[sent_count++ % 32U] = command->tx[0];
    memset(rx, 0xA5, command->three_wire != 0U ? command->read_size : command->size);
    DWT->CYCCNT += transfer_us * BOARD_CYCLES_PER_US;
    return !fail;
}

i2c_error_t board_i2c_console(const i2c_command_t *command, uint8_t rx[256], i2c_result_t *result)
{
    (void)command;
    memset(rx, 0x5A, 256U);
    memset(result, 0, sizeof(*result));
    result->rx_done = 2U;
    DWT->CYCCNT += transfer_us * BOARD_CYCLES_PER_US;
    return fail ? I2C_NACK : I2C_OK;
}

bool usart_tx_busy(void)
{
    return uart_busy;
}
bool usart_enabled(void)
{
    return uart_enabled;
}
bool usart_tx_info(const char *text, size_t size, uint32_t *duration)
{
    (void)text;
    (void)size;
    *duration = uart_minimum;
    return true;
}
uint32_t usart_control(const char *text, size_t size)
{
    (void)text;
    (void)size;
    ++sent_count;
    uart_busy = true;
    return fail ? 4U : 0U;
}

static uint32_t start(uint32_t bus, uint32_t mask, uint32_t delay, uint32_t timing)
{
    uint32_t i;
    size_t used = (size_t)snprintf(body, sizeof(body), "start bus=%lu mask=%lu\n",
                                   (unsigned long)bus, (unsigned long)mask);
    for (i = 0U; i < 4U; ++i)
    {
        char command[200];
        size_t bytes = 0U;
        if ((mask & (1UL << i)) != 0U)
        {
            const char *format =
                bus == 2U   ? "bus=2 mode=0 hz=24000000 lsb=0 cs_high=0 format=hex\n%02X"
                : bus == 1U ? "bus=1 hz=100000 addr=80 op=2 read=2 format=hex\n%02X"
                            : "tx format=0 eol=0\n%02X";
            bytes = (size_t)snprintf(command, sizeof(command), format, (unsigned int)(i + 1U));
        }
        used +=
            (size_t)snprintf(body + used, sizeof(body) - used, "delay=%lu timing=%lu bytes=%lu\n",
                             (unsigned long)delay, (unsigned long)timing, (unsigned long)bytes);
        memcpy(body + used, command, bytes);
        used += bytes;
    }
    return command_cycle_control(body, used);
}

int test_entry(void);
int test_entry(void)
{
    uint32_t end;
    CHECK(start(2U, 0U, 1U, 0U) == 1U);
    CHECK(start(2U, 1U, 10001U, 0U) == 1U);
    CHECK(start(2U, 1U, 0U, 1U) == 1U);
    CHECK(start(2U, 5U, 3U, 0U) == 0U);
    command_cycle_poll();
    CHECK(sent_count == 1U && sent[0] == 1U);
    end = DWT->CYCCNT;
    DWT->CYCCNT = end + 3U * (BOARD_CORE_HZ / 1000U) - 1U;
    command_cycle_poll();
    CHECK(sent_count == 1U);
    ++DWT->CYCCNT;
    command_cycle_poll();
    CHECK(sent_count == 2U && sent[1] == 3U);
    CHECK(start(2U, 1U, 1U, 0U) == 2U);
    CHECK(command_cycle_control("stop\n", 5U) == 0U && !command_cycle_running());
    sent_count = 0U;
    DWT->CYCCNT = 0xFFFFFF00UL;
    CHECK(start(2U, 1U, 1U, 1U) == 0U);
    command_cycle_poll();
    CHECK(sent_count == 1U);
    DWT->CYCCNT = 0xFFFFFF00UL + BOARD_CORE_HZ / 1000U - 1U;
    command_cycle_poll();
    CHECK(sent_count == 1U);
    ++DWT->CYCCNT;
    command_cycle_poll();
    CHECK(sent_count == 2U);
    CHECK(command_cycle_control("stop\n", 5U) == 0U);
    transfer_us = 1200U;
    CHECK(start(2U, 1U, 1U, 1U) == 0U);
    command_cycle_poll();
    CHECK(!command_cycle_running());
    CHECK(command_cycle_json(json, sizeof(json)) != 0U && strstr(json, "\"error\":5") != NULL);
    transfer_us = 100U;
    fail = true;
    CHECK(start(1U, 2U, 1U, 0U) == 0U);
    command_cycle_poll();
    CHECK(!command_cycle_running());
    CHECK(command_cycle_json(json, sizeof(json)) != 0U && strstr(json, "\"error\":11") != NULL);
    fail = false;
    uart_minimum = 32000U;
    CHECK(start(3U, 1U, 1U, 1U) == 3U);
    CHECK(command_cycle_json(json, sizeof(json)) != 0U);
    CHECK(strstr(json, "\"bus\":3") != NULL);
    CHECK(start(3U, 1U, 1U, 0U) == 0U);
    command_cycle_poll();
    CHECK(uart_busy && command_cycle_running());
    CHECK(command_cycle_control("stop\n", 5U) == 0U && command_cycle_running());
    DWT->CYCCNT += 32U * (BOARD_CORE_HZ / 1000U);
    command_cycle_poll();
    CHECK(command_cycle_running());
    uart_busy = false;
    command_cycle_poll();
    CHECK(!command_cycle_running());
    CHECK(command_cycle_json(json, sizeof(json)) != 0U && strstr(json, "\"count\":1") != NULL);
    uart_minimum = 100U;
    CHECK(start(3U, 1U, 0U, 0U) == 0U);
    command_cycle_poll();
    uart_busy = false;
    uart_enabled = false;
    command_cycle_poll();
    CHECK(!command_cycle_running());
    CHECK(command_cycle_json(json, sizeof(json)) != 0U && strstr(json, "\"error\":4") != NULL);
    {
        const char command[] = "bus=2 mode=0 hz=375000 lsb=1 cs_high=1 format=hex wire=1 read=256\nA1";
        char body[512];
        int size = snprintf(body, sizeof(body),
            "start bus=2 mask=1\ndelay=10 timing=0 bytes=%lu\n%s"
            "delay=0 timing=0 bytes=0\ndelay=0 timing=0 bytes=0\ndelay=0 timing=0 bytes=0\n",
            (unsigned long)(sizeof(command) - 1U), command);
        CHECK(size > 0 && command_cycle_control(body, (size_t)size) == 0U);
        command_cycle_poll();
        CHECK(command_cycle_json(json, sizeof(json)) != 0U);
        CHECK(strstr(json, "\"rx\":\"A5A5A5") != NULL);
        CHECK(strstr(json, "\"minimum_us\":5483") != NULL);
        CHECK(command_cycle_control("stop\n", 5U) == 0U);
    }
    return 0;
}
