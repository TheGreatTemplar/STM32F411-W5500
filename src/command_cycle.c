#include "command_cycle.h"
#include "board.h"
#include "clock.h"
#include "i2c_console.h"
#include "spi_console.h"
#include "usart_console.h"
#include <stdio.h>
#include <string.h>

typedef struct
{
    union
    {
        spi_command_t spi;
        i2c_command_t i2c;
        char uart[840];
    } command;
    size_t bytes;
    uint32_t delay;
    uint32_t timing;
    uint32_t count;
    uint32_t duration_us;
    uint32_t minimum_us;
    size_t rx_size;
    uint8_t rx[256];
} cycle_item_t;

static cycle_item_t items[4];
static uint32_t bus;
static uint32_t mask;
static uint32_t index_now;
static uint32_t last_index;
static uint32_t error;
static uint32_t started;
static uint32_t deadline;
static uint32_t max_late_us;
static bool running;
static bool waiting_uart;
static bool stopping;
static bool first;

bool command_cycle_running(void)
{
    return running;
}

/* All deadlines are < 2^31 core clocks, including the longest UART frame. */
static bool reached(uint32_t now, uint32_t target)
{
    return (int32_t)(now - target) >= 0;
}

static bool number(const char **text, const char *end, uint32_t *value)
{
    const char *begin = *text;
    *value = 0U;
    while (*text < end && **text >= '0' && **text <= '9')
    {
        const uint32_t digit = (uint32_t)(*(*text)++ - '0');
        if (*value > (UINT32_MAX - digit) / 10U)
        {
            return false;
        }
        *value = *value * 10U + digit;
    }
    return *text != begin;
}

static bool token(const char **text, const char *end, const char *value)
{
    const size_t size = strlen(value);
    if ((size_t)(end - *text) < size || memcmp(*text, value, size) != 0)
    {
        return false;
    }
    *text += size;
    return true;
}

static uint32_t control_request(const char *body, size_t size)
{
    const char *text = body;
    const char *end = body + size;
    uint32_t new_bus;
    uint32_t new_mask;
    uint32_t i;
    if (size == 5U && memcmp(body, "stop\n", 5U) == 0)
    {
        error = 0U;
        stopping = true;
        if (!waiting_uart)
        {
            running = false;
        }
        return 0U;
    }
    if (running || usart_tx_busy())
    {
        return 2U;
    }
    if (!token(&text, end, "start bus=") || !number(&text, end, &new_bus) || new_bus < 1U ||
        new_bus > 3U || !token(&text, end, " mask=") || !number(&text, end, &new_mask) ||
        new_mask == 0U || new_mask > 15U || !token(&text, end, "\n"))
    {
        return 1U;
    }
    bus = new_bus;
    mask = 0U;
    last_index = 0U;
    memset(items, 0, sizeof(items));
    for (i = 0U; i < 4U; ++i)
    {
        cycle_item_t *item = &items[i];
        uint32_t bytes;
        uint64_t bits;
        last_index = i;
        if (!token(&text, end, "delay=") || !number(&text, end, &item->delay) ||
            item->delay > 10000U || !token(&text, end, " timing=") ||
            !number(&text, end, &item->timing) ||
            (item->timing > 1U || (item->delay == 0U && item->timing != 0U)) ||
            !token(&text, end, " bytes=") || !number(&text, end, &bytes) || bytes > 1023U || (new_bus == 3U && bytes > 839U) ||
            !token(&text, end, "\n") || bytes > (size_t)(end - text))
        {
            return 1U;
        }
        item->bytes = bytes;
        if ((new_mask & (1UL << i)) != 0U)
        {
            if (new_bus == 2U)
            {
                spi_command_t *command = &item->command.spi;
                if (!spi_command_parse(text, bytes, command))
                {
                    return 1U;
                }
                bits = ((uint64_t)command->size + command->read_size) * 8U * 1000000U;
                item->minimum_us = (uint32_t)((bits + command->hz - 1U) / command->hz);
            }
            else if (new_bus == 1U)
            {
                i2c_command_t *command = &item->command.i2c;
                if (!i2c_command_parse(text, bytes, command))
                {
                    return 1U;
                }
                bits = ((uint64_t)command->size + command->read_size +
                        (command->operation == 2U ? 2U : 1U)) *
                       9U * 1000000U;
                item->minimum_us = (uint32_t)((bits + command->hz - 1U) / command->hz) + 4U;
            }
            else
            {
                if (!usart_tx_info(text, bytes, &item->minimum_us))
                {
                    return 1U;
                }
                memcpy(item->command.uart, text, bytes);
            }
            /* Reserve dispatch/CS overhead; I2C stretching is checked at completion. */
            if (item->timing == 1U && item->delay * 1000U < item->minimum_us + 50U)
            {
                error = 3U;
                last_index = i;
                return error;
            }
        }
        else if (bytes != 0U)
        {
            return 1U;
        }
        text += bytes;
    }
    if (text != end)
    {
        return 1U;
    }
    bus = new_bus;
    mask = new_mask;
    index_now = 0U;
    while ((mask & (1UL << index_now)) == 0U)
    {
        ++index_now;
    }
    error = 0U;
    max_late_us = 0U;
    first = true;
    waiting_uart = false;
    stopping = false;
    running = true;
    return 0U;
}

