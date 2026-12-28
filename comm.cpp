#include "comm.h"
#include <cstdint>
#include <sys/types.h>

/*
===================
global switch
===================
*/
bool nc1020mode = false;
bool nc2000mode = false;
bool nc3000mode = false;
bool pc1000mode = false;
bool nc1020tw_mode =false;

CpuVersion cpu_version = CPU_HANDYPSP;
CpuLoopVersion cpu_loop_version = CPU_RUN3;

NorFormat nor_read_format = NorFormat::PHYSICAL_ORDER;
NorFormat nor_write_format = NorFormat::PHYSICAL_ORDER;

bool enable_load_state=false;
bool reset_after_load_state=false;
bool save_flash_on_exit=false;
bool save_state_on_exit=false;

bool sync_on_resume = true;

bool pro_key= false;

int log_on_key_press = 0;

bool log_all_dsp_io = false;
/*
===================
debug related
===================
*/

string inject_code;
u64_t tick=0;  //tick is mostly for debug

bool enable_dyn_debug=false;
int enable_dyn_debug_next_n=0;
int enable_dyn_debug_next_n_default=100*1000000;
bool enable_quit_after_debug_next_n=false;


bool enable_debug_nand=false;

bool enable_debug_pc=false;
bool enable_oops=false;
bool enable_inject=false;

bool wanna_inject=false;
bool injected=false;

double beeper_volume = 1.0;
double speaker_volume = 1.0;

bool enable_debug_beeper=false;
bool enable_debug_dsp=false;

bool enable_debug_timer=false;
bool enable_debug_cks = false;

int enable_key_debug_once=0;

int debug_level = 0;

bool enable_assert_for_wqx_software = false;

/*
===================
emulation parameter
===================
*/
uint32_t SLICE_INTERVAL= 1;  //unit ms
uint32_t power_save_interval=1200;
uint32_t cpu_batch=32;
bool enable_keepon = true;
bool enable_auto_time_sync= true;

double timer01_speed_fix=1.0;

bool enable_emulate_cks = false;

bool forced_erase_before_write = true;

bool fast_forward=false;

double speed_multiplier=1.0;
double rtc_speed=1.0;
double fast_forward_limit=0;
/*
===================
cycles related
===================
*/

double oc_factor=1.0;

//uint32_t static_multipler;
uint32_t CYCLES_SECOND;
uint32_t LEGACY_CYCLES_UNKNOWN_TIMER;
uint32_t LEGACY_CYCLES_TIMEBASE;
uint32_t CYCLES_MS;
/*
===================
rom related
===================
*/
uint32_t num_nor_pages;
uint32_t num_nand_pages;
uint32_t num_rom_pages;
uint32_t ROM_SIZE;
uint32_t NOR_SIZE;

string rom_path;
/*
===================
display related
===================
*/
int32_t LEFT_GAP_EXTRA=0; //unit pixel
int32_t RIGHT_GAP_EXTRA=0;

int pixel_size=4;
int gap_size=1;
int lcd_scale=1;
int total_size;
int logical_w;
int logical_h;

bool enable_lcd_latency_effect = true;
uint32_t LCD_INNER_REFRESH_INTERVAL=8; //unit ms
uint32_t LCD_OUTER_REFRESH_INTERVAL=16;
string lcdstripe_suffix;
bool enable_lcd_debug = false;
bool allow_resize = false;

//value for SDL_HINT_RENDER_DRIVER. can be overridden by --sdl-hint-render-driver, an empty value disables the hint.
string render_driver;

int lcd_effect_charge_a=1;
int lcd_effect_charge_b=6;
int lcd_effect_discharge_a=1;
int lcd_effect_discharge_b=8;

const double rgb_base=0.90;
double r_scale=rgb_base+0.02,g_scale=rgb_base+0.04,b_scale=rgb_base;
/*
===================
misc
===================
*/
bool shift_down =false;
bool ctrl_down =false;
int battery_level=11;
int battery_level_nc3000=28;
bool patch_nc1020tw_nor=false;
bool repair_mode=false;
bool enable_mic=false;

bool patch_table_experiment=false;

bool reload_pending=false;

bool spin_wait=false;

WqxRom nc2k_rom;

