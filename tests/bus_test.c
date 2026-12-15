/* bus_test.c
 * Copyright (C) 2026 tommojphillips
 * https://github.com/tommojphillips/
 *
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "i80386_bus.h"

static int read_port(void* context, uint16_t offset, uint32_t* value) {
    int* reads = context;
    assert(offset == 0);
    ++*reads;
    *value = 0x12345678;
    return 0;
}

static void test_io(I80386* cpu, i80386_bus_t* binding, uint8_t* ram, const int* reads) {
    /* IN EAX, DX followed by INSD and an unsupported IN AX, DX */
    static const uint8_t program[] = { 0x66, 0xed, 0x66, 0x6d, 0xed };

    i80386_pulse_reset(cpu);
    cpu->cs.desc.base = 0;
    cpu->eip = 0;
    cpu->dx = 0x80;
    cpu->di = 0x100;
    memcpy(ram, program, sizeof(program));

    if (setjmp(binding->stop)) {
        assert(binding->status == BUS_UNSUPPORTED);
        assert(binding->io && !binding->write);
        assert(binding->address == 0x80 && binding->width == 2);
        assert(*reads == 2);
        return;
    }

    assert(i80386_execute(cpu) == I80386_DECODE_OK);
    assert(cpu->eax == 0x12345678 && *reads == 1);
    assert(i80386_execute(cpu) == I80386_DECODE_OK);
    assert(memcmp(ram + 0x100, "\x78\x56\x34\x12", 4) == 0);
    i80386_execute(cpu);
    assert(0);
}

static void test_page_walk(I80386* cpu, i80386_bus_t* binding) {
    uint32_t address = 0;
    uint32_t entry = 0;

    if (setjmp(binding->stop)) {
        assert(0);
        return;
    }

    i80386_pulse_reset(cpu);
    cpu->msw.pe = 1;
    cpu->cr3 = 0x1000;
    cpu->cr4 = I80386_CR4_PSE;
    cpu->cr0.pg = 1;
    assert(bus_write_memory_dword(binding->bus, 0x1004, 0x800083) == BUS_OK);
    assert(i80386_page_translation(cpu, 0x401234, 0, &address));
    assert(address == 0x801234 && cpu->tlb.count == 1);
    assert(bus_read_memory_dword(binding->bus, 0x1004, &entry) == BUS_OK);
    assert(entry == 0x8000a3);
    assert(i80386_page_translation(cpu, 0x402345, 1, &address));
    assert(address == 0x802345 && cpu->tlb.count == 1);
    assert(bus_read_memory_dword(binding->bus, 0x1004, &entry) == BUS_OK);
    assert(entry == 0x8000e3);
}

static void test_rom(I80386* cpu, i80386_bus_t* binding, uint8_t* ram) {
    /* MOV [2000h], EAX */
    static const uint8_t program[] = { 0x66, 0xa3, 0x00, 0x20 };

    i80386_pulse_reset(cpu);
    cpu->cs.desc.base = 0;
    cpu->eip = 0;
    cpu->eax = 0xaabbccdd;
    memcpy(ram, program, sizeof(program));

    if (setjmp(binding->stop)) {
        assert(binding->status == BUS_WRITE_PROTECTED);
        assert(!binding->io && binding->write);
        assert(binding->address == 0x2000 && binding->width == 4);
        assert(binding->value == 0xaabbccdd);
        return;
    }

    i80386_execute(cpu);
    assert(0);
}

int main(void) {
    I80386 cpu = { 0 };
    bus_t bus = { 0 };
    i80386_bus_t binding = { .bus = &bus };
    uint8_t ram[8192] = { 0 };
    uint8_t rom[4] = { 0 };
    int reads = 0;
    int slot = 0;
    memory_region_t memory = {
        .size = sizeof(ram),
        .mask = UINT32_MAX,
        .flags = MREGION_FLAG_BORROWED,
        .data = ram,
        .data_size = sizeof(ram)
    };
    memory_region_t protected_memory = {
        .start = 0x2000,
        .size = sizeof(rom),
        .mask = UINT32_MAX,
        .flags = MREGION_FLAG_BORROWED | MREGION_FLAG_WRITE_PROTECTED,
        .data = rom,
        .data_size = sizeof(rom)
    };
    io_region_t port = {
        .start = 0x80,
        .size = 4,
        .mask = UINT16_MAX,
        .param = &reads,
        .read_dword = read_port
    };

    assert(i80386_init(&cpu, CPU_MODEL_I686, &binding) != 0);
    assert(bus_create(&bus, 2, 1) == BUS_OK);
    assert(memory_map_add_mregion(&bus.memory, &memory, &slot) == MEMORY_MAP_OK);
    assert(memory_map_add_mregion(&bus.memory, &protected_memory, &slot) == MEMORY_MAP_OK);
    assert(io_map_add_region(&bus.io, &port, &slot) == IO_MAP_OK);
    assert(i80386_init(&cpu, CPU_MODEL_I686, &binding) == 0);
    i80386_pulse_reset(&cpu);
    assert(cpu.model == CPU_MODEL_I686 && cpu.funcs.user_param == &binding);
    assert(cpu.funcs.exe_mem_byte && cpu.bus == &binding);
    assert(cpu.cs.desc.base + cpu.eip == 0xfffffff0);
    for (int i = 0; i < I80386_SEGMENT_COUNT; ++i) {
        assert(cpu.segment_registers[i].desc.limit == 0xffff);
        assert(cpu.segment_registers[i].desc.ar.rw && cpu.segment_registers[i].desc.ar.present);
    }

    test_io(&cpu, &binding, ram, &reads);
    test_page_walk(&cpu, &binding);
    test_rom(&cpu, &binding, ram);
    assert(memcmp(rom, "\0\0\0\0", sizeof(rom)) == 0);
    bus_destroy(&bus);
    puts("i80386 BUS tests passed");
    return 0;
}
