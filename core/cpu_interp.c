/*
 * cpu_interp.c - Intérprete x86-32 portable para PS3 (PPC BE)
 * 
 * Implementa subconjunto necesario para boot Xbox kernel + Tetris Worlds.
 * Instrucciones: MOV, PUSH/POP, CALL/RET, JMP/Jcc, ADD/SUB/INC/DEC,
 * CMP/TEST, AND/OR/XOR, SHL/SHR/SAL/SAR, LEA, NOP, HLT, INT,
 * FPU básico, instrucciones de string (REP MOVSB/STOSB), etc.
 * 
 * Big-endian safe: usa vm_read32/vm_write32 para memoria huésped.
 */

#include "cpu_interp.h"
#include "vm_ps3.h"
#include "xbox_core.h"
#include "ps3_log.h"
#include <stdint.h>
#include <string.h>
#include <stdio.h>

/* Watchdog para evitar bucles infinitos */
#define CPU_MAX_CYCLES_PER_RUN  500000
#define CPU_MAX_INSTRUCTIONS    500000

/* ============================================================
 * Tablas de decodificación y helpers
 * ============================================================ */

#define REX_W 0x08  /* REX.W bit (en modo 64-bit, ignorado en 32-bit) */

/* ModR/M decoding */
static inline uint8_t get_mod(uint8_t modrm) { return modrm >> 6; }
static inline uint8_t get_reg(uint8_t modrm) { return (modrm >> 3) & 7; }
static inline uint8_t get_rm(uint8_t modrm) { return modrm & 7; }

/* SIB decoding */
static inline uint8_t get_scale(uint8_t sib) { return sib >> 6; }
static inline uint8_t get_index(uint8_t sib) { return (sib >> 3) & 7; }
static inline uint8_t get_base(uint8_t sib) { return sib & 7; }

/* ============================================================
 * Acceso a registros
 * ============================================================ */
static inline uint32_t *reg_ptr(cpu_state_t *cpu, int idx) {
    return &cpu->regs[idx];
}

static inline uint32_t get_reg_val(cpu_state_t *cpu, int idx) {
    return cpu->regs[idx];
}

static inline void set_reg_val(cpu_state_t *cpu, int idx, uint32_t val) {
    cpu->regs[idx] = val;
}

/* ============================================================
 * Fetch de bytes desde memoria huésped (código)
 * ============================================================ */
static inline uint8_t fetch8(cpu_state_t *cpu) {
    uint8_t val = vm_read8(cpu->eip);
    cpu->eip++;
    return val;
}

static inline uint16_t fetch16(cpu_state_t *cpu) {
    uint16_t val = vm_read16(cpu->eip);
    cpu->eip += 2;
    return val;
}

static inline uint32_t fetch32(cpu_state_t *cpu) {
    uint32_t val = vm_read32(cpu->eip);
    cpu->eip += 4;
    return val;
}

/* ============================================================
 * Resolución de operandos ModR/M
 * ============================================================ */
typedef struct {
    int type;          /* 0=reg, 1=mem, 2=imm */
    int reg_idx;       /* para reg */
    uint32_t mem_addr; /* para mem (linear address) */
    uint32_t imm_val;  /* para immediate */
    int size;          /* 1, 2, 4 */
} operand_t;

/* Base del segmento sobrante de la instrucción actual (FS/GS). El modelo es
 * flat para DS/ES/SS/CS (base 0), pero Xbox usa FS -> KPCR. */
static uint32_t g_seg_base = 0;

/* Forward declarations for static functions */
static uint32_t exec_mov(cpu_state_t *cpu, operand_t *dst, operand_t *src);

static operand_t decode_modrm(cpu_state_t *cpu, int size)
{
    operand_t op = {0};
    op.size = size;
    
    uint8_t modrm = fetch8(cpu);
    uint8_t mod = get_mod(modrm);
    uint8_t reg = get_reg(modrm);
    uint8_t rm = get_rm(modrm);

    if (mod == 3) {
        /* Registro directo */
        op.type = 0;
        op.reg_idx = rm;
        return op;
    }

    /* Memoria */
    op.type = 1;
    uint32_t base = 0;
    uint32_t index = 0;
    uint32_t scale = 1;
    int has_sib = 0;

    if (mod == 0 && rm == 5) {
        /* [disp32] */
        base = fetch32(cpu);
    } else {
        if (rm == 4) {
            /* SIB byte */
            uint8_t sib = fetch8(cpu);
            scale = 1 << get_scale(sib);
            index = get_index(sib) == 4 ? 0 : cpu->regs[get_index(sib)];
            rm = get_base(sib);

            /* Con SIB, base=5 y mod=0 significa [index*scale + disp32],
             * NO [EBP]. Antes se usaba EBP y no se consumía el disp32. */
            if (rm == 5 && mod == 0) {
                base = fetch32(cpu);
            } else {
                base = cpu->regs[rm];
            }
            base += index * scale;
        } else {
            base = cpu->regs[rm];
        }

        if (mod == 1) {
            /* disp8 */
            base += (int8_t)fetch8(cpu);
        } else if (mod == 2) {
            /* disp32 */
            base += fetch32(cpu);
        }
    }

    op.mem_addr = base + g_seg_base;
    return op;
}

/* ============================================================
 * Lectura/escritura de operandos
 * ============================================================ */
static uint32_t read_operand(cpu_state_t *cpu, operand_t *op)
{
    switch (op->type) {
        case 0: /* reg */
            if (op->size == 1) return get_reg_val(cpu, op->reg_idx) & 0xFF;
            if (op->size == 2) return get_reg_val(cpu, op->reg_idx) & 0xFFFF;
            return get_reg_val(cpu, op->reg_idx);
        case 1: /* mem */
            switch (op->size) {
                case 1: return vm_read8(op->mem_addr);
                case 2: return vm_read16(op->mem_addr);
                case 4: return vm_read32(op->mem_addr);
            }
            break;
        case 2: /* imm */
            return op->imm_val;
    }
    return 0;
}

static void write_operand(cpu_state_t *cpu, operand_t *op, uint32_t val)
{
    switch (op->type) {
        case 0: /* reg */
            if (op->size == 1) {
                val = (get_reg_val(cpu, op->reg_idx) & 0xFFFFFF00) | (val & 0xFF);
            } else if (op->size == 2) {
                val = (get_reg_val(cpu, op->reg_idx) & 0xFFFF0000) | (val & 0xFFFF);
            }
            set_reg_val(cpu, op->reg_idx, val);
            break;
        case 1: /* mem */
            switch (op->size) {
                case 1: vm_write8(op->mem_addr, val); break;
                case 2: vm_write16(op->mem_addr, val); break;
                case 4: vm_write32(op->mem_addr, val); break;
            }
            break;
    }
}


/* ============================================================

 * Instrucción MOV (8-bit, 16-bit, 32-bit)

 * ============================================================ */



static uint32_t exec_mov(cpu_state_t *cpu, operand_t *dst, operand_t *src)

{

    uint32_t val = read_operand(cpu, src);

    write_operand(cpu, dst, val);

    return 1;

}

/* ============================================================
 * Flags arithmetic helpers (size-aware: 8/16/32 bits)
 * ============================================================ */
static inline uint32_t size_mask(int size)
{
    return (size == 1) ? 0xFFu : (size == 2) ? 0xFFFFu : 0xFFFFFFFFu;
}

static inline int size_bits(int size)
{
    return (size == 1) ? 8 : (size == 2) ? 16 : 32;
}

/* is_sub: 0=ADD/ADC, 1=SUB/SBB/CMP
 * carry_in: acarreo/borrow de entrada (ADC=CF, SBB=CF, resto 0) */
static inline void update_flags_arith(cpu_state_t *cpu, uint32_t result, uint32_t op1, uint32_t op2, int size, int is_sub, int carry_in)
{
    uint32_t mask = size_mask(size);
    int bits = size_bits(size);

    result &= mask;
    op1 &= mask;
    op2 &= mask;

    cpu_set_flag(cpu, FLAG_ZF, result == 0);
    cpu_set_flag(cpu, FLAG_SF, (result >> (bits - 1)) & 1);
    cpu_set_flag(cpu, FLAG_PF, __builtin_parity(result & 0xFF));

    /* Carry/borrow considerando el acarreo de entrada */
    if (is_sub) {
        uint64_t sub = (uint64_t)op2 + (uint64_t)(carry_in ? 1 : 0);
        cpu_set_flag(cpu, FLAG_CF, (uint64_t)op1 < sub);
    } else {
        uint64_t r64 = (uint64_t)op1 + (uint64_t)op2 + (uint64_t)(carry_in ? 1 : 0);
        cpu_set_flag(cpu, FLAG_CF, (r64 >> bits) & 1);
    }

    /* Overflow */
    uint32_t sign1 = (op1 >> (bits - 1)) & 1;
    uint32_t sign2 = (op2 >> (bits - 1)) & 1;
    uint32_t signr = (result >> (bits - 1)) & 1;
    if (is_sub) {
        cpu_set_flag(cpu, FLAG_OF, (sign1 != sign2) && (sign1 != signr));
    } else {
        cpu_set_flag(cpu, FLAG_OF, (sign1 == sign2) && (sign1 != signr));
    }

    /* Auxiliary carry (bit 3) */
    cpu_set_flag(cpu, FLAG_AF, ((op1 ^ op2 ^ result) & 0x10) != 0);
}

static inline void update_flags_logic(cpu_state_t *cpu, uint32_t result, int size)
{
    uint32_t mask = size_mask(size);
    int bits = size_bits(size);
    result &= mask;

    cpu_set_flag(cpu, FLAG_ZF, result == 0);
    cpu_set_flag(cpu, FLAG_SF, (result >> (bits - 1)) & 1);
    cpu_set_flag(cpu, FLAG_PF, __builtin_parity(result & 0xFF));
    cpu_set_flag(cpu, FLAG_CF, 0);
    cpu_set_flag(cpu, FLAG_OF, 0);
}

/* Compatibilidad para call-sites que ya trabajan en 32 bits */
static inline void update_flags_arith32(cpu_state_t *cpu, uint32_t result, uint32_t op1, uint32_t op2, int is_sub)
{
    update_flags_arith(cpu, result, op1, op2, 4, is_sub, 0);
}

static inline void update_flags_logic32(cpu_state_t *cpu, uint32_t result)
{
    update_flags_logic(cpu, result, 4);
}

/* ============================================================
 * Instrucciones de shift/rotate (SHL/SHR/SAL/SAR/ROL/ROR/RCL/RCR)
 * ============================================================ */

/* dst ya viene decodificado (decode_modrm consumió ModRM/SIB/disp).
 * reg_field = campo /digit del ModRM. El inmediato (C0/C1) se consume aquí. */
static uint32_t exec_shift_rotate(cpu_state_t *cpu, uint8_t opcode,
                                  operand_t *dst, int reg_field)
{
    uint32_t count;
    if (opcode == 0xD0 || opcode == 0xD1) {
        count = 1;
    } else if (opcode == 0xD2 || opcode == 0xD3) {
        count = cpu->regs[REG_ECX] & 0x1F;
    } else {
        count = fetch8(cpu) & 0x1F; /* C0/C1: imm8 */
    }
    if (count == 0) return 1;

    int bits = (dst->size == 1) ? 8 : 32;
    uint32_t mask = (bits == 8) ? 0xFFu : 0xFFFFFFFFu;
    uint32_t val = read_operand(cpu, dst) & mask;
    uint32_t result = val;

    switch (reg_field & 7) {
        case 0: /* ROL */
            result = ((val << count) | (val >> (bits - count))) & mask;
            cpu_set_flag(cpu, FLAG_CF, (val >> (bits - count)) & 1);
            break;
        case 1: /* ROR */
            result = ((val >> count) | (val << (bits - count))) & mask;
            cpu_set_flag(cpu, FLAG_CF, (val >> (count - 1)) & 1);
            break;
        case 2: /* RCL */
            {
                uint32_t cf = cpu_get_flag(cpu, FLAG_CF);
                result = ((val << count) | (val >> (bits - count)) |
                          (cf << (count - 1))) & mask;
                cpu_set_flag(cpu, FLAG_CF, (val >> (bits - count)) & 1);
                break;
            }
        case 3: /* RCR */
            {
                uint32_t cf = cpu_get_flag(cpu, FLAG_CF);
                result = ((val >> count) | (val << (bits - count)) |
                          (cf << (bits - count))) & mask;
                cpu_set_flag(cpu, FLAG_CF, (val >> (count - 1)) & 1);
                break;
            }
        case 4: case 6: /* SHL/SAL */
            result = (val << count) & mask;
            cpu_set_flag(cpu, FLAG_CF, (val >> (bits - count)) & 1);
            break;
        case 5: /* SHR */
            result = (val >> count) & mask;
            cpu_set_flag(cpu, FLAG_CF, (val >> (count - 1)) & 1);
            break;
        case 7: /* SAR */
            result = (uint32_t)(((int32_t)(val << (32 - bits))) >> (count + (32 - bits)));
            result &= mask;
            cpu_set_flag(cpu, FLAG_CF, (val >> (count - 1)) & 1);
            break;
    }

    write_operand(cpu, dst, result);
    if (bits == 32) update_flags_logic32(cpu, result);
    else cpu_set_flag(cpu, FLAG_ZF, (result & 0xFF) == 0);
    return 1;
}

/* ============================================================
 * Instrucciones MOVZX/MOVSX (0x0F 0xB6, 0x0F 0xB7, 0x0F 0xBE, 0x0F 0xBF)
 * ============================================================ */

static uint32_t exec_movzx_movsx(cpu_state_t *cpu, uint8_t op2)
{
    int size = (op2 == 0xB6 || op2 == 0xBE) ? 1 : 2;  /* B6/BE = 8-bit, B7/BF = 16-bit */
    int sign_extend = (op2 == 0xBE || op2 == 0xBF);   /* MOVSX */

    uint8_t modrm = vm_read8(cpu->eip);               /* peek: lo consume decode_modrm */
    operand_t src = decode_modrm(cpu, size);          /* r/m8 o r/m16 */
    uint32_t val = read_operand(cpu, &src);

    if (sign_extend) {
        if (size == 1) val = (uint32_t)(int32_t)(int8_t)val;
        else           val = (uint32_t)(int32_t)(int16_t)val;
    } else {
        if (size == 1) val &= 0xFFu;
        else           val &= 0xFFFFu;
    }

    cpu->regs[get_reg(modrm)] = val;                  /* destino siempre r32 */
    return 1;
}

/* ============================================================
 * Instrucciones SETcc (0x0F 0x90-0x9F)
 * ============================================================ */

