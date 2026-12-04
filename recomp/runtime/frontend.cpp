#define SDL_MAIN_HANDLED
#include "frontend.h"
#include <SDL.h>
#include <cstdio>

namespace {
const int W = 384, H = 224;
const double HZ = 8e6 / (512.0 * 262.0);   // 59.637...

SDL_Window* win; SDL_Renderer* ren; SDL_Texture* tex;
SDL_GameController* pad[2];
bool vsync = false, quit = false, first = true;
double next_t;                              // en ticks de SDL_GetPerformanceCounter
uint16_t in0 = 0xFFFF, in1 = 0xFFFF, in2 = 0xFFFE;

// 1944 = cps2_2p2b: sin boton 3/4 de P1/P2 (MAME los deja siempre a 1) y sin P3/P4
const uint16_t IN0_UNUSED = 0xC0C0;

void abre_pads() {
    for (auto& c : pad) if (c && !SDL_GameControllerGetAttached(c)) { SDL_GameControllerClose(c); c = nullptr; }
    for (int j = 0, n = SDL_NumJoysticks(); j < n; j++) {
        if (!SDL_IsGameController(j)) {
            // mando sin mapa (genericos, PowerA de Switch...): mapa por posicion, layout DInput tipo Switch
            // shortcut: adivina el orden de botones; si sale cruzado, poner su linea en gamecontrollerdb.txt
            char g[33], m[256];
            SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(j), g, sizeof g);
            snprintf(m, sizeof m, "%s,Generico,a:b1,b:b2,x:b0,y:b3,leftshoulder:b4,rightshoulder:b5,lefttrigger:b6,righttrigger:b7,"
                     "back:b8,start:b9,leftstick:b10,rightstick:b11,guide:b12,dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,"
                     "leftx:a0,lefty:a1,rightx:a2,righty:a3", g);
            if (SDL_GameControllerAddMapping(m) < 0) continue;   // IsGameController sigue en 0 hasta el siguiente pump; Open ya funciona
            SDL_Log("mando sin mapa, uso generico: %s", SDL_JoystickNameForIndex(j));
        }
        SDL_GameController* c = SDL_GameControllerOpen(j);   // si ya estaba abierto devuelve la misma instancia
        if (!c || c == pad[0] || c == pad[1]) continue;
        if (!pad[0]) pad[0] = c; else if (!pad[1]) pad[1] = c;
    }
}

bool btn(SDL_GameController* c, SDL_GameControllerButton b) { return SDL_GameControllerGetButton(c, b) != 0; }
int axis(SDL_GameController* c, SDL_GameControllerAxis a) { return SDL_GameControllerGetAxis(c, a); }

