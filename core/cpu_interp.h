#ifndef XBOX_CPU_INTERP_H
#define XBOX_CPU_INTERP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================
 * CPU Interpreter x86-32 para PS3 (PPC big-endian)
 * ============================================================
 * Implementación portable en C, sin JIT.
 * Ejecuta código x86-32 instrucción a instrucción.
 * ============================================================ */

/* Registros x86-32 (índices para array regs[8]) */
#define REG_EAX 0
#define REG_ECX 1
#define REG_EDX 2
#define REG_EBX 3
#define REG_ESP 4
#define REG_EBP 5
#define REG_ESI 6
#define REG_EDI 7

/* Banderas EFLAGS (bits) */
#define FLAG_CF  0  /* Carry */
#define FLAG_PF  2  /* Parity */
#define FLAG_AF  4  /* Adjust */
#define FLAG_ZF  6  /* Zero */
#define FLAG_SF  7  /* Sign */
#define FLAG_TF  8  /* Trap */
#define FLAG_IF  9  /* Interrupt enable */
#define FLAG_DF  10 /* Direction */
#define FLAG_OF  11 /* Overflow */
#define FLAG_IOPL 12 /* I/O privilege level (2 bits) */
#define FLAG_NT  14 /* Nested task */
#define FLAG_RF  16 /* Resume */
#define FLAG_VM  17 /* Virtual 8086 mode */
#define FLAG_AC  18 /* Alignment check */
#define FLAG_VIF 19 /* Virtual interrupt */
#define FLAG_VIP 20 /* Virtual interrupt pending */
#define FLAG_ID  21 /* ID flag */

/* Estado de la CPU */
typedef struct {
    uint32_t regs[8];        /* EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI */
    uint32_t eip;            /* Instruction pointer */
    uint32_t eflags;         /* Flags register */
    uint32_t seg_cs, seg_ds, seg_es, seg_fs, seg_gs, seg_ss; /* Segment registers */
    uint32_t fs_base, gs_base; /* bases reales (FS -> KPCR en Xbox) */
    
    /* FPU x87 (software, precisión double) */
    double   fpu_regs[8];      /* ST(0)..ST(7) lógicos                    */
    uint8_t  fpu_valid[8];     /* 1 = registro ocupado                     */
    int      fpu_top;          /* índice físico de ST(0)                   */
    uint16_t fpu_cw, fpu_sw, fpu_tag;
    uint32_t fpu_ip, fpu_dp;
    uint16_t fpu_opcode;
    
    /* Control */
    uint32_t cycles_executed;
    uint32_t instructions_executed;
    int halt;                /* HLT ejecutado */
    int exception;           /* Excepción pendiente */
    uint32_t exception_vector;
    uint32_t exception_error_code;
    
    /* Runaway detection */
    uint32_t unmapped_instructions;  /* Instrucciones consecutivas sin mapear */
    
    /* Paginación (CR0, CR3) - simplificado */
    uint32_t cr0, cr2, cr3, cr4;
    
    /* Debug/telemetría */
    uint32_t last_eip;
    uint8_t  last_opcode;
    int      trace_enabled;
} cpu_state_t;

/* Inicializa CPU (reset a estado por defecto Xbox) */
void cpu_init(cpu_state_t *cpu);

/* Ejecuta una instrucción. Retorna ciclos consumidos (aprox).
 * Retorna 0 si HLT o excepción. */
uint32_t cpu_step(cpu_state_t *cpu);

/* Ejecuta N instrucciones o hasta HLT/excepción.
 * Retorna total de ciclos. */
uint32_t cpu_run(cpu_state_t *cpu, uint32_t max_instructions);

/* Establece EIP (entry point) */
void cpu_set_eip(cpu_state_t *cpu, uint32_t eip);

/* Obtiene EIP actual */
uint32_t cpu_get_eip(const cpu_state_t *cpu);

/* Lee/escribe registro general */
uint32_t cpu_get_reg(const cpu_state_t *cpu, int reg_idx);
void cpu_set_reg(cpu_state_t *cpu, int reg_idx, uint32_t val);

/* Manejo de interrupciones/excepciones */
void cpu_raise_exception(cpu_state_t *cpu, uint32_t vector, uint32_t error_code);
int cpu_has_exception(const cpu_state_t *cpu);

/* MMU simplificado (para Fase 1: identity mapping + bounds check) */
uint32_t cpu_translate_addr(cpu_state_t *cpu, uint32_t linear_addr, int write);
int cpu_page_fault(cpu_state_t *cpu, uint32_t linear_addr, int write);

/* Helpers de flags */
static inline int cpu_get_flag(const cpu_state_t *cpu, int flag) {
    return (cpu->eflags >> flag) & 1;
}

static inline void cpu_set_flag(cpu_state_t *cpu, int flag, int val) {
    if (val) cpu->eflags |= (1u << flag);
    else cpu->eflags &= ~(1u << flag);
}

/* Telemetría */
typedef struct {
    uint32_t instructions;
    uint32_t cycles;
    uint32_t eip;
    uint32_t eax, ecx, edx, ebx, esp, ebp, esi, edi;
    uint32_t eflags;
} cpu_stats_t;

void cpu_get_stats(const cpu_state_t *cpu, cpu_stats_t *out);

/* Disassembly básico (para debug) */
const char *cpu_disasm(uint32_t eip, uint8_t *buf, int max_len);

#ifdef __cplusplus
}
#endif

#endif /* XBOX_CPU_INTERP_H */