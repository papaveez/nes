#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

struct Registers {
    uint16_t pc;
    uint8_t acc;
    uint8_t x;
    uint8_t y;
    uint8_t status;
    uint8_t sp;

    bool is_negative()          const;
    bool is_overflow()          const;
    bool is_unused()            const;
    bool is_break()             const;
    bool is_decimal()           const;
    bool is_interrupt_disable() const;
    bool is_zero()              const;
    bool is_carry()             const;

    void set_negative(bool);
    void set_overflow(bool);
    void set_unused(bool);
    void set_break(bool);
    void set_decimal(bool);
    void set_interrupt_disable(bool);
    void set_zero(bool);
    void set_carry(bool);
};

    
// a bus interface. 16-bit address space holding 8 bit values.
struct IBus {
    virtual uint8_t read(uint16_t addr) = 0;
    virtual void write(uint16_t addr, uint8_t val) = 0;
};


class CPU {
private:
    IBus& bus;
    Registers regs;

    void    stack_push(uint8_t val);
    uint8_t stack_pop();


    // Addressing modes

    uint16_t A_ACC();
    // Absolute: 16-bit address operand
    // Add x/y register (with carry) for abx and aby
    uint16_t A_ABS(); 
    uint16_t A_ABX(); 
    uint16_t A_ABY(); 

    // Immediate: 8 bit value operand
    uint16_t A_IMM(); 

    // Implied (no operand)
    uint16_t A_IMP(); 

    // Indirect: 16 bit address can be found at 16 bit memory 
    // location given in operand
    uint16_t A_IND(); 

    // Indirect, pre increment operand address with x
    uint16_t A_XIN(); 

    // Indirect, post increment lookup address with y
    uint16_t A_INY(); 

    // Relative: operand is signed 8-bit offset from pc provided in operand 
    uint16_t A_REL(); 

    // 8 bit address provided in operand, can be found on the zero page
    // Wrapping-add x/y to address for zpx and zpy
    uint16_t A_ZPG();
    uint16_t A_ZPX();
    uint16_t A_ZPY();

    struct Instruction {
        void (CPU::*exec)(uint16_t);
        uint16_t (CPU::*addr_mode)();
        const char* opcode_string;
        const char* addrmode_string;
        size_t cycle_count;
        bool page_cross_penalty;
    };

    bool page_crossed;
    bool branched;

// Instructions
    // accumulator re-implementations
    void I_ASL_ACC(uint16_t);
    void I_LSR_ACC(uint16_t);
    void I_ROL_ACC(uint16_t);
    void I_ROR_ACC(uint16_t);

    // Instruction set (operating on addresses) (some are implied, and ignore the address provided)
    void I_ADC(uint16_t); void I_AND(uint16_t); void I_ASL(uint16_t); void I_BCC(uint16_t);
    void I_BCS(uint16_t); void I_BEQ(uint16_t); void I_BIT(uint16_t); void I_BMI(uint16_t);
    void I_BNE(uint16_t); void I_BPL(uint16_t); void I_BRK(uint16_t); void I_BVC(uint16_t);
    void I_BVS(uint16_t); void I_CLC(uint16_t); void I_CLD(uint16_t); void I_CLI(uint16_t);
    void I_CLV(uint16_t); void I_CMP(uint16_t); void I_CPX(uint16_t); void I_CPY(uint16_t);
    void I_DEC(uint16_t); void I_DEX(uint16_t); void I_DEY(uint16_t); void I_EOR(uint16_t);
    void I_INC(uint16_t); void I_INX(uint16_t); void I_INY(uint16_t); void I_JMP(uint16_t);
    void I_JSR(uint16_t); void I_LDA(uint16_t); void I_LDX(uint16_t); void I_LDY(uint16_t);
    void I_LSR(uint16_t); void I_NOP(uint16_t); void I_ORA(uint16_t); void I_PHA(uint16_t);
    void I_PHP(uint16_t); void I_PLA(uint16_t); void I_PLP(uint16_t); void I_ROL(uint16_t);
    void I_ROR(uint16_t); void I_RTI(uint16_t); void I_RTS(uint16_t); void I_SBC(uint16_t);
    void I_SEC(uint16_t); void I_SED(uint16_t); void I_SEI(uint16_t); void I_STA(uint16_t);
    void I_STX(uint16_t); void I_STY(uint16_t); void I_TAX(uint16_t); void I_TAY(uint16_t);
    void I_TSX(uint16_t); void I_TXA(uint16_t); void I_TXS(uint16_t); void I_TYA(uint16_t);

    // table of opcode to instruction filled in cpu.cpp
    std::optional<Instruction> instruction_table[0xFF];

    size_t cycles_remaining = 0;
    bool in_instruction = false;

public:
    CPU(IBus& bus);
    void reset();
    void clock();
    void run_instr();
};
