#include "comm.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <set>
#include "iv_uart.h"
#include "state.h"
#include <sys/types.h>
using namespace std;

int uart_log_level=0;
bool uart_advance=0;

int uart_timeout_ms=100;
int baudrate_override = 0;

extern nc2k_states_t nc2k_states;
static uint8_t * ram_io=nc2k_states.ram_io;
static uint8_t * ext_reg=nc2k_states.ext_reg;

static uint8_t &bk=nc2k_states.bk;

uint32_t &iv_set=nc2k_states.iv_set;
uint8_t &RCR0=ext_reg[0x0a];
uint8_t &RCR1=ext_reg[0x0b];

void clear_iv(){
    iv_set = 0;
}
void put_iv(uint8_t value){
    assert(value!=IV_NONE);
    iv_set |= (1<<value);
}
void del_iv(uint8_t value){
    assert(value!=IV_NONE);
    iv_set &= ~(1<<value);
}
uint8_t peek_iv(){
    uint32_t impl_mask = (1<<IV_IMPL_MAX)-1;
    if((iv_set&impl_mask)==0) return IV_NONE; //fast path: no interrupt pending
    for(int i=0;i<IV_IMPL_MAX;i++){
        if(iv_set & (1<<i)) return i;
    }
    return IV_NONE;
}

/*
uint8_t get_iv(){
    if(iv_set.empty()) return IV_NONE;
    uint8_t value=*iv_set.begin();
    //iv_set.erase(iv_set.begin()); //interrupt vectors are not self clear?
    return value;
}*/

uint8_t read_rcr0(){
    return RCR0;
}
void write_rcr0(uint8_t value){
    if(debug_level>=1){
        printf("write_rcr0 %02x\n",value);
    }
    RCR0=value;
}

uint8_t read_rcr1(){
    return RCR1;
}
void write_rcr1(uint8_t value){
    if(value & RCR1_ALARM) del_iv(IV_ALARM);
    if(value & RCR1_2HZ) del_iv(IV_2HZ);
    if(value & RCR1_SAMPLE) del_iv(IV_SAMPLE);
    //the 3 low bits are self clear
    RCR1= value&0xf8;
}

/*
====================
uart host dev handle
====================
*/
#if defined (ENABLE_SERIAL_PORT)
#include <libserialport.h>
#include <algorithm>
#include <chrono>
#include <thread>

namespace {
// The passthrough UART uses wall-clock pacing, independently
// of CPU speed. The caller supplies monotonic time, including in tests.
struct UartTx {
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    static constexpr uint8_t READY = 0x20, EMPTY = 0x40;

    uint8_t status(Time now) const {
        if (now < ready_at) return 0;
        if (now < empty_at) return READY;
        return READY | EMPTY;
    }

    // An empty driver queue doesn't guarantee an idle wire. In loopback
    // tests, reconfiguring immediately could corrupt the last characters.
    // This empirical allowance affects only line reconfiguration, never LSR.
    Time reconfigure_at() const {
        constexpr int guard_chars = 3;
        return empty_at + guard_chars * (empty_at - ready_at);
    }

    void write(Time now, int baud, int bits) {
        // THR is free as soon as the shifter takes this character.
        ready_at = empty_at > now ? empty_at : now;
        const auto frame = std::chrono::nanoseconds((bits * 1000000000LL + baud - 1) / baud);
        empty_at = ready_at + std::chrono::duration_cast<Clock::duration>(frame);
    }

private:
    Time ready_at{}, empty_at{};
};
} // namespace

static sp_port *uart_port = nullptr;

static int check(enum sp_return result)
{
    if(result >= SP_OK) return result;
    if(result == SP_ERR_FAIL){
        char *message = sp_last_error_message();
        fprintf(stderr, "libserialport: %s\n", message ? message : "I/O error");
        if(message) sp_free_error_message(message);
    }else{
        fprintf(stderr, "libserialport: %s (%d)\n",
                result == SP_ERR_ARG ? "Invalid argument" :
                result == SP_ERR_SUPP ? "Not supported" : "Library error", int(result));
    }
    // Fail startup for an invalid port. A later disconnect should only stop UART.
    if(!uart_port) exit(EXIT_FAILURE);
    sp_close(uart_port);
    sp_free_port(uart_port);
    uart_port = nullptr;
    fprintf(stderr, "UART passthrough disabled.\n");
    return result;
}
int current_baudrate = 115200;
int current_wordlen = 8;
enum sp_parity current_parity = SP_PARITY_NONE;
int current_stopbits = 1;
static UartTx tx;
static int tx_baudrate = 115200;

