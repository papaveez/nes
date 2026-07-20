#include "cpu.hpp"
#include <cassert>
#include <cstdint>
#include <iostream>

// For instructions taking a base address and incrementing it, a page cross 
// can result in an additional cycle.
// This is because cpu addition operates on u8s, so a page cross is the 
// result of an overflow, which must be handled by an extra cycle.
bool is_page_crossed(uint16_t from_addr, uint16_t to_addr) {
    return (to_addr >> 8) != (from_addr >> 8);
}


// wraping-increment on only the low 2 btes.
uint16_t inc_without_pagecross(uint16_t a) {
    uint8_t a_lo = static_cast<uint8_t>(a);
    a_lo++;
    return (a & 0xFF00) | a_lo; // keep high byte the same, adding incremented low byte
}


// concatenate bytes given in little endian (low byte first, high byte next)
uint16_t concat_bytes_le(uint8_t lo, uint8_t hi) {
    return (static_cast<uint16_t>(hi) << 8) | lo;
}

// SECTION: Registers
#define NEGATIVE  0b10000000
#define OVERFLOW  0b01000000
#define UNUSED    0b00100000
#define BREAK     0b00010000
#define DECIMAL   0b00001000
#define INTERRUPT 0b00000100
#define ZERO      0b00000010
#define CARRY     0b00000001

#define FLAG_ON(flag)  status |= flag
#define FLAG_OFF(flag) status &= ~(flag)
#define SET_FLAG(flag, val) (val) ? FLAG_ON(flag) : FLAG_OFF(flag)

bool Registers::is_negative()           const { return status & NEGATIVE;  }
bool Registers::is_overflow()           const { return status & OVERFLOW;  }
bool Registers::is_unused()             const { return status & UNUSED;    }
bool Registers::is_decimal()            const { return status & DECIMAL;   }
bool Registers::is_break()              const { return status & BREAK;     }
bool Registers::is_interrupt_disable()  const { return status & INTERRUPT; }
bool Registers::is_zero()               const { return status & ZERO;      }
bool Registers::is_carry()              const { return status & CARRY;     }

void Registers::set_negative          (bool x) { SET_FLAG(NEGATIVE,  x); }
void Registers::set_overflow          (bool x) { SET_FLAG(OVERFLOW,  x); }
void Registers::set_unused            (bool x) { SET_FLAG(UNUSED,    x); }
void Registers::set_decimal           (bool x) { SET_FLAG(DECIMAL,   x); }
void Registers::set_break             (bool x) { SET_FLAG(BREAK,     x); }
void Registers::set_interrupt_disable (bool x) { SET_FLAG(INTERRUPT, x); }
void Registers::set_zero              (bool x) { SET_FLAG(ZERO,      x); }
void Registers::set_carry             (bool x) { SET_FLAG(CARRY,     x); }



void CPU::stack_push(uint8_t val) {
    bus.write(0x0100 + regs.sp--, val);
}

uint8_t CPU::stack_pop() {
    return bus.read(0x0100 + (++regs.sp));
}

// SECTION: Addressing modes

uint16_t CPU::A_ACC() {
    return 0;
}

// absolute address: operand is at address. 2 byte address in little endian read from pc.
uint16_t CPU::A_ABS() {
    uint16_t lo = bus.read(regs.pc++);
    uint16_t hi = bus.read(regs.pc++);
    return concat_bytes_le(lo, hi);
}

uint16_t CPU::A_ABX() {
    uint16_t base_addr = A_ABS();
    uint16_t addr_x = base_addr + regs.x;
    page_crossed = is_page_crossed(base_addr, addr_x);
    return addr_x;
}

uint16_t CPU::A_ABY() {
    uint16_t base_addr = A_ABS();
    uint16_t addr_y = base_addr + regs.y;
    page_crossed = is_page_crossed(base_addr, addr_y);
    return addr_y;
}

uint16_t CPU::A_IMM() {
    return regs.pc++;
};

uint16_t CPU::A_IMP() {
    return 0;
}

uint16_t CPU::A_IND() {
    // on the original nmos6502, if the lookup address crosses a page boundary,
    // both bytes are actually read on the same page. 
    // Example: JMP ($11FF) resolves to
    //     lo_byte at $11FF
    //     hi_byte at $1100
    // Where we would expect
    //     lo_byte at $11FF
    //     hi_byte at $1200

    uint16_t lo_addr = A_ABS();
    uint16_t hi_addr = inc_without_pagecross(lo_addr);

    return concat_bytes_le(bus.read(lo_addr), bus.read(hi_addr));
}

// pre indexed indirect (add contents of X to operand address)
uint16_t CPU::A_XIN() {
    uint8_t zpg_base_addr = bus.read(regs.pc++);

    uint8_t zpg_lo_addr = zpg_base_addr + regs.x;
    uint8_t zpg_hi_addr = zpg_lo_addr+1;

    uint8_t lookup_lo = bus.read(zpg_lo_addr);
    uint8_t lookup_hi = bus.read(zpg_hi_addr);

    return concat_bytes_le(lookup_lo, lookup_hi);
}


// post indexed indirect (add contents of Y to lookup address)
uint16_t CPU::A_INY() {
    uint8_t zpg_base_lo_addr = bus.read(regs.pc++);
    uint8_t zpg_base_hi_addr = zpg_base_lo_addr+1;

    uint8_t lo = bus.read(zpg_base_lo_addr);
    uint8_t hi = bus.read(zpg_base_hi_addr);

    uint16_t lookup = concat_bytes_le(lo, hi);
    uint16_t lookup_plus_y = lookup + regs.y;
    page_crossed = is_page_crossed(lookup, lookup_plus_y);

    return lookup_plus_y;
}


