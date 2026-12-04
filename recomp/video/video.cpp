// Renderizador CPS2 (1944). Replica cps_state::screen_update_cps1 + cps2_state::render_layers /
// cps2_render_sprites de MAME 0.289. Comentarios citan la funcion de MAME de la que sale cada regla.
#include "video.h"
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
constexpr uint32_t GFX_SIZE = 0x1400000;
constexpr int VX0 = 64, VY0 = 16;   // area visible del bitmap de MAME: x 64..447, y 16..239

std::vector<uint8_t> P;              // 1 byte por pixel: P[g*8+i] = pixel i del grupo de 4 bytes g
uint32_t pens[0xC00];                // paleta de MAME (PALETTE BLACK al inicio)
uint16_t obj[0x1000];                // m_cps2_buffered_obj
uint16_t pri_ctrl;                   // m_pri_ctrl
const uint8_t* M;                    // mem durante el render
uint16_t bmp[VIDEO_W * VIDEO_H];     // indice de pen (como bitmap_ind16)
uint8_t prio[VIDEO_W * VIDEO_H];     // screen.priority()
uint8_t layer[VIDEO_W * VIDEO_H];

inline uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
// cps1_base(): direccion de un bloque dentro de gfxram a partir de un registro CPS-A
inline uint32_t cps_base(uint16_t reg, uint32_t boundary) { return (uint32_t(reg) * 256 & ~(boundary - 1)) & 0x3ffff; }
inline uint16_t gram16(uint32_t off) { off &= 0x3fffe; return off < 0x30000 ? rd16(M + 0x900000 + off) : 0; } // shortcut: fuera de 0x30000 MAME lee basura; aqui 0
inline uint16_t cpsa(int i) { return rd16(M + 0x804100 + 2 * i); }
inline uint16_t cpsb(int i) { return rd16(M + 0x804140 + 2 * i); }
inline uint16_t outr(int i) { return rd16(M + 0x400000 + 2 * i); }

void draw_tilemap(int t, uint8_t primask) {
    static const uint32_t base_reg[3] = {1, 2, 3};            // CPS1_SCROLLn_BASE
    const uint32_t base = cps_base(cpsa(base_reg[t]), 0x4000);
    const int ts = 8 << t, wmask = 64 * ts - 1;               // 512 / 1024 / 2048
    const int scrollx = cpsa(6 + 2 * t), scrolly = cpsa(7 + 2 * t);
    const uint16_t vctl = cpsa(0x11);
    const uint32_t other = cps_base(cpsa(4), 0x800);
    for (int y = 0; y < VIDEO_H; y++) {
        const int by = y + VY0, ty = (by + scrolly) & wmask, row = ty / ts;
        int sx = scrollx;
        if (t == 1 && (vctl & 1)) sx = scrollx + gram16(other + 2 * ((by + cpsa(0x10)) & 0x3ff)); // linescroll
        for (int x = 0; x < VIDEO_W; x++) {
            const int tx = (x + VX0 + sx) & wmask, col = tx / ts;
            uint32_t idx;                                    // tilemapN_scan
            if (t == 0) idx = (row & 0x1f) + ((col & 0x3f) << 5) + ((row & 0x20) << 6);
            else if (t == 1) idx = (row & 0x0f) + ((col & 0x3f) << 4) + ((row & 0x30) << 6);
            else idx = (row & 0x07) + ((col & 0x3f) << 3) + ((row & 0x38) << 6);
            const uint16_t code = gram16(base + idx * 4), attr = gram16(base + idx * 4 + 2);
            int px = tx & (ts - 1), py = ty & (ts - 1);
            if (attr & 0x20) px = ts - 1 - px;
            if (attr & 0x40) py = ts - 1 - py;
            uint8_t pen;                                     // get_tileN_info + gfxrom_bank_mapper(mapper_cps2)
            if (t == 0) pen = P[(0x20000u + code) * 128 + py * 16 + ((idx >> 5) & 1) * 8 + px];  // 8x8, mitad izq/der por columna
            else if (t == 1) pen = P[(0x10000u + code) * 256 + py * 16 + px];
            else pen = P[(0x4000u + (code & 0x3fff)) * 1024 + py * 32 + px];
            if (pen == 15) continue;                          // TILEMAP_DRAW_LAYER1: transmask bg 0x8000
            const int i = y * VIDEO_W + x;
            bmp[i] = uint16_t(((attr & 0x1f) + 0x20 * (t + 1)) * 16 + pen);
            prio[i] |= primask; layer[i] = uint8_t(t + 1);
        }
    }
}