static uint32_t exec_setcc(cpu_state_t *cpu, uint8_t op2)
{
    uint8_t modrm = fetch8(cpu);
    operand_t dst = decode_modrm(cpu, 1);
    
    int take = 0;
    switch (op2) {
        case 0x90: take = cpu_get_flag(cpu, FLAG_OF); break;        /* SETO */
        case 0x91: take = !cpu_get_flag(cpu, FLAG_OF); break;       /* SETNO */
        case 0x92: take = cpu_get_flag(cpu, FLAG_CF); break;        /* SETB/SETC/SETNAE */
        case 0x93: take = !cpu_get_flag(cpu, FLAG_CF); break;       /* SETAE/SETNC/SETNB */
        case 0x94: take = cpu_get_flag(cpu, FLAG_ZF); break;        /* SETE/SETZ */
        case 0x95: take = !cpu_get_flag(cpu, FLAG_ZF); break;       /* SETNE/SETNZ */
        case 0x96: take = cpu_get_flag(cpu, FLAG_CF) || cpu_get_flag(cpu, FLAG_ZF); break; /* SETBE/SETNA */
        case 0x97: take = !cpu_get_flag(cpu, FLAG_CF) && !cpu_get_flag(cpu, FLAG_ZF); break; /* SETA/SETNBE */
        case 0x98: take = cpu_get_flag(cpu, FLAG_SF); break;        /* SETS */
        case 0x99: take = !cpu_get_flag(cpu, FLAG_SF); break;       /* SETNS */
        case 0x9A: take = cpu_get_flag(cpu, FLAG_PF); break;        /* SETP/SETPE */
        case 0x9B: take = !cpu_get_flag(cpu, FLAG_PF); break;       /* SETNP/SETPO */
        case 0x9C: take = cpu_get_flag(cpu, FLAG_SF) != cpu_get_flag(cpu, FLAG_OF); break; /* SETL/SETNGE */
        case 0x9D: take = cpu_get_flag(cpu, FLAG_SF) == cpu_get_flag(cpu, FLAG_OF); break; /* SETGE/SETNL */
        case 0x9E: take = cpu_get_flag(cpu, FLAG_ZF) || (cpu_get_flag(cpu, FLAG_SF) != cpu_get_flag(cpu, FLAG_OF)); break; /* SETLE/SETNG */
        case 0x9F: take = !cpu_get_flag(cpu, FLAG_ZF) && (cpu_get_flag(cpu, FLAG_SF) == cpu_get_flag(cpu, FLAG_OF)); break; /* SETG/SETNLE */
    }
    
    write_operand(cpu, &(operand_t){.type=1, .mem_addr=dst.mem_addr, .size=1}, take ? 1 : 0);
    return 1;
}

/* ============================================================
 * Instrucción BSWAP (0x0F 0xC8-0xCF)
 * ============================================================ */

static uint32_t exec_bswap(cpu_state_t *cpu, uint8_t opcode)
{
    int reg = opcode & 7;
    uint32_t val = cpu->regs[reg];
    cpu->regs[reg] = ((val & 0xFF) << 24) | ((val & 0xFF00) << 8) | ((val & 0xFF0000) >> 8) | ((val >> 24) & 0xFF);
    return 1;
}

/* ============================================================
 * Instrucción XCHG (0x86, 0x87, 0x90-0x97)
 * ============================================================ */

static uint32_t exec_xchg(cpu_state_t *cpu, uint8_t opcode)
{
    if (opcode >= 0x90 && opcode <= 0x97) {
        /* XCHG EAX, reg */
        int reg = opcode & 7;
        uint32_t temp = cpu->regs[REG_EAX];
        cpu->regs[REG_EAX] = cpu->regs[reg];
        cpu->regs[reg] = temp;
        return 1;
    }
    
    uint8_t modrm = fetch8(cpu);
    if (get_mod(modrm) == 3) {
        /* XCHG reg, reg */
        int reg1 = get_reg(modrm);
        int reg2 = get_rm(modrm);
        uint32_t temp = cpu->regs[reg1];
        cpu->regs[reg1] = cpu->regs[reg2];
        cpu->regs[reg2] = temp;
        return 1;
    }
    
    /* XCHG reg, mem */
    operand_t op1 = {.type=0, .reg_idx=get_reg(modrm), .size=4};
    operand_t op2 = decode_modrm(cpu, 4);
    uint32_t val1 = read_operand(cpu, &op1);
    uint32_t val2 = read_operand(cpu, &op2);
    write_operand(cpu, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, val2);
    write_operand(cpu, &(operand_t){.type=1, .mem_addr=0, .size=4}, val1); // need to fix
    return 1;
}

/* ============================================================
 * Instrucción CMPXCHG (0x0F 0xB0, 0x0F 0xB1)
 * ============================================================ */

static uint32_t exec_cmpxchg(cpu_state_t *cpu, uint8_t op2)
{
    uint8_t modrm = fetch8(cpu);
    operand_t dst = decode_modrm(cpu, (op2 == 0xB1) ? 4 : 1);
    int reg = get_reg(modrm);
    uint32_t val = cpu->regs[reg];
    
    uint32_t dst_val = read_operand(cpu, &(operand_t){.type=1, .mem_addr=dst.mem_addr, .size=(op2 == 0xB1) ? 4 : 1});
    
    if (cpu->regs[REG_EAX] == dst_val) {
        cpu_set_flag(cpu, FLAG_ZF, 1);
        write_operand(cpu, &(operand_t){.type=1, .mem_addr=dst.mem_addr, .size=(op2 == 0xB1) ? 4 : 1}, val);
    } else {
        cpu_set_flag(cpu, FLAG_ZF, 0);
        cpu->regs[REG_EAX] = dst_val;
    }
    return 1;
}

/* ============================================================
 * Instrucción TEST (0x84, 0x85)
 * ============================================================ */

static uint32_t exec_test(cpu_state_t *cpu, uint8_t opcode, uint8_t modrm)
{
    int size = (opcode == 0x84) ? 1 : 4;
    operand_t dst = decode_modrm(cpu, size);
    dst.reg_idx = get_reg(modrm);
    operand_t src = {.type=0, .reg_idx=get_reg(modrm), .size=size};

    uint32_t a = read_operand(cpu, &dst);
    uint32_t b = read_operand(cpu, &src);
    uint32_t result = a & b;

    update_flags_logic(cpu, result, size);
    return 1;
}

/* ============================================================
 * Instrucciones CPUID, RDTSC, MOV CR
 * ============================================================ */

static uint32_t exec_cpuid(cpu_state_t *cpu)
{
    uint32_t eax = cpu->regs[REG_EAX];
    uint32_t ecx = cpu->regs[REG_ECX];
    
    if (eax == 0) {
        cpu->regs[REG_EAX] = 1;  /* max basic */
        cpu->regs[REG_EBX] = 0x756E6547; /* "Genu" */
        cpu->regs[REG_EDX] = 0x49656E69; /* "ineI" */
        cpu->regs[REG_ECX] = 0x6C65746E; /* "ntel" */
    } else if (eax == 1) {
        cpu->regs[REG_EAX] = 0x00000633; /* Family 6, Model 3, Stepping 3 */
        cpu->regs[REG_EBX] = 0;
        cpu->regs[REG_ECX] = 0;
        cpu->regs[REG_EDX] = 0x00802001; /* FPU, VME, DE, PSE, TSC, MSR, PAE, MCE, CX8, APIC */
    } else {
        cpu->regs[REG_EAX] = 0;
        cpu->regs[REG_EBX] = 0;
        cpu->regs[REG_ECX] = 0;
        cpu->regs[REG_EDX] = 0;
    }
    return 1;
}

static uint32_t exec_rdtsc(cpu_state_t *cpu)
{
    cpu->regs[REG_EAX] = (uint32_t)(cpu->cycles_executed & 0xFFFFFFFF);
    cpu->regs[REG_EDX] = (uint32_t)(cpu->cycles_executed >> 32);
    return 1;
}

static uint32_t exec_mov_cr(cpu_state_t *cpu, uint8_t op2)
{
    uint8_t modrm = fetch8(cpu);
    int reg = get_reg(modrm);
    int cr = get_rm(modrm);
    
    if (modrm & 0xC0) { /* register to CR */
        if (cr == 0) cpu->cr0 = cpu->regs[reg];
        else if (cr == 3) cpu->cr3 = cpu->regs[reg];
        else if (cr == 4) cpu->cr4 = cpu->regs[reg];
    } else { /* CR to register */
        if (cr == 0) cpu->regs[reg] = cpu->cr0;
        else if (cr == 2) cpu->regs[reg] = cpu->cr2;
        else if (cr == 3) cpu->regs[reg] = cpu->cr3;
        else if (cr == 4) cpu->regs[reg] = cpu->cr4;
    }
    return 1;
}

/* ============================================================
 * Instrucciones SHLD/SHRD (0x0F 0xA4, 0x0F 0xA5)
 * ============================================================ */

static uint32_t exec_shld_shrd(cpu_state_t *cpu, uint8_t op2)
{
    uint8_t modrm = fetch8(cpu);
    operand_t dst = decode_modrm(cpu, 4);
    int reg = get_reg(modrm);
    uint32_t count = cpu->regs[REG_ECX] & 0x1F; /* CL */
    
    uint32_t val_dst = read_operand(cpu, &(operand_t){.type=1, .mem_addr=dst.mem_addr, .size=4});
    uint32_t val_src = cpu->regs[reg];
    
    uint32_t result;
    if (op2 == 0xA4) {
        /* SHLD - shift left double */
        result = (val_dst << count) | (val_src >> (32 - count));
    } else {
        /* SHRD - shift right double */
        result = (val_dst >> count) | (val_src << (32 - count));
    }
    
    write_operand(cpu, &(operand_t){.type=1, .mem_addr=dst.mem_addr, .size=4}, result);
    
    return 1;
}

/* ============================================================
 * Dispatcher principal - agregar casos 0x0F
 * ============================================================ */

static uint32_t exec_push(cpu_state_t *cpu, operand_t *op)
{
    uint32_t val = read_operand(cpu, op);
    if (op->size == 2) {
        cpu->regs[REG_ESP] -= 2;
        vm_write16(cpu->regs[REG_ESP], val & 0xFFFF);
    } else {
        cpu->regs[REG_ESP] -= 4;
        vm_write32(cpu->regs[REG_ESP], val);
    }
    return 2;
}

static uint32_t exec_pop(cpu_state_t *cpu, operand_t *op)
{
    uint32_t val;
    if (op->size == 2) {
        val = vm_read16(cpu->regs[REG_ESP]);
        cpu->regs[REG_ESP] += 2;
    } else {
        val = vm_read32(cpu->regs[REG_ESP]);
        cpu->regs[REG_ESP] += 4;
    }
    write_operand(cpu, op, val);
    return 2;
}

static uint32_t exec_call(cpu_state_t *cpu, int is_near, int is_rel)
{
    uint32_t target;
    if (is_rel) {
        int32_t rel = (int32_t)fetch32(cpu);
        target = cpu->eip + rel;
    } else {
        operand_t op = decode_modrm(cpu, 4);
        target = read_operand(cpu, &op);
    }
    
    cpu->regs[REG_ESP] -= 4;
    vm_write32(cpu->regs[REG_ESP], cpu->eip);
    cpu->eip = target;
    return 3;
}

static uint32_t exec_ret(cpu_state_t *cpu, int has_imm)
{
    uint32_t ret_addr = vm_read32(cpu->regs[REG_ESP]);
    cpu->regs[REG_ESP] += 4;
    if (has_imm) {
        uint16_t imm = fetch16(cpu);
        cpu->regs[REG_ESP] += imm;
    }
    cpu->eip = ret_addr;
    return 3;
}

static uint32_t exec_jmp(cpu_state_t *cpu, int is_rel)
{
    uint32_t target;
    if (is_rel) {
        int32_t rel = (int32_t)fetch32(cpu);
        target = cpu->eip + rel;
    } else {
        operand_t op = decode_modrm(cpu, 4);
        target = read_operand(cpu, &op);
    }
    cpu->eip = target;
    return 2;
}

static int jcc_take(cpu_state_t *cpu, int condition)
{
    switch (condition) {
        case 0: return cpu_get_flag(cpu, FLAG_OF);        /* JO */
        case 1: return !cpu_get_flag(cpu, FLAG_OF);       /* JNO */
        case 2: return cpu_get_flag(cpu, FLAG_CF);        /* JB/JC/JNAE */
        case 3: return !cpu_get_flag(cpu, FLAG_CF);       /* JAE/JNB/JNC */
        case 4: return cpu_get_flag(cpu, FLAG_ZF);        /* JE/JZ */
        case 5: return !cpu_get_flag(cpu, FLAG_ZF);       /* JNE/JNZ */
        case 6: return cpu_get_flag(cpu, FLAG_CF) || cpu_get_flag(cpu, FLAG_ZF); /* JBE/JNA */
        case 7: return !cpu_get_flag(cpu, FLAG_CF) && !cpu_get_flag(cpu, FLAG_ZF); /* JA/JNBE */
        case 8: return cpu_get_flag(cpu, FLAG_SF);        /* JS */
        case 9: return !cpu_get_flag(cpu, FLAG_SF);       /* JNS */
        case 10: return cpu_get_flag(cpu, FLAG_PF);       /* JP/JPE */
        case 11: return !cpu_get_flag(cpu, FLAG_PF);      /* JNP/JPO */
        case 12: return cpu_get_flag(cpu, FLAG_SF) != cpu_get_flag(cpu, FLAG_OF); /* JL/JNGE */
        case 13: return cpu_get_flag(cpu, FLAG_SF) == cpu_get_flag(cpu, FLAG_OF); /* JGE/JNL */
        case 14: return cpu_get_flag(cpu, FLAG_ZF) || (cpu_get_flag(cpu, FLAG_SF) != cpu_get_flag(cpu, FLAG_OF)); /* JLE/JNG */
        case 15: return !cpu_get_flag(cpu, FLAG_ZF) && (cpu_get_flag(cpu, FLAG_SF) == cpu_get_flag(cpu, FLAG_OF)); /* JG/JNLE */
    }
    return 0;
}

static uint32_t exec_jcc(cpu_state_t *cpu, int condition)
{
    int32_t rel = (int32_t)(int8_t)fetch8(cpu);   /* 0x70-0x7F: rel8 */
    uint32_t next_eip = cpu->eip;
    if (jcc_take(cpu, condition)) cpu->eip = next_eip + rel;
    return 2;
}

static uint32_t exec_jcc32(cpu_state_t *cpu, int condition)
{
    int32_t rel = (int32_t)fetch32(cpu);          /* 0F 80-8F: rel32 */
    uint32_t next_eip = cpu->eip;
    if (jcc_take(cpu, condition)) cpu->eip = next_eip + rel;
    return 2;
}

static uint32_t exec_arith(cpu_state_t *cpu, operand_t *dst, operand_t *src, int op)
{
    int size = dst->size;
    uint32_t mask = size_mask(size);
    uint32_t a = read_operand(cpu, dst) & mask;
    uint32_t b = read_operand(cpu, src) & mask;
    uint32_t result = 0;
    uint32_t cf = cpu_get_flag(cpu, FLAG_CF) ? 1 : 0;

    switch (op) {
        case 0: /* ADD */ result = a + b; update_flags_arith(cpu, result, a, b, size, 0, 0); break;
        case 1: /* OR  */ result = a | b; update_flags_logic(cpu, result, size); break;
        case 2: /* ADC */ result = a + b + cf; update_flags_arith(cpu, result, a, b, size, 0, cf); break;
        case 3: /* SBB */ result = a - b - cf; update_flags_arith(cpu, result, a, b, size, 1, cf); break;
        case 4: /* AND */ result = a & b; update_flags_logic(cpu, result, size); break;
        case 5: /* SUB */ result = a - b; update_flags_arith(cpu, result, a, b, size, 1, 0); break;
        case 6: /* XOR */ result = a ^ b; update_flags_logic(cpu, result, size); break;
        case 7: /* CMP */ result = a - b; update_flags_arith(cpu, result, a, b, size, 1, 0); break;
    }

    if (op != 7) write_operand(cpu, dst, result & mask);
    return 1;
}

