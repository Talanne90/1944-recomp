// Sonido 1944: reproduce los OGG por comando en lugar de emular Z80/QSound. Ver LEEME_sonido.md
#pragma once
#include <stdint.h>
bool snd_init(const char* dir_ogg);          // carga sonido.json + OGG y abre SDL audio (48 kHz estereo s16)
void snd_write(uint32_t addr, uint8_t v);    // CADA escritura de byte del 68000 a 0x618000-0x619FFF (direccion completa)
void snd_shutdown();
// Extras para pruebas sin dispositivo de audio:
bool snd_load(const char* dir_ogg);          // solo carga (sin SDL)
void snd_render(int16_t* out, int frames);   // mezcla 'frames' muestras estereo (lo mismo que hace el callback)
int  snd_voices();                           // voces activas ahora
int  snd_max_voices();                       // maximo simultaneo desde snd_load/init
const char* snd_last_event();                // ultima orden interpretada (depuracion)
uint32_t snd_ram_bytes();                    // PCM en memoria (bytes)