void init_parameters(){
    /*
    ===================
    cycles related
    ===================
    */
    //static_multipler=1; //tmp fix for speed and crash

    // cpu cycles per second (cpu freq).
    CYCLES_SECOND = 3686400*(pc1000mode||nc1020mode) + 4915200*(nc2000mode) + 4915200*2*nc3000mode;
    CYCLES_SECOND *= oc_factor;
    CYCLES_MS = CYCLES_SECOND / 1000;
    printf("cycles per second is %d\n",CYCLES_SECOND);
    
    // below are not used in new cpu loop,
    // but they are kept for old cpu loop for compare
    LEGACY_CYCLES_UNKNOWN_TIMER = CYCLES_SECOND / 2;
    LEGACY_CYCLES_TIMEBASE = CYCLES_SECOND / 250;


    /*
    ===================
    rom related
    ===================
    */
    num_nor_pages =0x10+uint32_t(nc1020mode&&nc1020tw_mode)*0x10+uint32_t(nc3000mode)*0x10;

    //this is the nand pages of 528byte each
    num_nand_pages = 0+ uint32_t(nc2000mode)*65536  + uint32_t(nc3000mode)*65536*2;

    num_rom_pages = 0x300;
    ROM_SIZE = 0x8000 * num_rom_pages;
    NOR_SIZE = 0x8000 * num_nor_pages;

    /*
    ===================
    display related
    ===================
    */
    total_size=pixel_size+gap_size;
    logical_w = (SCREEN_WIDTH + LEFT_GAP + RIGHT_GAP - 1) * total_size + LEFT_GAP_EXTRA + RIGHT_GAP_EXTRA + LCD_BORDER * 2;
    logical_h = SCREEN_HEIGHT * total_size + LCD_BORDER * 2;

}

void ProcessBinaryRev(uint8_t* dest, uint8_t* src, uint32_t size){
	uint32_t offset = 0;
    while (offset < size) {
        memcpy(dest + offset + 0x4000, src + offset, 0x4000);
        memcpy(dest + offset, src + offset + 0x4000, 0x4000);
        offset += 0x8000;
    }
}

void ProcessBinaryLinear(uint8_t* dest, uint8_t* src, uint32_t size){
	uint32_t offset = 0;
    while (offset < size) {
        memcpy(dest + offset , src + offset, 0x4000);
        memcpy(dest + offset + 0x4000, src + offset + 0x4000, 0x4000);
        offset += 0x8000;
    }
}

//use vector<char> here, because some platform's string has issue in storing '\0' in the middle
void read_file(string name,vector<char> &v){
    FILE *f = fopen(name.c_str(), "rb");
    if(f==0) {
        printf("open file %s fail!\n",name.c_str());
        exit(-1);
    }
    fseek(f, 0, SEEK_END);
    int fsize = ftell(f);
    fseek(f, 0, SEEK_SET);  /* same as rewind(f); */
    v.resize(fsize);
    if(fsize > 0) fread(&v[0], fsize, 1, f);
    fclose(f);
}

int read_file_noexit(string name,vector<char> &v){
    FILE *f = fopen(name.c_str(), "rb");
    if(f==0) {
        return -1;
    }
    fseek(f, 0, SEEK_END);
    int fsize = ftell(f);
    fseek(f, 0, SEEK_SET);  /* same as rewind(f); */
    v.resize(fsize);
    if(fsize > 0) fread(&v[0], fsize, 1, f);
    fclose(f);
    return 0;
}

void spin_iterations(int iterations){
    volatile int dummy = 0;
    for (int i = 0; i < iterations; ++i) {
        dummy += i;
    }
}

static int hex_nibble(char c){
    if(c>='0'&&c<='9') return c-'0';
    if(c>='a'&&c<='f') return c-'a'+10;
    if(c>='A'&&c<='F') return c-'A'+10;
    return -1;
}

// Expand `{hex}` byte escapes (e.g. `{d3a6}` -> 0xD3 0xA6) for entering GBK/binary bytes in commands.
// Outside `{...}`, GBK/Big5 2-byte chars (lead byte >= 0x81) are copied as pairs so trail bytes
// 0x7B/0x7D are never mistaken for `{`/`}`.
// Rejects unmatched/nested braces, empty `{}`, odd hex lengths, non-hex characters, or `00` bytes.
bool expand_hex_escapes(const string &in, string &out, string &err){
    out.clear();
    out.reserve(in.size());
    for(size_t i=0;i<in.size();){
        if((unsigned char)in[i]>=0x81 && i+1<in.size()){
            out.push_back(in[i++]);
            out.push_back(in[i++]);
            continue;
        }
        if(in[i]=='}'){
            err="unmatched '}'";
            return false;
        }
        if(in[i]!='{'){
            out.push_back(in[i++]);
            continue;
        }
        size_t j=i+1;
        while(j<in.size() && in[j]!='}'){
            if(in[j]=='{'){
                err="nested or unmatched '{'";
                return false;
            }
            j++;
        }
        if(j>=in.size()){
            err="unmatched '{'";
            return false;
        }
        size_t hex_len=j-(i+1);
        if(hex_len==0 || (hex_len%2)!=0){
            err="invalid hex length in '{" + in.substr(i+1,hex_len) + "}'";
            return false;
        }
        for(size_t k=i+1;k<j;k+=2){
            int hi=hex_nibble(in[k]);
            int lo=hex_nibble(in[k+1]);
            if(hi<0 || lo<0){
                err="non-hex character in '{" + in.substr(i+1,hex_len) + "}'";
                return false;
            }
            uint8_t byte=(uint8_t)((hi<<4)|lo);
            if(byte==0){
                err="null byte (00) not allowed in '{" + in.substr(i+1,hex_len) + "}'";
                return false;
            }
            out.push_back((char)byte);
        }
        i=j+1;
    }
    return true;
}