static uint32_t exec_inc_dec(cpu_state_t *cpu, operand_t *op, int is_inc)
{
    int size = op->size;
    uint32_t mask = size_mask(size);
    uint32_t a = read_operand(cpu, op) & mask;
    uint32_t result = (is_inc ? a + 1 : a - 1) & mask;

    /* INC/DEC no afectan CF */
    int old_cf = cpu_get_flag(cpu, FLAG_CF);
    update_flags_arith(cpu, result, a, 1, size, !is_inc, 0);
    cpu_set_flag(cpu, FLAG_CF, old_cf);

    write_operand(cpu, op, result);
    return 1;
}

static uint32_t exec_lea(cpu_state_t *cpu, operand_t *dst, operand_t *src)
{
    if (src->type == 1) {
        write_operand(cpu, dst, src->mem_addr);
    }
    return 1;
}

static uint32_t exec_nop(cpu_state_t *cpu)
{
    return 1;
}

static uint32_t exec_hlt(cpu_state_t *cpu)
{
    cpu->halt = 1;
    return 0;
}

static uint32_t exec_int(cpu_state_t *cpu)
{
    uint8_t vector = fetch8(cpu);

    /* INT 0x2D es el servicio de depuracion del kernel de Xbox:
     *   EAX = servicio (1 = imprimir cadena UNICODE_STRING en ECX)
     *   ECX -> UNICODE_STRING { USHORT Length; USHORT MaximumLength; PWSTR Buffer; }
     * Los CRT lo usan para mensajes de error en tiempo de ejecucion. */
    if (vector == 0x2D) {
        uint32_t service = cpu->regs[REG_EAX];
        uint32_t str = cpu->regs[REG_ECX];
        if (service == 1 && str && vm_translate(str) && vm_translate(str + 7)) {
            uint32_t len = vm_read16(str) & 0xFFFF;
            uint32_t buf = vm_read32(str + 4);
            char text[256];
            uint32_t i;
            for (i = 0; i < len && i < sizeof(text) - 1 && vm_translate(buf + i); i++) {
                char c = (char)vm_read8(buf + i);
                text[i] = (c == '\n' || c == '\r') ? ' ' : c;
            }
            text[i] = 0;
            ps3Log("[GUEST-DBG] %s", text);
            ps3LogFlush();
        }
        cpu->regs[REG_EAX] = 0;
        /* El CRT suele poner un INT3 tras el INT 0x2D para el depurador. */
        if (vm_translate(cpu->eip) && vm_read8(cpu->eip) == 0xCC)
            cpu->eip += 1;
        return 1;
    }

    cpu_raise_exception(cpu, vector, 0);
    return 5;
}

/* ============================================================
 * Tabla principal de decodificación (opcode -> handler)
 * ============================================================ */
typedef uint32_t (*instr_handler_t)(cpu_state_t *cpu);

static uint32_t handle_1byte(cpu_state_t *cpu, uint8_t opcode, int opsize)
{
    switch (opcode) {
        /* NOP */
        case 0x90: return exec_nop(cpu);
        
        /* HLT */
        case 0xF4: return exec_hlt(cpu);
        
        /* PUSH/POP reg */
        case 0x50: case 0x51: case 0x52: case 0x53:
        case 0x54: case 0x55: case 0x56: case 0x57: /* PUSH r32/r16 */
            return exec_push(cpu, &(operand_t){.type=0, .reg_idx=opcode&7, .size=opsize});
        case 0x58: case 0x59: case 0x5A: case 0x5B:
        case 0x5C: case 0x5D: case 0x5E: case 0x5F: /* POP r32/r16 */
            return exec_pop(cpu, &(operand_t){.type=0, .reg_idx=opcode&7, .size=opsize});
        
        /* INC/DEC reg */
        case 0x40: case 0x41: case 0x42: case 0x43:
        case 0x44: case 0x45: case 0x46: case 0x47: /* INC r32/r16 */
            return exec_inc_dec(cpu, &(operand_t){.type=0, .reg_idx=opcode&7, .size=opsize}, 1);
        case 0x48: case 0x49: case 0x4A: case 0x4B:
        case 0x4C: case 0x4D: case 0x4E: case 0x4F: /* DEC r32/r16 */
            return exec_inc_dec(cpu, &(operand_t){.type=0, .reg_idx=opcode&7, .size=opsize}, 0);
        
        /* RET */
        case 0xC3: return exec_ret(cpu, 0);        /* RET */
        case 0xC2: return exec_ret(cpu, 1);        /* RET imm16 */
        
        /* INT */
        case 0xCD: return exec_int(cpu);           /* INT imm8 */
        case 0xCC: cpu_raise_exception(cpu, 3, 0); return 5; /* INT3 */
        case 0xCE: cpu_raise_exception(cpu, 4, 0); return 5; /* INTO */
        
        /* CLC/STC/CLI/STI/CLD/STD */
        case 0xF8: cpu_set_flag(cpu, FLAG_CF, 0); return 1; /* CLC */
        case 0xF9: cpu_set_flag(cpu, FLAG_CF, 1); return 1; /* STC */
        case 0xFA: cpu_set_flag(cpu, FLAG_IF, 0); return 1; /* CLI */
        case 0xFB: cpu_set_flag(cpu, FLAG_IF, 1); return 1; /* STI */
        case 0xFC: cpu_set_flag(cpu, FLAG_DF, 0); return 1; /* CLD */
        case 0xFD: cpu_set_flag(cpu, FLAG_DF, 1); return 1; /* STD */
        
        /* LAHF/SAHF */
        case 0x9F: cpu->regs[REG_EAX] = (cpu->regs[REG_EAX] & 0xFFFFFF00) | (cpu->eflags & 0xFF); return 1; /* LAHF */
        case 0x9E: cpu->eflags = (cpu->eflags & 0xFFFFFF00) | (cpu->regs[REG_EAX] & 0xFF); return 1; /* SAHF */
        
        /* PUSHF/POPF */
        case 0x9C: return exec_push(cpu, &(operand_t){.type=2, .imm_val=cpu->eflags, .size=opsize});
        case 0x9D:
            if (opsize == 2) {
                uint32_t v = vm_read16(cpu->regs[REG_ESP]);
                cpu->eflags = (cpu->eflags & 0xFFFF0000u) | v;
                cpu->regs[REG_ESP] += 2;
            } else {
                cpu->eflags = vm_read32(cpu->regs[REG_ESP]);
                cpu->regs[REG_ESP] += 4;
            }
            return 1;

        /* ALU AL/eAX, imm (0x04,0x05,...0x3C,0x3D) */
        case 0x04: case 0x0C: case 0x14: case 0x1C:
        case 0x24: case 0x2C: case 0x34: case 0x3C: {
            operand_t dst = {.type=0, .reg_idx=REG_EAX, .size=1};
            operand_t src = {.type=2, .imm_val=fetch8(cpu), .size=1};
            return exec_arith(cpu, &dst, &src, (opcode >> 3) & 7);
        }
        case 0x05: case 0x0D: case 0x15: case 0x1D:
        case 0x25: case 0x2D: case 0x35: case 0x3D: {
            operand_t dst = {.type=0, .reg_idx=REG_EAX, .size=opsize};
            operand_t src = {.type=2, .size=opsize,
                             .imm_val=(opsize == 2) ? fetch16(cpu) : fetch32(cpu)};
            return exec_arith(cpu, &dst, &src, (opcode >> 3) & 7);
        }

        /* PUSH imm32 / PUSH imm8 */
        case 0x68: return exec_push(cpu, &(operand_t){.type=2, .size=opsize,
                          .imm_val=(opsize == 2) ? fetch16(cpu) : fetch32(cpu)});
        case 0x6A: return exec_push(cpu, &(operand_t){.type=2, .size=opsize,
                          .imm_val=(uint32_t)(int32_t)(int8_t)fetch8(cpu)});

        /* MOV AL/eAX <-> moffs32 */
        case 0xA0: case 0xA1: {
            operand_t dst = {.type=0, .reg_idx=REG_EAX, .size=(opcode & 1) ? opsize : 1};
            operand_t src = {.type=1, .mem_addr=fetch32(cpu) + g_seg_base, .size=dst.size};
            return exec_mov(cpu, &dst, &src);
        }
        case 0xA2: case 0xA3: {
            operand_t src = {.type=0, .reg_idx=REG_EAX, .size=(opcode & 1) ? opsize : 1};
            operand_t dst = {.type=1, .mem_addr=fetch32(cpu) + g_seg_base, .size=src.size};
            return exec_mov(cpu, &dst, &src);
        }

        /* TEST AL/eAX, imm */
        case 0xA8: {
            uint32_t a = cpu->regs[REG_EAX] & 0xFF, b = fetch8(cpu);
            update_flags_logic(cpu, a & b, 1);
            return 1;
        }
        case 0xA9: {
            uint32_t a = cpu->regs[REG_EAX] & (opsize == 2 ? 0xFFFF : 0xFFFFFFFF);
            uint32_t b = (opsize == 2) ? fetch16(cpu) : fetch32(cpu);
            update_flags_logic(cpu, a & b, opsize);
            return 1;
        }

        /* IN/OUT port I/O - no-op for emulation */
        case 0xE4: fetch8(cpu); return 1;          /* IN AL, imm8 */
        case 0xE5: fetch8(cpu); return 1;          /* IN EAX, imm8 */
        case 0xE6: fetch8(cpu); return 1;          /* OUT imm8, AL */
        case 0xE7: fetch8(cpu); return 1;          /* OUT imm8, EAX */
        case 0xEC: return 1;                       /* IN AL, DX */
        case 0xED: return 1;                       /* IN EAX, DX */
        case 0xEE: return 1;                       /* OUT DX, AL */
        case 0xEF: return 1;                       /* OUT DX, EAX */

        /* MOV r8, imm8 / MOV r32, imm32 */
        case 0xB0: case 0xB1: case 0xB2: case 0xB3:
        case 0xB4: case 0xB5: case 0xB6: case 0xB7: {
            int r = opcode & 7;
            cpu->regs[r] = (cpu->regs[r] & 0xFFFFFF00) | fetch8(cpu);
            return 1;
        }
        case 0xB8: case 0xB9: case 0xBA: case 0xBB:
        case 0xBC: case 0xBD: case 0xBE: case 0xBF: {
            cpu->regs[opcode & 7] = fetch32(cpu);
            return 1;
        }

        /* CBW/CWDE, CWD/CDQ */
        case 0x98:
            if (opsize == 2) {
                int8_t al = (int8_t)(cpu->regs[REG_EAX] & 0xFF);
                cpu->regs[REG_EAX] = (cpu->regs[REG_EAX] & 0xFFFF0000u) |
                                     (uint16_t)(int16_t)al;
            } else {
                cpu->regs[REG_EAX] = (uint32_t)(int32_t)(int16_t)(cpu->regs[REG_EAX] & 0xFFFF);
            }
            return 1;
        case 0x99:
            if (opsize == 2) {
                int16_t ax = (int16_t)(cpu->regs[REG_EAX] & 0xFFFF);
                cpu->regs[REG_EDX] = (cpu->regs[REG_EDX] & 0xFFFF0000u) |
                                     (uint16_t)(ax < 0 ? 0xFFFF : 0);
            } else {
                cpu->regs[REG_EDX] = ((int32_t)cpu->regs[REG_EAX] < 0) ? 0xFFFFFFFFu : 0;
            }
            return 1;

        /* LEAVE */
        case 0xC9:
            cpu->regs[REG_ESP] = cpu->regs[REG_EBP];
            cpu->regs[REG_EBP] = vm_read32(cpu->regs[REG_ESP]);
            cpu->regs[REG_ESP] += 4;
            return 2;

        default: break;
    }
    return 0; /* No implementado */
}

static uint32_t handle_2byte(cpu_state_t *cpu, uint8_t opcode, int opsize)
{
    /* Peek del ModRM: decode_modrm() es quien lo consume (no fetch doble). */
    uint8_t modrm = vm_read8(cpu->eip);
    int osize = (opcode & 1) ? opsize : 1;   /* x0/x2 = byte, x1/x3 = word/dword */
    operand_t dst = decode_modrm(cpu, osize);
    int reg = get_reg(modrm);
    operand_t src = {.type = 0, .reg_idx = reg, .size = osize};

    switch (opcode) {
        /* MOV */
        case 0x88: case 0x89: return exec_mov(cpu, &dst, &src);
        case 0x8A: case 0x8B: return exec_mov(cpu, &src, &dst);
        case 0x8D: return exec_lea(cpu, &src, &dst);

        /* ALU r/m, r */
        case 0x00: case 0x01: return exec_arith(cpu, &dst, &src, 0);
        case 0x08: case 0x09: return exec_arith(cpu, &dst, &src, 1);
        case 0x10: case 0x11: return exec_arith(cpu, &dst, &src, 2);
        case 0x18: case 0x19: return exec_arith(cpu, &dst, &src, 3);
        case 0x20: case 0x21: return exec_arith(cpu, &dst, &src, 4);
        case 0x28: case 0x29: return exec_arith(cpu, &dst, &src, 5);
        case 0x30: case 0x31: return exec_arith(cpu, &dst, &src, 6);
        case 0x38: case 0x39: return exec_arith(cpu, &dst, &src, 7);

        /* ALU r, r/m */
        case 0x02: case 0x03: return exec_arith(cpu, &src, &dst, 0);
        case 0x0A: case 0x0B: return exec_arith(cpu, &src, &dst, 1);
        case 0x12: case 0x13: return exec_arith(cpu, &src, &dst, 2);
        case 0x1A: case 0x1B: return exec_arith(cpu, &src, &dst, 3);
        case 0x22: case 0x23: return exec_arith(cpu, &src, &dst, 4);
        case 0x2A: case 0x2B: return exec_arith(cpu, &src, &dst, 5);
        case 0x32: case 0x33: return exec_arith(cpu, &src, &dst, 6);
        case 0x3A: case 0x3B: return exec_arith(cpu, &src, &dst, 7);

        /* TEST r/m, r */
        case 0x84: case 0x85: {
            uint32_t a = read_operand(cpu, &dst);
            uint32_t b = read_operand(cpu, &src);
            update_flags_logic(cpu, a & b, dst.size);
            return 1;
        }
        /* XCHG r/m, r */
        case 0x86: case 0x87: {
            uint32_t a = read_operand(cpu, &dst);
            uint32_t b = read_operand(cpu, &src);
            write_operand(cpu, &dst, b);
            write_operand(cpu, &src, a);
            return 2;
        }
        /* POP r/m */
        case 0x8F: return exec_pop(cpu, &dst);

        /* MOV r/m, imm */
        case 0xC6: case 0xC7: {
            uint32_t imm = (opcode == 0xC6) ? (fetch8(cpu) & 0xFF)
                          : (osize == 2) ? fetch16(cpu) : fetch32(cpu);
            operand_t op = {.type = 2, .size = osize, .imm_val = imm};
            return exec_mov(cpu, &dst, &op);
        }

        /* INC/DEC r/m8 */
        case 0xFE: return exec_inc_dec(cpu, &dst, reg == 0 ? 1 : 0);

        /* INC/DEC/CALL/JMP/PUSH r/m32 */
        case 0xFF: {
            if (reg == 0) return exec_inc_dec(cpu, &dst, 1);
            if (reg == 1) return exec_inc_dec(cpu, &dst, 0);
            if (reg == 2) {                       /* CALL r/m32 */
                uint32_t target = read_operand(cpu, &dst);
                cpu->regs[REG_ESP] -= 4;
                vm_write32(cpu->regs[REG_ESP], cpu->eip);
                cpu->eip = target;
                return 3;
            }
            if (reg == 4) {                       /* JMP r/m32 */
                cpu->eip = read_operand(cpu, &dst);
                return 2;
            }
            if (reg == 6) return exec_push(cpu, &dst);
            if (reg == 3 || reg == 5) {           /* far call/jmp m16:32 */
                uint32_t off = (dst.type == 1) ? vm_read32(dst.mem_addr)
                                               : read_operand(cpu, &dst);
                if (reg == 3) {
                    cpu->regs[REG_ESP] -= 4;
                    vm_write32(cpu->regs[REG_ESP], cpu->eip);
                }
                cpu->eip = off;
                return 3;
            }
            break;
        }

        default: break;
    }
    return 1;   /* ModRM ya consumido: mantener sincronía */
}

