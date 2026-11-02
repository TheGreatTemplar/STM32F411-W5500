#ifndef COMMAND_CYCLE_H
#define COMMAND_CYCLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool command_cycle_running(void);
void command_cycle_poll(void);
uint32_t command_cycle_control(const char *body, size_t size);
size_t command_cycle_json(char *json, size_t capacity);

#endif