void open_serial_port(char *port_name){
    sp_port *port = nullptr;
    printf("Looking for port %s.\n", port_name);
    check(sp_get_port_by_name(port_name, &port));

    printf("Opening port.\n");
    check(sp_open(port, SP_MODE_READ_WRITE));

    if(baudrate_override) current_baudrate = baudrate_override;
    tx = {};
    tx_baudrate = current_baudrate;
    printf("Setting port to %d 8N1, no flow control.\n", current_baudrate);
    check(sp_set_baudrate(port, current_baudrate));
    check(sp_set_bits(port, current_wordlen));
    check(sp_set_parity(port, current_parity));
    check(sp_set_stopbits(port, current_stopbits));
    check(sp_set_flowcontrol(port, SP_FLOWCONTROL_NONE));
    uart_port = port;
}
static uint8_t tx_status() {
    if(!uart_port) return 0;
    if(!uart_advance) return check(sp_output_waiting(uart_port)) == 0 ? 0x60 : 0;

    // The driver can hold back transmission, but an empty queue cannot
    // prove that the USB adapter has finished shifting the last byte.
    const uint8_t status = tx.status(UartTx::Clock::now());
    if(!status) return 0;
    const int queued = check(sp_output_waiting(uart_port));
    if(queued < 0 || queued >= 2) return 0;
    return queued ? status & UartTx::READY : status;
}

bool is_read_ready() {
    if(!uart_port) return false;
    return check(sp_input_waiting(uart_port)) > 0;
}
void write_one_byte(uint8_t byte) {
    if(!uart_port) return ;
    if(!(tx_status() & UartTx::READY)){
        if(uart_log_level>=1) printf("uart write but not ready\n");
        return ;
    }
    //on some windows, timeout 1ms or sp_nonblocking_write doesn't work, even if TxRDY is set.
    //here use larger value for compatibility
    unsigned int timeout_ms = uart_timeout_ms;
    if(uart_log_level>=2) printf("write one byte %02x , write pedning=%d\n",byte, sp_output_waiting(uart_port));
    int result = check(sp_blocking_write(uart_port, &byte, 1, timeout_ms));
    if(result!=1){
        printf("oops in write_one_byte(), result=%d\n", result);
        return;
    }
    if(uart_advance){
        const int bits = 1 + current_wordlen + (current_parity != SP_PARITY_NONE) + current_stopbits;
        tx.write(UartTx::Clock::now(), tx_baudrate, bits);
    }
}

uint8_t read_one_byte() {
    if(!uart_port) return 0xff;
    if(!is_read_ready()){
        if(uart_log_level>=1) printf("uart read but not ready\n");
        return 0xff;
    }
    unsigned int timeout_ms=uart_timeout_ms;
    unsigned char buf[2];
    int result = check(sp_blocking_read(uart_port, buf, 1, timeout_ms));
    if(result!=1){
        printf("oops in read_one_byte(), result=%d\n", result);
        return 0xff;
    }
    if(uart_log_level>=2) printf("read one byte %02x, read pending=%d\n",buf[0], sp_input_waiting(uart_port));
    return buf[0];
}

void clear_read_buffer(const char *hint){
    if(!uart_port) return ;
    // Discard only the initial backlog, even if the peer keeps transmitting.
    const int pending = check(sp_input_waiting(uart_port));
    int cleared = 0;
    unsigned char buf[256];
    while(cleared < pending){
        const int n = check(sp_nonblocking_read(uart_port, buf, (std::min)(pending - cleared, int(sizeof(buf)))));
        if(n <= 0) break;
        cleared += n;
    }
    if(cleared && uart_log_level>=2)
        printf("uart clear read buffer, cleared %d bytes hint=%s\n",cleared,hint);
}