/* Instrucciones con inmediato y ModR/M. decode_modrm consume el ModRM;
 * el inmediato se consume sólo en los opcodes que realmente lo llevan. */
static uint32_t handle_imm_op(cpu_state_t *cpu, uint8_t opcode, int size)
{
    uint8_t modrm = vm_read8(cpu->eip);   /* peek: lo consume decode_modrm */
    operand_t dst = decode_modrm(cpu, size);
    int reg = get_reg(modrm);

    switch (opcode) {
        /* ADD/OR/ADC/SBB/AND/SUB/XOR/CMP r/m, imm */
        case 0x80: case 0x81: case 0x82: case 0x83: {
            uint32_t imm;
            if (opcode == 0x80 || opcode == 0x82) {
                imm = fetch8(cpu);
            } else if (opcode == 0x81) {
                imm = (size == 2) ? fetch16(cpu) : fetch32(cpu);
            } else {                       /* 0x83: imm8 con signo */
                imm = (uint32_t)(int32_t)(int8_t)fetch8(cpu);
            }
            operand_t src = {.type = 2, .imm_val = imm, .size = size};
            return exec_arith(cpu, &dst, &src, reg);
        }

        /* SHL/SHR/SAL/SAR/ROL/ROR/RCL/RCR r/m, imm8|CL|1 */
        case 0xC0: case 0xC1:
        case 0xD0: case 0xD1: case 0xD2: case 0xD3:
            return exec_shift_rotate(cpu, opcode, &dst, reg);

        /* MOV r/m, imm */
        case 0xC6: case 0xC7: {
            uint32_t imm;
            if (size == 1)        imm = fetch8(cpu) & 0xFF;
            else if (size == 2)   imm = fetch16(cpu);
            else                  imm = fetch32(cpu);
            operand_t src = {.type = 2, .size = size, .imm_val = imm};
            return exec_mov(cpu, &dst, &src);
        }

        /* Grupo 3: TEST/NOT/NEG/MUL/IMUL/DIV/IDIV */
        case 0xF6: case 0xF7:
            switch (reg) {
                case 0: {                  /* TEST r/m, imm */
                    uint32_t imm = (size == 1) ? fetch8(cpu)
                                 : (size == 2) ? fetch16(cpu) : fetch32(cpu);
                    uint32_t a = read_operand(cpu, &dst);
                    update_flags_logic(cpu, a & imm, size);
                    return 1;
                }
                case 2: {                  /* NOT */
                    uint32_t a = read_operand(cpu, &dst);
                    write_operand(cpu, &dst, ~a);
                    return 1;
                }
                case 3: {                  /* NEG */
                    uint32_t a = read_operand(cpu, &dst) & size_mask(size);
                    uint32_t r = (uint32_t)(0u - a) & size_mask(size);
                    update_flags_arith(cpu, r, 0, a, size, 1, 0);
                    cpu_set_flag(cpu, FLAG_CF, a != 0);
                    write_operand(cpu, &dst, r);
                    return 1;
                }
                case 4: {                  /* MUL r/m */
                    if (size == 1) {
                        uint16_t p = (uint16_t)(cpu->regs[REG_EAX] & 0xFF) *
                                     (uint16_t)read_operand(cpu, &dst);
                        cpu->regs[REG_EAX] = (cpu->regs[REG_EAX] & 0xFFFF0000u) | p;
                        cpu_set_flag(cpu, FLAG_CF, (p >> 8) != 0);
                        cpu_set_flag(cpu, FLAG_OF, (p >> 8) != 0);
                    } else if (size == 2) {
                        uint32_t p = (uint32_t)(cpu->regs[REG_EAX] & 0xFFFF) *
                                     (uint32_t)(read_operand(cpu, &dst) & 0xFFFF);
                        cpu->regs[REG_EAX] = (cpu->regs[REG_EAX] & 0xFFFF0000u) | (p & 0xFFFF);
                        cpu->regs[REG_EDX] = (cpu->regs[REG_EDX] & 0xFFFF0000u) | (p >> 16);
                        cpu_set_flag(cpu, FLAG_CF, (p >> 16) != 0);
                        cpu_set_flag(cpu, FLAG_OF, (p >> 16) != 0);
                    } else {
                        uint64_t p = (uint64_t)cpu->regs[REG_EAX] *
                                     (uint64_t)read_operand(cpu, &dst);
                        cpu->regs[REG_EAX] = (uint32_t)p;
                        cpu->regs[REG_EDX] = (uint32_t)(p >> 32);
                        cpu_set_flag(cpu, FLAG_CF, cpu->regs[REG_EDX] != 0);
                        cpu_set_flag(cpu, FLAG_OF, cpu->regs[REG_EDX] != 0);
                    }
                    return 1;
                }
                case 5: {                  /* IMUL r/m (un operando, con signo) */
                    if (size == 1) {
                        int16_t p = (int16_t)(int8_t)(cpu->regs[REG_EAX] & 0xFF) *
                                    (int16_t)(int8_t)read_operand(cpu, &dst);
                        cpu->regs[REG_EAX] = (cpu->regs[REG_EAX] & 0xFFFF0000u) | (uint16_t)p;
                        int of = !(p == (int16_t)(int8_t)p);
                        cpu_set_flag(cpu, FLAG_CF, of);
                        cpu_set_flag(cpu, FLAG_OF, of);
                    } else if (size == 2) {
                        int32_t p = (int32_t)(int16_t)(cpu->regs[REG_EAX] & 0xFFFF) *
                                    (int32_t)(int16_t)read_operand(cpu, &dst);
                        cpu->regs[REG_EAX] = (cpu->regs[REG_EAX] & 0xFFFF0000u) | (uint16_t)p;
                        cpu->regs[REG_EDX] = (cpu->regs[REG_EDX] & 0xFFFF0000u) | (uint16_t)(p >> 16);
                        int of = !(p == (int32_t)(int16_t)p);
                        cpu_set_flag(cpu, FLAG_CF, of);
                        cpu_set_flag(cpu, FLAG_OF, of);
                    } else {
                        int64_t p = (int64_t)(int32_t)cpu->regs[REG_EAX] *
                                    (int64_t)(int32_t)read_operand(cpu, &dst);
                        cpu->regs[REG_EAX] = (uint32_t)p;
                        cpu->regs[REG_EDX] = (uint32_t)(p >> 32);
                        int of = !(p == (int64_t)(int32_t)p);
                        cpu_set_flag(cpu, FLAG_CF, of);
                        cpu_set_flag(cpu, FLAG_OF, of);
                    }
                    return 1;
                }
                case 6: {                  /* DIV r/m (sin signo) */
                    if (size == 1) {
                        uint32_t div = read_operand(cpu, &dst) & 0xFF;
                        uint32_t n = cpu->regs[REG_EAX] & 0xFFFF;
                        if (div == 0 || (n / div) > 0xFF) {
                            cpu_raise_exception(cpu, 0, 0);
                            return 1;
                        }
                        cpu->regs[REG_EAX] = (cpu->regs[REG_EAX] & 0xFFFF0000u) |
                                             ((n % div) << 8) | (n / div);
                    } else if (size == 2) {
                        uint32_t div = read_operand(cpu, &dst) & 0xFFFF;
                        uint32_t n = ((cpu->regs[REG_EDX] & 0xFFFF) << 16) |
                                     (cpu->regs[REG_EAX] & 0xFFFF);
                        if (div == 0 || (n / div) > 0xFFFF) {
                            cpu_raise_exception(cpu, 0, 0);
                            return 1;
                        }
                        cpu->regs[REG_EAX] = (cpu->regs[REG_EAX] & 0xFFFF0000u) | (n / div);
                        cpu->regs[REG_EDX] = (cpu->regs[REG_EDX] & 0xFFFF0000u) | (n % div);
                    } else {
                        uint32_t div = read_operand(cpu, &dst);
                        uint64_t n = ((uint64_t)cpu->regs[REG_EDX] << 32) | cpu->regs[REG_EAX];
                        if (div == 0 || (n / div) > 0xFFFFFFFFu) {
                            cpu_raise_exception(cpu, 0, 0);
                            return 1;
                        }
                        cpu->regs[REG_EAX] = (uint32_t)(n / div);
                        cpu->regs[REG_EDX] = (uint32_t)(n % div);
                    }
                    return 1;
                }
                case 7: {                  /* IDIV r/m (con signo) */
                    if (size == 1) {
                        int32_t div = (int8_t)read_operand(cpu, &dst);
                        int32_t n = (int16_t)(cpu->regs[REG_EAX] & 0xFFFF);
                        if (div == 0 || (n / div) > 127 || (n / div) < -128) {
                            cpu_raise_exception(cpu, 0, 0);
                            return 1;
                        }
                        int32_t q = n / div, r = n % div;
                        cpu->regs[REG_EAX] = (cpu->regs[REG_EAX] & 0xFFFF0000u) |
                                             (((uint32_t)r & 0xFF) << 8) | ((uint32_t)q & 0xFF);
                    } else if (size == 2) {
                        int32_t div = (int16_t)read_operand(cpu, &dst);
                        int32_t n = (int32_t)(((cpu->regs[REG_EDX] & 0xFFFF) << 16) |
                                              (cpu->regs[REG_EAX] & 0xFFFF));
                        if (div == 0 || (n / div) > 32767 || (n / div) < -32768) {
                            cpu_raise_exception(cpu, 0, 0);
                            return 1;
                        }
                        int32_t q = n / div, r = n % div;
                        cpu->regs[REG_EAX] = (cpu->regs[REG_EAX] & 0xFFFF0000u) | ((uint32_t)q & 0xFFFF);
                        cpu->regs[REG_EDX] = (cpu->regs[REG_EDX] & 0xFFFF0000u) | ((uint32_t)r & 0xFFFF);
                    } else {
                        int32_t div = (int32_t)read_operand(cpu, &dst);
                        int64_t n = (int64_t)(((uint64_t)cpu->regs[REG_EDX] << 32) |
                                              cpu->regs[REG_EAX]);
                        if (div == 0 || (n / div) > 2147483647LL || (n / div) < -2147483648LL) {
                            cpu_raise_exception(cpu, 0, 0);
                            return 1;
                        }
                        int64_t q = n / div, r = n % div;
                        cpu->regs[REG_EAX] = (uint32_t)q;
                        cpu->regs[REG_EDX] = (uint32_t)r;
                    }
                    return 1;
                }
                default: break;
            }
            break;

        default: break;
    }
    return 1;   /* ModRM ya consumido: mantener sincronía */
}

static uint32_t handle_jcc(cpu_state_t *cpu, uint8_t opcode)
{
    return exec_jcc(cpu, opcode & 0xF);
}

static uint32_t handle_jmp_call(cpu_state_t *cpu, uint8_t opcode)
{
    switch (opcode) {
        case 0xE8: return exec_call(cpu, 1, 1);   /* CALL rel32 */
        case 0xE9: return exec_jmp(cpu, 1);        /* JMP rel32 */
        case 0xEB: cpu->eip += (int8_t)fetch8(cpu); return 2; /* JMP rel8 */
        case 0xEA: /* JMP far */ cpu->eip += 6; return 3;
        default: break;
    }
    return 0;
}

/* ============================================================
 * FPU x87 (software, precisión double)
 * ============================================================ */
#define FPU_C0 (1u << 8)
#define FPU_C1 (1u << 9)
#define FPU_C2 (1u << 10)
#define FPU_C3 (1u << 14)

