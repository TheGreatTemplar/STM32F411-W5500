#ifndef SPI_CONSOLE_H
#define SPI_CONSOLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SPI_CONSOLE_MAX_BYTES 256U

typedef struct
{
    uint32_t hz;
    uint32_t mode;
    uint32_t lsb_first;
    uint32_t cs_high;
    size_t size;
    uint8_t tx[SPI_CONSOLE_MAX_BYTES];
    uint32_t ascii;
    uint32_t three_wire;
    uint32_t read_size;
} spi_command_t;

typedef struct
{
    uint32_t system_hz;
    uint32_t pclk1_hz;
    uint32_t prescaler;
} spi_clock_plan_t;

bool console_bytes_parse(const char *text, size_t size, bool ascii, uint8_t bytes[256],
                         size_t *count, bool allow_empty);
bool spi_clock_plan(uint32_t hz, spi_clock_plan_t *plan);
bool spi_stored_hz_valid(uint32_t hz);
bool spi_stored_command_parse(const char *text, size_t size, spi_command_t *command);
bool spi_command_parse(const char *text, size_t size, spi_command_t *command);
bool board_spi_console(const spi_command_t *command, uint8_t rx[SPI_CONSOLE_MAX_BYTES]);
bool board_spi_console_config(const spi_command_t *command);

#endif
