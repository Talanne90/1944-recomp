# Avisos de terceros

Este proyecto se distribuye bajo GPL-3.0. Incluye o deriva de los siguientes trabajos, cuyas licencias se respetan.

## MAME — BSD-3-Clause

Partes copiadas o derivadas de MAME (https://github.com/mamedev/mame):

- `tools/cps2dec.cpp`: núcleo copiado tal cual de `src/mame/capcom/cps2crypt.cpp` (descifrado CPS-2).
- `recomp/runtime/eeprom.cpp`, `eeprom.h`: port de `src/devices/machine/eepromser.cpp` y `eeprom.cpp` (93C46).
- `recomp/m68k_rt.h`: semántica de flags del 68000 tomada del núcleo m68000 de MAME.
- `recomp/ciclos/` (`ciclos68k.py`, `ciclos68k.h`, `irq_eff.json`): modelo de ciclos y de muestreo de interrupciones
  medido contra el núcleo m68000 de MAME 0.289.
- `recomp/video/`: datos del hardware CPS-1/CPS-2 (registros, mapas, prioridades, paleta) según el código de video
  cps1/cps2 de MAME (Paul Leaman et al.); el renderizador es propio.

```
Copyright (c) MAME contributors

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the
following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following
   disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following
   disclaimer in the documentation and/or other materials provided with the distribution.
3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote
   products derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

## Ciclos de DIVU/DIVS — J. Cwik

`recomp/ciclos/ciclos68k.h`: algoritmo de conteo de ciclos de DIVU/DIVS de Jorge Cwik ("68000 division timing").

## stb_vorbis — dominio público / MIT

`recomp/runtime/third_party/stb_vorbis.c`, de Sean Barrett (https://github.com/nothings/stb). Doble licencia:
dominio público o MIT, a elección.

## SDL2 — zlib

No se incluye en el repositorio; `fabricar.py` lo enlaza estáticamente. Simple DirectMedia Layer, Copyright (C)
1997-2024 Sam Lantinga, licencia zlib (https://www.libsdl.org/license.php).