static inline double fpu_bits_to_double(uint64_t b) { double d; memcpy(&d, &b, 8); return d; }
static inline uint64_t fpu_double_to_bits(double d) { uint64_t b; memcpy(&b, &d, 8); return b; }
static inline float  fpu_bits_to_float(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
static inline uint32_t fpu_float_to_bits(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }

static double fpu_round(double v)
{
    if (v != v) return 0.0;                 /* NaN */
    if (v >= 0.0) return (double)(int64_t)(v + 0.5);
    return (double)(int64_t)(v - 0.5);
}

static double fpu_sqrt(double x)
{
    if (x <= 0.0) return (x == 0.0) ? 0.0 : x;
    double r = x;
    for (int i = 0; i < 32; i++) r = 0.5 * (r + x / r);
    return r;
}

static double fpu_read_f32(uint32_t a) { return (double)fpu_bits_to_float(vm_read32(a)); }
static void   fpu_write_f32(uint32_t a, double v) { vm_write32(a, fpu_float_to_bits((float)v)); }
static double fpu_read_f64(uint32_t a)
{
    uint64_t b = (uint64_t)vm_read32(a) | ((uint64_t)vm_read32(a + 4) << 32);
    return fpu_bits_to_double(b);
}
static void fpu_write_f64(uint32_t a, double v)
{
    uint64_t b = fpu_double_to_bits(v);
    vm_write32(a, (uint32_t)b);
    vm_write32(a + 4, (uint32_t)(b >> 32));
}
static double fpu_read_i16(uint32_t a) { return (double)(int16_t)vm_read16(a); }
static double fpu_read_i32(uint32_t a) { return (double)(int32_t)vm_read32(a); }
static double fpu_read_i64(uint32_t a)
{
    uint64_t b = (uint64_t)vm_read32(a) | ((uint64_t)vm_read32(a + 4) << 32);
    return (double)(int64_t)b;
}
static void fpu_write_i16(uint32_t a, double v) { vm_write16(a, (uint16_t)(int16_t)fpu_round(v)); }
static void fpu_write_i32(uint32_t a, double v) { vm_write32(a, (uint32_t)(int32_t)fpu_round(v)); }
static void fpu_write_i64(uint32_t a, double v)
{
    uint64_t b = (uint64_t)(int64_t)fpu_round(v);
    vm_write32(a, (uint32_t)b);
    vm_write32(a + 4, (uint32_t)(b >> 32));
}

/* 80-bit extended: word = [sign:1][exp:15], mantisa de 64 bits con bit entero. */
static double fpu_read_f80(uint32_t a)
{
    uint64_t mant = (uint64_t)vm_read32(a) | ((uint64_t)vm_read32(a + 4) << 32);
    uint16_t se = vm_read16(a + 8);
    int sign = (se >> 15) & 1;
    int exp = se & 0x7FFF;
    if (exp == 0 && mant == 0) return sign ? -0.0 : 0.0;
    if (exp == 0x7FFF) return sign ? -1e308 : 1e308;
    double m = (double)mant / 9223372036854775808.0;   /* 2^63 */
    int e = exp - 16383;
    double scale = 1.0;
    if (e > 0) { while (e--) scale *= 2.0; }
    else { int n = -e; while (n--) scale *= 0.5; }
    double v = m * scale;
    return sign ? -v : v;
}
static void fpu_write_f80(uint32_t a, double v)
{
    uint16_t se = 0;
    uint64_t mant = 0;
    if (v != v) { se = 0x7FFF; mant = 0xC000000000000000ULL; }
    else if (v != 0.0) {
        if (v < 0) { se |= 0x8000; v = -v; }
        int e = 16383;
        while (v >= 2.0) { v *= 0.5; e++; }
        while (v < 1.0)  { v *= 2.0; e--; }
        mant = (uint64_t)(v * 9223372036854775808.0);
        se |= (uint16_t)e;
    }
    vm_write32(a, (uint32_t)mant);
    vm_write32(a + 4, (uint32_t)(mant >> 32));
    vm_write16(a + 8, se);
}

static void fpu_push(cpu_state_t *cpu, double v)
{
    cpu->fpu_top = (cpu->fpu_top - 1) & 7;
    cpu->fpu_regs[cpu->fpu_top] = v;
    cpu->fpu_valid[cpu->fpu_top] = 1;
}
static void fpu_pop(cpu_state_t *cpu)
{
    cpu->fpu_valid[cpu->fpu_top] = 0;
    cpu->fpu_top = (cpu->fpu_top + 1) & 7;
}
static double fpu_st(cpu_state_t *cpu, int i) { return cpu->fpu_regs[(cpu->fpu_top + i) & 7]; }
static void fpu_set_st(cpu_state_t *cpu, int i, double v)
{
    int t = (cpu->fpu_top + i) & 7;
    cpu->fpu_regs[t] = v;
    cpu->fpu_valid[t] = 1;
}
static void fpu_finit(cpu_state_t *cpu)
{
    cpu->fpu_top = 0;
    cpu->fpu_cw = 0x037F;
    cpu->fpu_sw = 0;
    cpu->fpu_tag = 0xFFFF;
    for (int i = 0; i < 8; i++) { cpu->fpu_valid[i] = 0; cpu->fpu_regs[i] = 0.0; }
}

static void fpu_cmp_sw(cpu_state_t *cpu, double a, double b)
{
    cpu->fpu_sw &= ~(FPU_C0 | FPU_C2 | FPU_C3);
    if (a != a || b != b) cpu->fpu_sw |= FPU_C0 | FPU_C2 | FPU_C3;
    else if (a > b) { }
    else if (a < b) cpu->fpu_sw |= FPU_C0;
    else cpu->fpu_sw |= FPU_C3;
}
static void fpu_eflags_cmp(cpu_state_t *cpu, double a, double b)
{
    cpu_set_flag(cpu, FLAG_CF, 0); cpu_set_flag(cpu, FLAG_PF, 0); cpu_set_flag(cpu, FLAG_ZF, 0);
    cpu_set_flag(cpu, FLAG_OF, 0); cpu_set_flag(cpu, FLAG_SF, 0); cpu_set_flag(cpu, FLAG_AF, 0);
    if (a != a || b != b) { cpu_set_flag(cpu, FLAG_CF, 1); cpu_set_flag(cpu, FLAG_PF, 1); cpu_set_flag(cpu, FLAG_ZF, 1); }
    else if (a < b) cpu_set_flag(cpu, FLAG_CF, 1);
    else if (a == b) cpu_set_flag(cpu, FLAG_ZF, 1);
}

static uint32_t exec_fpu(cpu_state_t *cpu, uint8_t opcode)
{
    uint8_t modrm = vm_read8(cpu->eip);
    uint8_t mod = get_mod(modrm);
    uint8_t reg = get_reg(modrm);
    uint8_t rm  = get_rm(modrm);
    operand_t m = decode_modrm(cpu, 4);       /* consume ModRM + desplazamiento */
    uint32_t ea = m.mem_addr;

    if (mod == 3) {
        int i = (int)rm;                      /* ST(i) */
        switch (opcode) {
        case 0xD8:
            switch (reg) {
            case 0: fpu_set_st(cpu, 0, fpu_st(cpu, 0) + fpu_st(cpu, i)); break;
            case 1: fpu_set_st(cpu, 0, fpu_st(cpu, 0) * fpu_st(cpu, i)); break;
            case 2: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_st(cpu, i)); break;
            case 3: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_st(cpu, i)); fpu_pop(cpu); break;
            case 4: fpu_set_st(cpu, 0, fpu_st(cpu, 0) - fpu_st(cpu, i)); break;
            case 5: fpu_set_st(cpu, 0, fpu_st(cpu, i) - fpu_st(cpu, 0)); break;
            case 6: fpu_set_st(cpu, 0, fpu_st(cpu, 0) / fpu_st(cpu, i)); break;
            case 7: fpu_set_st(cpu, 0, fpu_st(cpu, i) / fpu_st(cpu, 0)); break;
            }
            return 2;
        case 0xD9:
            switch (modrm) {
            case 0xD0: break;                                  /* FNOP */
            case 0xE0: fpu_set_st(cpu, 0, -fpu_st(cpu, 0)); break;               /* FCHS */
            case 0xE1: { double v = fpu_st(cpu, 0); fpu_set_st(cpu, 0, v < 0 ? -v : v); break; } /* FABS */
            case 0xE4: fpu_cmp_sw(cpu, fpu_st(cpu, 0), 0.0); break;             /* FTST */
            case 0xE5: break;                                                   /* FXAM */
            case 0xE8: fpu_push(cpu, 1.0); break;                               /* FLD1 */
            case 0xE9: fpu_push(cpu, 3.3219280948873623); break;               /* FLDL2T */
            case 0xEA: fpu_push(cpu, 1.4426950408889634); break;               /* FLDL2E */
            case 0xEB: fpu_push(cpu, 3.1415926535897932); break;               /* FLDPI */
            case 0xEC: fpu_push(cpu, 0.3010299956639812); break;               /* FLDLG2 */
            case 0xED: fpu_push(cpu, 0.6931471805599453); break;               /* FLDLN2 */
            case 0xEE: fpu_push(cpu, 0.0); break;                               /* FLDZ */
            case 0xF6: cpu->fpu_top = (cpu->fpu_top + 1) & 7; break;           /* FDECSTP */
            case 0xF7: cpu->fpu_top = (cpu->fpu_top + 7) & 7; break;           /* FINCSTP */
            case 0xFA: fpu_set_st(cpu, 0, fpu_sqrt(fpu_st(cpu, 0))); break;     /* FSQRT */
            case 0xFC: fpu_set_st(cpu, 0, fpu_round(fpu_st(cpu, 0))); break;    /* FRNDINT */
            case 0xFD: {                                                       /* FSCALE */
                double n = fpu_round(fpu_st(cpu, 1));
                double s = 1.0; int k = (int)n;
                if (k > 0) { while (k--) s *= 2.0; } else { k = -k; while (k--) s *= 0.5; }
                fpu_set_st(cpu, 0, fpu_st(cpu, 0) * s);
                break;
            }
            default:
                if ((modrm & 0xF8) == 0xC0) {                 /* FLD ST(i) */
                    fpu_push(cpu, fpu_st(cpu, i));
                } else if ((modrm & 0xF8) == 0xC8) {          /* FXCH ST(i) */
                    double a = fpu_st(cpu, 0), b = fpu_st(cpu, i);
                    fpu_set_st(cpu, 0, b);
                    fpu_set_st(cpu, i, a);
                }
                break;
            }
            return 2;
        case 0xDA:
            if (modrm == 0xE9) { fpu_pop(cpu); fpu_pop(cpu); break; } /* FUCOMPP */
            switch (reg) {
            case 0: fpu_set_st(cpu, 0, fpu_st(cpu, 0) + fpu_st(cpu, i)); break;
            case 1: fpu_set_st(cpu, 0, fpu_st(cpu, 0) * fpu_st(cpu, i)); break;
            case 2: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_st(cpu, i)); break;
            case 3: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_st(cpu, i)); fpu_pop(cpu); break;
            case 4: fpu_set_st(cpu, 0, fpu_st(cpu, 0) - fpu_st(cpu, i)); break;
            case 5: fpu_set_st(cpu, 0, fpu_st(cpu, i) - fpu_st(cpu, 0)); break;
            case 6: fpu_set_st(cpu, 0, fpu_st(cpu, 0) / fpu_st(cpu, i)); break;
            case 7: fpu_set_st(cpu, 0, fpu_st(cpu, i) / fpu_st(cpu, 0)); break;
            }
            return 2;
        case 0xDB:
            switch (modrm) {
            case 0xE2: cpu->fpu_sw = 0; break;                  /* FCLEX */
            case 0xE3: fpu_finit(cpu); break;                   /* FNINIT */
            default:
                if ((modrm & 0xF8) == 0xE8) fpu_eflags_cmp(cpu, fpu_st(cpu, 0), fpu_st(cpu, i));      /* FUCOMI */
                else if ((modrm & 0xF8) == 0xF0) { fpu_eflags_cmp(cpu, fpu_st(cpu, 0), fpu_st(cpu, i)); fpu_pop(cpu); } /* FCOMI */
                break;
            }
            return 2;
        case 0xDC:
            switch (reg) {
            case 0: fpu_set_st(cpu, i, fpu_st(cpu, i) + fpu_st(cpu, 0)); break;
            case 1: fpu_set_st(cpu, i, fpu_st(cpu, i) * fpu_st(cpu, 0)); break;
            case 2: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_st(cpu, i)); break;
            case 3: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_st(cpu, i)); fpu_pop(cpu); break;
            case 4: fpu_set_st(cpu, i, fpu_st(cpu, i) - fpu_st(cpu, 0)); break;
            case 5: fpu_set_st(cpu, i, fpu_st(cpu, 0) - fpu_st(cpu, i)); break;
            case 6: fpu_set_st(cpu, i, fpu_st(cpu, i) / fpu_st(cpu, 0)); break;
            case 7: fpu_set_st(cpu, i, fpu_st(cpu, 0) / fpu_st(cpu, i)); break;
            }
            return 2;
        case 0xDD:
            switch (reg) {
            case 0: cpu->fpu_valid[(cpu->fpu_top + i) & 7] = 0; break;         /* FFREE */
            case 2: fpu_set_st(cpu, i, fpu_st(cpu, 0)); break;                  /* FST ST(i) */
            case 3: fpu_set_st(cpu, i, fpu_st(cpu, 0)); fpu_pop(cpu); break;    /* FSTP ST(i) */
            case 4: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_st(cpu, i)); break;     /* FUCOM */
            case 5: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_st(cpu, i)); fpu_pop(cpu); break; /* FUCOMP */
            }
            return 2;
        case 0xDE:
            if (modrm == 0xD9) {                               /* FCOMPP */
                fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_st(cpu, 1));
                fpu_pop(cpu); fpu_pop(cpu);
            } else {
                switch (reg) {
                case 0: fpu_set_st(cpu, i, fpu_st(cpu, i) + fpu_st(cpu, 0)); fpu_pop(cpu); break;
                case 1: fpu_set_st(cpu, i, fpu_st(cpu, i) * fpu_st(cpu, 0)); fpu_pop(cpu); break;
                case 2: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_st(cpu, i)); fpu_pop(cpu); break;
                case 3: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_st(cpu, i)); fpu_pop(cpu); fpu_pop(cpu); break;
                case 4: fpu_set_st(cpu, i, fpu_st(cpu, i) - fpu_st(cpu, 0)); fpu_pop(cpu); break;
                case 5: fpu_set_st(cpu, i, fpu_st(cpu, 0) - fpu_st(cpu, i)); fpu_pop(cpu); break;
                case 6: fpu_set_st(cpu, i, fpu_st(cpu, i) / fpu_st(cpu, 0)); fpu_pop(cpu); break;
                case 7: fpu_set_st(cpu, i, fpu_st(cpu, 0) / fpu_st(cpu, i)); fpu_pop(cpu); break;
                }
            }
            return 2;
        case 0xDF:
            if (modrm == 0xE0) {                               /* FNSTSW AX */
                cpu->regs[REG_EAX] = (cpu->regs[REG_EAX] & 0xFFFF0000u) | cpu->fpu_sw;
            } else if ((modrm & 0xF8) == 0xE8) {               /* FUCOMIP */
                fpu_eflags_cmp(cpu, fpu_st(cpu, 0), fpu_st(cpu, i));
                fpu_pop(cpu);
            } else if ((modrm & 0xF8) == 0xF0) {               /* FCOMIP */
                fpu_eflags_cmp(cpu, fpu_st(cpu, 0), fpu_st(cpu, i));
                fpu_pop(cpu);
            }
            return 2;
        }
        return 2;
    }

    /* Formas de memoria */
    switch (opcode) {
    case 0xD8:
        switch (reg) {
        case 0: fpu_set_st(cpu, 0, fpu_st(cpu, 0) + fpu_read_f32(ea)); break;
        case 1: fpu_set_st(cpu, 0, fpu_st(cpu, 0) * fpu_read_f32(ea)); break;
        case 2: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_read_f32(ea)); break;
        case 3: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_read_f32(ea)); fpu_pop(cpu); break;
        case 4: fpu_set_st(cpu, 0, fpu_st(cpu, 0) - fpu_read_f32(ea)); break;
        case 5: fpu_set_st(cpu, 0, fpu_read_f32(ea) - fpu_st(cpu, 0)); break;
        case 6: fpu_set_st(cpu, 0, fpu_st(cpu, 0) / fpu_read_f32(ea)); break;
        case 7: fpu_set_st(cpu, 0, fpu_read_f32(ea) / fpu_st(cpu, 0)); break;
        }
        return 2;
    case 0xD9:
        switch (reg) {
        case 0: fpu_push(cpu, fpu_read_f32(ea)); break;                    /* FLD m32 */
        case 2: fpu_write_f32(ea, fpu_st(cpu, 0)); break;                  /* FST m32 */
        case 3: fpu_write_f32(ea, fpu_st(cpu, 0)); fpu_pop(cpu); break;    /* FSTP m32 */
        case 5: cpu->fpu_cw = vm_read16(ea); break;                        /* FLDCW */
        case 7: vm_write16(ea, cpu->fpu_cw); break;                        /* FNSTCW */
        default: break;                                                    /* env */
        }
        return 2;
    case 0xDA:
        switch (reg) {
        case 0: fpu_set_st(cpu, 0, fpu_st(cpu, 0) + fpu_read_i32(ea)); break;
        case 1: fpu_set_st(cpu, 0, fpu_st(cpu, 0) * fpu_read_i32(ea)); break;
        case 2: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_read_i32(ea)); break;
        case 3: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_read_i32(ea)); fpu_pop(cpu); break;
        case 4: fpu_set_st(cpu, 0, fpu_st(cpu, 0) - fpu_read_i32(ea)); break;
        case 5: fpu_set_st(cpu, 0, fpu_read_i32(ea) - fpu_st(cpu, 0)); break;
        case 6: fpu_set_st(cpu, 0, fpu_st(cpu, 0) / fpu_read_i32(ea)); break;
        case 7: fpu_set_st(cpu, 0, fpu_read_i32(ea) / fpu_st(cpu, 0)); break;
        }
        return 2;
    case 0xDB:
        switch (reg) {
        case 0: fpu_push(cpu, fpu_read_i32(ea)); break;                    /* FILD m32 */
        case 2: fpu_write_i32(ea, fpu_st(cpu, 0)); break;                  /* FIST m32 */
        case 3: fpu_write_i32(ea, fpu_st(cpu, 0)); fpu_pop(cpu); break;    /* FISTP m32 */
        case 5: fpu_push(cpu, fpu_read_f80(ea)); break;                    /* FLD m80 */
        case 7: fpu_write_f80(ea, fpu_st(cpu, 0)); fpu_pop(cpu); break;    /* FSTP m80 */
        default: break;
        }
        return 2;
    case 0xDC:
        switch (reg) {
        case 0: fpu_set_st(cpu, 0, fpu_st(cpu, 0) + fpu_read_f64(ea)); break;
        case 1: fpu_set_st(cpu, 0, fpu_st(cpu, 0) * fpu_read_f64(ea)); break;
        case 2: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_read_f64(ea)); break;
        case 3: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_read_f64(ea)); fpu_pop(cpu); break;
        case 4: fpu_set_st(cpu, 0, fpu_st(cpu, 0) - fpu_read_f64(ea)); break;
        case 5: fpu_set_st(cpu, 0, fpu_read_f64(ea) - fpu_st(cpu, 0)); break;
        case 6: fpu_set_st(cpu, 0, fpu_st(cpu, 0) / fpu_read_f64(ea)); break;
        case 7: fpu_set_st(cpu, 0, fpu_read_f64(ea) / fpu_st(cpu, 0)); break;
        }
        return 2;
    case 0xDD:
        switch (reg) {
        case 0: fpu_push(cpu, fpu_read_f64(ea)); break;                    /* FLD m64 */
        case 2: fpu_write_f64(ea, fpu_st(cpu, 0)); break;                  /* FST m64 */
        case 3: fpu_write_f64(ea, fpu_st(cpu, 0)); fpu_pop(cpu); break;    /* FSTP m64 */
        case 7: vm_write16(ea, cpu->fpu_sw); break;                        /* FNSTSW m16 */
        default: break;
        }
        return 2;
    case 0xDE:
        switch (reg) {
        case 0: fpu_set_st(cpu, 0, fpu_st(cpu, 0) + fpu_read_i16(ea)); break;
        case 1: fpu_set_st(cpu, 0, fpu_st(cpu, 0) * fpu_read_i16(ea)); break;
        case 2: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_read_i16(ea)); break;
        case 3: fpu_cmp_sw(cpu, fpu_st(cpu, 0), fpu_read_i16(ea)); fpu_pop(cpu); break;
        case 4: fpu_set_st(cpu, 0, fpu_st(cpu, 0) - fpu_read_i16(ea)); break;
        case 5: fpu_set_st(cpu, 0, fpu_read_i16(ea) - fpu_st(cpu, 0)); break;
        case 6: fpu_set_st(cpu, 0, fpu_st(cpu, 0) / fpu_read_i16(ea)); break;
        case 7: fpu_set_st(cpu, 0, fpu_read_i16(ea) / fpu_st(cpu, 0)); break;
        }
        return 2;
    case 0xDF:
        switch (reg) {
        case 0: fpu_push(cpu, fpu_read_i16(ea)); break;                    /* FILD m16 */
        case 2: fpu_write_i16(ea, fpu_st(cpu, 0)); break;                  /* FIST m16 */
        case 3: fpu_write_i16(ea, fpu_st(cpu, 0)); fpu_pop(cpu); break;    /* FISTP m16 */
        case 5: fpu_push(cpu, fpu_read_i64(ea)); break;                    /* FILD m64 */
        case 7: fpu_write_i64(ea, fpu_st(cpu, 0)); fpu_pop(cpu); break;    /* FISTP m64 */
        default: break;
        }
        return 2;
    }
    return 2;
}