uint16_t CPU::A_REL() {
    uint16_t offset = bus.read(regs.pc++);
    // check hi byte:
    if (offset & 0x80) offset |= 0xFF00; // causes wrapping addition
                                         // e.g. if offset is $EE = - 0x12
                                         // this is cast as $FFEE = $FFFF - 0x12
                                         // so plus pc yields a full wrap around
                                         // minus 0x12.
    uint16_t addr = regs.pc + offset;
    page_crossed = is_page_crossed(addr, regs.pc);
    return addr;
}

uint16_t CPU::A_ZPG() {
    return bus.read(regs.pc++) & 0xFF;
}

uint16_t CPU::A_ZPX() {
    uint8_t addr = bus.read(regs.pc++) + regs.x;
    return addr;
}

uint16_t CPU::A_ZPY() {
    uint8_t addr = bus.read(regs.pc++) + regs.y;
    return addr;
}


// SECTION: Instruction implementations

#define SET_ZN(value)                  \
    regs.set_zero(!((value) & 0xFF));  \
    regs.set_negative((value) & 0x80)

void CPU::I_ADC(uint16_t addr) {
    uint16_t memory = bus.read(addr);
    uint16_t acc = regs.acc;

    uint16_t result = memory + acc + (regs.is_carry() ? 1 : 0);
    regs.set_carry(result > 0xFF);

    // pos + pos -> neg || neg + neg -> pos
    bool same_sign = !((memory ^ acc) & 0x80); // check bit 7 equality
    regs.set_overflow(same_sign && ((memory ^ result) & 0x80)); // same sign, but result sign differs

    regs.acc = result & 0xFF;
    SET_ZN(regs.acc);
}

void CPU::I_AND(uint16_t addr) {
    regs.acc = bus.read(addr) & regs.acc;
    SET_ZN(regs.acc);
}

void CPU::I_ASL(uint16_t addr) {
    uint8_t value = bus.read(addr);
    regs.set_carry(value & 0x80); // if the top bit is 1 then we carray
    uint8_t result = (value << 1) & 0xFF;
    SET_ZN(result);
    bus.write(addr, result);
}

void CPU::I_ASL_ACC(uint16_t addr) {
    uint8_t value = regs.acc;
    regs.set_carry(value & 0x80);
    uint8_t result = (value << 1) & 0xFF;
    SET_ZN(result);
    regs.acc = result;
}

void CPU::I_BIT(uint16_t addr) {
    uint8_t result = bus.read(addr) & regs.acc;
    regs.set_zero(!result);
    regs.set_overflow(result & OVERFLOW);
    regs.set_negative(result & NEGATIVE);
}

void CPU::I_BRK(uint16_t addr) {
    uint8_t hi = regs.pc >> 8;
    uint8_t lo = regs.pc & 0xFF;
    stack_push(hi);
    stack_push(lo);
    stack_push(regs.status | UNUSED | BREAK );
    uint8_t new_pc_lo = bus.read(0xFFFE);
    uint8_t new_pc_hi = bus.read(0xFFFF);

    regs.pc = concat_bytes_le(new_pc_lo, new_pc_hi);
    regs.set_interrupt_disable(true);
}

#define BRANCH_IMPL(addr, condition)\
    if (condition) {                \
        regs.pc = addr;             \
        branched = true;            \
    } else page_crossed = false

void CPU::I_BCC(uint16_t addr) {
    BRANCH_IMPL(addr, !regs.is_carry());
}

void CPU::I_BCS(uint16_t addr) {
    BRANCH_IMPL(addr, regs.is_carry());
}

void CPU::I_BEQ(uint16_t addr) {
    BRANCH_IMPL(addr, regs.is_zero());
}

void CPU::I_BMI(uint16_t addr) {
    BRANCH_IMPL(addr, regs.is_negative());
}

void CPU::I_BNE(uint16_t addr) {
    BRANCH_IMPL(addr, !regs.is_zero());
}

void CPU::I_BPL(uint16_t addr) {
    BRANCH_IMPL(addr, !regs.is_negative());
}

void CPU::I_BVC(uint16_t addr) {
    BRANCH_IMPL(addr, !regs.is_overflow());
}

void CPU::I_BVS(uint16_t addr) {
    BRANCH_IMPL(addr, regs.is_overflow());
}

void CPU::I_CLC(uint16_t addr) {
    regs.set_carry(false);
}

void CPU::I_CLD(uint16_t addr) {
    regs.set_decimal(false);
}

void CPU::I_CLI(uint16_t addr) {
    regs.set_interrupt_disable(false);
}

void CPU::I_CLV(uint16_t addr) {
    regs.set_overflow(false);
}

void CPU::I_CMP(uint16_t addr) {
    uint8_t mem = bus.read(addr);
    regs.set_carry(regs.acc >= mem);
    uint8_t result = regs.acc - mem;
    SET_ZN(result);
}

void CPU::I_CPX(uint16_t addr) {
    uint8_t mem = bus.read(addr);
    regs.set_carry(regs.x >= mem);
    uint8_t result = regs.x - mem;
    SET_ZN(result);
}

