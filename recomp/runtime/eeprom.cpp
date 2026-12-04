#include "eeprom.h"
#include <cstdio>
#include <cstring>

namespace {
enum St { IN_RESET, WAIT_START, WAIT_CMD, READING, WAIT_DATA, WAIT_DONE };
enum Cmd { C_INVALID, C_READ, C_WRITE, C_ERASE, C_LOCK, C_UNLOCK, C_WRITEALL, C_ERASEALL };
enum { NW = 64, AB = 6, DB = 16 };

uint16_t data[NW];
St st = IN_RESET;
int cs = 0, clk = 0, di = 0;
bool locked = true;
int bits_accum = 0;
uint32_t cmd_addr_accum = 0, shift = 0;
Cmd cmd = C_INVALID;
unsigned address = 0;
uint64_t t_ns = 0, completion = 0, last_cs_rise = 0;
bool ext_time = false;

bool ready() { return !ext_time || t_ns >= completion; }

void set_state(St s) { st = s; }

// MAME: DO en WAIT_FOR_START_BIT = READY; en READING = bit 31 del shift; resto = 1 (pull-up)
int do_line() {
    if (st == WAIT_START) return ready();
    if (st == READING) return (shift >> 31) & 1;
    return 1;
}

void parse() {
    cmd = C_INVALID;
    address = cmd_addr_accum & ((1u << AB) - 1);
    switch (cmd_addr_accum >> AB) {
        case 0:
            switch (address >> (AB - 2)) {
                case 0: cmd = C_LOCK; break;
                case 1: cmd = C_WRITEALL; break;
                case 2: cmd = C_ERASEALL; break;
                case 3: cmd = C_UNLOCK; break;
            }
            address = 0; break;
        case 1: cmd = C_WRITE; break;
        case 2: cmd = C_READ; break;
        case 3: cmd = C_ERASE; break;
    }
}

void exec_cmd() {
    parse(); bits_accum = 0;
    switch (cmd) {
        case C_READ: shift = 0; set_state(READING); break;   // bit 0 "dummy" previo al primer reloj
        case C_WRITE: case C_WRITEALL: shift = 0; set_state(WAIT_DATA); break;
        case C_ERASE:
            if (locked) { set_state(IN_RESET); break; }
            data[address & (NW - 1)] = 0xFFFF; completion = t_ns + 1000000ull; set_state(WAIT_DONE); break;
        case C_LOCK: locked = true; set_state(IN_RESET); break;
        case C_UNLOCK: locked = false; set_state(IN_RESET); break;
        case C_ERASEALL:
            if (locked) { set_state(IN_RESET); break; }
            for (auto& w : data) w = 0xFFFF;
            completion = t_ns + 8000000ull; set_state(WAIT_DONE); break;
        default: set_state(IN_RESET); break;
    }
}

void exec_write() {
    if (locked) { set_state(IN_RESET); return; }
    if (cmd == C_WRITE) { data[address & (NW - 1)] = (uint16_t)shift; completion = t_ns + 1750000ull; }
    else { for (auto& w : data) w &= (uint16_t)shift; completion = t_ns + 8000000ull; }   // WRAL hace AND (MAME)
    set_state(WAIT_DONE);
}

enum Ev { CS_RISE, CS_FALL, CLK_RISE, CLK_FALL };

void event(Ev e) {
    switch (st) {
        case IN_RESET: if (e == CS_RISE) set_state(WAIT_START); break;
        case WAIT_START:
            if (e == CLK_RISE && di && ready() && t_ns > last_cs_rise) { cmd_addr_accum = bits_accum = 0; set_state(WAIT_CMD); }
            else if (e == CS_FALL) set_state(IN_RESET);
            break;
        case WAIT_CMD:
            if (e == CLK_RISE) { cmd_addr_accum = (cmd_addr_accum << 1) | di; if (++bits_accum == 2 + AB) exec_cmd(); }
            else if (e == CS_FALL) set_state(IN_RESET);
            break;
        case READING:
            if (e == CLK_RISE) {
                int bi = bits_accum++;
                // sin streaming: solo se carga la palabra en el primer reloj; despues entran 1s
                if (bi % DB == 0 && bi == 0) shift = (uint32_t)data[(address + bits_accum / DB) & (NW - 1)] << (32 - DB);
                else shift = (shift << 1) | 1;
            } else if (e == CS_FALL) set_state(IN_RESET);
            break;
        case WAIT_DATA:
            if (e == CLK_RISE) { shift = (shift << 1) | di; if (++bits_accum == DB) exec_write(); }
            else if (e == CS_FALL) set_state(IN_RESET);
            break;
        case WAIT_DONE: if (e == CS_FALL) set_state(IN_RESET); break;
    }
}

void w_di(int v) { di = v & 1; }
void w_clk(int v) { v &= 1; if (v == clk) return; clk = v; event(v ? CLK_RISE : CLK_FALL); }
void w_cs(int v) { v &= 1; if (v == cs) return; cs = v; if (v) last_cs_rise = t_ns; event(v ? CS_RISE : CS_FALL); }
}  // namespace

void eep_set_time_ns(uint64_t ns) { ext_time = true; t_ns = ns; }

void eep_load(const char* path) {
    for (auto& w : data) w = 0xFFFF;
    FILE* f = fopen(path, "rb"); if (!f) return;
    uint8_t b[NW * 2];
    if (fread(b, 1, sizeof b, f) == sizeof b) for (int i = 0; i < NW; i++) data[i] = b[2 * i] | (b[2 * i + 1] << 8);
    fclose(f);
}

bool eep_save(const char* path) {
    FILE* f = fopen(path, "wb"); if (!f) return false;
    uint8_t b[NW * 2];
    for (int i = 0; i < NW; i++) { b[2 * i] = data[i] & 255; b[2 * i + 1] = data[i] >> 8; }
    bool ok = fwrite(b, 1, sizeof b, f) == sizeof b;
    return fclose(f) == 0 && ok;
}

void eep_write_port(uint16_t v) {
    if (!ext_time) t_ns++;                 // sin reloj externo: tiempo estrictamente creciente
    w_di((v >> 12) & 1); w_clk((v >> 13) & 1); w_cs((v >> 14) & 1);
}

int eep_do() { return do_line(); }
uint16_t eep_peek(int p) { return data[p & (NW - 1)]; }
