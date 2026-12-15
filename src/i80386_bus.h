/* i80386_bus.h
 * Copyright (C) 2025-2026 Thomas J. Armytage
 * https://github.com/tommojphillips/
 *
 * Intel x86 bus
 */

#ifndef I80386_BUS_H
#define I80386_BUS_H

#include <setjmp.h>
#include "bus.h"
#include "i80386.h"

#define I80386_CACHE_LINE_SIZE 32U
#define I80386_CACHE_SETS 512U
#define I80386_CACHE_WAYS 8U

typedef struct _i80386_cache_line {
    uint32_t base;
    uint8_t valid;
    uint8_t dirty;
    uint8_t data[I80386_CACHE_LINE_SIZE];
} i80386_cache_line_t;

typedef struct _i80386_cache_set {
    i80386_cache_line_t lines[I80386_CACHE_WAYS];
    uint8_t next;
} i80386_cache_set_t;

/* Caller-owned binding. Establish setjmp(stop) before CPU accesses.
 A failed transaction terminates execution with its BUS status and operands */
typedef struct _i80386_bus {
    bus_t* bus;
    void* context;
    void (*fetch)(void* context, uint32_t address, uint8_t value);
    jmp_buf stop;
    int status;
    int io;
    int write;
    uint32_t address;
    uint32_t width;
    uint32_t value;
    const I80386* cpu;
    i80386_cache_set_t cache[I80386_CACHE_SETS];
} i80386_bus_t;

void i80386_invalidate_cache(i80386_bus_t* binding, int write_dirty);
int i80386_attach_bus(I80386* cpu, i80386_bus_t* binding);

#endif