void CPU::I_CPY(uint16_t addr) {
    uint8_t mem = bus.read(addr);
    regs.set_carry(regs.y >= mem);
    uint8_t result = regs.y - mem;
    SET_ZN(result);
}

void CPU::I_DEC(uint16_t addr) {
    uint8_t result = bus.read(addr) - 1;
    SET_ZN(result);
    bus.write(addr, result);
}

void CPU::I_DEX(uint16_t addr) {
    regs.x--;
    SET_ZN(regs.x);
}

void CPU::I_DEY(uint16_t addr) {
    regs.y--;
    SET_ZN(regs.y);
}

void CPU::I_EOR(uint16_t addr) {
    regs.acc ^= bus.read(addr);
    SET_ZN(regs.acc);
}


void CPU::I_INC(uint16_t addr) {
    uint8_t result = bus.read(addr) + 1;
    bus.write(addr, result);
    SET_ZN(result);
}

void CPU::I_INX(uint16_t addr) {
    regs.x++;
    SET_ZN(regs.x);
}

void CPU::I_INY(uint16_t addr) {
    regs.y++;
    SET_ZN(regs.y);
}

void CPU::I_JMP(uint16_t addr) {
    regs.pc = addr;
}

void CPU::I_JSR(uint16_t addr) {
    regs.pc--; // pc is supposed to be before the next instruction
    stack_push((regs.pc>>8) & 0xFF);
    stack_push(regs.pc & 0xFF);

    regs.pc = addr;
}


void CPU::I_LDA(uint16_t addr) {
    regs.acc = bus.read(addr);
    SET_ZN(regs.acc);
}


void CPU::I_LDX(uint16_t addr) {
    regs.x = bus.read(addr);
    SET_ZN(regs.x);
}

void CPU::I_LDY(uint16_t addr) {
    regs.y = bus.read(addr);
    SET_ZN(regs.y);
}

void CPU::I_LSR(uint16_t addr) {
    uint8_t mem = bus.read(addr);
    regs.set_carry(mem & 0x01);
    uint8_t result = mem >> 1;
    SET_ZN(result);
    bus.write(addr, result);
}

void CPU::I_LSR_ACC(uint16_t addr) {
    uint8_t reg = regs.acc;
    regs.set_carry(reg & 0x01);
    uint8_t result = reg >> 1;
    SET_ZN(result);
    regs.acc = result;
}

void CPU::I_NOP(uint16_t addr) {
    return; // do nothing lmao
}

void CPU::I_ORA(uint16_t addr) {
    regs.acc |= bus.read(addr);
    SET_ZN(regs.acc);
}

void CPU::I_PHA(uint16_t addr) {
    stack_push(regs.acc);
}

void CPU::I_PHP(uint16_t addr) {
    stack_push(regs.status | UNUSED | BREAK);
}

void CPU::I_PLA(uint16_t addr) {
    regs.acc = stack_pop();
    SET_ZN(regs.acc);
}

void CPU::I_PLP(uint16_t addr) {
    // move stack head into processor status, preserving the UNUSED and BREAK flags
    regs.status = (regs.status & (UNUSED | BREAK)) | (stack_pop() & ~(UNUSED| BREAK));
}

void CPU::I_ROL(uint16_t addr) {
    uint8_t mem = bus.read(addr);
    uint8_t result = mem << 1;
    if (regs.is_carry()) result |= 0x01;
    regs.set_carry(mem & 0x80); // top bit overflows into carry after rotation
    bus.write(addr, result);
    SET_ZN(result);
}


void CPU::I_ROL_ACC(uint16_t addr) {
    uint8_t acc = regs.acc;
    uint8_t result = acc << 1;
    if (regs.is_carry()) result |= 0x01;
    regs.set_carry(acc & 0x80);
    regs.acc = result;
    SET_ZN(result);
}

void CPU::I_ROR(uint16_t addr) {
    uint8_t mem = bus.read(addr);
    uint8_t result = mem >> 1;
    if (regs.is_carry()) result |= 0x80;
    regs.set_carry(mem & 0x01);
    bus.write(addr, result);
    SET_ZN(result);
}


void CPU::I_ROR_ACC(uint16_t addr) {
    uint8_t acc = regs.acc;
    uint8_t result = acc >> 1;
    if (regs.is_carry()) result |= 0x80;
    regs.set_carry(acc & 0x01);
    regs.acc = result;
    SET_ZN(result);
}

void CPU::I_RTI(uint16_t addr) {
    regs.status = (regs.status & (UNUSED | BREAK)) | (stack_pop() & ~(UNUSED | BREAK));
    uint8_t pc_lo = stack_pop();
    uint8_t pc_hi = stack_pop();
    regs.pc = concat_bytes_le(pc_lo, pc_hi);
}

void CPU::I_RTS(uint16_t addr) {
    uint8_t pc_lo = stack_pop();
    uint8_t pc_hi = stack_pop();
    regs.pc = concat_bytes_le(pc_lo, pc_hi) + 1;
}

void CPU::I_SBC(uint16_t addr) {
    uint16_t mem = bus.read(addr);
    uint16_t acc = regs.acc;

    int result = regs.acc - mem - (regs.is_carry() ? 0 : 1);

    // pos + pos -> neg || neg + neg -> pos
    bool same_sign = !((mem ^ acc) & 0x80); // check bit 7 equality
    regs.set_overflow(same_sign && ((mem ^ result) & 0x80)); // same sign, but result sign differs
    regs.set_carry(result >= 0);
    regs.acc = result & 0xFF;
    SET_ZN(regs.acc);

}
void CPU::I_SEC(uint16_t addr) {
    regs.set_carry(true);
}

