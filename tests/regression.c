/* regression.c
 * Copyright (C) 2026 tommojphillips
 * https://github.com/tommojphillips/
 *
 * From the repository root in a Visual Studio developer shell
 * cl /Isrc /I../bus/inc tests/regression.c src/i80386.c src/i80386_alu.c src/i80386_mnem.c src/i80386_bus.c ../bus/src/bus.c ../bus/src/io_map.c ../bus/src/memory_map.c
 */

#include <stdio.h>
#include <string.h>
#include "i80386.h"
#include "i80386_mnem.h"

#define CHECK(expr) do { if (!(expr)) { printf("Failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static uint8_t ram[65536];
static int fetches;
static int bus_reads;

static uint8_t read_bus(void* context, uint32_t address) {
	++bus_reads;
	return ram[address & 65535];
}

static uint8_t fetch_bus(void* context, uint32_t address) {
	fetches++;
	return read_bus(context, address);
}

static void write_bus(void* context, uint32_t address, uint8_t value) {
	ram[address & 65535] = value;
}

static void setup(I80386* cpu) {
	memset(ram, 0, sizeof(ram));
	memset(cpu, 0, sizeof(*cpu));
    cpu->model = CPU_MODEL_I386;
	cpu->funcs.read_mem_byte = read_bus;
	cpu->funcs.exe_mem_byte = fetch_bus;
	cpu->funcs.write_mem_byte = write_bus;
	i80386_pulse_reset(cpu);
	cpu->esp = 0x8000;
	fetches = 0;
}

