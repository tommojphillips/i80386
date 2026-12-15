/* cache_test.c
 * Copyright (C) 2026 tommojphillips
 * https://github.com/tommojphillips/
 *
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "i80386_bus.h"

static I80386 cpu;
static bus_t bus;
static i80386_bus_t binding;
static uint8_t ram[0x40000];
static uint8_t rom[0x1000];
static int device_reads;
static uint8_t direct[32];

static int device_read(void* context, uint32_t offset, uint32_t* value) {
    (void)context;
    assert(offset == 31);
    ++device_reads;
    *value = 0xaabbccdd;
    return 0;
}

static void reset_cache(void) {
    i80386_pulse_reset(&cpu);
    assert((cpu.cr0.dword & 0x60000000) == 0x60000000);
    cpu.cs.desc.base = 0;
    cpu.eip = 0;
    cpu.cr0.dword &= ~(I80386_CR0_CD | I80386_CR0_NW);
    cpu.msr.mtrr_default = 0x806;
    memset(ram, 0, sizeof(ram));
}

static void test_invalidate(void) {
    reset_cache();
    memcpy(ram, "\x0f\x08\x0f\x09", 4);
    cpu.funcs.write_mem_dword(&binding, 31, 0x12345678);
    assert(cpu.funcs.read_mem_word(&binding, 31) == 0x5678);
    assert(cpu.funcs.exe_mem_byte(&binding, 34) == 0x12);
    assert(!ram[31] && !ram[34]);
    assert(i80386_execute(&cpu) == I80386_DECODE_OK);
    assert(!cpu.funcs.read_mem_dword(&binding, 31));

    cpu.funcs.write_mem_dword(&binding, 31, 0x12345678);
    assert(i80386_execute(&cpu) == I80386_DECODE_OK);
    assert(!memcmp(ram + 31, "\x78\x56\x34\x12", 4));
    ram[31] = 0x55;
    assert(cpu.funcs.read_mem_byte(&binding, 31) == 0x55);
    cpu.funcs.write_mem_byte(&binding, 31, 0x34);
    i80386_pulse_reset(&cpu);
    assert(cpu.funcs.read_mem_byte(&binding, 31) == 0x55);
}

static void test_replacement(void) {
    uint32_t stride = I80386_CACHE_LINE_SIZE * I80386_CACHE_SETS;

    reset_cache();
    for (uint32_t i = 0; i < I80386_CACHE_WAYS; ++i) {
        cpu.funcs.write_mem_byte(&binding, i * stride, (uint8_t)(i + 1));
        assert(!ram[i * stride]);
    }

    assert(!cpu.funcs.read_mem_byte(&binding, stride * I80386_CACHE_WAYS));
    assert(ram[0] == 1 && !ram[stride]);
    cpu.cr0.dword |= I80386_CR0_CD;
    cpu.funcs.write_mem_byte(&binding, stride, 0x45);
    assert(cpu.funcs.read_mem_byte(&binding, stride) == 0x45 && !ram[stride]);
    cpu.funcs.write_mem_byte(&binding, 0x100, 0x34);
    assert(ram[0x100] == 0x34);
    ram[0x100] = 0x56;
    assert(cpu.funcs.read_mem_byte(&binding, 0x100) == 0x56);
}

static void test_types(void) {
    reset_cache();
    cpu.msr.mtrr_default = 0;
    cpu.funcs.write_mem_byte(&binding, 0x200, 1);
    assert(ram[0x200] == 1);
    cpu.msr.mtrr_default = 0xc06;
    cpu.msr.mtrr_fixed[0] = 0x0406;
    cpu.funcs.write_mem_byte(&binding, 0x200, 2);
    assert(ram[0x200] == 1);
    assert(!cpu.funcs.read_mem_byte(&binding, 0x10000));
    cpu.funcs.write_mem_byte(&binding, 0x10000, 3);
    assert(ram[0x10000] == 3 && cpu.funcs.read_mem_byte(&binding, 0x10000) == 3);

    reset_cache();
    cpu.msr.mtrr_variable[0] = 0x20006;
    cpu.msr.mtrr_variable[1] = 0xfffff0800ULL;
    cpu.msr.mtrr_variable[2] = 0x20004;
    cpu.msr.mtrr_variable[3] = 0xfffff0800ULL;
    cpu.funcs.write_mem_byte(&binding, 0x20000, 4);
    assert(ram[0x20000] == 4);
    cpu.msr.mtrr_variable[4] = 0x21000;
    cpu.msr.mtrr_variable[5] = 0xffffff800ULL;
    cpu.funcs.write_mem_byte(&binding, 0x21000, 5);
    ram[0x21000] = 6;
    assert(cpu.funcs.read_mem_byte(&binding, 0x21000) == 6);
    cpu.funcs.write_mem_dword(&binding, 0x3ffde, 0x12345678);
    assert(!ram[0x3ffde] && direct[0] == 0x34 && direct[1] == 0x12);
    assert(cpu.funcs.read_mem_dword(&binding, 0x3ffde) == 0x12345678);
    assert(cpu.funcs.read_mem_dword(&binding, 0x5001f) == 0xaabbccdd);
    assert(device_reads == 1);
}

static void test_paging(void) {
    uint32_t physical = 0;

    reset_cache();
    /* MOV [0xffe], EAX spans two noncontiguous pages with different PAT entries */
    memcpy(ram + 0x4000, "\x66\xa3\xfe\x0f", 4);
    assert(!bus_write_memory_dword(&bus, 0x1000, 0x2013));
    assert(!bus_write_memory_dword(&bus, 0x2000, 0x4003));
    assert(!bus_write_memory_dword(&bus, 0x2004, 0x6083));
    cpu.msr.pat &= ~(0xffULL << 32);
    cpu.msw.pe = 1;
    cpu.cr3 = 0x1010;
    cpu.cr0.pg = 1;
    cpu.eax = 0x12345678;
    assert(i80386_execute(&cpu) == I80386_DECODE_OK);
    assert(!ram[0x4ffe] && !ram[0x4fff]);
    assert(ram[0x6000] == 0x34 && ram[0x6001] == 0x12);
    assert((ram[0x2000] & 0x60) == 0x60 && (ram[0x2004] & 0x60) == 0x60);
    assert(i80386_page_translation(&cpu, 0xffe, 0, &physical));
    assert(physical == 0x4ffe && cpu.funcs.read_mem_word(&binding, physical) == 0x5678);

    reset_cache();
    assert(!bus_write_memory_dword(&bus, 0x1000, 0x1083));
    cpu.msr.pat &= ~(0xffULL << 32);
    cpu.msw.pe = 1;
    cpu.cr3 = 0x1000;
    cpu.cr4 = I80386_CR4_PSE;
    cpu.cr0.pg = 1;
    assert(i80386_page_translation(&cpu, 0x7000, 0, &physical));
    assert(i80386_page_translation(&cpu, 0x8000, 1, &physical));
    cpu.funcs.write_mem_byte(&binding, physical, 7);
    assert(ram[0x8000] == 7 && ram[0x1000] == 0x83);
    i80386_invalidate_cache(cpu.bus, 1);
    assert(ram[0x1000] == 0xe3);
}