void CPU::I_SED(uint16_t addr) {
    regs.set_decimal(true);
}

void CPU::I_SEI(uint16_t addr) {
    regs.set_interrupt_disable(1);
}

void CPU::I_STA(uint16_t addr) {
    bus.write(addr, regs.acc);
}

void CPU::I_STX(uint16_t addr) {
    bus.write(addr, regs.x);
}

void CPU::I_STY(uint16_t addr) {
    bus.write(addr, regs.y);
}

void CPU::I_TAX(uint16_t addr) {
    regs.x = regs.acc;
    SET_ZN(regs.x);
}

void CPU::I_TAY(uint16_t addr) {
    regs.y = regs.acc;
    SET_ZN(regs.y);
}

void CPU::I_TSX(uint16_t addr) {
    regs.x = regs.sp;
    SET_ZN(regs.x);
}

void CPU::I_TXA(uint16_t addr) {
    regs.acc = regs.x;
    SET_ZN(regs.acc);
}


void CPU::I_TXS(uint16_t addr) {
    regs.sp = regs.x;
}


void CPU::I_TYA(uint16_t addr) {
    regs.acc = regs.y;
    SET_ZN(regs.acc);
}


// SECTION: Public methods

void CPU::reset() {
    regs.acc = 0x00;
    regs.x = 0x00;
    regs.y = 0x00;
    regs.sp -= 3;
    regs.set_interrupt_disable(true);
    regs.set_unused(true);
    regs.pc = concat_bytes_le(bus.read(0xFFFC), bus.read(0xFFFD));
}

void CPU::clock() {
    if (!cycles_remaining) {
        page_crossed = false;
        branched = false;
        uint8_t opcode = bus.read(regs.pc++);
        std::optional<Instruction> i = instruction_table[opcode];
        assert(i.has_value());
        Instruction instr = i.value();
        uint16_t addr = (this->*(instr.addr_mode))();
        std::cout << 
            instr.opcode_string << 
            " " << instr.addrmode_string << 
            " 0x" << std::uppercase
            << std::hex << static_cast<int>(addr) << std::endl;
        (this->*(instr.exec))(addr);
        cycles_remaining = instr.cycle_count;
        if (branched) cycles_remaining += 1;
        if (instr.page_cross_penalty && page_crossed) cycles_remaining += 1;
    }

    cycles_remaining -= 1;
}


void CPU::run_instr() {
    if (!cycles_remaining) {
        clock();
    }

    while (cycles_remaining) clock();
}


