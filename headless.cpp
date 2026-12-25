/* this file is AI written */
#include <SDL2/SDL.h>
#include <SDL_keycode.h>
#include <SDL_keyboard.h>
#include <iostream>
#include <fstream>
#include <sstream>
#include <vector>
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <cstdint>

#include "comm.h"
#include "nc2000.h"
#include "key_new.h"
#include "display.h"
#include "cmd.h"
#include "mem.h"
#include "cpu.h"
#include "headless.h"

using namespace std;

bool headless_mode = false;
string headless_script;
uint64_t headless_max_ms = 0;

namespace {

struct Ev {
    uint64_t ms = 0;
    string type;
    string arg1;
    string arg2;
    Ev() = default;
    Ev(uint64_t m, string t, string a1 = "", string a2 = "") : ms(m), type(t), arg1(a1), arg2(a2) {}
};

vector<Ev> parse_script() {
    vector<Ev> evs;
    if (headless_script.empty()) return evs;

    ifstream fin(headless_script);
    if (!fin.is_open()) {
        printf("headless: failed to open script file: %s\n", headless_script.c_str());
        return evs;
    }

    string line;
    uint64_t last_ms = 0;
    while (getline(fin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;

        // format: [+]ms:type[:arg1[:arg2]]
        size_t p1 = line.find(':');
        if (p1 == string::npos) continue;

        string ts = line.substr(0, p1);
        uint64_t ms = 0;
        if (!ts.empty() && ts[0] == '+') {
            ms = last_ms + stoull(ts.substr(1));
        } else {
            ms = stoull(ts);
        }
        last_ms = ms;
        string rest = line.substr(p1 + 1);

        size_t p2 = rest.find(':');
        string type, arg1, arg2;
        if (p2 == string::npos) {
            type = rest;
        } else {
            type = rest.substr(0, p2);
            string rest2 = rest.substr(p2 + 1);
            size_t p3 = rest2.find(':');
            if (p3 == string::npos) {
                arg1 = rest2;
            } else {
                arg1 = rest2.substr(0, p3);
                arg2 = rest2.substr(p3 + 1);
            }
        }

        if (type == "key") {
            if (arg2.empty()) {
                evs.push_back({ms, "key", arg1, "down"});
                evs.push_back({ms + 150, "key", arg1, "up"});
            } else {
                evs.push_back({ms, "key", arg1, arg2});
            }
        } else {
            evs.push_back({ms, type, arg1, arg2});
        }
    }

    stable_sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
        return a.ms < b.ms;
    });

    return evs;
}

void dump_lcd() {
    unsigned char &lcden = nc2k_states.lcden;
    unsigned char &lcdon = nc2k_states.lcdon;
    bool is_on = true;
    if (nc2000mode || nc1020mode) {
        if (nc2000mode) is_on = (lcden && lcdon);
        if (nc1020mode) is_on = lcdon;
        if (nc2k_states.ram_io[0x05] >> 5 == 7) {
            is_on = false;
        }
    }

    if (!is_on) {
        printf("[lcd off] PC=$%04X bs=%02X roabbs=%02X vol=%02X io05=%02X lcden=%d lcdon=%d\n",
            cpu->PC, nc2k_states.ram_io[0], nc2k_states.ram_io[0x0a], nc2k_states.ram_io[0x0d],
            nc2k_states.ram_io[0x05], (int)lcden, (int)lcdon);
        return;
    }

    if (!CopyLcdBuffer(lcd_buf)) {
        printf("[failed to copy lcd buffer]\n");
        return;
    }
    printf("CPU: PC=$%04X bs=%02X roabbs=%02X vol=%02X\n", cpu->PC, nc2k_states.ram_io[0], nc2k_states.ram_io[0x0a], nc2k_states.ram_io[0x0d]);

    for (int y = 0; y < SCREEN_HEIGHT; y += 2) {
        for (int x = 0; x < SCREEN_WIDTH; x++) {
            int off1 = y * (SCREEN_WIDTH / 8) + (x >> 3);
            int off2 = (y + 1) * (SCREEN_WIDTH / 8) + (x >> 3);
            int bit = 1 << (7 - (x & 7));
            bool u = (lcd_buf[off1] & bit) != 0;
            bool l = (lcd_buf[off2] & bit) != 0;
            if (u && l) {
                printf("█");
            } else if (u && !l) {
                printf("▀");
            } else if (!u && l) {
                printf("▄");
            } else {
                printf(" ");
            }
        }
        printf("\n");
    }
    printf("\n");
    fflush(stdout);
}