// gfx_element::prio_transpen, gfx(2) = 16x16, pen 15 transparente
void draw_sprite(uint32_t code, int color, bool fx, bool fy, int sx, int sy, uint32_t pmask) {
    pmask |= 1u << 31;
    const uint8_t* src = &P[(code % (GFX_SIZE / 128)) * 256];
    for (int yy = 0; yy < 16; yy++) {
        const int y = sy + yy - VY0;
        if (y < 0 || y >= VIDEO_H) continue;
        for (int xx = 0; xx < 16; xx++) {
            const int x = sx + xx - VX0;
            if (x < 0 || x >= VIDEO_W) continue;
            const uint8_t pen = src[(fy ? 15 - yy : yy) * 16 + (fx ? 15 - xx : xx)];
            if (pen == 15) continue;
            const int i = y * VIDEO_W + x;
            if (!((1u << (prio[i] & 0x1f)) & pmask)) { bmp[i] = uint16_t(color * 16 + pen); layer[i] = 4; }
            prio[i] = 31;
        }
    }
}

void draw_sprites(const uint32_t* primasks) {
    int last = 0x1000 - 4;                                    // cps2_state::find_last_sprite
    for (int off = 0; off < 0x1000; off += 4)
        if (obj[off + 1] >= 0x8000 || obj[off + 3] >= 0xff00) { last = off - 4; break; }
    const int xoffs = 64 - outr(4), yoffs = 16 - outr(5);
    for (int i = last; i >= 0; i -= 4) {                      // cps2_render_sprites
        int x = obj[i], y = obj[i + 1];
        const int pri = (x >> 13) & 7;
        const uint32_t code = obj[i + 2] + ((y & 0x6000) << 3);
        const int colour = obj[i + 3], col = colour & 0x1f;
        const bool fx = colour & 0x20, fy = colour & 0x40;
        if (colour & 0x80) { x += outr(4); y += outr(5); }
        if (!(colour & 0xff00)) { draw_sprite(code, col, fx, fy, (x + xoffs) & 0x3ff, (y + yoffs) & 0x3ff, primasks[pri]); continue; }
        const int nx = ((colour >> 8) & 15) + 1, ny = ((colour >> 12) & 15) + 1;
        for (int nys = 0; nys < ny; nys++) {
            const int sy = (y + nys * 16 + yoffs) & 0x3ff;
            for (int nxs = 0; nxs < nx; nxs++) {
                const int sx = (x + nxs * 16 + xoffs) & 0x3ff;
                uint32_t c;
                const int ry = fy ? ny - 1 - nys : nys;
                if (fx) c = code + (nx - 1) - nxs + 0x10 * ry;
                else if (fy) c = code + nxs + 0x10 * ry;
                else c = (code & ~0xfu) + ((code + nxs) & 0xf) + 0x10 * nys;   // "pgear fix" de MAME
                draw_sprite(c, col, fx, fy, sx, sy, primasks[pri]);
            }
        }
    }
}
} // namespace

bool video_init(const char* gfx_path) {
    FILE* f = std::fopen(gfx_path, "rb");
    if (!f) return false;
    std::vector<uint8_t> raw(GFX_SIZE);
    const bool ok = std::fread(raw.data(), 1, GFX_SIZE, f) == GFX_SIZE;
    std::fclose(f);
    if (!ok) return false;
    P.resize(GFX_SIZE * 2);                                   // layout cps1: planos {24,16,8,0}, bit 7 = pixel 0
    for (uint32_t g = 0; g < GFX_SIZE / 4; g++)
        for (int i = 0; i < 8; i++) {
            const uint8_t* b = &raw[g * 4];
            const int s = 7 - i;
            P[g * 8 + i] = uint8_t((b[3] >> s & 1) << 3 | (b[2] >> s & 1) << 2 | (b[1] >> s & 1) << 1 | (b[0] >> s & 1));
        }
    std::memset(pens, 0, sizeof pens);
    for (uint32_t& p : pens) p = 0xff000000;
    return true;
}