CPU::CPU(IBus& bus) : bus(bus) {
    regs.sp = 0x00;
    regs.status = 0x00;
    reset();
    for (size_t i=0;i<0xFF;++i) {
        instruction_table[i] = std::nullopt;
    }

    // macro register instruction to opcode table
#define I(NAME, OPCODE, ADDRMODE, CYCLES, PGX_PENALTY)  \
    instruction_table[OPCODE] = Instruction {           \
        .exec = &CPU::I_ ## NAME,                       \
        .addr_mode = &CPU::A_ ## ADDRMODE,              \
        .opcode_string = # NAME,                        \
        .addrmode_string = # ADDRMODE,                  \
        .cycle_count = CYCLES,                          \
        .page_cross_penalty = PGX_PENALTY               \
    } 

// The instruction annotations are used as a quick referenced
// They are taken from the website
// https://www.masswerk.at/6502/6502_instruction_set.html


// ADC: Add Memory to Accumulator with Carry
// A + M + C -> A, C
// N	Z	C	I	D	V
// +	+	+	-	-	+
// addressing	assembler	    opc	bytes	cycles
// immediate	ADC #oper	    69	2	    2  
// zeropage	    ADC oper	    65	2	    3  
// zeropage,X	ADC oper,X	    75	2	    4  
// absolute	    ADC oper	    6D	3	    4  
// absolute,X	ADC oper,X	    7D	3	    4* 
// absolute,Y	ADC oper,Y	    79	3	    4* 
// (indirect,X)	ADC (oper,X)	61	2	    6  
// (indirect),Y	ADC (oper),Y	71	2	    5* 
    I(ADC, 0x69, IMM, 2, false);
    I(ADC, 0x65, ZPG, 3, false);
    I(ADC, 0x75, ZPX, 4, false);
    I(ADC, 0x6D, ABS, 4, false);
    I(ADC, 0x7D, ABX, 4, true);
    I(ADC, 0x79, ABY, 4, true);
    I(ADC, 0x61, XIN, 6, false);
    I(ADC, 0x71, INY, 5, true);


// AND: AND Memory with Accumulator
// A AND M -> A
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	    opc	bytes	cycles
// immediate	AND #oper	    29	2	    2  
// zeropage	    AND oper	    25	2	    3  
// zeropage,X	AND oper,X	    35	2	    4  
// absolute	    AND oper	    2D	3	    4  
// absolute,X	AND oper,X	    3D	3	    4* 
// absolute,Y	AND oper,Y	    39	3	    4* 
// (indirect,X)	AND (oper,X)	21	2	    6  
// (indirect),Y	AND (oper),Y	31	2	    5* 
    I(AND, 0x29, IMM, 2, false);
    I(AND, 0x25, ZPG, 3, false);
    I(AND, 0x35, ZPX, 4, false);
    I(AND, 0x2D, ABS, 4, false);
    I(AND, 0x3D, ABX, 4, true );
    I(AND, 0x39, ABY, 4, true );
    I(AND, 0x21, XIN, 6, false);
    I(AND, 0x31, INY, 5, true );


// ASL: Shift Left One Bit (Memory or Accumulator)
// C <- [76543210] <- 0
// N	Z	C	I	D	V
// +	+	+	-	-	-
// addressing	assembler	opc	bytes	cycles
// accumulator	ASL A	    0A	1	    2  
// zeropage	    ASL oper	06	2	    5  
// zeropage,X	ASL oper,X	16	2	    6  
// absolute	    ASL oper	0E	3	    6  
// absolute,X	ASL oper,X	1E	3	    7  
    I(ASL_ACC,  0x0A, ACC, 2, false);
    I(ASL,      0x06, ZPG, 5, false);
    I(ASL,      0x16, ZPX, 6, false);
    I(ASL,      0x0E, ABS, 6, false);
    I(ASL,      0x1E, ABX, 7, false);


// BCC: Branch on Carry Clear
// branch on C = 0
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// relative	    BCC oper	90	2	2**
    I(BCC, 0x90, REL, 2, true);


// BCS: Branch on Carry Set
// branch on C = 1
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// relative	       BCS oper	B0	2	    2**
    I(BCS, 0xB0, REL, 2, true);


// BEQ: Branch on Result Zero
// branch on Z = 1
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// relative	BEQ oper	    F0	2	    2**
    I(BEQ, 0xF0, REL, 2, true);


// BIT: Test Bits in Memory with Accumulator
// A AND M -> Z, M[7] -> N, M[6] -> V
// N	Z	C	I	D	V
// M7	+	-	-	-	M6
// addressing	assembler	opc	bytes	cycles
// zeropage	    BIT oper	24	2	    3  
// absolute	    BIT oper	2C	3	    4  
    I(BIT, 0x24, ZPG, 3, false);
    I(BIT, 0x2C, ABS, 4, false);


// BMI: Branch on Result Minus
// branch on N = 1
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// relative	BMI oper	    30	2	    2**
    I(BMI, 0x30, REL, 2, true);


// BNE: Branch on Result not Zero
// branch on Z = 0
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// relative	    BNE oper    D0	2	    2**
    I(BNE, 0xD0, REL, 2, true);


// BPL: Branch on Result Plus
// branch on N = 0
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// relative	    BPL oper	10	2	    2**
    I(BPL, 0x10, REL, 2, true);


// BRK: Force Break
// interrupt, push PC+2, push SR
// N	Z	C	I	D	V
// -	-	-	1	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    BRK	        00	1	    7  
    I(BRK, 0x00, IMP, 7, false);


// BVC: Branch on Overflow Clear
// branch on V = 0
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// relative	BVC oper	    50	2	    2**
    I(BVC, 0x50, REL, 2, true);


// BVS: Branch on Overflow Set
// branch on V = 1
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// relative	    BVS oper	70	2	    2**
    I(BVS, 0x70, REL, 2, true);


// CLC: Clear Carry Flag
// 0 -> C
// N	Z	C	I	D	V
// -	-	0	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    CLC	        18  1	    2  
    I(CLC, 0x18, IMP, 2, false);


// CLD: Clear Decimal Mode
// 0 -> D
// N	Z	C	I	D	V
// -	-	-	-	0	-
// addressing	assembler	opc	bytes	cycles
// implied	    CLD	        D8	1	    2  
    I(CLD, 0xD8, IMP, 2, false);


// CLI: Clear Interrupt Disable Bit
// 0 -> I
// N	Z	C	I	D	V
// -	-	-	0	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    CLI	        58	1	    2  
    I(CLI, 0x58, IMP, 2, false);
    

// CLV: Clear Overflow Flag
// 0 -> V
// N	Z	C	I	D	V
// -	-	-	-	-	0
// addressing	assembler	opc	bytes	cycles
// implied	    CLV	        B8	1	    2  
    I(CLV, 0xB8, IMP, 2, false);


// CMP: Compare Memory with Accumulator
// A - M
// N	Z	C	I	D	V
// +	+	+	-	-	-
// addressing	assembler	    opc	bytes	cycles
// immediate	CMP #oper	    C9	2	    2  
// zeropage	    CMP oper	    C5	2	    3  
// zeropage,X	CMP oper,X	    D5	2	    4  
// absolute	    CMP oper	    CD	3	    4  
// absolute,X	CMP oper,X	    DD	3	    4* 
// absolute,Y	CMP oper,Y	    D9	3	    4* 
// (indirect,X)	CMP (oper,X)	C1	2	    6  
// (indirect),Y	CMP (oper),Y	D1	2	    5* 
    I(CMP, 0xC9, IMM, 2, false);
    I(CMP, 0xC5, ZPG, 3, false);
    I(CMP, 0xD5, ZPX, 4, false);
    I(CMP, 0xCD, ABS, 4, false);
    I(CMP, 0xDD, ABX, 4, true);
    I(CMP, 0xD9, ABY, 4, true);
    I(CMP, 0xC1, XIN, 6, false);
    I(CMP, 0xD1, INY, 5, true);


// CPX: Compare Memory and Index X
// X - M
// N	Z	C	I	D	V
// +	+	+	-	-	-
// addressing	assembler	opc	bytes	cycles
// immediate	CPX #oper	E0	2	    2  
// zeropage	    CPX oper	E4	2	    3  
// absolute	    CPX oper	EC	3	    4  
    I(CPX, 0xE0, IMM, 2, false);
    I(CPX, 0xE4, ZPG, 3, false);
    I(CPX, 0xEC, ABS, 4, false);


// CPY: Compare Memory and Index Y
// Y - M
// N	Z	C	I	D	V
// +	+	+	-	-	-
// addressing	assembler	opc	bytes	cycles
// immediate	CPY #oper	C0	2	    2  
// zeropage	    CPY oper	C4	2	    3  
// absolute	    CPY oper	CC	3	    4  
    I(CPY, 0xC0, IMM, 2, false);
    I(CPY, 0xC4, ZPG, 3, false);
    I(CPY, 0xCC, ABS, 4, false);


// DEC: Decrement Memory by One
// M - 1 -> M
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// zeropage	    DEC oper	C6	2	    5  
// zeropage,X	DEC oper,X	D6	2	    6  
// absolute	    DEC oper	CE	3	    6  
// absolute,X	DEC oper,X	DE	3	    7  
    I(DEC, 0xC9, ZPG, 5, false);
    I(DEC, 0xD6, ZPX, 6, false);
    I(DEC, 0xCE, ABS, 6, false);
    I(DEC, 0xDE, ABX, 7, false);


// DEX: Decrement Index X by One
// X - 1 -> X
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    DEX	        CA	1	    2  
    I(DEX, 0xCA, IMP, 2, false);
    

// DEY: Decrement Index Y by One
// Y - 1 -> Y
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    DEY	        88	1	    2  
    I(DEY, 0x88, IMP, 2, false);


// EOR: Exclusive-OR Memory with Accumulator
// A EOR M -> A
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	    opc	bytes	cycles
// immediate	EOR #oper	    49	2	    2  
// zeropage	    EOR oper	    45	2	    3  
// zeropage,X	EOR oper,X	    55	2	    4  
// absolute	    EOR oper	    4D	3	    4  
// absolute,X	EOR oper,X	    5D	3	    4* 
// absolute,Y	EOR oper,Y	    59	3	    4* 
// (indirect,X)	EOR (oper,X)	41	2	    6  
// (indirect),Y	EOR (oper),Y	51	2	    5* 
    I(EOR, 0x49, IMM, 2, false);
    I(EOR, 0x45, ZPG, 3, false);
    I(EOR, 0x55, ZPX, 4, false);
    I(EOR, 0x4D, ABS, 4, false);
    I(EOR, 0x5D, ABX, 4, true );
    I(EOR, 0x59, ABY, 4, true );
    I(EOR, 0x41, XIN, 6, false);
    I(EOR, 0x51, INY, 5, true );


// INC: Increment Memory by One
// M + 1 -> M
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// zeropage	    INC oper	E6	2	    5  
// zeropage,X	INC oper,X	F6	2	    6  
// absolute	    INC oper	EE	3	    6  
// absolute,X	INC oper,X	FE	3	    7  
    I(INC, 0xE6, ZPG, 5, false);
    I(INC, 0xF6, ZPX, 6, false);
    I(INC, 0xEE, ABS, 6, false);
    I(INC, 0xFE, ABX, 7, false);


// INX: Increment Index X by One
// X + 1 -> X
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    INX	        E8  1	    2  
    I(INX, 0xE8, IMP, 2, false);


// INY: Increment Index Y by One
// Y + 1 -> Y
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    INY	        C8	1	    2  
    I(INY, 0xC8, IMP, 2, false);


// JMP: Jump to New Location
// operand 1st byte -> PCL
// operand 2nd byte -> PCH
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// absolute	    JMP oper	4C	3	    3  
// indirect	    JMP (oper)	6C	3	    5
    I(JMP, 0x4C, ABS, 3, false);
    I(JMP, 0x6C, IND, 5, false); 


// JSR: Jump to New Location Saving Return Address
// push (PC+2),
// operand 1st byte -> PCL
// operand 2nd byte -> PCH
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// absolute	    JSR oper	20	3	    6  
    I(JSR, 0x20, ABS, 6, false);


// LDA: Load Accumulator with Memory
// M -> A
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	    opc	bytes	cycles
// immediate	LDA #oper	    A9	2	    2  
// zeropage	    LDA oper	    A5	2	    3  
// zeropage,X	LDA oper,X	    B5	2	    4  
// absolute	    LDA oper	    AD	3	    4  
// absolute,X	LDA oper,X	    BD	3	    4* 
// absolute,Y	LDA oper,Y	    B9	3	    4* 
// (indirect,X)	LDA (oper,X)	A1	2	    6  
// (indirect),Y	LDA (oper),Y	B1	2	    5* 
    I(LDA, 0xA9, IMM, 2, false);
    I(LDA, 0xA5, ZPG, 3, false);
    I(LDA, 0xB5, ZPX, 4, false);
    I(LDA, 0xAD, ABS, 4, false);
    I(LDA, 0xBD, ABX, 4, true );
    I(LDA, 0xB9, ABY, 4, true );
    I(LDA, 0xA1, XIN, 6, false);
    I(LDA, 0xB1, INY, 5, true );


// LDX: Load Index X with Memory
// M -> X
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// immediate	LDX #oper	A2	2	    2  
// zeropage	    LDX oper	A6	2	    3  
// zeropage,Y	LDX oper,Y	B6	2	    4  
// absolute	    LDX oper	AE	3	    4  
// absolute,Y	LDX oper,Y	BE	3	    4* 
    I(LDX, 0xA2, IMM, 2, false);
    I(LDX, 0xA6, ZPG, 3, false);
    I(LDX, 0xB6, ZPY, 4, false);
    I(LDX, 0xAE, ABS, 4, false);
    I(LDX, 0xBE, ABY, 4, true );


// LDY: Load Index Y with Memory
// M -> Y
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// immediate	LDY #oper	A0	2	    2  
// zeropage	    LDY oper	A4	2	    3  
// zeropage,X	LDY oper,X	B4	2	    4  
// absolute	    LDY oper	AC	3	    4  
// absolute,X	LDY oper,X	BC	3	    4* 
    I(LDY, 0xA0, IMM, 2, false);
    I(LDY, 0xA4, ZPG, 3, false);
    I(LDY, 0xB4, ZPX, 4, false);
    I(LDY, 0xAC, ABS, 4, false);
    I(LDY, 0xBC, ABX, 4, true );


// LSR: Shift One Bit Right (Memory or Accumulator)
// 0 -> [76543210] -> C
// N	Z	C	I	D	V
// 0	+	+	-	-	-
// addressing	assembler	opc	bytes	cycles
// accumulator	LSR A	    4A	1	    2  
// zeropage	    LSR oper	46	2	    5  
// zeropage,X	LSR oper,X	56	2	    6  
// absolute	    LSR oper	4E	3	    6  
// absolute,X	LSR oper,X	5E	3	    7  
    I(LSR_ACC, 0x4A, ACC, 2, false);
    I(LSR,     0x46, ZPG, 5, false);
    I(LSR,     0x56, ZPX, 6, false);
    I(LSR,     0x4E, ABS, 6, false);
    I(LSR,     0x5E, ABX, 7, false);


// NOP: No Operation
// addressing	assembler	opc	bytes	cycles
// implied	    NOP	        EA	1	    2  
    I(NOP, 0xEA, IMP, 2, false);


// ORA: OR Memory with Accumulator
// A OR M -> A
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	    opc	bytes	cycles
// immediate	ORA #oper	    09	2	    2  
// zeropage	    ORA oper	    05	2	    3  
// zeropage,X	ORA oper,X	    15	2	    4  
// absolute	    ORA oper	    0D	3	    4  
// absolute,X	ORA oper,X	    1D	3	    4* 
// absolute,Y	ORA oper,Y	    19	3	    4* 
// (indirect,X)	ORA (oper,X)	01	2	    6  
// (indirect),Y	ORA (oper),Y	11	2	    5* 
   I(ORA, 0x09, IMM, 2, false);
   I(ORA, 0x05, ZPG, 3, false);
   I(ORA, 0x15, ZPX, 4, false);
   I(ORA, 0x0D, ABS, 4, false);
   I(ORA, 0x1D, ABX, 4, true );
   I(ORA, 0x19, ABY, 4, true );
   I(ORA, 0x01, XIN, 6, false);
   I(ORA, 0x11, INY, 5, true );


// PHA: Push Accumulator on Stack
// push A
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    PHA	        48	1	    3  
    I(PHA, 0x48, IMP, 3, false);


// PHP: Push Processor Status on Stack
// The status register will be pushed with the break
// flag and bit 5 set to 1.
// push SR
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    PHP	        08  1	    3  
    I(PHP, 0x08, IMP, 3, false);


// PLA: Pull Accumulator from Stack
// pull A
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    PLA	        68	1	    4  
    I(PLA, 0x68, IMP, 4, false);


// PLP: Pull Processor Status from Stack
// The status register will be pulled with the break
// flag and bit 5 ignored.
// pull SR
// N	Z	C	I	D	V
// from stack
// addressing	assembler	opc	bytes	cycles
// implied	    PLP	        28	1	    4  
    I(PLP, 0x28, IMP, 4, false);


// ROL: Rotate One Bit Left (Memory or Accumulator)
// C <- [76543210] <- C
// N	Z	C	I	D	V
// +	+	+	-	-	-
// addressing	assembler	opc	bytes	cycles
// accumulator	ROL A	    2A	1	    2  
// zeropage	    ROL oper	26	2	    5  
// zeropage,X	ROL oper,X	36	2	    6  
// absolute	    ROL oper	2E	3	    6  
// absolute,X	ROL oper,X	3E	3	    7  
    I(ROL_ACC,  0x2A, ACC, 2, false);
    I(ROL,      0x26, ZPG, 5, false);
    I(ROL,      0x36, ZPX, 6, false);
    I(ROL,      0x2E, ABS, 6, false);
    I(ROL,      0x3E, ABX, 7, false);


// ROR: Rotate One Bit Right (Memory or Accumulator)
// C -> [76543210] -> C
// N	Z	C	I	D	V
// +	+	+	-	-	-
// addressing	assembler	opc	bytes	cycles
// accumulator	ROR A	    6A	1	    2  
// zeropage	    ROR oper	66	2	    5  
// zeropage,X	ROR oper,X	76	2	    6  
// absolute	    ROR oper	6E	3	    6  
// absolute,X	ROR oper,X	7E	3	    7  
    I(ROR_ACC,  0x6A, ACC, 2, false);
    I(ROR,      0x66, ZPG, 5, false);
    I(ROR,      0x76, ZPX, 6, false);
    I(ROR,      0x6E, ABS, 6, false);
    I(ROR,      0x7E, ABX, 7, false);


// RTI: Return from Interrupt
// The status register is pulled with the break flag
// and bit 5 ignored. Then PC is pulled from the stack.
// pull SR, pull PC
// N	Z	C	I	D	V
// from stack
// addressing	assembler	opc	bytes	cycles
// implied	    RTI	        40	1	    6  
    I(RTI, 0x40, IMP, 6, false);


// RTS: Return from Subroutine
// pull PC, PC+1 -> PC
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    RTS	        60	1	    6  
    I(RTS, 0x60, IMP, 6, false);


// SBC: Subtract Memory from Accumulator with Borrow
// A - M - C̅ -> A
// N	Z	C	I	D	V
// +	+	+	-	-	+
// addressing	assembler	    opc	bytes	cycles
// immediate	SBC #oper	    E9	2	    2  
// zeropage	    SBC oper	    E5	2	    3  
// zeropage,X	SBC oper,X	    F5	2	    4  
// absolute	    SBC oper	    ED	3	    4  
// absolute,X	SBC oper,X	    FD	3	    4* 
// absolute,Y	SBC oper,Y	    F9	3	    4* 
// (indirect,X)	SBC (oper,X)	E1	2	    6  
// (indirect),Y	SBC (oper),Y	F1	2	    5* 
    I(SBC, 0xE9, IMM, 2, false);
    I(SBC, 0xE5, ZPG, 3, false);
    I(SBC, 0xF5, ZPX, 4, false);
    I(SBC, 0xED, ABS, 4, false);
    I(SBC, 0xFD, ABX, 4, true );
    I(SBC, 0xF9, ABY, 4, true );
    I(SBC, 0xE1, XIN, 6, false);
    I(SBC, 0xF1, INY, 5, true );


// SEC: Set Carry Flag
// 1 -> C
// N	Z	C	I	D	V
// -	-	1	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    SEC	        38	1	    2  
    I(SEC, 0x38, IMP, 2, false);

// SED: Set Decimal Flag
// 1 -> D
// N	Z	C	I	D	V
// -	-	-	-	1	-
// addressing	assembler	opc	bytes	cycles
// implied	    SED	        F8	1	    2  
    I(SED, 0xF8, IMP, 2, false);


// SEI: Set Interrupt Disable Status
// 1 -> I
// N	Z	C	I	D	V
// -	-	-	1	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    SEI	        78	1	    2  
    I(SEI, 0x78, IMP, 2, false);


// STA: Store Accumulator in Memory
// A -> M
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	    opc	bytes	cycles
// zeropage	    STA oper	    85	2	    3  
// zeropage,X	STA oper,X	    95	2	    4  
// absolute	    STA oper	    8D	3	    4  
// absolute,X	STA oper,X	    9D	3	    5  
// absolute,Y	STA oper,Y	    99	3	    5  
// (indirect,X)	STA (oper,X)	81	2	    6  
// (indirect),Y	STA (oper),Y	91	2	    6  
    I(STA, 0x85, ZPG, 3, false);
    I(STA, 0x95, ZPX, 4, false);
    I(STA, 0x8D, ABS, 4, false);
    I(STA, 0x9D, ABX, 5, false);
    I(STA, 0x99, ABY, 5, false);
    I(STA, 0x81, XIN, 6, false);
    I(STA, 0x91, INY, 6, false);


// STX: Store Index X in Memory
// X -> M
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// zeropage	    STX oper	86	2	    3  
// zeropage,Y	STX oper,Y	96	2	    4  
// absolute	    STX oper	8E	3	    4  
    I(STX, 0x86, ZPG, 3, false);
    I(STX, 0x96, ZPY, 4, false);
    I(STX, 0x8E, ABS, 4, false);


// STY: Sore Index Y in Memory
// Y -> M
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// zeropage	    STY oper	84	2	    3  
// zeropage,X	STY oper,X	94	2	    4  
// absolute	    STY oper	8C	3	    4  
    I(STY, 0x84, ZPG, 3, false);
    I(STY, 0x94, ZPX, 4, false);
    I(STY, 0x8C, ABS, 4, false);


// TAX: Transfer Accumulator to Index X
// A -> X
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    TAX	        AA	1	    2  
    I(TAX, 0xAA, IMP, 2, false);

// TAY: Transfer Accumulator to Index Y
// A -> Y
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    TAY	        A8	1	    2  
    I(TAY, 0xA8, IMP, 2, false);


// TSX: Transfer Stack Pointer to Index X
// SP -> X
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    TSX	        BA	1	    2  
    I(TSX, 0xBA, IMP, 2, false);


// TXA: Transfer Index X to Accumulator
// X -> A
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    TXA	        8A	1	    2  
    I(TXA, 0x8A, IMP, 2, false);


// TXS: Transfer Index X to Stack Register
// X -> SP
// N	Z	C	I	D	V
// -	-	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    TXS	        9A	1	    2  
    I(TXS, 0x9A, IMP, 2, false);


// TYA: Transfer Index Y to Accumulator
// Y -> A
// N	Z	C	I	D	V
// +	+	-	-	-	-
// addressing	assembler	opc	bytes	cycles
// implied	    TYA	        98	1	    2  
    I(TYA, 0x98, IMP, 2, false);
}