void shot_lcd(const string& filename) {
    if (!CopyLcdBuffer(lcd_buf)) {
        printf("shot_lcd: CopyLcdBuffer failed, lcdbuffaddr=%x mask=%x\n", nc2k_states.lcdbuffaddr, nc2k_states.lcdbuffaddrmask);
        return;
    }

    uint8_t header[54] = {
        'B', 'M',
        0x36, 0x96, 0x00, 0x00, // file size: 54 + 38400 = 38454
        0, 0, 0, 0,
        0x36, 0, 0, 0,          // data offset 54
        40, 0, 0, 0,            // header size 40
        (uint8_t)(SCREEN_WIDTH & 0xFF), (uint8_t)((SCREEN_WIDTH >> 8) & 0xFF), 0, 0,
        (uint8_t)(SCREEN_HEIGHT & 0xFF), (uint8_t)((SCREEN_HEIGHT >> 8) & 0xFF), 0, 0,
        1, 0,                   // planes
        24, 0,                  // bpp 24
        0, 0, 0, 0,             // compression 0
        0x00, 0x96, 0x00, 0x00, // image size 38400
        0x12, 0x0B, 0, 0,       // 2834 ppm
        0x12, 0x0B, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0
    };

    FILE* fp = fopen(filename.c_str(), "wb");
    if (!fp) return;

    fwrite(header, 1, 54, fp);

    // 24bpp BMP: bottom to top
    vector<uint8_t> row_buf(SCREEN_WIDTH * 3);
    for (int y = SCREEN_HEIGHT - 1; y >= 0; y--) {
        for (int x = 0; x < SCREEN_WIDTH; x++) {
            int off = y * (SCREEN_WIDTH / 8) + (x >> 3);
            int bit = 1 << (7 - (x & 7));
            uint8_t color = (lcd_buf[off] & bit) ? 0 : 255;
            row_buf[x * 3 + 0] = color; // B
            row_buf[x * 3 + 1] = color; // G
            row_buf[x * 3 + 2] = color; // R
        }
        fwrite(row_buf.data(), 1, row_buf.size(), fp);
    }
    fclose(fp);
}

} // namespace

void headless_main() {
    fast_forward = true;
    fast_forward_limit = 0;
    enable_auto_time_sync = false;
    sync_on_resume = false;

    vector<Ev> evs = parse_script();
    if (!headless_script.empty()) {
        printf("headless: loaded script <%s> (%zu events)\n", headless_script.c_str(), evs.size());
    } else {
        printf("headless: running without script (idle mode)\n");
    }

    LoadNC2k();

    if (headless_max_ms == 0) {
        headless_max_ms = 60000;
    }

    uint32_t step_ms = SLICE_INTERVAL;
    bool quit = false;
    size_t next_idx = 0;

    while (!quit) {
        uint64_t now_ms = nc2k_states.cycles / CYCLES_MS;
        if (headless_max_ms && now_ms >= headless_max_ms) {
            printf("[%llums] reached max time limit (%llums), exiting\n", (unsigned long long)now_ms, (unsigned long long)headless_max_ms);
            break;
        }
        if (!evs.empty() && next_idx >= evs.size() && now_ms > evs.back().ms + 3000) {
            printf("[%llums] all script events finished, auto-exiting\n", (unsigned long long)now_ms);
            break;
        }

        while (next_idx < evs.size() && evs[next_idx].ms <= now_ms) {
            auto& ev = evs[next_idx++];
            if (ev.type == "key") {
                SDL_Keycode sym = SDL_GetKeyFromName(ev.arg1.c_str());
                if (sym == SDLK_UNKNOWN) {
                    if (ev.arg1 == "enter" || ev.arg1 == "return") sym = SDLK_RETURN;
                    else if (ev.arg1 == "esc") sym = SDLK_ESCAPE;
                    else if (ev.arg1 == "space") sym = SDLK_SPACE;
                    else if (ev.arg1 == "left") sym = SDLK_LEFT;
                    else if (ev.arg1 == "right") sym = SDLK_RIGHT;
                    else if (ev.arg1 == "up") sym = SDLK_UP;
                    else if (ev.arg1 == "down") sym = SDLK_DOWN;
                }
                if (sym == SDLK_UNKNOWN) {
                    printf("headless: unknown key %s\n", ev.arg1.c_str());
                } else {
                    bool is_down = (ev.arg2 == "down");
                    printf("[%llums] %s %s\n", (unsigned long long)now_ms, ev.arg1.c_str(), ev.arg2.c_str());
                    handle_key_wayback(sym, is_down);
                }
            } else if (ev.type == "dump") {
                printf("[%llums] dump\n", (unsigned long long)now_ms);
                dump_lcd();
            } else if (ev.type == "cmd") {
                push_message(ev.arg1);
            } else if (ev.type == "mem") {
                uint32_t addr = 0, len = 0;
                string s = ev.arg1 + (ev.arg2.empty() ? "" : (":" + ev.arg2));
                sscanf(s.c_str(), "%x:%u", &addr, &len);
                printf("[%llums] mem %04x:", (unsigned long long)now_ms, addr);
                for (uint32_t i = 0; i < len; i++) {
                    printf(" %02x", Peek16(addr + i));
                }
                printf("\n");
                fflush(stdout);
            } else if (ev.type == "shot") {
                printf("[%llums] shot_lcd: %s\n", (unsigned long long)now_ms, ev.arg1.c_str());
                shot_lcd(ev.arg1);
            } else if (ev.type == "log") {
                debug_level = stoi(ev.arg1);
                if (debug_level > 0) enable_dyn_debug = true;
                else enable_dyn_debug = false;
            } else if (ev.type == "cpulog") {
                int n = max(0, stoi(ev.arg1));
                printf("[%llums] cpulog %d\n", (unsigned long long)now_ms, n);
                enable_dyn_debug_next_n = n;
            } else if (ev.type == "quit") {
                printf("[%llums] quit event, exiting\n", (unsigned long long)now_ms);
                quit = true;
                break;
            }
        }

        RunTimeSlice(step_ms);
    }
}
