#define SDL_MAIN_HANDLED
#include "sound.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <map>
extern "C" int stb_vorbis_decode_filename(const char* filename, int* channels, int* sample_rate, short** output);  // third_party/stb_vorbis.c (compilado como C)

namespace {
enum { MUSICA, EFECTO, BUCLE };
struct Sample { std::vector<int16_t> pcm; int type = EFECTO; int ls = -1, le = 0; };
struct Voice { Sample* s = 0; uint32_t cmd = 0; int64_t pos = 0; float gain = 1, dgain = 0; bool act = false; uint64_t t = 0; };
const int NV = 32, MAX_SAME = 4;
std::map<uint32_t, Sample> g_s;
Voice g_v[NV];
uint8_t g_latch[0x20];
uint64_t g_tick = 0;
int g_max = 0;
uint32_t g_ram = 0;
SDL_AudioDeviceID g_dev = 0;
bool g_sdl_own = false;
char g_ev[64] = "";

int nact() { int n = 0; for (auto& v : g_v) n += v.act; return n; }

Voice* alloc() {
  Voice* o = 0;
  for (auto& v : g_v) if (!v.act) return &v;
  for (auto& v : g_v) if (v.s->type != MUSICA && (!o || v.t < o->t)) o = &v;  // roba la mas antigua que no sea musica
  return o ? o : &g_v[0];
}

void trigger(uint32_t cmd, int param) {
  if (cmd == 0xFF05) { for (auto& v : g_v) v.act = false; snprintf(g_ev, 64, "FF05 stop"); return; }
  if (cmd == 0xFF07) {  // shortcut: duraciones del fundido supuestas (66=1 s, 12=2.5 s, 210=5 s); el LEEME solo dice rapido/medio/lento
    float sec = param == 66 ? 1.f : param == 12 ? 2.5f : param == 210 ? 5.f : 2.f;
    for (auto& v : g_v) if (v.act) v.dgain = -v.gain / (sec * 48000.f);
    snprintf(g_ev, 64, "FF07 fade %d", param); return;
  }
  auto it = g_s.find(cmd);
  if (it == g_s.end()) return;  // FF02, FF0F, FF0B, 0000... y todo lo desconocido
  Sample* s = &it->second;
  if (s->pcm.empty()) return;
  if (s->type == MUSICA) { for (auto& v : g_v) if (v.act && v.s->type == MUSICA) v.act = false; }
  else if (s->type == BUCLE) { for (auto& v : g_v) if (v.act && v.cmd == cmd && v.dgain == 0) return; }  // ya sonando: no reiniciar
  else {  // efecto: superposicion con tope por comando
    int n = 0; Voice* old = 0;
    for (auto& v : g_v) if (v.act && v.cmd == cmd) { n++; if (!old || v.t < old->t) old = &v; }
    if (n >= MAX_SAME) old->act = false;
  }
  Voice* v = alloc();
  *v = Voice(); v->s = s; v->cmd = cmd; v->act = true; v->t = ++g_tick;
  int n = nact(); if (n > g_max) g_max = n;
  snprintf(g_ev, 64, "%04X", cmd);
}

std::string slurp(const std::string& p) {
  std::string r; FILE* f = fopen(p.c_str(), "rb"); if (!f) return r;
  char b[65536]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) r.append(b, n);
  fclose(f); return r;
}
bool isk(const std::string& j, size_t p) {  // clave de comando: "XXXX": {
  if (p + 9 > j.size() || j.compare(p + 5, 4, "\": {") != 0) return false;
  for (int i = 1; i <= 4; i++) if (!isxdigit((unsigned char)j[p + i])) return false;
  return true;
}
std::string jstr(const std::string& b, const char* k) {
  size_t p = b.find(std::string("\"") + k + "\": \""); if (p == std::string::npos) return "";
  p += strlen(k) + 5; return b.substr(p, b.find('"', p) - p);
}
long jnum(const std::string& b, const char* k, long d) {
  size_t p = b.find(std::string("\"") + k + "\": "); if (p == std::string::npos) return d;
  return atol(b.c_str() + p + strlen(k) + 4);
}
}  // namespace