void handle_uart_parameter_change(){
    if(!uart_advance) return;
    if(!uart_port) return ;
    int baud=nc2k_states.BSR & 0x0f;
    int translated_baudrate;
    switch (baud){
        case 0: translated_baudrate= 230400; break;
        case 1: translated_baudrate= 115200; break;
        case 2: translated_baudrate= 57600; break;
        case 3: translated_baudrate= 38400; break;
        case 4: translated_baudrate= 19200; break;
        case 5: translated_baudrate= 9600; break;
        case 6: translated_baudrate= 4800; break;
        case 7: translated_baudrate= 2400; break;
        case 8: translated_baudrate= 1200; break;
        case 9: translated_baudrate= 600; break;
        case 10: translated_baudrate= 300; break;
        case 11: translated_baudrate= 150; break;
        case 12: case 13: case 14: case 15:
            translated_baudrate= 75; break;
        default:
            assert(false);
    }
    if(nc3000mode){
        // looks like datasheet is wrong or out dated.
        // value comfirmed by wqxfixer
        // 0 -----> 230400  same as spdc1024
        // 1 -----> 115200  same as spdc1024
        // 15 -----> 921600
        if(baud == 15) { //confirmed
            translated_baudrate= 921600;
        }
        if(baud == 14) { //guess only
            translated_baudrate= 460800;
        }
    }
    const int wordlen = (nc2k_states.LCR & 0x01) ? 8 : 7;
    const int stopbits = (nc2k_states.LCR & 0x02) ? 2 : 1;
    enum sp_parity parity = SP_PARITY_NONE;
    int paritybits= (nc2k_states.LCR >>2) &0x7;
    if(paritybits == 0) parity=SP_PARITY_NONE;
    else if(paritybits == 1) parity=SP_PARITY_ODD;
    else if(paritybits == 3) parity=SP_PARITY_EVEN;
    else if(paritybits == 5) parity=SP_PARITY_MARK;
    else if(paritybits == 7) parity=SP_PARITY_SPACE;
    else {
        if(uart_log_level>=1) printf("unsupported parity setting %d, set to none\n",paritybits);
        parity=SP_PARITY_NONE;
    }
    const int physical_baudrate = baudrate_override ? baudrate_override : translated_baudrate;
    // Pace at the guest rate, capped by the actual link when overridden.
    tx_baudrate = (std::min)(translated_baudrate, physical_baudrate);
    if(physical_baudrate == current_baudrate && wordlen == current_wordlen &&
       stopbits == current_stopbits && parity == current_parity) return;

    // Protect the old frame before changing any physical line parameter.
    const auto deadline = tx.reconfigure_at();
    if(deadline != UartTx::Time{}){
        const auto drained = sp_drain(uart_port);
        if(drained != SP_ERR_SUPP && check(drained) < 0) return;
        std::this_thread::sleep_until(deadline);
        tx = {};
    }
    if(physical_baudrate != current_baudrate){
        if(uart_log_level>=1) printf("changing baudrate to %d\n",physical_baudrate);
        if(check(sp_set_baudrate(uart_port, physical_baudrate)) < 0) return;
        current_baudrate=physical_baudrate;
    }
    if(wordlen != current_wordlen){
        if(uart_log_level>=1) printf("changing wordlen to %d\n", wordlen);
        if(check(sp_set_bits(uart_port, wordlen)) < 0) return;
        current_wordlen=wordlen;
    }
    if(stopbits != current_stopbits){
        if(uart_log_level>=1) printf("changing stopbits to %d\n", stopbits);
        if(check(sp_set_stopbits(uart_port, stopbits)) < 0) return;
        current_stopbits=stopbits;
    }
    if(parity != current_parity){
        if(uart_log_level>=1) printf("changing parity to %d\n", parity);
        if(check(sp_set_parity(uart_port, parity)) < 0) return;
        current_parity=parity;
    }
}
#else
void open_serial_port(char *port_name){
    printf("WARN: open_serial_port() is called but it is disabled at compile time\n");
}
static uint8_t tx_status() {return 0;}
bool is_read_ready() {return false;}
void write_one_byte(uint8_t byte) {return;}
uint8_t read_one_byte() {return 0xff;}
void clear_read_buffer(const char *hint){return;}
void handle_uart_parameter_change(){}
#endif
/*
====================
uart wqx io handle
====================
*/