static uint32_t read32(uint32_t address) {
	uint32_t value = 0;
	memcpy(&value, &ram[address], 4);
	return value;
}
static void write32(uint32_t address, uint32_t value) {
	memcpy(&ram[address], &value, 4);
}
static void protected_mode(I80386* cpu) {
	setup(cpu);
	cpu->msw.pe = 1;
	cpu->eip = 0x4000;
	cpu->cs.desc.base = 0;
	cpu->cs.selector = 8;
	cpu->ss.selector = 16;
	cpu->gdtr.base = 0x1000;
	cpu->gdtr.limit = 0x3F;
	cpu->idtr.base = 0x2000;
	cpu->idtr.limit = 0x7FF;
	memcpy(&ram[0x1008], "\xff\xff\x00\x00\x00\x9a\x40\x00", 8);
	memcpy(&ram[0x1010], "\xff\xff\x00\x50\x00\x92\x40\x00", 8);
	memcpy(&ram[0x2068], "\x00\x30\x08\x00\x00\x8e\x00\x00", 8);
	memcpy(&ram[0x2070], "\x10\x30\x08\x00\x00\x8e\x00\x00", 8);
}
static void ring3(I80386* cpu) {
	protected_mode(cpu);
	cpu->cpl = 3;
	cpu->cs.selector = 0x1B;
	cpu->cs.desc.ar.dpl = 3;
	cpu->ss.selector = 0x23;
	cpu->ss.desc.ar.dpl = 3;
	cpu->ss.desc.base = 0x8000;
	cpu->esp = 0x800;
	cpu->tss.stacks[0].ss = 16;
	cpu->tss.stacks[0].esp = 0x1000;
}
static void paging(I80386* cpu) {
	cpu->cr3 = 0xA000;
	write32(0xA000, 0xB007);
	for (int i = 0; i < 16; ++i) {
		write32(0xB000 + i * 4, (i << 12) | 3);
	}
	cpu->cr0.pg = 1;
}
static int test_fetch(void) {
	I80386 cpu;
	protected_mode(&cpu);
	cpu.cs.desc.ar.rw = 0;
	ram[0x4000] = 0x90;
	i80386_execute(&cpu);
	CHECK(cpu.eip == 0x4001 && fetches == 1);

	protected_mode(&cpu);
	paging(&cpu);
	cpu.eip = 0x4FFE;
	write32(0xB014, 0x9003);
	ram[0x4FFE] = 0xB8;
	ram[0x4FFF] = 0x34;
	ram[0x9000] = 0x12;
	i80386_execute(&cpu);
	CHECK(cpu.ax == 0x1234 && fetches == 3);
	cpu.funcs.exe_mem_byte = NULL;
	ram[0x9001] = 0x90;
	i80386_execute(&cpu);
	CHECK(cpu.eip == 0x5002 && fetches == 3);
	return 0;
}
static int test_bits(void) {
	I80386 cpu;
	for (int wide = 0; wide < 2; ++wide) {
		for (int reverse = 0; reverse < 2; ++reverse) {
			for (int bit = -1; bit < (wide ? 32 : 16); ++bit) {
				I80386_MNEM mnem = { 0 };
				protected_mode(&cpu);
				cpu.cs.desc.ar.default_size = wide;
				cpu.eax = 0x12345678;
				cpu.ecx = bit < 0 ? 0 : 1U << bit;
				memcpy(&ram[0x4000], "\x0f\xbc\xc1", 3);
				ram[0x4001] += reverse;
				mnem.state = &cpu;
				mnem.funcs.exe_mem_byte = read_bus;
				mnem.funcs.read_mem_byte = read_bus;
				i80386_mnem(&mnem);
				CHECK(mnem.line.token_count == 3);
				CHECK(!strcmp(mnem.line.tokens[0].text, reverse ? "bsr" : "bsf"));
				CHECK(!strcmp(mnem.line.tokens[1].text, wide ? "eax" : "ax"));
				CHECK(!strcmp(mnem.line.tokens[2].text, wide ? "ecx" : "cx"));
				i80386_execute(&cpu);
				CHECK(cpu.psw.zf == (bit < 0));
				if (bit >= 0) {
					CHECK(cpu.eax == ((wide ? 0 : 0x12340000U) | bit));
				}
			}
		}
	}
	return 0;
}
static int test_segments(void) {
	I80386 cpu;
	setup(&cpu);
	cpu.ax = 0x100;
	memcpy(&ram[0xFFF0], "\x8e\xd8\xa2\x01\x00", 5);
	i80386_execute(&cpu);
	cpu.al = 0x5A;
	i80386_execute(&cpu);
	CHECK(ram[0x1001] == 0x5A);
	const uint32_t offsets[] = { 0x7FFF, 0x8000, 0xFFFF, 0x10000 };
	for (int i = 0; i < 4; ++i) {
		uint32_t offset = offsets[i];
		protected_mode(&cpu);
		cpu.ds.desc.ar.expand_down = 1;
		cpu.ds.desc.limit = 0x7FFF;
		memcpy(&ram[0x4000], "\x67\xa0", 2);
		write32(0x4002, offset);
		i80386_execute(&cpu);
		CHECK(cpu.exception.number == (offset == 0x7FFF || offset == 0x10000 ? 13 : 0));
	}
	protected_mode(&cpu);
	CHECK(!i80386_load_segment_register(&cpu, &cpu.ds, SEG_DS, 0x13));
	CHECK(cpu.eip == 0x3000 && cpu.esp == 0x7FF0 && read32(0x7FF0) == 16);
	return 0;
}
static int test_descriptors(void) {
	I80386 cpu;
	I80386_DESCRIPTOR_TABLE_ENTRY entry = { 0 };
	for (int write = 0; write < 2; ++write) {
		protected_mode(&cpu);
		paging(&cpu);
		cpu.gdtr.limit = 0x5FFF;
		write32(0xB018, 0);
		if (write) {
			CHECK(!i80386_write_descriptor_table_entry(&cpu, 0x5028, &entry));
		}
		else {
			CHECK(!i80386_read_descriptor_table_entry(&cpu, 0x5028, &entry));
		}
		CHECK(cpu.exception.number == 14 && cpu.cr2 == 0x6028);
		CHECK(cpu.eip == 0x3010 && read32(cpu.esp) == (write ? 2 : 0));
	}
	return 0;
}
static int test_gates(void) {
	I80386 cpu;
	ring3(&cpu);
	paging(&cpu);
	CHECK(!i80386_load_segment_register(&cpu, &cpu.ds, SEG_DS, 0x10));
	CHECK(cpu.cpl == 0 && cpu.ss.selector == 16 && cpu.cs.selector == 8);
	CHECK(cpu.esp == 0xFE8 && cpu.eip == 0x3000);
	CHECK(read32(0x5FE8) == 16 && read32(0x5FEC) == 0x4000);
	CHECK(read32(0x5FF0) == 0x1B && read32(0x5FF4) == 2);
	CHECK(read32(0x5FF8) == 0x800 && read32(0x5FFC) == 0x23);
	CHECK(read32(0x8FEC) == 0);

	ring3(&cpu);
	ram[0x206D] = 0xE7;
	memcpy(&ram[0x4000], "\xcd\x0d", 2);
	i80386_execute(&cpu);
	CHECK(cpu.eip == 0x3000 && cpu.esp == 0xFF6);
	CHECK(read32(0x5FF6) == 0x001B4002 && read32(0x5FFA) == 0x08000002);

	ring3(&cpu);
	memcpy(&ram[0x1028], "\x00\x30\x08\x00\x02\xec\x00\x00", 8);
	memcpy(&ram[0x4000], "\x9a\x00\x00\x2b\x00", 5);
	/* The first parameter straddles two non-contiguous user pages */
	paging(&cpu);
	write32(0xB010, 0x4007);
	write32(0xB020, 0x8007);
	write32(0xB024, 0xC007);
	cpu.esp = 0xFFE;
	memcpy(&ram[0x8FFE], "\x78\x56", 2);
	memcpy(&ram[0xC000], "\x34\x12", 2);
	write32(0xC002, 0x9ABCDEF0);
	i80386_execute(&cpu);
	CHECK(cpu.eip == 0x3000 && cpu.esp == 0xFE8);
	CHECK(read32(0x5FE8) == 0x4005 && read32(0x5FEC) == 0x1B);
	CHECK(read32(0x5FF0) == 0x12345678 && read32(0x5FF4) == 0x9ABCDEF0);
	CHECK(read32(0x5FF8) == 0xFFE && read32(0x5FFC) == 0x23);
	return 0;
}
static int test_i686(void) {
	I80386 cpu;
	const uint8_t opcodes[] = { 0x08, 0x09, 0x30, 0x32, 0xC8 };
	const char* names[] = { "invd", "wbinvd", "wrmsr", "rdmsr", "bswap" };

	for (int i = 0; i < 5; ++i) {
		I80386_MNEM mnem = { 0 };
		setup(&cpu);
		CHECK(cpu.model == CPU_MODEL_I386);
		cpu.cs.desc.ar.default_size = 1;
		ram[0xFFF0] = 0x0F;
		ram[0xFFF1] = opcodes[i];
		CHECK(i80386_execute(&cpu) == I80386_DECODE_UNDEFINED);
		CHECK(cpu.exception.number == 6);

		protected_mode(&cpu);
		cpu.model = CPU_MODEL_I686;
		cpu.cs.desc.ar.default_size = 1;
		ram[0x4000] = 0x0F;
		ram[0x4001] = opcodes[i];
		mnem.state = &cpu;
		mnem.funcs.exe_mem_byte = read_bus;
		mnem.funcs.read_mem_byte = read_bus;
		i80386_mnem(&mnem);
		CHECK(mnem.line.token_count && !strcmp(mnem.line.tokens[0].text, names[i]));
		cpu.ecx = 0x200;
		CHECK(i80386_execute(&cpu) == I80386_DECODE_OK && cpu.eip == 0x4002);
		if (i < 4) {
			ring3(&cpu);
			cpu.model = CPU_MODEL_I686;
			ram[0x4000] = 0x0F;
			ram[0x4001] = opcodes[i];
			i80386_execute(&cpu);
			CHECK(cpu.exception.number == 13 && cpu.eip == 0x3000);
		}
	}

	for (int i = 0; i < 8; ++i) {
		protected_mode(&cpu);
		cpu.model = CPU_MODEL_I686;
		cpu.cs.desc.ar.default_size = 1;
		cpu.general_registers[i].r32 = 0x12345678;
		cpu.psw.cf = 1;
		ram[0x4000] = 0x0F;
		ram[0x4001] = 0xC8 + i;
		i80386_execute(&cpu);
		CHECK(cpu.general_registers[i].r32 == 0x78563412 && cpu.psw.cf);
	}
	return 0;
}
static int test_msr(void) {
	I80386 cpu;
	const uint32_t indices[] = { 0x200, 0x20F, 0x250, 0x258, 0x259, 0x268, 0x26F, 0x277, 0x2FF };
	const uint64_t values[] = { 0xF00000006ULL, 0xFFFFFF800ULL, 1, 4, 5, 6, 0x0606060606060606ULL, 0x0007010600070106ULL, 0xC06 };
	for (int i = 0; i < 9; ++i) {
		protected_mode(&cpu);
		cpu.model = CPU_MODEL_I686;
		memcpy(&ram[0x4000], "\x0f\x30\x0f\x32", 4);
		cpu.ecx = indices[i];
		cpu.eax = (uint32_t)values[i];
		cpu.edx = (uint32_t)(values[i] >> 32);
		i80386_execute(&cpu);
		cpu.eax = 0;
		cpu.edx = 0;
		i80386_execute(&cpu);
		CHECK(cpu.eip == 0x4004 && (((uint64_t)cpu.edx << 32) | cpu.eax) == values[i]);
	}
	i80386_pulse_reset(&cpu);
	CHECK(cpu.model == CPU_MODEL_I686 && !cpu.msr.mtrr_default);
	CHECK(cpu.msr.pat == 0x0007040600070406ULL);
	memcpy(&ram[0xFFF0], "\x0f\x32\x0f\x30", 4);
	cpu.ecx = 0xFE;
	i80386_execute(&cpu);
	CHECK(cpu.eax == 0x508 && cpu.edx == 0);
	i80386_execute(&cpu);
	CHECK(cpu.exception.number == 13);

	protected_mode(&cpu);
	cpu.model = CPU_MODEL_I686;
	memcpy(&ram[0x4000], "\x0f\x30", 2);
	cpu.ecx = 0xFFFFFFFF;
	CHECK(i80386_execute(&cpu) == I80386_DECODE_UNKNOWN_MSR && cpu.eip == 0x4000);
	cpu.ecx = 0x200;
	cpu.eax = 2;
	i80386_execute(&cpu);
	CHECK(cpu.exception.number == 13 && cpu.msr.mtrr_variable[0] == 0);
	return 0;
}
static int test_pse(void) {
	I80386 cpu;
	uint32_t address = 0;
	protected_mode(&cpu);
	cpu.model = CPU_MODEL_I686;
	memcpy(&ram[0x4000], "\x0f\x22\xe0\x0f\x20\xe1", 6);
	cpu.eax = 0x610;
	i80386_execute(&cpu);
	i80386_execute(&cpu);
	CHECK(cpu.ecx == 0x610 && cpu.cr4 == 0x610);
	paging(&cpu);
	write32(0xA004, 0x800083);
	CHECK(i80386_page_translation(&cpu, 0x523456, 0, &address));
	CHECK(address == 0x923456 && read32(0xA004) == 0x8000A3);
	CHECK(i80386_page_translation(&cpu, 0x7FFFFF, 1, &address));
	CHECK(address == 0xBFFFFF && read32(0xA004) == 0x8000E3);
	for (int cached = 0; cached < 2; ++cached) {
		protected_mode(&cpu);
		cpu.model = CPU_MODEL_I686;
		paging(&cpu);
		write32(0xB018, 0x6001);
		if (cached) {
			CHECK(i80386_page_translation(&cpu, 0x6000, 0, &address));
		}
		cpu.cr0.wp = 1;
		CHECK(!i80386_page_translation(&cpu, 0x6000, 1, &address));
		CHECK(cpu.exception.number == 14 && cpu.cr2 == 0x6000 && read32(cpu.esp) == 3);
	}
	return 0;
}
static int test_pse_tlb(void) {
	I80386 cpu;
	uint32_t address = 0;
	protected_mode(&cpu);
	cpu.model = CPU_MODEL_I686;
	cpu.cr4 = I80386_CR4_PSE;
	paging(&cpu);

	/* PAT is not part of the physical base. Fill from the middle of the page */
	write32(0xA004, 0x801083);
	CHECK(i80386_page_translation(&cpu, 0x523456, 0, &address));
	CHECK(address == 0x923456 && cpu.tlb.count == 1);
	bus_reads = 0;
	CHECK(i80386_page_translation(&cpu, 0x400000, 0, &address));
	CHECK(address == 0x800000);
	CHECK(i80386_page_translation(&cpu, 0x7FFFFF, 0, &address));
	CHECK(address == 0xBFFFFF && !bus_reads && cpu.tlb.count == 1);

	/* The first cached write sets D without replacing the cached translation */
	CHECK(i80386_page_translation(&cpu, 0x600000, 1, &address));
	CHECK(address == 0xA00000 && read32(0xA004) == 0x8010E3);
	bus_reads = 0;
	CHECK(i80386_page_translation(&cpu, 0x401000, 1, &address));
	CHECK(address == 0x801000 && !bus_reads);

	/* Adjacent large pages and a 4 KiB mapping can coexist */
	write32(0xA008, 0xC00083);
	CHECK(i80386_page_translation(&cpu, 0x800000, 0, &address));
	CHECK(address == 0xC00000);
	CHECK(i80386_page_translation(&cpu, 0x6000, 0, &address));
	CHECK(address == 0x6000 && cpu.tlb.count == 3);
	CHECK(i80386_page_translation(&cpu, 0x6000, 1, &address));
	CHECK(read32(0xB018) == 0x6063);

	/* A CR3 reload must expose the new PDE even when CR3 is unchanged */
	write32(0xA004, 0x1000083);
	CHECK(i80386_page_translation(&cpu, 0x400123, 0, &address));
	CHECK(address == 0x800123);
	memcpy(&ram[0x4000], "\x0f\x22\xd8\x0f\x22\xe0", 6);
	cpu.eax = cpu.cr3;
	i80386_execute(&cpu);
	CHECK(cpu.eip == 0x4003 && !cpu.tlb.count);
	CHECK(i80386_page_translation(&cpu, 0x400123, 0, &address));
	CHECK(address == 0x1000123);

	/* Disabling PSE must evict the entire range */
	cpu.eax = 0;
	i80386_execute(&cpu);
	CHECK(cpu.eip == 0x4006 && !cpu.tlb.count && !cpu.cr4);
	write32(0xA004, 0xB003);
	CHECK(i80386_page_translation(&cpu, 0x400123, 0, &address));
	CHECK(address == 0x123);
	return 0;
}
static int test_pse_replacement(void) {
	I80386 cpu;
	uint32_t address = 0;
	protected_mode(&cpu);
	cpu.model = CPU_MODEL_I686;
	cpu.cr4 = I80386_CR4_PSE;
	paging(&cpu);

	/* Fill every slot, then replace the first large page with a 4 KiB page */
	for (uint32_t i = 1; i <= I80386_TLB_SIZE; ++i) {
		write32(0xA000 + i * 4, (i << 22) | 0x83);
		CHECK(i80386_page_translation(&cpu, i << 22, 1, &address));
		CHECK(address == (i << 22));
		CHECK(read32(0xA000 + i * 4) == ((i << 22) | 0xE3));
	}
	CHECK(cpu.tlb.count == I80386_TLB_SIZE);
	CHECK(i80386_page_translation(&cpu, 0x6000, 0, &address));
	CHECK(address == 0x6000 && cpu.tlb.count == I80386_TLB_SIZE);
	write32(0xA004, 0xFFC00083);
	CHECK(i80386_page_translation(&cpu, 0x7FFFFF, 0, &address));
	CHECK(address == 0xFFFFFFFF);
	bus_reads = 0;
	CHECK(i80386_page_translation(&cpu, 0x400000, 0, &address));
	CHECK(address == 0xFFC00000 && !bus_reads);
	CHECK(i80386_page_translation(&cpu, 0x6001, 0, &address));
	CHECK(address == 0x6001 && !bus_reads);
	return 0;
}
static int test_pse_protection(void) {
	for (int user = 0; user < 2; ++user) {
		I80386 cpu;
		uint32_t address = 0;
		protected_mode(&cpu);
		cpu.model = CPU_MODEL_I686;
		cpu.cr4 = I80386_CR4_PSE;
		paging(&cpu);
		write32(0xA004, 0x800081);
		CHECK(i80386_page_translation(&cpu, 0x400000, 0, &address));
		cpu.cr0.wp = 1;
		if (user) {
			cpu.cpl = 3;
			cpu.tss.stacks[0].ss = 16;
			cpu.tss.stacks[0].esp = 0x1000;
		}
		CHECK(!i80386_page_translation(&cpu, 0x712345, !user, &address));
		CHECK(cpu.exception.number == 14 && cpu.cr2 == 0x712345);
		CHECK(cpu.exception.code == (user ? 5 : 3));
		CHECK(read32(0xA004) == 0x8000A1);
	}
	return 0;
}
static int test_neg(void) {
    I80386 cpu = { 0 };

    /* The Xbox 3944 Huffman decoder negates a sign-extended tree index */
    protected_mode(&cpu);
    cpu.cs.desc.ar.default_size = 1;
    memcpy(ram + 0x4000, "\xf7\xdb\x66\xf7\xdb\xf6\xdb", 7);
    cpu.ebx = 0xfffffdd8;
    i80386_execute(&cpu);
    CHECK(cpu.ebx == 0x228 && cpu.eip == 0x4002);
    CHECK((cpu.eflags.dword & 0x8c1) == 1);

    cpu.ebx = 0x12340001;
    i80386_execute(&cpu);
    CHECK(cpu.ebx == 0x1234ffff && cpu.eip == 0x4005);
    i80386_execute(&cpu);
    CHECK(cpu.ebx == 0x1234ff01 && cpu.eip == 0x4007);

    /* Dword memory operand in a 16-bit code segment */
    protected_mode(&cpu);
    memcpy(ram + 0x4000, "\x66\xf7\x1e\x00\x50", 5);
    write32(0x5000, 0x80000000);
    i80386_execute(&cpu);
    CHECK(read32(0x5000) == 0x80000000 && cpu.eip == 0x4005);
    CHECK((cpu.eflags.dword & 0x8c1) == 0x881);
    return 0;
}