static void test_protected_write_back(void) {
    reset_cache();
    cpu.funcs.write_mem_dword(&binding, 0xffffd52c, 0x12345678);
    assert(cpu.funcs.read_mem_dword(&binding, 0xffffd52c) == 0x12345678);
    assert(!rom[0x52c]);
    if (setjmp(binding.stop)) {
        assert(binding.status == BUS_WRITE_PROTECTED);
        assert(binding.address == 0xffffd520 && binding.width == I80386_CACHE_LINE_SIZE);
        assert(!rom[0x52c]);
        assert(cpu.funcs.read_mem_dword(&binding, 0xffffd52c) == 0x12345678);
        i80386_invalidate_cache(cpu.bus, 0);
        assert(!cpu.funcs.read_mem_dword(&binding, 0xffffd52c));
        return;
    }

    i80386_invalidate_cache(cpu.bus, 1);
    assert(0);
}

static int transfers;
static int reject_transfer;

static int receive_write_back(void* context, uint32_t address, const uint8_t* data, size_t size) {
    assert(context == rom);
    assert(address == 0xffffd520 && size == I80386_CACHE_LINE_SIZE);
    assert(!memcmp(data, rom + 0x520, 12));
    assert(!memcmp(data + 12, "\x80\xf1\x3f\x00", 4));
    assert(!memcmp(data + 16, rom + 0x530, 16));
    ++transfers;
    return reject_transfer;
}

