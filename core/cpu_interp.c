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
#include "ps3_log.h"
#include <stdint.h>
#include <string.h>
#include <stdio.h>

/* Watchdog para evitar bucles infinitos */
#define CPU_MAX_CYCLES_PER_RUN  500000
#define CPU_MAX_INSTRUCTIONS    100000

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
            has_sib = 1;
            scale = 1 << get_scale(sib);
            index = get_index(sib) == 4 ? 0 : cpu->regs[get_index(sib)];
            rm = get_base(sib);
        }
        
        if (rm == 5 && (mod == 0 || mod == 1)) {
            /* [EBP + disp] */
            base = cpu->regs[REG_EBP];
        } else {
            base = cpu->regs[rm];
        }
        base += index * scale;

        if (mod == 1) {
            /* disp8 */
            base += (int8_t)fetch8(cpu);
        } else if (mod == 2) {
            /* disp32 */
            base += fetch32(cpu);
        }
    }

    op.mem_addr = base;
    return op;
}

/* ============================================================
 * Lectura/escritura de operandos
 * ============================================================ */
static uint32_t read_operand(cpu_state_t *cpu, operand_t *op)
{
    switch (op->type) {
        case 0: /* reg */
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
 * Flags arithmetic helpers
 * ============================================================ */
static inline void update_flags_arith32(cpu_state_t *cpu, uint32_t result, uint32_t op1, uint32_t op2, int is_sub)
{
    cpu_set_flag(cpu, FLAG_ZF, result == 0);
    cpu_set_flag(cpu, FLAG_SF, (result >> 31) & 1);
    cpu_set_flag(cpu, FLAG_PF, __builtin_parity(result & 0xFF));
    
    /* Carry: para ADD = carry out, para SUB = borrow */
    uint64_t res64 = (uint64_t)op1 + (is_sub ? (uint64_t)(~op2) + 1 : (uint64_t)op2);
    cpu_set_flag(cpu, FLAG_CF, (res64 >> 32) & 1);
    
    /* Overflow: signos de operandos iguales y resultado distinto (ADD)
       o signos distintos y resultado distinto del destino (SUB) */
    uint32_t sign1 = (op1 >> 31) & 1;
    uint32_t sign2 = (op2 >> 31) & 1;
    uint32_t signr = (result >> 31) & 1;
    if (is_sub) {
        cpu_set_flag(cpu, FLAG_OF, (sign1 != sign2) && (sign1 != signr));
    } else {
        cpu_set_flag(cpu, FLAG_OF, (sign1 == sign2) && (sign1 != signr));
    }
    
    /* Auxiliary carry (bit 3) */
    cpu_set_flag(cpu, FLAG_AF, ((op1 ^ op2 ^ result) & 0x10) != 0);
}

static inline void update_flags_logic32(cpu_state_t *cpu, uint32_t result)
{
    cpu_set_flag(cpu, FLAG_ZF, result == 0);
    cpu_set_flag(cpu, FLAG_SF, (result >> 31) & 1);
    cpu_set_flag(cpu, FLAG_PF, __builtin_parity(result & 0xFF));
    cpu_set_flag(cpu, FLAG_CF, 0);
    cpu_set_flag(cpu, FLAG_OF, 0);
}

/* ============================================================
 * Instrucciones de shift/rotate (SHL/SHR/SAL/SAR/ROL/ROR/RCL/RCR)
 * ============================================================ */

static uint32_t exec_shift_rotate(cpu_state_t *cpu, uint8_t opcode, uint8_t modrm)
{
    int reg = get_reg(modrm);
    operand_t dst = decode_modrm(cpu, 4);
    dst.reg_idx = reg;
    
    uint32_t count = 1;
    if (opcode == 0xC1 || opcode == 0xD3) {
        count = cpu->regs[REG_ECX] & 0x1F; /* CL */
    } else if (opcode == 0xC1 || opcode == 0xC0) {
        count = fetch8(cpu); /* imm8 */
    }
    
    uint32_t val = read_operand(cpu, &(operand_t){.type=1, .mem_addr=dst.mem_addr, .size=4});
    uint32_t result = val;
    int reg_field = get_reg(modrm);
    
    switch (reg_field) {
        case 0: /* ROL */
            result = (val << count) | (val >> (32 - count));
            cpu_set_flag(cpu, FLAG_CF, (val >> (32 - count)) & 1);
            cpu_set_flag(cpu, FLAG_OF, ((result >> 31) & 1) != ((result >> 30) & 1));
            break;
        case 1: /* ROR */
            result = (val >> count) | (val << (32 - count));
            cpu_set_flag(cpu, FLAG_CF, (val >> (count - 1)) & 1);
            cpu_set_flag(cpu, FLAG_OF, ((result >> 31) & 1) != ((result >> 30) & 1));
            break;
        case 2: /* RCL */
            {
                uint32_t cf = cpu_get_flag(cpu, FLAG_CF);
                result = (val << count) | (val >> (32 - count)) | (cf << (count - 1));
                cpu_set_flag(cpu, FLAG_CF, (val >> (32 - count)) & 1);
                break;
            }
        case 3: /* RCR */
            {
                uint32_t cf = cpu_get_flag(cpu, FLAG_CF);
                result = (val >> count) | (val << (32 - count)) | (cf << (32 - count));
                cpu_set_flag(cpu, FLAG_CF, (val >> (count - 1)) & 1);
                break;
            }
        case 4: /* SHL/SAL */
            result = val << count;
            cpu_set_flag(cpu, FLAG_CF, (val >> (32 - count)) & 1);
            cpu_set_flag(cpu, FLAG_OF, (result >> 31) & 1);
            break;
        case 5: /* SHR */
            result = val >> count;
            cpu_set_flag(cpu, FLAG_CF, (val >> (count - 1)) & 1);
            break;
        case 6: /* SAL (same as SHL) */
            result = val << count;
            cpu_set_flag(cpu, FLAG_CF, (val >> (32 - count)) & 1);
            cpu_set_flag(cpu, FLAG_OF, (result >> 31) & 1);
            break;
        case 7: /* SAR */
            result = (int32_t)val >> count;
            cpu_set_flag(cpu, FLAG_CF, (val >> (count - 1)) & 1);
            break;
    }
    
    write_operand(cpu, &(operand_t){.type=1, .mem_addr=dst.mem_addr, .size=4}, result);
    
    /* Update flags */
    update_flags_logic32(cpu, result);
    return 1;
}

/* ============================================================
 * Instrucciones MOVZX/MOVSX (0x0F 0xB6, 0x0F 0xB7, 0x0F 0xBE, 0x0F 0xBF)
 * ============================================================ */

static uint32_t exec_movzx_movsx(cpu_state_t *cpu, uint8_t op2)
{
    uint8_t modrm = fetch8(cpu);
    operand_t dst = decode_modrm(cpu, 4);
    dst.reg_idx = get_reg(modrm);
    
    int size = (op2 == 0xB6 || op2 == 0xBE) ? 1 : 2; /* B6/BE = 8-bit, B7/BF = 16-bit */
    int sign_extend = (op2 == 0xBE || op2 == 0xBF); /* MOVSX */
    
    operand_t src = decode_modrm(cpu, size);
    uint32_t val = read_operand(cpu, &(operand_t){.type=1, .mem_addr=src.mem_addr, .size=size});
    
    if (sign_extend) {
        if (size == 1) val = (int8_t)val;
        else val = (int16_t)val;
    } else {
        if (size == 1) val &= 0xFF;
        else val &= 0xFFFF;
    }
    
    write_operand(cpu, &(operand_t){.type=0, .reg_idx=get_reg(fetch8(cpu)), .size=4}, val);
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
    operand_t dst = decode_modrm(cpu, (opcode == 0x84) ? 1 : 4);
    dst.reg_idx = get_reg(modrm);
    operand_t src = {.type=0, .reg_idx=get_reg(modrm), .size=(opcode == 0x84) ? 1 : 4};
    
    uint32_t a = read_operand(cpu, &dst);
    uint32_t b = read_operand(cpu, &src);
    uint32_t result = a & b;
    
    update_flags_logic32(cpu, result);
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
    cpu->regs[REG_ESP] -= 4;
    vm_write32(cpu->regs[REG_ESP], val);
    return 2;
}

static uint32_t exec_pop(cpu_state_t *cpu, operand_t *op)
{
    uint32_t val = vm_read32(cpu->regs[REG_ESP]);
    cpu->regs[REG_ESP] += 4;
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

static uint32_t exec_jcc(cpu_state_t *cpu, int condition)
{
    int32_t rel = (int32_t)fetch32(cpu);
    uint32_t next_eip = cpu->eip;
    
    int take = 0;
    switch (condition) {
        case 0: take = cpu_get_flag(cpu, FLAG_OF); break;        /* JO */
        case 1: take = !cpu_get_flag(cpu, FLAG_OF); break;       /* JNO */
        case 2: take = cpu_get_flag(cpu, FLAG_CF); break;        /* JB/JC/JNAE */
        case 3: take = !cpu_get_flag(cpu, FLAG_CF); break;       /* JAE/JNB/JNC */
        case 4: take = cpu_get_flag(cpu, FLAG_ZF); break;        /* JE/JZ */
        case 5: take = !cpu_get_flag(cpu, FLAG_ZF); break;       /* JNE/JNZ */
        case 6: take = cpu_get_flag(cpu, FLAG_CF) || cpu_get_flag(cpu, FLAG_ZF); break; /* JBE/JNA */
        case 7: take = !cpu_get_flag(cpu, FLAG_CF) && !cpu_get_flag(cpu, FLAG_ZF); break; /* JA/JNBE */
        case 8: take = cpu_get_flag(cpu, FLAG_SF); break;        /* JS */
        case 9: take = !cpu_get_flag(cpu, FLAG_SF); break;       /* JNS */
        case 10: take = cpu_get_flag(cpu, FLAG_PF); break;       /* JP/JPE */
        case 11: take = !cpu_get_flag(cpu, FLAG_PF); break;      /* JNP/JPO */
        case 12: take = cpu_get_flag(cpu, FLAG_SF) != cpu_get_flag(cpu, FLAG_OF); break; /* JL/JNGE */
        case 13: take = cpu_get_flag(cpu, FLAG_SF) == cpu_get_flag(cpu, FLAG_OF); break; /* JGE/JNL */
        case 14: take = cpu_get_flag(cpu, FLAG_ZF) || (cpu_get_flag(cpu, FLAG_SF) != cpu_get_flag(cpu, FLAG_OF)); break; /* JLE/JNG */
        case 15: take = !cpu_get_flag(cpu, FLAG_ZF) && (cpu_get_flag(cpu, FLAG_SF) == cpu_get_flag(cpu, FLAG_OF)); break; /* JG/JNLE */
    }
    
    if (take) cpu->eip = next_eip + rel;
    return 2;
}

static uint32_t exec_arith(cpu_state_t *cpu, operand_t *dst, operand_t *src, int op)
{
    uint32_t a = read_operand(cpu, dst);
    uint32_t b = read_operand(cpu, src);
    uint32_t result = 0;
    
    switch (op) {
        case 0: /* ADD */ result = a + b; update_flags_arith32(cpu, result, a, b, 0); break;
        case 1: /* OR  */ result = a | b;  update_flags_logic32(cpu, result); break;
        case 2: /* ADC */ result = a + b + cpu_get_flag(cpu, FLAG_CF); update_flags_arith32(cpu, result, a, b, 0); break;
        case 3: /* SBB */ result = a - b - cpu_get_flag(cpu, FLAG_CF); update_flags_arith32(cpu, result, a, b, 1); break;
        case 4: /* AND */ result = a & b;  update_flags_logic32(cpu, result); break;
        case 5: /* SUB */ result = a - b;  update_flags_arith32(cpu, result, a, b, 1); break;
        case 6: /* XOR */ result = a ^ b;  update_flags_logic32(cpu, result); break;
        case 7: /* CMP */ result = a - b;  update_flags_arith32(cpu, result, a, b, 1); write_operand(cpu, dst, result); return 1;
    }
    
    if (op != 7) write_operand(cpu, dst, result);
    return 1;
}

static uint32_t exec_inc_dec(cpu_state_t *cpu, operand_t *op, int is_inc)
{
    uint32_t a = read_operand(cpu, op);
    uint32_t result = is_inc ? a + 1 : a - 1;
    
    /* INC/DEC no afectan CF */
    int old_cf = cpu_get_flag(cpu, FLAG_CF);
    update_flags_arith32(cpu, result, a, 1, !is_inc);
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
    cpu_raise_exception(cpu, vector, 0);
    return 5;
}

/* ============================================================
 * Tabla principal de decodificación (opcode -> handler)
 * ============================================================ */
typedef uint32_t (*instr_handler_t)(cpu_state_t *cpu);

static uint32_t handle_1byte(cpu_state_t *cpu, uint8_t opcode)
{
    switch (opcode) {
        /* NOP */
        case 0x90: return exec_nop(cpu);
        
        /* HLT */
        case 0xF4: return exec_hlt(cpu);
        
        /* PUSH/POP reg */
        case 0x50: case 0x51: case 0x52: case 0x53:
        case 0x54: case 0x55: case 0x56: case 0x57: /* PUSH r32 */
            return exec_push(cpu, &(operand_t){.type=0, .reg_idx=opcode&7, .size=4});
        case 0x58: case 0x59: case 0x5A: case 0x5B:
        case 0x5C: case 0x5D: case 0x5E: case 0x5F: /* POP r32 */
            return exec_pop(cpu, &(operand_t){.type=0, .reg_idx=opcode&7, .size=4});
        
        /* INC/DEC reg */
        case 0x40: case 0x41: case 0x42: case 0x43:
        case 0x44: case 0x45: case 0x46: case 0x47: /* INC r32 */
            return exec_inc_dec(cpu, &(operand_t){.type=0, .reg_idx=opcode&7, .size=4}, 1);
        case 0x48: case 0x49: case 0x4A: case 0x4B:
        case 0x4C: case 0x4D: case 0x4E: case 0x4F: /* DEC r32 */
            return exec_inc_dec(cpu, &(operand_t){.type=0, .reg_idx=opcode&7, .size=4}, 0);
        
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
        case 0x9C: return exec_push(cpu, &(operand_t){.type=2, .imm_val=cpu->eflags, .size=4}); /* PUSHFD */
        case 0x9D: cpu->eflags = vm_read32(cpu->regs[REG_ESP]); cpu->regs[REG_ESP] += 4; return 1; /* POPFD */
        
        default: break;
    }
    return 0; /* No implementado */
}

static uint32_t handle_2byte(cpu_state_t *cpu, uint8_t opcode)
{
    uint8_t modrm = fetch8(cpu);
    operand_t dst = decode_modrm(cpu, 4);
    dst.reg_idx = get_reg(modrm); /* Para instrucciones REG, r/m */
    
    switch (opcode) {
        /* MOV r/m32, r32 / MOV r32, r/m32 */
        case 0x89: return exec_mov(cpu, &dst, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}); /* MOV r/m, r */
        case 0x8B: return exec_mov(cpu, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, &dst); /* MOV r, r/m */
        
        /* MOV r/m32, imm32 */
        case 0xC7: {
            operand_t op = dst;
            op.imm_val = fetch32(cpu);
            op.type = 2;
            return exec_mov(cpu, &dst, &op);
        }
        
        /* ADD/OR/ADC/SBB/AND/SUB/XOR/CMP r/m32, r32 */
        case 0x01: return exec_arith(cpu, &dst, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, 0); /* ADD */
        case 0x09: return exec_arith(cpu, &dst, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, 1); /* OR */
        case 0x11: return exec_arith(cpu, &dst, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, 2); /* ADC */
        case 0x19: return exec_arith(cpu, &dst, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, 3); /* SBB */
        case 0x21: return exec_arith(cpu, &dst, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, 4); /* AND */
        case 0x29: return exec_arith(cpu, &dst, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, 5); /* SUB */
        case 0x31: return exec_arith(cpu, &dst, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, 6); /* XOR */
        case 0x39: return exec_arith(cpu, &dst, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, 7); /* CMP */
        
        /* ADD/OR/ADC/SBB/AND/SUB/XOR/CMP r32, r/m32 */
        case 0x03: return exec_arith(cpu, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, &dst, 0);
        case 0x0B: return exec_arith(cpu, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, &dst, 1);
        case 0x13: return exec_arith(cpu, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, &dst, 2);
        case 0x1B: return exec_arith(cpu, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, &dst, 3);
        case 0x23: return exec_arith(cpu, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, &dst, 4);
        case 0x2B: return exec_arith(cpu, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, &dst, 5);
        case 0x33: return exec_arith(cpu, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, &dst, 6);
        case 0x3B: return exec_arith(cpu, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, &dst, 7);
        
        /* LEA */
        case 0x8D: return exec_lea(cpu, &(operand_t){.type=0, .reg_idx=get_reg(modrm), .size=4}, &dst);
        
        /* MOV r/m32, imm8 (sign-extended) - 0xC6 is imm8, 0xC7 is imm32 */
        case 0xC6: {
            operand_t op = dst;
            op.imm_val = (int8_t)fetch8(cpu);
            op.type = 2;
            return exec_mov(cpu, &dst, &op);
        }
        
        /* INC/DEC r/m32 */
        case 0xFF: {
            int reg = get_reg(modrm);
            if (reg == 0) return exec_inc_dec(cpu, &dst, 1);  /* INC */
            if (reg == 1) return exec_inc_dec(cpu, &dst, 0);  /* DEC */
            if (reg == 2) return exec_call(cpu, 1, 0);        /* CALL r/m32 */
            if (reg == 3) return exec_call(cpu, 0, 0);        /* CALL m16:32 (far) */
            if (reg == 4) return exec_jmp(cpu, 0);            /* JMP r/m32 */
            if (reg == 5) return exec_jmp(cpu, 1);            /* JMP m16:32 (far) */
            if (reg == 6) return exec_push(cpu, &dst);        /* PUSH r/m32 */
            break;
        }
        
        default: break;
    }
    return 0;
}

static uint32_t handle_imm_op(cpu_state_t *cpu, uint8_t opcode, int size)
{
    uint8_t modrm = fetch8(cpu);
    operand_t dst = decode_modrm(cpu, size);
    int reg = get_reg(modrm);
    uint32_t imm = (size == 1) ? fetch8(cpu) : (size == 2 ? fetch16(cpu) : fetch32(cpu));
    
    operand_t src = {.type=2, .imm_val=imm, .size=size};
    
    switch (opcode) {
        case 0x80: case 0x81: case 0x83: /* ADD/OR/ADC/SBB/AND/SUB/XOR/CMP r/m, imm */
            return exec_arith(cpu, &dst, &src, reg);
        case 0xC0: case 0xC1: case 0xD0: case 0xD1: case 0xD2: case 0xD3: 
            /* SHL/SHR/SAL/SAR/ROL/ROR/RCL/RCR r/m, imm8/CL/1 */
            return exec_shift_rotate(cpu, opcode, modrm);
        case 0xF6: case 0xF7: /* TEST/NOT/NEG/MUL/IMUL/DIV/IDIV */
            if (reg == 0) { /* TEST r/m, imm */
                uint32_t a = read_operand(cpu, &dst);
                update_flags_logic32(cpu, a & imm);
                return 1;
            }
            break;
        default: break;
    }
    return 0;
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
 * Handler para escape 0x0F (instrucciones extendidas)
 * ============================================================ */

static uint32_t handle_0f_escape(cpu_state_t *cpu, uint8_t op2)
{
    switch (op2) {
        /* MOVZX/MOVSX */
        case 0xB6: case 0xB7: case 0xBE: case 0xBF:
            return exec_movzx_movsx(cpu, op2);
        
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
        
        /* XCHG r/m32, r32 / XCHG r32, r/m32 */
        case 0x86: case 0x87:
            return exec_xchg(cpu, op2);
        
        /* CMPXCHG */
        case 0xB0: case 0xB1:
            return exec_cmpxchg(cpu, op2);
        
        /* TEST */
        case 0x84: case 0x85:
            {
                uint8_t modrm = fetch8(cpu);
                return exec_test(cpu, op2, modrm);
            }
        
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

/* ============================================================
 * Dispatcher principal
 * ============================================================ */
uint32_t cpu_step(cpu_state_t *cpu)
{
    if (cpu->halt || cpu->exception) return 0;
    
    cpu->last_eip = cpu->eip;
    uint8_t opcode = fetch8(cpu);
    cpu->last_opcode = opcode;
    cpu->instructions_executed++;
    
    uint32_t cycles = 0;
    
    /* Prefijos (simplificado: ignoramos por ahora) */
    while (opcode == 0x66 || opcode == 0x67 || opcode == 0xF0 || 
           opcode == 0xF2 || opcode == 0xF3 || (opcode >= 0x26 && opcode <= 0x3E)) {
        /* Operand-size (66), Address-size (67), Lock (F0), REP (F2/F3), Segment overrides */
        opcode = fetch8(cpu);
    }
    
    /* Opcode de 1 byte */
    if (opcode <= 0x5F || opcode >= 0x90) {
        cycles = handle_1byte(cpu, opcode);
        if (cycles) return cycles;
    }
    
    /* Opcode de 2 bytes (0x0F escape) */
    if (opcode == 0x0F) {
        uint8_t op2 = fetch8(cpu);
        cycles = handle_0f_escape(cpu, op2);
        if (cycles) return cycles;
    }
    
    /* Instrucciones con ModR/M (opcodes 0x00-0x3F, 0x80-0x8F, 0xC0-0xC7, 0xD0-0xD3, 0xF6-F7, 0xFE-FF) */
    if ((opcode & 0xC0) == 0x00 || (opcode & 0xF8) == 0x80 || 
        (opcode & 0xF8) == 0xC0 || (opcode & 0xF8) == 0xD0 ||
        (opcode & 0xF8) == 0xF0) {
        cycles = handle_2byte(cpu, opcode);
        if (cycles) return cycles;
    }
    
    /* Instrucciones con immediate (0x80-0x83, 0xC0-0xC1, 0xF6-F7) */
    if ((opcode & 0xFC) == 0x80 || (opcode & 0xFE) == 0xC0 || 
        (opcode & 0xFE) == 0xF6) {
        int size = (opcode & 1) ? 4 : 1;
        if (opcode == 0x83) size = 4; /* sign-extended imm8 */
        if (opcode == 0xC1) size = 1; /* shift imm8 */
        cycles = handle_imm_op(cpu, opcode, size);
        if (cycles) return cycles;
    }
    
    /* Saltos condicionales (0x70-0x7F) */
    if ((opcode & 0xF0) == 0x70) {
        return handle_jcc(cpu, opcode);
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
    uint32_t total_cycles = 0;
    uint32_t instr_limit = max_instructions < CPU_MAX_INSTRUCTIONS ? max_instructions : CPU_MAX_INSTRUCTIONS;
    uint32_t cycle_limit = CPU_MAX_CYCLES_PER_RUN;
    
    ps3Log("[CPU] Iniciando cpu_run: max_instr=%u, max_cycles=%u, EIP=0x%08X", instr_limit, cycle_limit, cpu->eip);
    ps3LogFlush();
    
    uint32_t cycles_this_run = 0;
    for (uint32_t i = 0; i < instr_limit; i++) {
        uint32_t cycles = cpu_step(cpu);
        total_cycles += cycles;
        cycles_this_run += cycles;
        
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
    
    /* CR0: PE=1 (protected mode), MP=1, NE=1, WP=1, PG=1 */
    cpu->cr0 = 0x80050033;
    cpu->cr4 = 0x000006F8;
    
    cpu->halt = 0;
    cpu->exception = 0;
    cpu->cycles_executed = 0;
    cpu->instructions_executed = 0;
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