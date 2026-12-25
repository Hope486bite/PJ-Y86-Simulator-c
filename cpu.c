#include "cpu_common.h"

/* 每个阶段通过 CPU 结构体中的暂存值传递数据。请补全以下六个阶段。 */
void fetch(CPU *cpu)
{
    uint64_t byte0 = read_mem(cpu, cpu->pc, 1);
    if (cpu->stat != AOK) return;
    cpu->icode = (int)(byte0 >> 4);
    cpu->ifun = (int)(byte0 & 15);

    if (cpu->icode > I_POPQ) {
        cpu->stat = INS;
        return;
    }
    if (cpu->icode == I_HALT) {
        cpu->valP = cpu->pc + 1;
        cpu->stat = HLT;
        return;
    }

    cpu->rA = RNONE;
    cpu->rB = RNONE;
    cpu->valC = 0;
    uint64_t next_pc = cpu->pc + 1;

    int need_reg = cpu->icode == I_RRMOVQ || cpu->icode == I_IRMOVQ ||
                   cpu->icode == I_RMMOVQ || cpu->icode == I_MRMOVQ ||
                   cpu->icode == I_ALU || cpu->icode == I_PUSHQ ||
                   cpu->icode == I_POPQ;
    if (need_reg) {
        uint64_t reg_byte = read_mem(cpu, next_pc, 1);
        if (cpu->stat != AOK) return;
        cpu->rA = (int)(reg_byte >> 4);
        cpu->rB = (int)(reg_byte & 15);
        next_pc++;
    }

    int need_valC = cpu->icode == I_IRMOVQ || cpu->icode == I_RMMOVQ ||
                    cpu->icode == I_MRMOVQ || cpu->icode == I_JMP ||
                    cpu->icode == I_CALL;
    if (need_valC) {
        cpu->valC = read_mem(cpu, next_pc, 8);
        if (cpu->stat != AOK) return;
        next_pc += 8;
    }

    cpu->valP = next_pc;
}

void decode(CPU *cpu)
{
    int srcA = RNONE;
    int srcB = RNONE;

    if (cpu->icode == I_RRMOVQ || cpu->icode == I_RMMOVQ || cpu->icode == I_ALU)
        srcA = cpu->rA;
    if (cpu->icode == I_RMMOVQ || cpu->icode == I_MRMOVQ || cpu->icode == I_ALU)
        srcB = cpu->rB;
    if (cpu->icode == I_PUSHQ) {
        srcA = cpu->rA;
        srcB = RSP;
    }
    if (cpu->icode == I_POPQ || cpu->icode == I_RET) {
        srcA = RSP;
        srcB = RSP;
    }
    if (cpu->icode == I_CALL) srcB = RSP;

    cpu->valA = srcA != RNONE ? cpu->reg[srcA] : 0;
    cpu->valB = srcB != RNONE ? cpu->reg[srcB] : 0;
}

void execute(CPU *cpu)
{
    uint64_t aluA = 0;
    uint64_t aluB = 0;
    int alufun = 0;

    if (cpu->icode == I_IRMOVQ) {
        aluA = cpu->valC;
    } else if (cpu->icode == I_RRMOVQ || cpu->icode == I_ALU) {
        aluA = cpu->valA;
        aluB = cpu->icode == I_ALU ? cpu->valB : 0;
        if (cpu->icode == I_ALU) alufun = cpu->ifun;
    } else if (cpu->icode == I_RMMOVQ || cpu->icode == I_MRMOVQ) {
        aluA = cpu->valC;
        aluB = cpu->valB;
    } else if (cpu->icode == I_CALL || cpu->icode == I_PUSHQ) {
        aluA = cpu->valB;
        aluB = (uint64_t)-8;
    } else if (cpu->icode == I_RET || cpu->icode == I_POPQ) {
        aluA = cpu->valB;
        aluB = 8;
    }

    if (cpu->icode != I_ALU) {
        cpu->valE = aluA + aluB;
    } else {
        const uint64_t sign_bit = UINT64_C(1) << 63;
        uint64_t result = 0;
        int overflow = 0;

        if (alufun == 0) {
            result = aluA + aluB;
            overflow = (~(aluA ^ aluB) & (aluA ^ result) & sign_bit) != 0;
        } else if (alufun == 1) {
            uint64_t a = aluB;
            uint64_t b = aluA;
            result = a - b;
            overflow = ((a ^ b) & (a ^ result) & sign_bit) != 0;
        } else if (alufun == 2) {
            result = aluA & aluB;
        } else {
            result = aluA ^ aluB;
        }

        cpu->valE = result;
        cpu->zf = result == 0;
        cpu->sf = (result & sign_bit) != 0;
        cpu->of = overflow;
    }

    if (cpu->icode == I_JMP || cpu->icode == I_RRMOVQ)
        cpu->cnd = check_cond(cpu, cpu->ifun);
}

void memory_stage(CPU *cpu)
{
    if (cpu->icode == I_RMMOVQ || cpu->icode == I_PUSHQ || cpu->icode == I_CALL) {
        uint64_t data = cpu->icode == I_CALL ? cpu->valP : cpu->valA;
        write_mem(cpu, cpu->valE, 8, data);
    } else if (cpu->icode == I_MRMOVQ || cpu->icode == I_POPQ || cpu->icode == I_RET) {
        uint64_t addr = cpu->icode == I_MRMOVQ ? cpu->valE : cpu->valA;
        cpu->valM = read_mem(cpu, addr, 8);
    }
}

void write_back(CPU *cpu)
{
    int dstE = RNONE;
    int dstM = RNONE;

    if (cpu->icode == I_RRMOVQ || cpu->icode == I_IRMOVQ || cpu->icode == I_ALU)
        dstE = cpu->rB;
    else if (cpu->icode == I_CALL || cpu->icode == I_PUSHQ ||
             cpu->icode == I_RET || cpu->icode == I_POPQ)
        dstE = RSP;

    if (cpu->icode == I_RRMOVQ && !cpu->cnd) dstE = RNONE;
    if (cpu->icode == I_MRMOVQ || cpu->icode == I_POPQ) dstM = cpu->rA;

    if (dstE != RNONE) cpu->reg[dstE] = cpu->valE;
    if (dstM != RNONE) cpu->reg[dstM] = cpu->valM;
}

void update_pc(CPU *cpu)
{
    if (cpu->icode == I_CALL) {
        cpu->pc = cpu->valC;
    } else if (cpu->icode == I_RET) {
        cpu->pc = cpu->valM;
    } else if (cpu->icode == I_JMP && cpu->cnd) {
        cpu->pc = cpu->valC;
    } else {
        cpu->pc = cpu->valP;
    }
}
