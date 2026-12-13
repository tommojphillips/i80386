/* i80386_bus.h
 * Copyright (C) 2026 tommojphillips
 * https://github.com/tommojphillips/
 *
 */

#ifndef I80386_BUS_H
#define I80386_BUS_H

#include <setjmp.h>
#include "bus.h"
#include "i80386.h"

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
} i80386_bus_t;

int i80386_attach_bus(I80386* cpu, i80386_bus_t* binding);

#endif