uint32_t command_cycle_control(const char *body, size_t size)
{
    const uint32_t result = control_request(body, size);
    if (result != 0U && !running)
    {
        error = result;
    }
    return result;
}

static void completed(uint32_t now)
{
    cycle_item_t *item = &items[index_now];
    const uint32_t clocks = now - started;
    item->duration_us = clocks / BOARD_CYCLES_PER_US;
    ++item->count;
    last_index = index_now;
    deadline = item->timing == 0U ? now + item->delay * (BOARD_CORE_HZ / 1000U)
                                  : started + item->delay * (BOARD_CORE_HZ / 1000U);
    if (item->timing == 1U && reached(now, deadline))
    {
        error = 5U;
        running = false;
        return;
    }
    do
    {
        index_now = (index_now + 1U) % 4U;
    } while ((mask & (1UL << index_now)) == 0U);
    if (stopping)
    {
        running = false;
    }
}

void command_cycle_poll(void)
{
    cycle_item_t *item;
    uint32_t now;
    if (!running)
    {
        return;
    }
    now = DWT->CYCCNT;
    if (waiting_uart)
    {
        if (!usart_tx_busy())
        {
            waiting_uart = false;
            if (!usart_enabled())
            {
                error = 4U;
                running = false;
                return;
            }
            completed(now);
        }
        return;
    }
    if (!first && !reached(now, deadline))
    {
        return;
    }
    if (!first)
    {
        const uint32_t late = (now - deadline) / BOARD_CYCLES_PER_US;
        if (late > max_late_us)
        {
            max_late_us = late;
        }
    }
    first = false;
    item = &items[index_now];
    last_index = index_now;
    started = DWT->CYCCNT;
    if (bus == 2U)
    {
        if (!board_spi_console(&item->command.spi, item->rx))
        {
            error = 4U;
            running = false;
            return;
        }
        item->rx_size = item->command.spi.three_wire != 0U
                            ? item->command.spi.read_size : item->command.spi.size;
    }
    else if (bus == 1U)
    {
        i2c_result_t result;
        const i2c_error_t status = board_i2c_console(&item->command.i2c, item->rx, &result);
        if (status != I2C_OK)
        {
            error = 10U + (uint32_t)status;
            running = false;
            return;
        }
        item->rx_size = result.rx_done;
    }
    else
    {
        if (usart_control(item->command.uart, item->bytes) != 0U)
        {
            error = 4U;
            running = false;
            return;
        }
        waiting_uart = true;
        return;
    }
    completed(DWT->CYCCNT);
}

size_t command_cycle_json(char *json, size_t capacity)
{
    static const char digits[] = "0123456789ABCDEF";
    uint32_t i;
    size_t used;
    int count = snprintf(json, capacity,
                         "{\"running\":%s,\"stopping\":%s,\"bus\":%lu,\"index\":%lu,\"error\":%lu,"
                         "\"max_late_us\":%lu,\"items\":[",
                         running ? "true" : "false", stopping ? "true" : "false",
                         (unsigned long)bus, (unsigned long)(error != 0U ? last_index : index_now),
                         (unsigned long)error, (unsigned long)max_late_us);
    if (count < 0 || (size_t)count >= capacity)
    {
        return 0U;
    }
    used = (size_t)count;
    for (i = 0U; i < 4U; ++i)
    {
        char hex[513];
        char tx_hex[513];
        const uint8_t *tx = bus == 2U ? items[i].command.spi.tx : items[i].command.i2c.tx;
        const size_t tx_size = bus == 2U   ? items[i].command.spi.size
                               : bus == 1U ? items[i].command.i2c.size
                                           : 0U;
        size_t j;
        const size_t safe_tx_size = tx_size <= 256U ? tx_size : 0U;
        for (j = 0U; j < items[i].rx_size; ++j)
        {
            hex[j * 2U] = digits[items[i].rx[j] >> 4U];
            hex[j * 2U + 1U] = digits[items[i].rx[j] & 15U];
        }
        hex[items[i].rx_size * 2U] = '\0';
        for (j = 0U; j < safe_tx_size; ++j)
        {
            tx_hex[j * 2U] = digits[tx[j] >> 4U];
            tx_hex[j * 2U + 1U] = digits[tx[j] & 15U];
        }
        tx_hex[safe_tx_size * 2U] = '\0';
        count = snprintf(
            json + used, capacity - used,
            "%s{\"count\":%lu,\"duration_us\":%lu,\"minimum_us\":%lu,\"rx\":\"%s\",\"tx\":\"%s\"}",
            i == 0U ? "" : ",", (unsigned long)items[i].count, (unsigned long)items[i].duration_us,
            (unsigned long)items[i].minimum_us, hex, tx_hex);
        if (count < 0 || (size_t)count >= capacity - used)
        {
            return 0U;
        }
        used += (size_t)count;
    }
    if (capacity - used < 3U)
    {
        return 0U;
    }
    memcpy(json + used, "]}", 3U);
    return used + 2U;
}