void lee_entradas() {
    const Uint8* k = SDL_GetKeyboardState(nullptr);
    auto K = [&](SDL_Scancode s) { return k[s] != 0; };
    uint16_t a0 = 0, a2 = 0;   // bits PULSADOS (se invierten al final)
    // IN0: P1 en bits 0-7, P2 en 8-15: 0 der, 1 izq, 2 abajo, 3 arriba, 4-7 botones 1-4
    if (K(SDL_SCANCODE_RIGHT)) a0 |= 0x01;
    if (K(SDL_SCANCODE_LEFT)) a0 |= 0x02;
    if (K(SDL_SCANCODE_DOWN)) a0 |= 0x04;
    if (K(SDL_SCANCODE_UP)) a0 |= 0x08;
    if (K(SDL_SCANCODE_LCTRL)) a0 |= 0x10;
    if (K(SDL_SCANCODE_LALT)) a0 |= 0x20;
    if (K(SDL_SCANCODE_SPACE)) a0 |= 0x40;
    if (K(SDL_SCANCODE_LSHIFT)) a0 |= 0x80;
    if (K(SDL_SCANCODE_G)) a0 |= 0x0100;
    if (K(SDL_SCANCODE_D)) a0 |= 0x0200;
    if (K(SDL_SCANCODE_F)) a0 |= 0x0400;
    if (K(SDL_SCANCODE_R)) a0 |= 0x0800;
    if (K(SDL_SCANCODE_A)) a0 |= 0x1000;
    if (K(SDL_SCANCODE_S)) a0 |= 0x2000;
    if (K(SDL_SCANCODE_Q)) a0 |= 0x4000;
    if (K(SDL_SCANCODE_W)) a0 |= 0x8000;
    // IN2: 1 service(F2), 2 service1(9), 8 start1, 9 start2, 12 coin1, 13 coin2
    if (K(SDL_SCANCODE_F2)) a2 |= 0x0002;
    if (K(SDL_SCANCODE_9)) a2 |= 0x0004;
    if (K(SDL_SCANCODE_1)) a2 |= 0x0100;
    if (K(SDL_SCANCODE_2)) a2 |= 0x0200;
    if (K(SDL_SCANCODE_5)) a2 |= 0x1000;
    if (K(SDL_SCANCODE_6)) a2 |= 0x2000;
    // mandos: A=boton1, B/X=boton2, Y=boton3, LB=boton4, dpad o stick izq, Start=start, Back=moneda
    for (int p = 0; p < 2; p++) {
        SDL_GameController* c = pad[p];
        if (!c) continue;
        uint16_t m = 0;
        if (btn(c, SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || axis(c, SDL_CONTROLLER_AXIS_LEFTX) > 16000) m |= 0x01;
        if (btn(c, SDL_CONTROLLER_BUTTON_DPAD_LEFT) || axis(c, SDL_CONTROLLER_AXIS_LEFTX) < -16000) m |= 0x02;
        if (btn(c, SDL_CONTROLLER_BUTTON_DPAD_DOWN) || axis(c, SDL_CONTROLLER_AXIS_LEFTY) > 16000) m |= 0x04;
        if (btn(c, SDL_CONTROLLER_BUTTON_DPAD_UP) || axis(c, SDL_CONTROLLER_AXIS_LEFTY) < -16000) m |= 0x08;
        if (btn(c, SDL_CONTROLLER_BUTTON_A)) m |= 0x10;
        if (btn(c, SDL_CONTROLLER_BUTTON_B) || btn(c, SDL_CONTROLLER_BUTTON_X)) m |= 0x20;
        if (btn(c, SDL_CONTROLLER_BUTTON_Y)) m |= 0x40;
        if (btn(c, SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) m |= 0x80;
        a0 |= (uint16_t)(m << (p * 8));
        if (btn(c, SDL_CONTROLLER_BUTTON_START)) a2 |= 0x0100 << p;
        if (btn(c, SDL_CONTROLLER_BUTTON_BACK)) a2 |= 0x1000 << p;
    }
    in0 = (uint16_t)(~a0) | IN0_UNUSED;
    in1 = 0xFFFF;
    // bit0 (DO) lo pone la EEPROM; bits 3-7, START3/4, COIN3/4 sin uso => 1
    in2 = ((uint16_t)(~a2) & 0xFFFE) | 0x08F8 | 0xC000 | 0x0400;
}

void espera(double t) {                      // hasta el instante t (ticks)
    const double f = (double)SDL_GetPerformanceFrequency();
    for (;;) {
        double rem = (t - (double)SDL_GetPerformanceCounter()) / f;
        if (rem <= 0) return;
        if (rem > 0.002) SDL_Delay((Uint32)((rem - 0.0015) * 1000.0));   // sueno grueso, el resto en espera activa
    }
}
}  // namespace

void fe_set_vsync(bool on) { vsync = on; }

bool fe_init(int escala) {
    if (escala < 1) escala = 1;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");   // Nintendo por posicion: el boton de abajo dispara en todos los mandos
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) { SDL_Log("SDL_Init: %s", SDL_GetError()); return false; }
    win = SDL_CreateWindow("1944", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W * escala, H * escala, SDL_WINDOW_RESIZABLE);
    if (!win) { SDL_Log("ventana: %s", SDL_GetError()); return false; }
    ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | (vsync ? SDL_RENDERER_PRESENTVSYNC : 0));
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!ren) { SDL_Log("renderer: %s", SDL_GetError()); return false; }
    SDL_RenderSetLogicalSize(ren, W, H);
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, W, H);
    if (!tex) { SDL_Log("textura: %s", SDL_GetError()); return false; }
    SDL_GameControllerAddMappingsFromFile("gamecontrollerdb.txt");   // opcional, junto al exe
    abre_pads();
    quit = false; first = true;
    return true;
}

bool fe_frame(const uint32_t* fb) {
    if (fb) SDL_UpdateTexture(tex, nullptr, fb, W * 4);
    if (!vsync) {
        const double f = (double)SDL_GetPerformanceFrequency(), now = (double)SDL_GetPerformanceCounter();
        if (first) { next_t = now; first = false; }
        next_t += f / HZ;
        if (now - next_t > f * 0.1) next_t = now;      // atrasado >100 ms (pausa/arrastre de ventana): no recuperar a rafagas
        espera(next_t);
    }
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, tex, nullptr, nullptr);
    SDL_RenderPresent(ren);
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT) quit = true;
        else if (e.type == SDL_KEYDOWN && e.key.keysym.scancode == SDL_SCANCODE_ESCAPE) quit = true;
        else if (e.type == SDL_KEYDOWN && !e.key.repeat) {
            SDL_Scancode k = e.key.keysym.scancode;
            if (k == SDL_SCANCODE_F11 || (k == SDL_SCANCODE_RETURN && (e.key.keysym.mod & KMOD_ALT)))
                SDL_SetWindowFullscreen(win, (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP) ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
            else if (k == SDL_SCANCODE_F10) { static bool c43 = false; c43 = !c43; SDL_RenderSetLogicalSize(ren, c43 ? 1200 : W, c43 ? 900 : H); }   // 4:3: el logico 4:3 estira la textura
        }
        else if (e.type == SDL_CONTROLLERDEVICEADDED || e.type == SDL_CONTROLLERDEVICEREMOVED || e.type == SDL_JOYDEVICEADDED) abre_pads();
    }
    lee_entradas();
    return !quit;
}

uint16_t fe_in0() { return in0; }
uint16_t fe_in1() { return in1; }
uint16_t fe_in2_sin_eeprom() { return in2; }

void fe_shutdown() {
    for (auto& c : pad) { if (c) SDL_GameControllerClose(c); c = nullptr; }
    if (tex) SDL_DestroyTexture(tex);
    if (ren) SDL_DestroyRenderer(ren);
    if (win) SDL_DestroyWindow(win);
    tex = nullptr; ren = nullptr; win = nullptr;
    SDL_Quit();
}
