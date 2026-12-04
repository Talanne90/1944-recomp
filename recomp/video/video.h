// Renderizador de video CPS2 para 1944 (replica de MAME 0.289: cps1_v.cpp + cps2.cpp).
// mem = espacio 68000 plano de 16 MB, big-endian. Direcciones que se leen:
//   0x700000..0x701FFF  objram FISICA 1 (MAME objram[0])  \  ver LEEME.md: el runtime debe mapear
//   0x708000..0x709FFF  objram FISICA 2 (MAME objram[1])  /  la ventana de CPU 0x708000-0x70FFFF a objram[banco^1]
//   0x8040E1 bit0       banco objram (ultimo byte bajo escrito en 0x8040E0)
//   0x400000..0x40000B  regs "output" CPS2 (PRI en +4, XOFFS +8, YOFFS +0xA)
//   0x804100..0x80413F  CPS-A (espejos 0x800100.. deben guardarse aqui)
//   0x804140..0x80417F  CPS-B (layer control +0x26, palette control +0x30)
//   0x900000..0x92FFFF  gfxram
#pragma once
#include <cstdint>

constexpr int VIDEO_W = 384, VIDEO_H = 224;

// Carga la region gfx (0x1400000 bytes, salida de mkgfx.py). false si falla.
bool video_init(const char* gfx_path);
// Llamar DESPUES de cada escritura de la CPU al registro PALETTE_BASE de CPS-A (0x80410A o 0x80010A),
// con mem ya actualizada: copia gfxram -> paleta interna en ese instante (como MAME).
void video_palette_latch(const uint8_t* mem);
// Llamar UNA vez por cuadro al inicio de vblank (linea 240), ANTES de que corra la IRQ2.
// Hace lo mismo que MAME en ese instante y en este orden:
//   1) si out != nullptr dibuja 384*224 pixeles 0xAARRGGBB con regs CPS-A/B, output, gfxram ACTUALES de mem
//      y con la lista de sprites + prioridades OBJ latcheadas en el vblank ANTERIOR;
//   2) latchea objram[banco] y output[PRI] (0x400004) para el cuadro siguiente.
// out == nullptr: solo latchea (salto de cuadro).
void video_vblank(const uint8_t* mem, uint32_t* out);
// Depuracion/verificacion: capa que puso cada pixel del ultimo render (0=fondo, 1..3=SCROLL1..3, 4=sprite).
const uint8_t* video_debug_layer();
