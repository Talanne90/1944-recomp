// Frontend SDL2 para el port nativo de 1944 (CPS2): ventana, ritmo 59.637 Hz, entradas.
// Ver LEEME_frontend.md (tabla de bits y compilacion).
#pragma once
#include <cstdint>

bool fe_init(int escala);                 // ventana 384x224*escala, nearest, titulo "1944". false si falla SDL
void fe_set_vsync(bool on);               // llamar ANTES de fe_init. Con vsync ON no se aplica el ritmo propio (lo marca el monitor)
bool fe_frame(const uint32_t* fb);        // fb: 384x224 0xAARRGGBB (nullptr = repite el ultimo). Presenta, procesa eventos y
                                          // espera al instante exacto de cuadro (8e6/(512*262) Hz). false si el usuario cerro (o ESC)
uint16_t fe_in0();                        // 0x804000 (activo-bajo; reposo 0xFFFF)
uint16_t fe_in1();                        // 0x804010 (activo-bajo; reposo 0xFFFF)
uint16_t fe_in2_sin_eeprom();             // 0x804020 con bit0 = 0; el llamador hace  | eep_do()  (reposo 0xFFFE)
void fe_shutdown();