static int test_cwd_cdq(void) {
    I80386 cpu = { 0 };

    /* BIOS 5838 executes CDQ with stale bits in the upper half of EDX */
    protected_mode(&cpu);
    cpu.cs.desc.ar.default_size = 1;
    memcpy(ram + 0x4000, "\x99\x66\x99", 3);
    cpu.eflags.dword = 0x8d7;
    cpu.eax = 0;
    cpu.edx = 0x475c02b2;
    i80386_execute(&cpu);
    CHECK(cpu.eax == 0 && cpu.edx == 0 && cpu.eip == 0x4001);
    CHECK(cpu.eflags.dword == 0x8d7);

    /* CWD uses bit 15 and preserves the high word of EDX */
    cpu.eax = 0x00008000;
    cpu.edx = 0x12340000;
    i80386_execute(&cpu);
    CHECK(cpu.eax == 0x00008000 && cpu.edx == 0x1234ffff && cpu.eip == 0x4003);
    CHECK(cpu.eflags.dword == 0x8d7);

    /* The same negative dword has a positive low word */
    protected_mode(&cpu);
    memcpy(ram + 0x4000, "\x99\x66\x99", 3);
    cpu.eax = 0x80000001;
    cpu.edx = 0x1234ffff;
    i80386_execute(&cpu);
    CHECK(cpu.eax == 0x80000001 && cpu.edx == 0x12340000 && cpu.eip == 0x4001);
    i80386_execute(&cpu);
    CHECK(cpu.eax == 0x80000001 && cpu.edx == UINT32_MAX && cpu.eip == 0x4003);
    return 0;
}