static void test_device_write_back(int slot, memory_region_t* bios) {
    uint32_t stride = I80386_CACHE_SETS * I80386_CACHE_LINE_SIZE;
    reset_cache();
    assert(!memory_map_remove_mregion(&bus.memory, slot));
    bios->param = rom;
    bios->write_back = receive_write_back;
    assert(!memory_map_add_mregion(&bus.memory, bios, &slot));
    memset(rom, 0xa5, sizeof(rom));
    memcpy(ram, "\x0f\x09\x0f\x08", 4);
    cpu.funcs.write_mem_dword(&binding, 0xffffd52c, 0x003ff180);
    cpu.cr0.dword |= I80386_CR0_CD | I80386_CR0_NW;
    assert(!transfers);
    reject_transfer = 1;
    if (!setjmp(binding.stop)) {
        i80386_invalidate_cache(cpu.bus, 1);
        assert(0);
    }

    assert(binding.status == BUS_DEVICE_ERROR && transfers == 1);
    assert(cpu.funcs.read_mem_dword(&binding, 0xffffd52c) == 0x003ff180);
    reject_transfer = 0;
    assert(i80386_execute(&cpu) == I80386_DECODE_OK);
    assert(transfers == 2);
    cpu.cr0.dword &= ~(I80386_CR0_CD | I80386_CR0_NW);
    assert(cpu.funcs.read_mem_dword(&binding, 0xffffd52c) == 0xa5a5a5a5);
    cpu.funcs.write_mem_dword(&binding, 0xffffd52c, 0x003ff180);
    assert(i80386_execute(&cpu) == I80386_DECODE_OK);
    assert(transfers == 2);

    cpu.funcs.write_mem_dword(&binding, 0xffffd52c, 0x003ff180);
    for (uint32_t i = 0; i < I80386_CACHE_WAYS; ++i) {
        assert(!cpu.funcs.read_mem_byte(&binding, 0x1520 + i * stride));
    }

    assert(transfers == 3);
    assert(cpu.funcs.read_mem_dword(&binding, 0xffffd52c) == 0xa5a5a5a5);
}

int main(void) {
    int bios_slot = 0;
    int index = 0;
    memory_region_t memory = {
        .size = sizeof(ram),
        .mask = UINT32_MAX,
        .flags = MREGION_FLAG_BORROWED | MREGION_FLAG_CACHEABLE,
        .data = ram,
        .data_size = sizeof(ram)
    };
    memory_region_t bios = {
        .start = 0xffffd000,
        .size = sizeof(rom),
        .mask = UINT32_MAX,
        .flags = MREGION_FLAG_BORROWED | MREGION_FLAG_CACHEABLE | MREGION_FLAG_WRITE_PROTECTED,
        .data = rom,
        .data_size = sizeof(rom)
    };
    memory_region_t overlay = {
        .start = 0x3ffe0,
        .size = sizeof(direct),
        .mask = UINT32_MAX,
        .flags = MREGION_FLAG_BORROWED,
        .priority = 1,
        .data = direct,
        .data_size = sizeof(direct)
    };
    memory_region_t device = {
        .start = 0x50000,
        .size = 64,
        .mask = UINT32_MAX,
        .flags = MREGION_FLAG_MMIO,
        .read_dword = device_read
    };

    assert(!bus_create(&bus, 4, 1));
    assert(!memory_map_add_mregion(&bus.memory, &memory, &index));
    assert(!memory_map_add_mregion(&bus.memory, &bios, &bios_slot));
    assert(!memory_map_add_mregion(&bus.memory, &overlay, &index));
    assert(!memory_map_add_mregion(&bus.memory, &device, &index));
    binding.bus = &bus;
    assert(!i80386_init(&cpu, CPU_MODEL_I686, &binding));
    if (setjmp(binding.stop)) {
        return 1;
    }

    test_invalidate();
    test_replacement();
    test_types();
    test_paging();
    test_protected_write_back();
    test_device_write_back(bios_slot, &bios);
    bus_destroy(&bus);
    puts("i80386 cache tests passed");
    return 0;
}