uint8_t &RHR=nc2k_states.RHR, &THR=nc2k_states.THR;
uint8_t &BSR=nc2k_states.BSR;
uint8_t &CSTOP=nc2k_states.CSTOP;
uint8_t &GPC=nc2k_states.GPC;

uint8_t read_3a_inner(){
    if(bk==0){
        /*if( (TMR&0x20) == 0 and (IVR&0x04) ==0){
            printf("uart read but both not enabled\n");
            return 0xff ;
        }*/
        if((nc2k_states.TMR&0x20) == 0 ){
            if(uart_log_level>=1) printf("uart read but uart not enabled\n");
            return 0xff;
        }
        /*if((IVR&0x04) == 0 ){
            printf("uart read but clock not enabled\n");
            return 0xff;
        }*/
        return read_one_byte();
    } else if(bk==1){
        return BSR;
    } else if(bk==2){
        return CSTOP;
    } else if(bk==3){
        return GPC;
    }
    assert(false);
}
uint8_t read_3a(){
    uint8_t ret= read_3a_inner();
    if(uart_log_level>=2){
        printf("read_3a(), returned %02x\n",ret);
    }
    return ret;
}
void write_3a(uint8_t value){
    if(uart_log_level>=2){
        printf("write_3a(), value %02x\n",value);
    }
    if(bk==0){
        /*if( (TMR&0x20) == 0 and (IVR&0x04) ==0){
            printf("uart write but both not enabled\n");
            return ;
        }*/
        if((nc2k_states.TMR&0x20) == 0 ){
            if(uart_log_level>=1) printf("uart write but uart not enabled\n");
            return ;
        }
        /*if((IVR&0x04) == 0 ){
            printf("uart write but clock not enabled\n");
            return ;
        }*/
        write_one_byte(value);
    }else if(bk==1){
        BSR=value;
        handle_uart_parameter_change();
        BSR&=0xcf;// 4 5 are zero when read back
        if(uart_log_level>=1){
            printf("write BSR=%02x baudrate=%x\n",value,value &0xf);
        }
    }else if(bk==2){
        CSTOP=value;
    } else if(bk==3){
        GPC=value;
        //extern uint8_t P05;
        //P05&=~GPC;
    }else assert(false);
}

uint8_t &LSR=nc2k_states.LSR, &LCR=nc2k_states.LCR;
uint8_t &IRCR=nc2k_states.IRCR;
uint8_t &CSTART=nc2k_states.CSTART;
uint8_t &RESERVED=nc2k_states.RESERVED;

uint8_t read_3b_inner(){
    if(bk==0){//LSR
        //lda LSReg
        //and #10011110b
        //bne wait_empty_err

        uint8_t ret=tx_status();
        if(nc2k_states.TMR&0x20 /*&& IVR&0x04*/){ //uart enabled
            if(is_read_ready()) ret|=0x01;
        }
        return ret;
    }else if(bk==1){
        return IRCR;
    }else if(bk==2){
        return CSTART;
    }else if(bk==3){
        return RESERVED;
    }
    assert(false);
}
uint8_t read_3b(){
    uint8_t ret= read_3b_inner();
    if(uart_log_level>=2){
        printf("read_3b(), returned %02x\n",ret);
    }
    return ret;
}
void write_3b(uint8_t value){
    if(uart_log_level>=2){
        printf("write_3b(), value %02x\n",value);
    }
    if(bk==0){
        LCR=value;
        handle_uart_parameter_change();
    }else if(bk==1){
        //irda control register
        IRCR=value;
    }else if(bk==2){
        CSTART=value;
    }else if(bk==3){
        RESERVED=value;
    }else{
        assert(false);
    }
    //ram_io[0x3b]=value;
}


