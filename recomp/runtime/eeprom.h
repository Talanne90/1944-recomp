// EEPROM serie 93C46 (16 bits, 64 palabras) de CPS2: port fiel de MAME
// (src/devices/machine/eepromser.cpp + eeprom.cpp, 93cxx, streaming DESACTIVADO).
// Ver LEEME_frontend.md.
#pragma once
#include <cstdint>

void eep_load(const char* path);   // 128 bytes (64 palabras little-endian, formato nvram de MAME). Si falta/corto: todo 0xFFFF
bool eep_save(const char* path);   // escribe 128 bytes; true si ok
void eep_write_port(uint16_t v);   // valor escrito en 0x804040: bit12=DI, bit13=CLK, bit14=CS (orden de aplicacion MAME: DI, CLK, CS)
int  eep_do();                     // bit para IN2 bit0 (0x804020): DO / READY-BUSY
// Reloj para emular "busy" tras WRITE/ERASE (1750us/1000us/8000us) y el filtro CLK-simultaneo-a-CS.
// Llamar antes de cada acceso a 0x804020/0x804040 con el tiempo emulado. Si nunca se llama:
// el chip nunca esta ocupado y el "tiempo" avanza 1 por escritura de puerto.
void eep_set_time_ns(uint64_t ns);
// Acceso directo (para tests)
uint16_t eep_peek(int palabra);
