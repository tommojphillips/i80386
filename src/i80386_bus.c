/* i80386_bus.c
 * Copyright (C) 2026 tommojphillips
 * https://github.com/tommojphillips/
 *
 */

#include "i80386_bus.h"

static void fail_access(i80386_bus_t* binding, int status, int io, int write, uint32_t address, uint32_t width, uint32_t value) {
    binding->status = status;
    binding->io = io;
    binding->write = write;
    binding->address = address;
    binding->width = width;
    binding->value = value;
    longjmp(binding->stop, 1);
}

static uint8_t read_mem_byte(void* context, uint32_t address) {
    i80386_bus_t* binding = context;
    uint8_t value = 0;
    int status = bus_read_memory_byte(binding->bus, address, &value);
    if (status) {
        fail_access(binding, status, 0, 0, address, 1, value);
    }
    return value;
}

static void write_mem_byte(void* context, uint32_t address, uint8_t value) {
    i80386_bus_t* binding = context;
    int status = bus_write_memory_byte(binding->bus, address, value);
    if (status) {
        fail_access(binding, status, 0, 1, address, 1, value);
    }
}

static uint16_t read_mem_word(void* context, uint32_t address) {
    i80386_bus_t* binding = context;
    uint16_t value = 0;
    int status = bus_read_memory_word(binding->bus, address, &value);
    if (status) {
        fail_access(binding, status, 0, 0, address, 2, value);
    }
    return value;
}

static void write_mem_word(void* context, uint32_t address, uint16_t value) {
    i80386_bus_t* binding = context;
    int status = bus_write_memory_word(binding->bus, address, value);
    if (status) {
        fail_access(binding, status, 0, 1, address, 2, value);
    }
}

static uint32_t read_mem_dword(void* context, uint32_t address) {
    i80386_bus_t* binding = context;
    uint32_t value = 0;
    int status = bus_read_memory_dword(binding->bus, address, &value);
    if (status) {
        fail_access(binding, status, 0, 0, address, 4, value);
    }
    return value;
}

static void write_mem_dword(void* context, uint32_t address, uint32_t value) {
    i80386_bus_t* binding = context;
    int status = bus_write_memory_dword(binding->bus, address, value);
    if (status) {
        fail_access(binding, status, 0, 1, address, 4, value);
    }
}

static uint8_t fetch_byte(void* context, uint32_t address) {
    i80386_bus_t* binding = context;
    uint8_t value = read_mem_byte(context, address);
    if (binding->fetch) {
        binding->fetch(binding->context, address, value);
    }
    return value;
}

static uint32_t read_io(void* context, uint16_t port, uint32_t width) {
    i80386_bus_t* binding = context;
    uint32_t value = 0;
    int status = 0;

    if (width == 1) {
        uint8_t byte = 0;
        status = bus_read_io_byte(binding->bus, port, &byte);
        value = byte;
    }
    else if (width == 2) {
        uint16_t word = 0;
        status = bus_read_io_word(binding->bus, port, &word);
        value = word;
    }
    else {
        status = bus_read_io_dword(binding->bus, port, &value);
    }

    if (status) {
        fail_access(binding, status, 1, 0, port, width, 0);
    }

    return value;
}

static void write_io(void* context, uint16_t port, uint32_t width, uint32_t value) {
    i80386_bus_t* binding = context;
    int status = 0;

    if (width == 1) {
        value = (uint8_t)value;
        status = bus_write_io_byte(binding->bus, port, (uint8_t)value);
    }
    else if (width == 2) {
        value = (uint16_t)value;
        status = bus_write_io_word(binding->bus, port, (uint16_t)value);
    }
    else {
        status = bus_write_io_dword(binding->bus, port, value);
    }

    if (status) {
        fail_access(binding, status, 1, 1, port, width, value);
    }
}

int i80386_attach_bus(I80386* cpu, i80386_bus_t* binding) {
    if (!cpu || !binding || !binding->bus || !binding->bus->memory.regions || !binding->bus->io.slots) {
        return 1;
    }

    cpu->funcs = (I80386_FUNCS){
        .exe_mem_byte = fetch_byte,
        .read_mem_byte = read_mem_byte,
        .write_mem_byte = write_mem_byte,
        .user_param = binding,
        .read_mem_word = read_mem_word,
        .write_mem_word = write_mem_word,
        .read_mem_dword = read_mem_dword,
        .write_mem_dword = write_mem_dword,
        .read_io = read_io,
        .write_io = write_io
    };
    return 0;
}