uint8_t &MCR=nc2k_states.MCR;
uint8_t &MSR=nc2k_states.MSR;
uint8_t &TMR=nc2k_states.TMR;
uint8_t &P05=nc2k_states.P05;

uint8_t read_3c_inner(){
    if(bk==0){
        if(MCR == 0x02){
            //lda     #00000010b
            //sta     MCReg           ;clear
            // handle "clear"?
        }
        MCR&=0xef;
        if(TMR&0x20 /*&& IVR&0x04*/){ //uart enabled
            if(is_read_ready()){
                MCR|=0x10;
            }
        }
        return MCR;
    } else if(bk==1){
        return MSR & 0xee; // bits 4 and 0 always read back as 0
    } else if(bk==2){
        return TMR;
    } else if(bk==3){
        //output value are read back
        //how to handle input value?
        return P05;
    }
    assert(false);
}
uint8_t read_3c(){
    uint8_t ret= read_3c_inner();
    if(uart_log_level>=2){
        printf("read_3c(), returned %02x\n",ret);
    }
    return ret;
}
void write_3c(uint8_t value){
    if(uart_log_level>=2){
        printf("write_3c(), value %02x\n",value);
    }
    if(bk==0){
        MCR=value;
    } else if(bk==1){
        // MSR is read-only
    } else if(bk==2){
        if((TMR^value)&0x20){
            if(uart_log_level>=1) printf("uart enable/disable change\n");
            clear_read_buffer("uart enable/disable change");
        }else if(!(value & 0x20)){
            clear_read_buffer("uart disable");
        }
        TMR=value;
    } else if(bk==3){
        //save output value for read back
        P05=value&GPC;
    }
    else assert(false);
}

uint8_t &IVR=nc2k_states.IVR; //only for UCE bit
uint8_t &FCR=nc2k_states.FCR;
uint8_t &IER=nc2k_states.IER;
//uint8_t BK_ONLY;
uint8_t read_3d_inner(){
    if(bk==0) {
        return peek_iv()<<3|(IVR&0x04)|bk;
    }
    else if(bk==1){
        return FCR|bk;
    }
    else if(bk==2){
        return IER|bk;
    }
    else if(bk==3){
        return bk;
    }
    assert(false);
}
void write_3d(uint8_t value){
    if(uart_log_level>=2){
        printf("write_3d(), value %02x\n",value);
    }
    uint8_t new_bk=value &3;
    value&=0xfc;
    if(bk==0){
        if((IVR^value)&0x4){
            if(uart_log_level>=1) printf("uart clock change\n");
            //clear_read_buffer("uart clock change");
        }
        
        IVR=value &0x4;//UCE: enable UART clock
        if(value&0x4){
            //enable uart clock
        }else{
            //clear_read_buffer("uart clock disable");
            //disable uart clock
        }

        //TODO how to handle IV write?
    }
    else if(bk==1){
        if(value & 0x10){
            if(uart_log_level>=1) printf("RFRST\n");
            //clear_read_buffer("RFRST");
            //TODO RFRST
        }
        if(value & 0x20){
            if(uart_log_level>=1) printf("TFRST\n");
            //TODO TFRST
        }
        if(value & 0x08){
            if(uart_log_level>=1) printf("BRKT\n");
        }
        if(value & 0xc0){
            if(uart_log_level>=1) printf("FIFO trigger not zero !!! value= %x\n",value>>6);
        }
        // bit 2 is zero when read back; bits 4,5 (RFRST/TFRST) are self-clear
        FCR=value&0xc8;
    }
    else if(bk==2){
        if(value!=0){
            if(uart_log_level>=1) printf("IER not zero!!! value= %2x\n",value);
        }
        IER=value;
    }
    else if(bk==3){
        //no action
    }
    else{
        assert(false);
    }
    bk=new_bk;
}

uint8_t read_3d(){
    uint8_t ret= read_3d_inner();
    if(uart_log_level>=2){
        printf("read_3d(), returned %02x\n",ret);
    }
    return ret;
}