/* IMUL r32, r/m32 (0F AF /r): dst = dst * src (signed, 32-bit result).
 * CF/OF = 1 si el resultado con signo no cabe en 32 bits. */
static uint32_t exec_imul(cpu_state_t *cpu)
{
    uint8_t modrm = fetch8(cpu);
    int reg_idx = get_reg(modrm);
    operand_t src = decode_modrm(cpu, 4);
    uint32_t a = cpu->regs[reg_idx];
    uint32_t b = read_operand(cpu, &src);
    int64_t prod = (int64_t)(int32_t)a * (int64_t)(int32_t)b;
    uint32_t lo = (uint32_t)prod;
    cpu->regs[reg_idx] = lo;
    int overflow = (prod != (int64_t)(int32_t)lo);
    cpu_set_flag(cpu, FLAG_CF, overflow);
    cpu_set_flag(cpu, FLAG_OF, overflow);
    cpu_set_flag(cpu, FLAG_ZF, lo == 0);
    cpu_set_flag(cpu, FLAG_SF, (lo >> 31) & 1);
    cpu_set_flag(cpu, FLAG_PF, __builtin_parity(lo & 0xFF));
    return 1;
}

/* ============================================================
 * Handler para escape 0x0F (instrucciones extendidas)
 * ============================================================ */

static uint32_t handle_0f_escape(cpu_state_t *cpu, uint8_t op2)
{
    switch (op2) {
        /* Jcc rel32 (0F 80-8F) */
        case 0x80: case 0x81: case 0x82: case 0x83:
        case 0x84: case 0x85: case 0x86: case 0x87:
        case 0x88: case 0x89: case 0x8A: case 0x8B:
        case 0x8C: case 0x8D: case 0x8E: case 0x8F:
            return exec_jcc32(cpu, op2 & 0xF);

        /* MOVZX/MOVSX */
        case 0xB6: case 0xB7: case 0xBE: case 0xBF:
            return exec_movzx_movsx(cpu, op2);

        /* IMUL r32, r/m32 (0F AF /r) */
        case 0xAF:
            return exec_imul(cpu);
        
        /* SETcc */
        case 0x90: case 0x91: case 0x92: case 0x93:
        case 0x94: case 0x95: case 0x96: case 0x97:
        case 0x98: case 0x99: case 0x9A: case 0x9B:
        case 0x9C: case 0x9D: case 0x9E: case 0x9F:
            return exec_setcc(cpu, op2);
        
        /* Shift/rotate extendidos (SHLD/SHRD) */
        case 0xA4: case 0xA5:
            return exec_shld_shrd(cpu, op2);
        
        /* BSWAP */
        case 0xC8: case 0xC9: case 0xCA: case 0xCB:
        case 0xCC: case 0xCD: case 0xCE: case 0xCF:
            return exec_bswap(cpu, op2);
        
        /* XCHG/CMPXCHG */
        /* CMPXCHG */
        case 0xB0: case 0xB1:
            return exec_cmpxchg(cpu, op2);

        /* CPUID */
        case 0xA2:
            return exec_cpuid(cpu);
        
        /* RDTSC */
        case 0x31:
            return exec_rdtsc(cpu);
        
        /* MOV CR */
        case 0x20: case 0x21: case 0x22: case 0x23:
            {
                uint8_t modrm = fetch8(cpu);
                return exec_mov_cr(cpu, op2);
            }
        
        default:
            break;
    }
    return 0; /* No implementado */
}

/* HLE de imports del kernel (definidos en xbe_ps3.c) */
extern uint32_t g_hle_ordinal[];
extern uint16_t g_hle_argbytes[];
extern uint8_t  g_hle_abi[];
extern const char *g_hle_name[];
extern int      g_hle_count;
#ifndef HLE_STUB_BASE
#define HLE_STUB_BASE   0x03F00000u
#endif
#ifndef HLE_STUB_STRIDE
#define HLE_STUB_STRIDE 16u
#endif
#ifndef HLE_MAX_ORDINALS_LOCAL
#define HLE_MAX_ORDINALS_LOCAL 512
#endif
#ifndef HLE_DATA_BASE
#define HLE_DATA_BASE   0x03E00000u
#endif

/* ============================================================
 * Dispatcher principal
 * ============================================================ */
/* Heap simple para las llamadas HLE de memoria del kernel. Vive en RAM
 * huésped por encima de las imágenes XBE (Halo acaba en ~0x003B47A0,
 * Tetris en ~0x00230000) y por debajo de las pilas de hilos y las celdas
 * de datos (0x03E00000). */
#define HLE_HEAP_BASE   0x00800000u
#define HLE_HEAP_LIMIT  0x03B00000u
static uint32_t g_hle_heap = HLE_HEAP_BASE;

static uint32_t hle_alloc(uint32_t size)
{
    if (size == 0) size = 16;
    size = (size + 15u) & ~15u;
    if (g_hle_heap + size >= HLE_HEAP_LIMIT) return 0;
    uint32_t p = g_hle_heap;
    g_hle_heap += size;
    return p;   /* la RAM ya está a cero */
}

/* NtAllocateVirtualMemory: reserva/compromete memoria huésped. Si el
 * llamador pide una dirección concreta (p.ej. recommit de una reserva)
 * se respeta; si no, se asigna con el bump allocator. */
static uint32_t hle_vm_alloc(uint32_t size, uint32_t requested)
{
    if (size == 0) size = 0x1000;
    size = (size + 0xFFFu) & ~0xFFFu;

    if (requested) {
        uint32_t base = requested & ~0xFFFu;
        if (base >= HLE_HEAP_BASE && base + size <= HLE_HEAP_LIMIT) {
            if (base >= g_hle_heap) g_hle_heap = base + size;
            /* base < g_hle_heap => recommit de una reserva ya existente */
            memset(vm_translate(base), 0, size);
            return base;
        }
    }

    uint32_t p = hle_alloc(size);
    if (p) memset(vm_translate(p), 0, size);
    return p;
}

/* ============================================================
 * Runtime mínimo de hilos + KPCR (FS -> KPCR como en Xbox)
 * ============================================================ */
#define HLE_THREAD_EXIT   0x03F10000u
#define HLE_KPCR          0x03E80000u
#define HLE_ETHREAD_BASE  0x03E40000u
#define HLE_MAX_THREADS   8
#define HLE_STACK_TOP0    0x03E00000u
#define HLE_STACK_LIMIT   0x03A00000u

typedef struct {
    cpu_state_t ctx;
    uint32_t ethread;
    uint32_t stack_base, stack_top, tib;
    int used;
    int runnable;
} hle_thread_t;

static hle_thread_t g_threads[HLE_MAX_THREADS];
static int      g_cur_thread = 0;
static int      g_thread_count = 1;
static uint32_t g_stack_top = HLE_STACK_TOP0;
static int      g_rt_ready = 0;

static void hle_pcr_enter(cpu_state_t *cpu, int idx)
{
    cpu->fs_base = HLE_KPCR;
    vm_write32(HLE_KPCR + 0x00, 0xFFFFFFFFu);          /* SEH end */
    vm_write32(HLE_KPCR + 0x04, g_threads[idx].tib);    /* StackBase */
    vm_write32(HLE_KPCR + 0x08, g_threads[idx].stack_base);
    vm_write32(HLE_KPCR + 0x1C, HLE_KPCR);              /* SelfPcr */
    vm_write32(HLE_KPCR + 0x20, HLE_KPCR + 0x28);       /* Prcb */
    vm_write32(HLE_KPCR + 0x24, 0);                     /* Irql */
    vm_write32(HLE_KPCR + 0x28, g_threads[idx].ethread);/* CurrentThread */
}

static void hle_rt_init(cpu_state_t *cpu)
{
    if (g_rt_ready) return;
    g_rt_ready = 1;
    memset(g_threads, 0, sizeof(g_threads));
    g_cur_thread = 0;
    g_thread_count = 1;
    g_stack_top = HLE_STACK_TOP0;

    hle_thread_t *t = &g_threads[0];
    t->ctx = *cpu;
    t->used = 1;
    t->runnable = 1;
    t->stack_top  = 0x03FFF000u;
    t->stack_base = 0x03FF0000u;
    t->tib        = t->stack_top - 0x210u;
    t->ethread    = HLE_ETHREAD_BASE;

    /* El entry point del XBE retorna cuando termina: poner un centinela
     * como dirección de retorno inicial del hilo de arranque. */
    {
        uint32_t esp0 = t->ctx.regs[REG_ESP];
        vm_write32(esp0 - 4u, HLE_THREAD_EXIT);
        t->ctx.regs[REG_ESP] = esp0 - 4u;
        cpu->regs[REG_ESP] = esp0 - 4u;
    }

    vm_write32(t->ethread + 0x1C, t->stack_top);
    vm_write32(t->ethread + 0x20, t->stack_base);
    vm_write32(t->ethread + 0x28, 0);
    vm_write32(t->ethread + 0x2C, 2);          /* Running */
    vm_write32(t->ethread + 0x32, 8);          /* priority */
    vm_write32(t->ethread + 0x12C, 1);         /* UniqueThread */
    hle_pcr_enter(cpu, 0);
}

