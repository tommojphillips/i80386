/* i80386_bus.c
 * Copyright (C) 2025-2026 Thomas J. Armytage
 * https://github.com/tommojphillips/
 *
 * Intel x86 bus
 */

#include <string.h>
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

typedef enum _memory_type {
    MEMORY_UC = 0, /* Uncacheable (Reads and writes bypass the cache completely) */
    MEMORY_WC = 1, /* Write-Combining (Uncacheable, writes are buffered) */
    MEMORY_WT = 4, /* Write-through (Reads are cached; writes update both the cache and memory) */
    MEMORY_WP = 5, /* Write-protected (Reads are cached; writes update memory and invalidate matching cache lines) */
    MEMORY_WB = 6  /* Write-back (Reads are cached; dirty writes are cached; lines are written to RAM only when evicted) */
} memory_type_t;

#define MTRR_ENABLED 0x800U
#define MTRR_FIXED_ENABLED 0x400U
#define MTRR_MASK_VALID 0x800U
#define CACHE_OFFSET_MASK (I80386_CACHE_LINE_SIZE - 1U)

static uint8_t fixed_type(const x86_msr_t* msr, uint32_t address) {
    uint32_t index = 0;
    uint32_t slot = 0;

    if (address < 0x80000) {
        slot = address >> 16;
    }
    else if (address < 0xc0000) {
        index = 1 + ((address - 0x80000) >> 17);
        slot = (address >> 14) & 7;
    }
    else {
        index = 3 + ((address - 0xc0000) >> 15);
        slot = (address >> 12) & 7;
    }

    return (uint8_t)(msr->mtrr_fixed[index] >> (slot * 8));
}
static uint8_t range_type(const x86_msr_t* msr, uint32_t address) {
    uint8_t type = (uint8_t)msr->mtrr_default;
    int matched = 0;

    if (!(msr->mtrr_default & MTRR_ENABLED)) {
        return MEMORY_UC;
    }

    if (address < 0x100000 && (msr->mtrr_default & MTRR_FIXED_ENABLED)) {
        return fixed_type(msr, address);
    }

    for (int i = 0; i < 16; i += 2) {
        uint64_t base = msr->mtrr_variable[i];
        uint64_t mask = msr->mtrr_variable[i + 1];
        uint8_t current = (uint8_t)base;

        if (!(mask & MTRR_MASK_VALID) || ((address ^ base) & mask & ~0xfffULL)) {
            continue;
        }

        if (current == MEMORY_UC) {
            return MEMORY_UC;
        }

        if (!matched || current == type) {
            type = current;
            matched = 1;
        }
        else if ((type == MEMORY_WB && current == MEMORY_WT) || (type == MEMORY_WT && current == MEMORY_WB)) {
            type = MEMORY_WT;
        }
        else {
            /* Treat architecturally undefined overlaps conservatively */
            return MEMORY_UC;
        }
    }

    return type;
}
static uint8_t memory_type(const I80386* cpu, uint32_t address) {
    uint8_t type = range_type(&cpu->msr, address);
    uint8_t page = 0;

    if (!cpu->cr0.pg) {
        return type;
    }

    /* Intel SDM Vol. 3A, effective page-level types for Pentium III.
     UC, UC- and WC all use direct transfers in this model */
    page = (uint8_t)(cpu->msr.pat >> (cpu->pat_index * 8));
    if (page == MEMORY_WB) {
        return type;
    }
    if ((type == MEMORY_WB || type == MEMORY_WT || type == MEMORY_WP) && (page == MEMORY_WT || page == MEMORY_WP)) {
        return page;
    }
    return MEMORY_UC;
}
static void write_back(i80386_bus_t* binding, i80386_cache_line_t* line) {
    if (line->valid && line->dirty) {
        int status = bus_write_back(binding->bus, line->base, line->data, sizeof(line->data));
        if (status) {
            fail_access(binding, status, 0, 1, line->base, I80386_CACHE_LINE_SIZE, line->data[0]);
        }
        line->dirty = 0;
    }
}
static int cacheable_line(const bus_t* bus, uint32_t base) {
    /* Never fetch across an overlay, mirror wrap or MMIO boundary */
    memory_mapping_t mapping = { 0 };
    if (bus_query_memory(bus, base, &mapping)) {
        return 0;
    }
    return mapping.span >= I80386_CACHE_LINE_SIZE && (mapping.region->flags & (MREGION_FLAG_CACHEABLE | MREGION_FLAG_MMIO)) == MREGION_FLAG_CACHEABLE;
}
static i80386_cache_line_t* find_line(i80386_bus_t* binding, uint32_t base, int allocate) {
    i80386_cache_set_t* set = &binding->cache[(base / I80386_CACHE_LINE_SIZE) % I80386_CACHE_SETS];
    i80386_cache_line_t* victim = NULL;
    int status = 0;

    for (uint32_t i = 0; i < I80386_CACHE_WAYS; ++i) {
        i80386_cache_line_t* line = &set->lines[i];
        if (line->valid && line->base == base) {
            return line;
        }
        if (!line->valid && !victim) {
            victim = line;
        }
    }

    if (!allocate || (binding->cpu->cr0.dword & I80386_CR0_CD)) {
        return NULL;
    }

    if (!victim) {
        victim = &set->lines[set->next];
        write_back(binding, victim);
        set->next = (uint8_t)((set->next + 1) % I80386_CACHE_WAYS);
    }

    status = bus_read_memory_block(binding->bus, base, victim->data, sizeof(victim->data));
    if (status) {
        fail_access(binding, status, 0, 0, base, I80386_CACHE_LINE_SIZE, 0);
    }

    victim->base = base;
    victim->valid = 1;
    victim->dirty = 0;
    return victim;
}
static void direct_access(i80386_bus_t* binding, uint32_t address, uint32_t width, int write, uint32_t* value) {
    int status = 0;

    if (width == 1) {
        uint8_t byte = (uint8_t)*value;
        if (write) {
            status = bus_write_memory_byte(binding->bus, address, byte);
        }
        else {
            status = bus_read_memory_byte(binding->bus, address, &byte);
            *value = byte;
        }
    }
    else if (width == 2) {
        uint16_t word = (uint16_t)*value;
        if (write) {
            status = bus_write_memory_word(binding->bus, address, word);
        }
        else {
            status = bus_read_memory_word(binding->bus, address, &word);
            *value = word;
        }
    }
    else if (write) {
        status = bus_write_memory_dword(binding->bus, address, *value);
    }
    else {
        status = bus_read_memory_dword(binding->bus, address, value);
    }

    if (status) {
        fail_access(binding, status, 0, write, address, width, *value);
    }
}
static void memory_access(i80386_bus_t* binding, uint32_t address, uint32_t width, int write, uint32_t* value) {
    const I80386* cpu = binding->cpu;
    uint32_t base = address & ~CACHE_OFFSET_MASK;
    uint32_t offset = address & CACHE_OFFSET_MASK;
    uint8_t type = 0;
    i80386_cache_line_t* line = NULL;

    if (cpu->model != CPU_MODEL_I686 || !(cpu->msr.mtrr_default & MTRR_ENABLED)) {
        direct_access(binding, address, width, write, value);
        return;
    }

    if (offset + width > I80386_CACHE_LINE_SIZE) {
        /* A native device transfer must never turn into multiple byte callbacks.
         Preflight both sides before combining cached and direct buffer accesses */
        if (address > UINT32_MAX - (width - 1)) {
            direct_access(binding, address, width, write, value);
            return;
        }

        for (uint32_t i = 0; i < width; ++i) {
            memory_mapping_t mapping = { 0 };
            uint32_t current = address + i;

            if (bus_query_memory(binding->bus, current, &mapping)) {
                direct_access(binding, address, width, write, value);
                return;
            }

            if (mapping.region->flags & MREGION_FLAG_MMIO) {
                direct_access(binding, address, width, write, value);
                return;
            }

            if (write && (mapping.region->flags & MREGION_FLAG_WRITE_PROTECTED)) {
                uint32_t line_base = current & ~CACHE_OFFSET_MASK;
                if (memory_type(cpu, current) != MEMORY_WB || !cacheable_line(binding->bus, line_base)) {
                    fail_access(binding, BUS_WRITE_PROTECTED, 0, 1, address, width, *value);
                }

                if ((cpu->cr0.dword & I80386_CR0_CD) && !find_line(binding, line_base, 0)) {
                    fail_access(binding, BUS_WRITE_PROTECTED, 0, 1, address, width, *value);
                }
            }
        }

        for (uint32_t i = 0; i < width; ++i) {
            uint32_t byte = (uint8_t)(*value >> (8 * i));
            memory_access(binding, address + i, 1, write, &byte);
            if (!write) {
                *value |= byte << (8 * i);
            }
        }

        return;
    }

    type = memory_type(cpu, address);
    if (type == MEMORY_UC || type == MEMORY_WC || !cacheable_line(binding->bus, base)) {
        direct_access(binding, address, width, write, value);
        return;
    }

    line = find_line(binding, base, !write || type == MEMORY_WB);
    if (!line) {
        direct_access(binding, address, width, write, value);
        return;
    }

    if (write && type != MEMORY_WB) {
        write_back(binding, line);
        direct_access(binding, address, width, 1, value);
        if (type == MEMORY_WP) {
            line->valid = 0;
            return;
        }
    }

    if (write) {
        for (uint32_t i = 0; i < width; ++i) {
            line->data[offset + i] = (uint8_t)(*value >> (8 * i));
        }
        line->dirty = type == MEMORY_WB;
    }
    else {
        *value = 0;
        for (uint32_t i = 0; i < width; ++i) {
            *value |= (uint32_t)line->data[offset + i] << (8 * i);
        }
    }
}
static uint8_t read_mem_byte(void* context, uint32_t address) {
    uint32_t value = 0;
    memory_access(context, address, 1, 0, &value);
    return (uint8_t)value;
}
static void write_mem_byte(void* context, uint32_t address, uint8_t value) {
    uint32_t data = value;
    memory_access(context, address, 1, 1, &data);
}
static uint16_t read_mem_word(void* context, uint32_t address) {
    uint32_t value = 0;
    memory_access(context, address, 2, 0, &value);
    return (uint16_t)value;
}
static void write_mem_word(void* context, uint32_t address, uint16_t value) {
    uint32_t data = value;
    memory_access(context, address, 2, 1, &data);
}
static uint32_t read_mem_dword(void* context, uint32_t address) {
    uint32_t value = 0;
    memory_access(context, address, 4, 0, &value);
    return (uint32_t)value;
}
static void write_mem_dword(void* context, uint32_t address, uint32_t value) {
    uint32_t data = value;
    memory_access(context, address, 4, 1, &data);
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

void i80386_invalidate_cache(i80386_bus_t* binding, int write_dirty) {
    if (!binding || !binding->bus) {
        return;
    }
    if (write_dirty) {
        for (uint32_t i = 0; i < I80386_CACHE_SETS; ++i) {
            for (uint32_t j = 0; j < I80386_CACHE_WAYS; ++j) {
                write_back(binding, &binding->cache[i].lines[j]);
            }
        }
    }
    memset(binding->cache, 0, sizeof(binding->cache));
}

int i80386_attach_bus(I80386* cpu, i80386_bus_t* binding) {
    if (!cpu || !binding || !binding->bus || !binding->bus->memory.regions || !binding->bus->io.slots) {
        return 1;
    }

    cpu->bus = binding;
    binding->cpu = cpu;
    i80386_invalidate_cache(binding, 0);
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
