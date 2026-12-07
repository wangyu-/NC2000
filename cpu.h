#pragma once

#include "compare/c6502.h"
#include "comm.h"

extern unsigned char illegal_op_byte[256];
extern unsigned char illegal_op_cycle[256];
void initialize_illegal_op_tables();

class CPUInterface{
public:
	int &A;
    int &X;
    int &Y;
    //int &P;
    int &SP;
    int &PC;

    CPUInterface();
    CPUInterface(C6502 *cpu);

    void reset();
    int execute(int max_cycles);
    void set_nmi_pending();
	void irq_now();//only used for old code
    int P();

    bool I(); //the I flag
    bool effective_I(); // the effective I flag, considering the delayed effect of CLI/SEI/PLP

    void set_irq_mode(IrqMode mode){
        irq_mode = mode;
    }

    bool irq_pending();

    //void set_irq_pending();

    private:
    CpuVersion version = CPU_INVALID; //use a flag instead of inheritance, to avoid virtual function overhead
    IrqMode irq_mode= IrqMode::IRQ_NONE;

    //only for emux cpu
    C6502 *cpu_impl_emux = NULL;
    int emux_exec_helper(int max_cycles);

    //only for w65c02
    int cycle=0;
    // Emulated the delay of CLI($58)/SEI($78)/PLP($28) when updating the I flag
    // The change of I is delayed for an instruction
    // (RTI($40) is not affected and takes effect immediately in next instruction)
    // (currently only implemented in handypsp cpu)
    bool &effective_i;

};

extern CPUInterface* cpu;