void video_palette_latch(const uint8_t* mem) {               // cps1_build_palette
    const uint32_t base = cps_base(rd16(mem + 0x80410a), 0x400);
    const uint16_t ctrl = rd16(mem + 0x804170);
    uint32_t p = base;
    for (int page = 0; page < 6; page++) {
        if (ctrl >> page & 1) {
            for (int o = 0; o < 0x200; o++, p += 2) {
                const uint16_t c = rd16(mem + 0x900000 + (p & 0x3ffff));
                const int bright = 0x0f + ((c >> 12) << 1);
                const int r = ((c >> 8) & 15) * 0x11 * bright / 0x2d, g = ((c >> 4) & 15) * 0x11 * bright / 0x2d, b = (c & 15) * 0x11 * bright / 0x2d;
                pens[page * 0x200 + o] = 0xff000000u | r << 16 | g << 8 | b;
            }
        } else if (p != base) p += 0x400;
    }
}

namespace {
void render(uint32_t* out) {
    for (int i = 0; i < VIDEO_W * VIDEO_H; i++) { bmp[i] = 0xbff; prio[i] = 0; layer[i] = 0; }
    const uint16_t lc = cpsb(0x26 / 2), vctl = cpsa(0x11);
    // cps1_get_video_base: habilitacion de capas (layer_enable_mask CPS_B_21_DEF = 02,04,08)
    const bool en[4] = {false, (lc & 0x02) != 0, (lc & 0x04) && (vctl & 4), (lc & 0x08) && (vctl & 8)};
    int l[4] = {(lc >> 6) & 3, (lc >> 8) & 3, (lc >> 10) & 3, (lc >> 12) & 3};
    int lp[4];
    for (int i = 0; i < 4; i++) lp[i] = (pri_ctrl >> 4 * l[i]) & 15;
    if (l[0] == 0) { l[0] = l[1]; l[1] = 0; lp[0] = lp[1]; }   // cps2_state::render_layers
    if (l[1] == 0) { l[1] = l[2]; l[2] = 0; lp[1] = lp[2]; }
    if (l[2] == 0) { l[2] = l[3]; l[3] = 0; lp[2] = lp[3]; }
    uint32_t primasks[8], mask0 = 0xaa, mask1 = 0xcc;
    if (lp[0] > lp[1]) mask0 &= ~0x88;
    if (lp[0] > lp[2]) mask0 &= ~0xa0;
    if (lp[1] > lp[2]) mask1 &= ~0xc0;
    primasks[0] = 0xff;
    for (int i = 1; i < 8; i++) {
        if (i <= lp[0] && i <= lp[1] && i <= lp[2]) { primasks[i] = 0xfe; continue; }
        primasks[i] = 0;
        if (i <= lp[0]) primasks[i] |= mask0;
        if (i <= lp[1]) primasks[i] |= mask1;
        if (i <= lp[2]) primasks[i] |= 0xf0;
    }
    // shortcut: si tras el reacomodo queda l==0 MAME dibujaria sprites CPS1 (nunca pasa en 1944); aqui se omite
    for (int k = 0; k < 3; k++)
        if (l[k] && en[l[k]]) draw_tilemap(l[k] - 1, uint8_t(1 << k));
    draw_sprites(primasks);
    // shortcut: flip screen (VIDEOCONTROL bit 15) no implementado; 1944 escribe 0x000E
    for (int i = 0; i < VIDEO_W * VIDEO_H; i++) out[i] = pens[bmp[i] % 0xC00];
}

} // namespace

// MAME 0.289, screen_device::vblank_begin: primero frame_update() (dibuja con la lista OBJ y pri_ctrl
// latcheadas en el vblank ANTERIOR y con regs/gfxram actuales), despues los callbacks de vblank
// (cps2_objram_latch copia objram[banco] y output[PRI]). Verificado contra snapshots.
void video_vblank(const uint8_t* mem, uint32_t* out) {
    M = mem;
    if (out) render(out);
    pri_ctrl = rd16(mem + 0x400004);                          // cps2_objram_latch
    const uint8_t* src = mem + ((mem[0x8040e1] & 1) ? 0x708000 : 0x700000);   // cps2_objbase
    for (int i = 0; i < 0x1000; i++) obj[i] = rd16(src + 2 * i);
}

const uint8_t* video_debug_layer() { return layer; }