static int test_division(void) {
    I80386 cpu = { 0 };

    /* BIOS 5838 divides EDX:EAX by ECX at FFFFD87C */
    protected_mode(&cpu);
    cpu.cs.desc.ar.default_size = 1;
    memcpy(ram + 0x4000, "\xf7\xf1", 2);
    cpu.edx = 1;
    cpu.eax = 0;
    cpu.ecx = 0xa44b1bbd;
    i80386_execute(&cpu);
    CHECK(cpu.eax == 1 && cpu.edx == 0x5bb4e443 && cpu.eip == 0x4002);

    /* Operand-size override with a dword memory divisor */
    protected_mode(&cpu);
    memcpy(ram + 0x4000, "\x66\xf7\x36\x00\x50", 5);
    write32(0x5000, 0x10000);
    cpu.edx = 0xffff;
    cpu.eax = 0xffffffff;
    i80386_execute(&cpu);
    CHECK(cpu.eax == UINT32_MAX && cpu.edx == 0xffff && cpu.eip == 0x4005);

    /* Positive dividend and negative memory divisor */
    protected_mode(&cpu);
    cpu.cs.desc.ar.default_size = 1;
    memcpy(ram + 0x4000, "\xf7\x3d\x00\x50\x00\x00", 6);
    write32(0x5000, (uint32_t)-3);
    cpu.edx = 1;
    cpu.eax = 0;
    i80386_execute(&cpu);
    CHECK(cpu.eax == (uint32_t)-1431655765 && cpu.edx == 1 && cpu.eip == 0x4006);

    protected_mode(&cpu);
    memcpy(ram + 0x4000, "\x66\xf7\xf9", 3);
    cpu.edx = UINT32_MAX;
    cpu.eax = (uint32_t)-17;
    cpu.ecx = 5;
    i80386_execute(&cpu);
    CHECK(cpu.eax == (uint32_t)-3 && cpu.edx == (uint32_t)-2);

    protected_mode(&cpu);
    cpu.cs.desc.ar.default_size = 1;
    memcpy(ram + 0x4000, "\xf7\xf9", 2);
    cpu.edx = UINT32_MAX;
    cpu.eax = 0;
    cpu.ecx = 2;
    i80386_execute(&cpu);
    CHECK(cpu.eax == 0x80000000 && cpu.edx == 0);

    /* Word and byte forms leave the upper register bits intact */
    protected_mode(&cpu);
    cpu.cs.desc.ar.default_size = 1;
    memcpy(ram + 0x4000, "\x66\xf7\xf1\xf6\xf1", 5);
    cpu.edx = 0xabcd0000;
    cpu.eax = 0x12340011;
    cpu.ecx = 3;
    i80386_execute(&cpu);
    CHECK(cpu.eax == 0x12340005 && cpu.edx == 0xabcd0002);
    i80386_execute(&cpu);
    CHECK(cpu.eax == 0x12340201 && cpu.edx == 0xabcd0002);
    return 0;
}