static int hle_create_thread(cpu_state_t *cpu, const uint32_t *a)
{
    if (g_thread_count >= HLE_MAX_THREADS) return -1;

    int idx = g_thread_count;
    uint32_t tls = (a[3] + 3u) & ~3u;
    uint32_t req = a[2] ? a[2] : 0x10000u;
    if (req > 0x200000u) req = 0x200000u;
    uint32_t size = (req + 0x210u + tls + 16u + 0xFFFu) & ~0xFFFu;
    if (size < 0x3000u) size = 0x3000u;
    if (g_stack_top < HLE_STACK_LIMIT + size) return -1;

    uint32_t top  = g_stack_top;
    uint32_t base = top - size;
    g_stack_top = base - 0x1000u;   /* guarda */

    hle_thread_t *t = &g_threads[idx];
    memset(t, 0, sizeof(*t));
    t->used = 1;
    t->runnable = 1;
    t->stack_top  = top;
    t->stack_base = base;
    t->tib        = top - 0x210u;
    t->ethread    = HLE_ETHREAD_BASE + (uint32_t)idx * 0x200u;

    if (tls >= 4) vm_write32(t->tib - tls, t->tib - tls + 4u);

    vm_write32(t->ethread + 0x1C, top);
    vm_write32(t->ethread + 0x20, base);
    vm_write32(t->ethread + 0x28, tls ? t->tib - tls : 0);
    vm_write32(t->ethread + 0x2C, 1);                     /* Ready */
    vm_write32(t->ethread + 0x32, 8);
    vm_write32(t->ethread + 0x12C, 0x100u + (uint32_t)idx);/* UniqueThread */
    vm_write32(t->ethread + 0x130, a[5]);                 /* StartAddress */

    cpu_state_t *n = &t->ctx;
    memset(n, 0, sizeof(*n));
    n->eflags = 0x202;
    n->eip = a[5];
    n->cr0 = cpu->cr0;
    n->cr4 = cpu->cr4;
    n->fs_base = HLE_KPCR;
    n->fpu_top = 0;
    n->fpu_cw = 0x037F;
    n->fpu_sw = 0;
    n->fpu_tag = 0xFFFF;
    uint32_t esp = top - 16u - 8u;
    vm_write32(esp, HLE_THREAD_EXIT);       /* retorno al salir del hilo */
    vm_write32(esp + 4, a[6]);              /* argumento StartContext */
    n->regs[REG_ESP] = esp;
    n->regs[REG_EBP] = esp;

    if (a[0]) vm_write32(a[0], 0x00000100u + (uint32_t)idx); /* ThreadHandle */
    if (a[4]) vm_write32(a[4], 0x100u + (uint32_t)idx);      /* ThreadId */

    g_thread_count++;

    ps3Log("[HLE] hilo %d creado: start=0x%08X stack=0x%08X-0x%08X tls=%u",
           idx, a[5], base, top, tls);
    ps3LogFlush();

    /* Cambio cooperativo: guardar el hilo actual y ejecutar el nuevo. */
    g_threads[g_cur_thread].ctx = *cpu;
    g_cur_thread = idx;
    *cpu = t->ctx;
    hle_pcr_enter(cpu, idx);
    return idx;
}

/* Cambio cooperativo: cede el CPU a otro hilo listo (para waits/sleeps). */
static int hle_yield(cpu_state_t *cpu)
{
    int next = -1;
    for (int k = 1; k <= HLE_MAX_THREADS; k++) {
        int i = (g_cur_thread + k) % HLE_MAX_THREADS;
        if (i == g_cur_thread) continue;
        if (g_threads[i].used && g_threads[i].runnable) { next = i; break; }
    }
    if (next < 0) return 0;

    g_threads[g_cur_thread].ctx = *cpu;
    g_cur_thread = next;
    *cpu = g_threads[next].ctx;
    hle_pcr_enter(cpu, next);
    return 1;
}

static uint32_t hle_thread_exit(cpu_state_t *cpu)
{
    g_threads[g_cur_thread].runnable = 0;

    int next = -1;
    for (int k = 1; k <= HLE_MAX_THREADS; k++) {
        int i = (g_cur_thread + k) % HLE_MAX_THREADS;
        if (g_threads[i].used && g_threads[i].runnable) { next = i; break; }
    }
    if (next < 0) {
        ps3Log("[HLE] todos los hilos terminaron (halt)");
        ps3LogFlush();
        cpu->halt = 1;
        return 0;
    }

    ps3Log("[HLE] hilo %d termina; cambia a %d", g_cur_thread, next);
    ps3LogFlush();
    g_cur_thread = next;
    *cpu = g_threads[next].ctx;
    hle_pcr_enter(cpu, next);
    cpu->instructions_executed++;
    cpu->last_opcode = 0xF1;
    cpu->last_eip = cpu->eip;
    return 1;
}

static uint32_t hle_stub_call(cpu_state_t *cpu)
{
    int idx = (int)((cpu->eip - HLE_STUB_BASE) / HLE_STUB_STRIDE);

    /* La instrucción previa fue `call [thunk]`: ya empujó la dirección de
     * retorno. Emulamos el retorno con eax=0 (STATUS_SUCCESS). Los imports
     * del kernel son stdcall: el llamador NO limpia los argumentos, los
     * limpia el callee, así que hay que sumar arg_bytes al ESP. */
    uint32_t ret = vm_read32(cpu->regs[REG_ESP]);
    cpu->regs[REG_ESP] += 4;

    /* Argumentos (en pila) antes de limpiar, por si la función los usa. */
    uint32_t a[10];
    for (int i = 0; i < 10; i++)
        a[i] = vm_read32(cpu->regs[REG_ESP] + (uint32_t)i * 4u);

    uint32_t ord = 0;
    uint16_t pop_bytes = 0;
    uint8_t abi = 0xFF;
    const char *name = "?";
    if (idx >= 0 && idx < g_hle_count) {
        ord = g_hle_ordinal[idx];
        abi = g_hle_abi[idx];
        if (abi == 0) pop_bytes = g_hle_argbytes[idx]; /* stdcall */
        name = g_hle_name[idx];
    }

    uint32_t result = 0;
    int spawn = 0;
    int do_yield = 0;
    switch (ord) {
    case 3:                  /* AvSetDisplayMode(mode) - configure video mode for D3D8 */
        {
            uint32_t mode = a[0];
            ps3Log("[HLE] AvSetDisplayMode(0x%08X)", mode);
            ps3LogFlush();
            /* Store video mode for NV2A HLE */
            extern uint32_t g_av_mode;
            g_av_mode = mode;
            result = 0;  /* STATUS_SUCCESS */
        }
        break;
    case 14:                 /* ExAllocatePool(size) */
    case 15:                 /* ExAllocatePoolWithTag(size, tag) */
    case 165:                /* MmAllocateContiguousMemory(size) */
        result = hle_alloc(a[0]);
        break;
    case 17:                 /* ExFreePool */
    case 171:                /* MmFreeContiguousMemory */
        result = 0;
        break;
    case 178:                /* MmPersistContiguousMemory(addr,size,persist) */
        result = 1;          /* TRUE */
        break;
    case 184: {              /* NtAllocateVirtualMemory(Base,ZeroBits,Size,Type,Protect) */
        uint32_t base_ptr = a[0];
        uint32_t size_ptr = a[2];
        uint32_t size = size_ptr ? vm_read32(size_ptr) : 0;
        uint32_t req = base_ptr ? vm_read32(base_ptr) : 0;
        if (size == 0) size = 0x1000;
        uint32_t p = hle_vm_alloc(size, req);
        if (p) {
            if (base_ptr) vm_write32(base_ptr, p);
            if (size_ptr) vm_write32(size_ptr, (size + 0xFFFu) & ~0xFFFu);
            result = 0;              /* STATUS_SUCCESS */
        } else {
            result = 0xC0000017u;    /* STATUS_NO_MEMORY */
        }
        break;
    }
    case 199:                /* NtFreeVirtualMemory(Base,Size*,FreeType) */
        if (a[1]) vm_write32(a[1], 0);
        result = 0;
        break;
    case 204:                /* NtProtectVirtualMemory(Base,Size*,New,Old*) */
        if (a[3]) vm_write32(a[3], 4);   /* PAGE_READWRITE */
        result = 0;
        break;
    case 255:                /* PsCreateSystemThreadEx(...) */
        spawn = 1;
        result = 0;          /* STATUS_SUCCESS */
        break;
    case 99:                 /* KeDelayExecutionThread */
    case 158: case 159:      /* KeWaitForMultipleObjects / SingleObject */
    case 233: case 234: case 235: /* NtWaitForSingle/MultipleObjects(Ex) */
    case 238:                /* NtYieldExecution */
        do_yield = 1;
        result = 0;          /* STATUS_SUCCESS (sin APCs) */
        break;

    /* Xe graphics exports (D3D8 static library uses these) */
    case 400: {              /* XeSubmitCommandBuffer(cmd_buf, size, fence) */
        uint32_t pb = a[0];
        uint32_t sz = a[1];
        uint32_t fnc = a[2];
        ps3Log("[HLE] XeSubmitCommandBuffer(pb=0x%08X sz=%u fence=0x%08X)", pb, sz, fnc);
        ps3LogFlush();
        /* Decode and execute pushbuffer */
        extern void nv2a_decode_pushbuffer(void);
        nv2a_decode_pushbuffer();
        result = 0;
        break;
    }
    case 401: {              /* XePresent(surface, fence) */
        ps3Log("[HLE] XePresent(surface=0x%08X fence=0x%08X)", a[0], a[1]);
        ps3LogFlush();
        /* Signal flip pending */
        extern volatile int g_nv2a_flip_pending;
        extern volatile uint32_t g_nv2a_flip_addr;
        extern uint32_t g_pcrct_start;
        g_nv2a_flip_pending = 1;
        g_nv2a_flip_addr = g_pcrct_start;
        result = 0;
        break;
    }
    case 402:                /* XeFlip (legacy) */
        ps3Log("[HLE] XeFlip");
        ps3LogFlush();
        extern volatile int g_nv2a_flip_pending;
        extern uint32_t g_pcrct_start;
        g_nv2a_flip_pending = 1;
        result = 0;
        break;
    case 403: {              /* XeSetDisplayMode(mode, format, refresh) */
        uint32_t mode = a[0];
        ps3Log("[HLE] XeSetDisplayMode(0x%08X)", mode);
        ps3LogFlush();
        extern uint32_t g_av_mode;
        g_av_mode = mode;
        result = 0;
        break;
    }
    case 404:                /* XeClear(surface, flags, color, z, stencil) */
        ps3Log("[HLE] XeClear(surf=0x%08X flags=0x%08X color=0x%08X z=%u stencil=%u)",
               a[0], a[1], a[2], a[3], a[4]);
        ps3LogFlush();
        /* Clear framebuffer if color bit set */
        if (a[1] & 1) {
            extern uint32_t g_nv2a_clear_color;
            extern xbox_core_t *g_nv2a_core;
            extern int xbox_core_get_framebuffer(xbox_core_t *, xbox_frame_t *);
            xbox_frame_t frame;
            if (g_nv2a_core && xbox_core_get_framebuffer(g_nv2a_core, &frame) == 0 && frame.framebuffer) {
                uint32_t w = frame.width, h = frame.height, pitch = frame.pitch / 4;
                for (uint32_t y = 0; y < h; y++) {
                    uint32_t *row = frame.framebuffer + y * pitch;
                    for (uint32_t x = 0; x < w; x++) row[x] = g_nv2a_clear_color;
                }
            }
        }
        result = 0;
        break;
    case 405:                /* XeDraw(prim_type, count, indexed, index_buf, vertex_buf) */
        ps3Log("[HLE] XeDraw(prim=%u count=%u idx=%u ib=0x%08X vb=0x%08X)",
               a[0], a[1], a[2], a[3], a[4]);
        ps3LogFlush();
        result = 0;
        break;
    case 406:                /* XeGetDisplayMode(mode_out) */
        if (a[0]) {
            extern uint32_t g_av_mode;
            vm_write32(a[0], g_av_mode);
        }
        result = 0;
        break;
    case 407:                /* XeSync(fence) */
        ps3Log("[HLE] XeSync(fence=0x%08X)", a[0]);
        ps3LogFlush();
        result = 0;
        break;

    /* Vd* Video/GPU functions (used by statically-linked D3D8) */
    case 479:                /* VdCallGraphicsNotificationRoutines */
        ps3Log("[HLE] VdCallGraphicsNotificationRoutines");
        ps3LogFlush();
        /* Process pending GPU notifications - could trigger pushbuffer */
        extern void nv2a_decode_pushbuffer(void);
        nv2a_decode_pushbuffer();
        result = 0;
        break;
    case 488: {              /* VdSetSystemCommandBuffer(buf, size) */
        uint32_t buf = a[0];
        uint32_t sz = a[1];
        ps3Log("[HLE] VdSetSystemCommandBuffer(buf=0x%08X sz=%u)", buf, sz);
        ps3LogFlush();
        extern uint32_t g_pfifo_instance;
        g_pfifo_instance = buf >> 12; /* 4KB pages */
        result = 0;
        break;
    }
    case 493: {              /* VdGetSystemCommandBuffer(buf_out) */
        ps3Log("[HLE] VdGetSystemCommandBuffer(out=0x%08X)", a[0]);
        ps3LogFlush();
        extern uint32_t g_pfifo_instance;
        if (a[0]) vm_write32(a[0], g_pfifo_instance << 12);
        result = 0;
        break;
    }
    case 496:                /* VdInitializeEngines */
        ps3Log("[HLE] VdInitializeEngines");
        ps3LogFlush();
        result = 0;
        break;
    case 497:                /* VdInitializeRingBuffer */
        ps3Log("[HLE] VdInitializeRingBuffer");
        ps3LogFlush();
        result = 0;
        break;
    case 498:                /* VdInitializeScaler */
        ps3Log("[HLE] VdInitializeScaler");
        ps3LogFlush();
        result = 0;
        break;
    case 501:                /* VdPersistDisplay */
        ps3Log("[HLE] VdPersistDisplay");
        ps3LogFlush();
        result = 0;
        break;
    case 502:                /* VdQuerySystemCommandBuffer */
        ps3Log("[HLE] VdQuerySystemCommandBuffer");
        ps3LogFlush();
        result = 0;
        break;
    case 503:                /* VdQueryVideoFlags */
        ps3Log("[HLE] VdQueryVideoFlags");
        ps3LogFlush();
        if (a[0]) vm_write32(a[0], 0);
        result = 0;
        break;
    case 504:                /* VdQueryVideoMode */
        ps3Log("[HLE] VdQueryVideoMode");
        ps3LogFlush();
        extern uint32_t g_av_mode;
        if (a[0]) vm_write32(a[0], g_av_mode);
        result = 0;
        break;
    case 505:                /* VdReadDVERegisterUlong(reg, val_out) */
        ps3Log("[HLE] VdReadDVERegisterUlong(reg=0x%08X out=0x%08X)", a[0], a[1]);
        ps3LogFlush();
        if (a[1]) vm_write32(a[1], 0);
        result = 0;
        break;
    case 507:                /* VdRegisterGraphicsNotification */
        ps3Log("[HLE] VdRegisterGraphicsNotification");
        ps3LogFlush();
        result = 0;
        break;
    case 509:                /* VdSendClosedCaptionData */
        ps3Log("[HLE] VdSendClosedCaptionData");
        ps3LogFlush();
        result = 0;
        break;
    case 510:                /* VdSetCGMSOption */
        ps3Log("[HLE] VdSetCGMSOption");
        ps3LogFlush();
        result = 0;
        break;
    case 511:                /* VdSetColorProfileAdjustment */
        ps3Log("[HLE] VdSetColorProfileAdjustment");
        ps3LogFlush();
        result = 0;
        break;
    case 512:                /* VdSetCscMatricesOverride */
        ps3Log("[HLE] VdSetCscMatricesOverride");
        ps3LogFlush();
        result = 0;
        break;
    case 513: {              /* VdSetDisplayMode(mode) */
        uint32_t mode = a[0];
        ps3Log("[HLE] VdSetDisplayMode(0x%08X)", mode);
        ps3LogFlush();
        extern uint32_t g_av_mode;
        g_av_mode = mode;
        result = 0;
        break;
    }
    case 514:                /* VdSetDisplayModeOverride */
        ps3Log("[HLE] VdSetDisplayModeOverride");
        ps3LogFlush();
        result = 0;
        break;
    case 515:                /* VdSetGraphicsInterruptCallback */
        ps3Log("[HLE] VdSetGraphicsInterruptCallback");
        ps3LogFlush();
        result = 0;
        break;
    case 516:                /* VdSetHDCPOption */
        ps3Log("[HLE] VdSetHDCPOption");
        ps3LogFlush();
        result = 0;
        break;
    case 517:                /* VdSetMacrovisionOption */
        ps3Log("[HLE] VdSetMacrovisionOption");
        ps3LogFlush();
        result = 0;
        break;
    case 522:                /* VdSetWSSData / VdShutdownEngines */
        ps3Log("[HLE] VdSetWSSData/VdShutdownEngines");
        ps3LogFlush();
        result = 0;
        break;
    case 523:                /* VdSetWSSOption / VdTurnDisplayOff */
        ps3Log("[HLE] VdSetWSSOption/VdTurnDisplayOff");
        ps3LogFlush();
        result = 0;
        break;
    case 524:                /* VdTurnDisplayOn */
        ps3Log("[HLE] VdTurnDisplayOn");
        ps3LogFlush();
        result = 0;
        break;
    case 526:                /* VdWriteDVERegisterUlong(reg, val) */
        ps3Log("[HLE] VdWriteDVERegisterUlong(reg=0x%08X val=0x%08X)", a[0], a[1]);
        ps3LogFlush();
        result = 0;
        break;

    default:
        result = 0;
        break;
    }

    cpu->regs[REG_ESP] += pop_bytes;

    static unsigned char logged[HLE_MAX_ORDINALS_LOCAL];
    if (idx >= 0 && idx < g_hle_count && idx < HLE_MAX_ORDINALS_LOCAL && !logged[idx]) {
        logged[idx] = 1;
        ps3Log("[HLE] %s(ord 0x%X) idx %d desde 0x%08X abi=%u args=%u -> 0x%08X",
               name, ord, idx, ret, abi, pop_bytes, result);
        ps3LogFlush();
    }

    /* Terminar el estado del hilo llamador (por si hay cambio de contexto). */
    cpu->regs[REG_EAX] = result;
    cpu->eip = ret;
    cpu->instructions_executed++;
    cpu->last_opcode = 0xF1;
    cpu->last_eip = cpu->eip;

    if (spawn && hle_create_thread(cpu, a) >= 0) {
        /* hle_create_thread ya cargó el contexto del hilo nuevo en *cpu. */
        return 1;
    }
    if (do_yield) {
        hle_yield(cpu);   /* si no hay otro hilo, continúa el actual */
        return 1;
    }
    return 1;
}