bool snd_load(const char* dir) {
  g_s.clear(); g_ram = 0; g_max = 0; for (auto& v : g_v) v = Voice(); memset(g_latch, 0, sizeof g_latch);
  std::string d = dir; if (!d.empty() && d.back() != '/' && d.back() != '\\') d += '/';
  std::string j = slurp(d + "sonido.json");
  if (j.empty()) { fprintf(stderr, "snd: no hay %ssonido.json\n", d.c_str()); return false; }
  std::vector<size_t> ks;
  for (size_t p = 0; p < j.size(); p++) if (j[p] == '"' && isk(j, p)) ks.push_back(p);
  for (size_t i = 0; i < ks.size(); i++) {
    std::string blk = j.substr(ks[i], (i + 1 < ks.size() ? ks[i + 1] : j.size()) - ks[i]);
    std::string file = jstr(blk, "archivo"); if (file.empty()) continue;  // controles: archivo null
    std::string tipo = jstr(blk, "tipo");
    Sample s; s.type = tipo == "musica" ? MUSICA : tipo == "efecto_bucle" ? BUCLE : EFECTO;
    int ch, sr; short* out;
    int n = stb_vorbis_decode_filename((d + file).c_str(), &ch, &sr, &out);
    if (n <= 0 || sr != 48000 || ch < 1 || ch > 2) { fprintf(stderr, "snd: %s no valido\n", file.c_str()); if (n > 0) free(out); continue; }
    s.pcm.resize((size_t)n * 2);
    for (int k = 0; k < n; k++) { s.pcm[2*k] = out[k*ch]; s.pcm[2*k+1] = out[k*ch + ch - 1]; }
    free(out);
    long le = jnum(blk, "loop_end_muestras", -1);
    if (le > 0 && le <= n) { s.le = (int)le; s.ls = (int)jnum(blk, "loop_start_muestras", 0); }
    else if (s.type == BUCLE) { s.le = n; s.ls = 0; }  // bucle sin datos: todo el OGG
    else s.le = n;
    g_ram += (uint32_t)(s.pcm.size() * 2);
    g_s[(uint32_t)strtoul(blk.substr(1, 4).c_str(), 0, 16)] = std::move(s);
  }
  return !g_s.empty();
}

void snd_render(int16_t* out, int frames) {
  static int32_t acc[2048 * 2];
  while (frames > 0) {
    int n = frames > 2048 ? 2048 : frames;
    memset(acc, 0, n * 8);
    for (auto& v : g_v) {
      if (!v.act) continue;
      const Sample& s = *v.s; int le = s.le;
      for (int i = 0; i < n; i++) {
        if (v.pos >= le) {
          if (s.ls < 0 || le <= s.ls) { v.act = false; break; }
          v.pos = s.ls + (v.pos - le) % (le - s.ls);
        }
        float g = v.gain; v.gain += v.dgain;
        if (v.gain <= 0 && v.dgain < 0) { v.act = false; break; }
        acc[2*i] += (int32_t)(s.pcm[2*v.pos] * g); acc[2*i+1] += (int32_t)(s.pcm[2*v.pos+1] * g);
        v.pos++;
      }
    }
    for (int i = 0; i < n * 2; i++) out[i] = (int16_t)(acc[i] > 32767 ? 32767 : acc[i] < -32768 ? -32768 : acc[i]);
    out += n * 2; frames -= n;
  }
}

static void SDLCALL cb(void*, Uint8* st, int len) { snd_render((int16_t*)st, len / 4); }

bool snd_init(const char* dir) {
  if (!snd_load(dir)) return false;
  if (!SDL_WasInit(SDL_INIT_AUDIO)) { if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return false; g_sdl_own = true; }
  SDL_AudioSpec w = {}, h; w.freq = 48000; w.format = AUDIO_S16SYS; w.channels = 2; w.samples = 1024; w.callback = cb;
  g_dev = SDL_OpenAudioDevice(0, 0, &w, &h, 0);  // allowed_changes=0: SDL convierte si el dispositivo es distinto
  if (!g_dev) { fprintf(stderr, "snd: %s\n", SDL_GetError()); return false; }
  SDL_PauseAudioDevice(g_dev, 0);
  return true;
}

void snd_write(uint32_t a, uint8_t val) {
  if (a < 0x618000 || a > 0x61801F || !(a & 1)) return;  // solo bytes impares de los slots de comando
  int x = (a - 0x618001) & 0x1E; g_latch[x] = val;
  if (x != 0x1E) return;  // 1E es la ultima del orden 06,08,00,02,04,0C,0E,10,16,18,12,14,1E
  if (g_dev) SDL_LockAudioDevice(g_dev);
  trigger(g_latch[0] << 8 | g_latch[2], g_latch[8]);
  if (g_dev) SDL_UnlockAudioDevice(g_dev);
}

void snd_shutdown() {
  if (g_dev) { SDL_CloseAudioDevice(g_dev); g_dev = 0; }
  if (g_sdl_own) { SDL_QuitSubSystem(SDL_INIT_AUDIO); g_sdl_own = false; }
  g_s.clear();
}
int snd_voices() { return nact(); }
int snd_max_voices() { return g_max; }
const char* snd_last_event() { return g_ev; }
uint32_t snd_ram_bytes() { return g_ram; }