static int test_divide_error(uint8_t modrm, uint32_t high, uint32_t low, uint32_t divisor) {
    I80386 cpu = { 0 };

    protected_mode(&cpu);
    cpu.cs.desc.ar.default_size = 1;
    memcpy(ram + 0x2000, "\x00\x30\x08\x00\x00\x8e\x00\x00", 8);
    ram[0x4000] = 0xf7;
    ram[0x4001] = modrm;
    cpu.edx = high;
    cpu.eax = low;
    cpu.ecx = divisor;
    i80386_execute(&cpu);
    CHECK(cpu.exception.number == 0 && cpu.eip == 0x3000);
    CHECK(cpu.eax == low && cpu.edx == high);
    CHECK(read32(cpu.esp) == 0x4000);
    return 0;
}

static int test_rdtsc(void) {
    I80386 cpu = { 0 };
    I80386_MNEM mnem = { 0 };

    setup(&cpu);
    memcpy(&ram[0xfff0], "\x0f\x31", 2);
    CHECK(i80386_execute(&cpu) == I80386_DECODE_UNDEFINED);
    CHECK(cpu.exception.number == 6 && cpu.cycles == 0);

    setup(&cpu);
    cpu.model = CPU_MODEL_I686;
    memcpy(&ram[0xfff0], "\xf0\x0f\x31", 3);
    CHECK(i80386_execute(&cpu) == I80386_DECODE_UNDEFINED);
    CHECK(cpu.exception.number == 6);

    protected_mode(&cpu);
    cpu.model = CPU_MODEL_I686;
    memcpy(&ram[0x4000], "\x0f\x22\xe0\x0f\x31\x90\x0f\x31", 8);
    cpu.eax = I80386_CR4_TSD;
    CHECK(i80386_execute(&cpu) == I80386_DECODE_OK);
    CHECK(cpu.cr4 == I80386_CR4_TSD && cpu.eip == 0x4003);
    mnem.state = &cpu;
    mnem.funcs.exe_mem_byte = read_bus;
    mnem.funcs.read_mem_byte = read_bus;
    i80386_mnem(&mnem);
    CHECK(mnem.line.token_count && !strcmp(mnem.line.tokens[0].text, "rdtsc"));

    cpu.cycles = 0xfffffffeULL;
    cpu.psw.cf = 1;
    CHECK(i80386_execute(&cpu) == I80386_DECODE_OK);
    CHECK(cpu.edx == 0 && cpu.eax == UINT32_MAX && cpu.psw.cf);
    CHECK(i80386_execute(&cpu) == I80386_DECODE_OK);
    CHECK(i80386_execute(&cpu) == I80386_DECODE_OK);
    CHECK(cpu.edx == 1 && cpu.eax == 1 && cpu.psw.cf);

    ring3(&cpu);
    cpu.model = CPU_MODEL_I686;
    memcpy(&ram[0x4000], "\x0f\x31\x0f\x31", 4);
    CHECK(i80386_execute(&cpu) == I80386_DECODE_OK);
    CHECK(cpu.eip == 0x4002 && cpu.eax == 1 && cpu.edx == 0);
    cpu.cr4 = I80386_CR4_TSD;
    CHECK(i80386_execute(&cpu) == I80386_DECODE_OK);
    CHECK(cpu.exception.number == 13 && cpu.eip == 0x3000);
    CHECK(cpu.eax == 1 && cpu.edx == 0);

    i80386_pulse_reset(&cpu);
    CHECK(cpu.cycles == 0);
    memcpy(&ram[0xfff0], "\x0f\x30\x0f\x32\x0f\x31", 6);
    cpu.ecx = 0x10;
    cpu.edx = 0x12345678;
    cpu.eax = UINT32_MAX;
    CHECK(i80386_execute(&cpu) == I80386_DECODE_OK);
    CHECK(cpu.cycles == UINT32_MAX);
    CHECK(i80386_execute(&cpu) == I80386_DECODE_OK);
    CHECK(cpu.edx == 1 && cpu.eax == 0);
    CHECK(i80386_execute(&cpu) == I80386_DECODE_OK);
    CHECK(cpu.edx == 1 && cpu.eax == 1);
    return 0;
}

int main(void) {
    CHECK(!test_rdtsc());
    CHECK(!test_neg());
    CHECK(!test_cwd_cdq());
    CHECK(!test_division());
    CHECK(!test_divide_error(0xf1, 0, 123, 0));
    CHECK(!test_divide_error(0xf1, 2, 0, 2));
    CHECK(!test_divide_error(0xf9, 0, 123, 0));
    CHECK(!test_divide_error(0xf9, 0, 0x80000000, 1));
    CHECK(!test_divide_error(0xf9, UINT32_MAX, 0x7fffffff, 1));
    CHECK(!test_divide_error(0xf9, 0x80000000, 0, UINT32_MAX));
	CHECK(!test_pse_tlb());
	CHECK(!test_pse_replacement());
	CHECK(!test_pse_protection());
	CHECK(!test_i686());
	CHECK(!test_msr());
	CHECK(!test_pse());
	CHECK(!test_fetch());
	CHECK(!test_bits());
	CHECK(!test_segments());
	CHECK(!test_descriptors());
	CHECK(!test_gates());
	puts("i80386 regression tests passed");
	return 0;
}