uint32_t cpu_step(cpu_state_t *cpu)
{
    if (cpu->halt || cpu->exception) return 0;

    hle_rt_init(cpu);

    /* Retorno de un hilo: el centinela lo puso el scheduler en su pila. */
    if (cpu->eip == HLE_THREAD_EXIT) {
        return hle_thread_exit(cpu);
    }

    /* Trampolín HLE de import del kernel */
    if (cpu->eip >= HLE_STUB_BASE &&
        cpu->eip < HLE_STUB_BASE + (uint32_t)g_hle_count * HLE_STUB_STRIDE) {
        return hle_stub_call(cpu);
    }

    /* The XBE's ExAllocatePoolWithTag has entry at BD808 (stack probe) that
     * incorrectly RETs instead of falling through to the real impl at BD852.
     * We patch the RET at BD840 to JMP BD852 so the stack probe runs then
     * falls through to the real function with the correct stack frame. */
    static int bd808_patched = 0;
    if (!bd808_patched) {
        uint8_t *p = vm_translate(0xBD840);
        if (p && p[0] == 0xC3) {  // RET
            // Patch RET (C3) to JMP rel32 to BD852 (E9 0D 00 00 00)
            p[0] = 0xE9;
            *(int32_t*)(p+1) = 0x0000000D;  // BD852 - (BD840+5) = 0xD
            bd808_patched = 1;
            ps3Log("[CPU] Patched BD840 RET -> JMP BD852");
            ps3LogFlush();
        }
    }

    /* Si EIP cae fuera de la RAM mapeada, no ejecutar basura: saltar la instrucción
     * y registrar el destino (import/enlace aún sin resolver). */
    if (!vm_translate(cpu->eip)) {
        cpu->unmapped_instructions++;
        if (cpu->unmapped_instructions > 16) {
            ps3Log("[CPU] Runaway detectado: %u instrucciones sin mapear en 0x%08X (halt)", cpu->unmapped_instructions, cpu->eip);
            ps3LogFlush();
            cpu->halt = 1;
            return 0;
        }
        ps3Log("[CPU] EIP no mapeado: 0x%08X (saltando instrucción %u)", cpu->eip, cpu->unmapped_instructions);
        ps3LogFlush();
        cpu->eip += 1;  // Saltar instrucción inválida para evitar bucle infinito
        return 1;
    }
    
    cpu->unmapped_instructions = 0;  // Reset contador al ejecutar instrucción válida
    
    cpu->last_eip = cpu->eip;
    uint8_t opcode = fetch8(cpu);
    cpu->last_opcode = opcode;
    cpu->instructions_executed++;
    
    uint32_t cycles = 0;
    g_seg_base = 0;
    int opsize = 4;   /* 0x66 → operandos de 16 bits */

    /* Prefijos (simplificado: 66/67/F0/F2/F3 y overrides de segmento).
     * Sólo estos bytes son prefijos reales; NO todo 0x26-0x3E, porque
     * 0x2B/0x2D/0x33/0x35/0x3B/0x3D son ALU y deben ejecutarse.
     * FS (0x64) y GS (0x65) sí cambian la base efectiva (FS -> KPCR). */
    while (opcode == 0x66 || opcode == 0x67 || opcode == 0xF0 ||
           opcode == 0xF2 || opcode == 0xF3 ||
           opcode == 0x26 || opcode == 0x2E ||
           opcode == 0x36 || opcode == 0x3E ||
           opcode == 0x64 || opcode == 0x65) {
        /* Operand-size (66), Address-size (67), Lock (F0), REP (F2/F3),
         * Segment overrides (26/2E/36/3E/64/65) */
        if (opcode == 0x66) opsize = 2;
        if (opcode == 0x64) g_seg_base = cpu->fs_base;
        else if (opcode == 0x65) g_seg_base = cpu->gs_base;
        opcode = fetch8(cpu);
    }
    
    /* MOV r16, imm16 (0x66 B8-BF) */
    if (opsize == 2 && opcode >= 0xB8 && opcode <= 0xBF) {
        int r = opcode & 7;
        uint32_t v = get_reg_val(cpu, r);
        set_reg_val(cpu, r, (v & 0xFFFF0000u) | fetch16(cpu));
        return 1;
    }
    
    /* Opcode de 1 byte: handle_1byte sólo consume bytes en casos
     * implementados; si no lo reconoce devuelve 0 y sigue el resto. */
    cycles = handle_1byte(cpu, opcode, opsize);
    if (cycles) return cycles;
    
    /* Opcode de 2 bytes (0x0F escape) */
    if (opcode == 0x0F) {
        uint8_t op2 = fetch8(cpu);
        cycles = handle_0f_escape(cpu, op2);
        if (cycles) return cycles;
    }
    
    /* Grupo con ModR/M + inmediato: 80-83, C0/C1, C6/C7, D0-D3, F6/F7.
     * Debe ir ANTES que handle_2byte; si no, se consume el ModRM pero no el
     * inmediato y el decodificador se desincroniza. */
    if ((opcode & 0xFC) == 0x80 ||   /* 80-83 ALU imm */
        (opcode & 0xFE) == 0xC0 ||   /* C0/C1 shift imm8 */
        (opcode & 0xFE) == 0xC6 ||   /* C6/C7 MOV imm */
        (opcode & 0xFC) == 0xD0 ||   /* D0-D3 shift */
        (opcode & 0xFE) == 0xF6) {   /* F6/F7 grupo 3 */
        int size = (opcode & 1) ? opsize : 1;   /* x1/x3/x7 = opsize (4 o 2) */
        cycles = handle_imm_op(cpu, opcode, size);
        if (cycles) return cycles;
    }

    /* Grupo con ModR/M SIN inmediato: ALU 00-3B, 84-8F, FE/FF. */
    if (((opcode & 0xC0) == 0x00 && (opcode & 0x07) <= 0x03) ||
        (opcode >= 0x84 && opcode <= 0x8F) ||
        opcode == 0xFE || opcode == 0xFF) {
        cycles = handle_2byte(cpu, opcode, opsize);
        if (cycles) return cycles;
    }
    
    /* Saltos condicionales (0x70-0x7F) */
    if ((opcode & 0xF0) == 0x70) {
        return handle_jcc(cpu, opcode);
    }

    /* FPU: FWAIT (0x9B) y escapes x87 (0xD8-0xDF) */
    if (opcode == 0x9B) return 1;
    if (opcode >= 0xD8 && opcode <= 0xDF) {
        return exec_fpu(cpu, opcode);
    }

    /* JMP/CALL (0xE8-0xEB) */
    if (opcode >= 0xE8 && opcode <= 0xEB) {
        return handle_jmp_call(cpu, opcode);
    }
    
    /* No implementado: contar como 1 ciclo y avanzar */
    return 1;
}

uint32_t cpu_run(cpu_state_t *cpu, uint32_t max_instructions)
{
    /* Clear exception flag from previous frame so CPU can resume */
    cpu->exception = 0;
    cpu->exception_vector = 0;
    cpu->exception_error_code = 0;
    
    uint32_t total_cycles = 0;
    uint32_t instr_limit = max_instructions < CPU_MAX_INSTRUCTIONS ? max_instructions : CPU_MAX_INSTRUCTIONS;
    uint32_t cycle_limit = CPU_MAX_CYCLES_PER_RUN;
    
    ps3Log("[CPU] Iniciando cpu_run: max_instr=%u, max_cycles=%u, EIP=0x%08X", instr_limit, cycle_limit, cpu->eip);
    ps3LogFlush();
    
    /* Traza de las primeras instrucciones tras el arranque (una sola vez). */
    static int trace_steps = 0;

    uint32_t cycles_this_run = 0;
    for (uint32_t i = 0; i < instr_limit; i++) {
        uint32_t cycles = cpu_step(cpu);
        total_cycles += cycles;
        cycles_this_run += cycles;

        if (trace_steps < 24) {
            ps3Log("[CPU] [T%02d] eip=0x%08X op=0x%02X next=0x%08X",
                   trace_steps, cpu->last_eip, cpu->last_opcode, cpu->eip);
            ps3LogFlush();
            trace_steps++;
        }
        
        if (cycles == 0) {
            ps3Log("[CPU] cpu_step retorno 0 (HLT/excepción), parando");
            ps3LogFlush();
            break; /* HLT o excepción */
        }
        if (cpu->exception) {
            ps3Log("[CPU] Excepción detectada: vector=0x%X, error=0x%X", cpu->exception_vector, cpu->exception_error_code);
            ps3LogFlush();
            break;
        }
        if (cycles_this_run >= cycle_limit) {
            ps3Log("[CPU] WATCHDOG: límite de ciclos alcanzado (%u), parando por seguridad", cycle_limit);
            ps3LogFlush();
            break;
        }
    }
    cpu->cycles_executed += total_cycles;
    ps3Log("[CPU] cpu_run completado: %u ciclos, %u instrucciones, EIP=0x%08X", total_cycles, cpu->instructions_executed, cpu->eip);
    ps3LogFlush();
    return total_cycles;
}

void cpu_init(cpu_state_t *cpu)
{
    memset(cpu, 0, sizeof(cpu_state_t));
    
    /* Estado inicial Xbox (según xbased) */
    cpu->eip = 0x00010000;  /* Entry point típico */
    cpu->eflags = 0x00000202; /* IF=1, bit 1 siempre 1 */
    cpu->regs[REG_ESP] = 0x0012FFFC; /* Stack pointer inicial */
    cpu->regs[REG_EBP] = 0x0012FFFC;
    
    /* Segmentos flat (Xbox usa flat model) */
    cpu->seg_cs = cpu->seg_ds = cpu->seg_es = cpu->seg_fs = cpu->seg_gs = cpu->seg_ss = 0;
    cpu->fs_base = 0;
    cpu->gs_base = 0;
    
    /* CR0: PE=1 (protected mode), MP=1, NE=1, WP=1, PG=1 */
    cpu->cr0 = 0x80050033;
    cpu->cr4 = 0x000006F8;

    /* FPU en estado post-FINIT */
    cpu->fpu_top = 0;
    cpu->fpu_cw  = 0x037F;
    cpu->fpu_sw  = 0;
    cpu->fpu_tag = 0xFFFF;
    memset(cpu->fpu_valid, 0, sizeof(cpu->fpu_valid));
    memset(cpu->fpu_regs, 0, sizeof(cpu->fpu_regs));
    
    cpu->halt = 0;
    cpu->exception = 0;
    cpu->cycles_executed = 0;
    cpu->instructions_executed = 0;
    cpu->unmapped_instructions = 0;
    cpu->trace_enabled = 0;
}

void cpu_set_eip(cpu_state_t *cpu, uint32_t eip)
{
    cpu->eip = eip;
}

uint32_t cpu_get_eip(const cpu_state_t *cpu)
{
    return cpu->eip;
}

uint32_t cpu_get_reg(const cpu_state_t *cpu, int reg_idx)
{
    if (reg_idx >= 0 && reg_idx < 8) return cpu->regs[reg_idx];
    return 0;
}

void cpu_set_reg(cpu_state_t *cpu, int reg_idx, uint32_t val)
{
    if (reg_idx >= 0 && reg_idx < 8) cpu->regs[reg_idx] = val;
}

void cpu_raise_exception(cpu_state_t *cpu, uint32_t vector, uint32_t error_code)
{
    cpu->exception = 1;
    cpu->exception_vector = vector;
    cpu->exception_error_code = error_code;
}

int cpu_has_exception(const cpu_state_t *cpu)
{
    return cpu->exception;
}

uint32_t cpu_translate_addr(cpu_state_t *cpu, uint32_t linear_addr, int write)
{
    /* Fase 1: identity mapping, sin paginación real */
    if (linear_addr >= XBOX_RAM_SIZE) return 0xFFFFFFFF;
    return linear_addr;
}

int cpu_page_fault(cpu_state_t *cpu, uint32_t linear_addr, int write)
{
    cpu_raise_exception(cpu, 14, write ? 2 : 0); /* #PF */
    return 0;
}

void cpu_get_stats(const cpu_state_t *cpu, cpu_stats_t *out)
{
    if (!out) return;
    out->instructions = cpu->instructions_executed;
    out->cycles = cpu->cycles_executed;
    out->eip = cpu->eip;
    out->eax = cpu->regs[REG_EAX];
    out->ecx = cpu->regs[REG_ECX];
    out->edx = cpu->regs[REG_EDX];
    out->ebx = cpu->regs[REG_EBX];
    out->esp = cpu->regs[REG_ESP];
    out->ebp = cpu->regs[REG_EBP];
    out->esi = cpu->regs[REG_ESI];
    out->edi = cpu->regs[REG_EDI];
    out->eflags = cpu->eflags;
}

const char *cpu_disasm(uint32_t eip, uint8_t *buf, int max_len)
{
    static char str[128];
    snprintf(str, sizeof(str), "EIP=0x%08X [disasm not implemented]", eip);
    return str;
}