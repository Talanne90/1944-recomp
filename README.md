# 1944: The Loop Master — port nativo por recompilación estática

Port nativo para PC de *1944: The Loop Master* (Capcom / Raizing, CPS-2, 2000). El programa 68000 del juego se
traduce a C por adelantado (`recomp/gen68k.py`) y corre sobre un runtime propio (memoria, interrupciones, video,
EEPROM). No hay emulador ni datos del juego en este repositorio.

**Verificado contra MAME 0.289 cuadro a cuadro:** RAM, registros, PC interrumpido y memoria de objetos idénticos en
más de 250 000 cuadros de partidas reales (partida completa de 148 061 cuadros, menú de servicio, región japonesa,
EEPROM guardada), con un modelo de ciclos exacto del 68000 (incluido el instante en que se muestrea cada interrupción).

> No afiliado ni respaldado por Capcom. "Capcom", "CPS-2" y "QSound" son marcas de sus dueños.
> **No se incluye ningún juego:** el port se fabrica en tu máquina con el set de ROM de una placa que poseas.

## Qué necesitas

- Tu set de MAME **`1944`** (Europe 000620) como `rom/1944.zip`. Solo esa revisión: el código se tradujo y verificó
  contra ella, y `fabricar.py` comprueba el CRC-32 de cada archivo.
- **Python 3** con **numpy** (`pip install numpy`).
- **g++ / gcc** de MinGW-w64 en el PATH (por ejemplo WinLibs o MSYS2).
- **SDL2 para MinGW:** descarga `SDL2-devel-2.30.12-mingw.zip` de
  https://github.com/libsdl-org/SDL/releases/tag/release-2.30.12 y descomprímelo en `third_party/`
  (debe quedar `third_party/SDL2-2.30.12/x86_64-w64-mingw32/`).

## Fabricar

```
python fabricar.py            (o doble clic en fabricar.bat)
```

1. Revisa el set (CRC-32).
2. Descifra el programa con la llave de **tu** set (el descifrador es el de MAME).
3. Arma los gráficos.
4. Comprueba que programa y gráficos son idénticos byte a byte a los de la versión verificada.
5. Traduce el 68000 a C (3 734 funciones) y compila. La compilación tarda unos 15 minutos, una sola vez.

Resultado: `juego/1944.exe` más los archivos que generó. La carpeta `obra/` se puede borrar.

## Jugar

`juego/1944.exe [escala]`. F11 o Alt+Enter: pantalla completa. F10: 4:3. F2: menú de servicio.
`region.txt` junto al exe (`JPN`, `USA`, `EUR`, `ASIA`, `HISPANIC`, `BRAZIL`) cambia la región.

**Sonido:** esta versión no trae sonido. El juego corre completo y en silencio.

## Cómo está hecho

| Pieza | Archivo |
|---|---|
| Recompilador 68000 → C | `recomp/gen68k.py`, `recomp/batch.py` |
| Funciones conocidas (solo direcciones) | `recomp/cobertura_1944.json`, `recomp/semillas_*.txt` |
| Modelo de ciclos exacto (MAME 0.289) | `recomp/ciclos/` |
| Intérprete de respaldo (código no traducido, exacto al ciclo) | `recomp/runtime/interp.inc`, `recomp/interp_cyc.py` |
| Runtime: memoria, E/S, IRQ, EEPROM 93C46, ventana | `recomp/runtime/` |
| Video CPS-2 | `recomp/video/` |
| Referencia cuadro a cuadro desde MAME | `recomp/ref_log.lua` |

Si el juego llega a una función que no se tradujo, el intérprete la ejecuta con la misma semántica y los mismos ciclos,
y anota su dirección en `faltantes.txt`.

## Licencia

GPL-3.0 (`LICENSE`). Partes derivadas de MAME (BSD-3-Clause) y otras dependencias: `THIRD_PARTY_NOTICES.md`.
Créditos: `CREDITS.md`.
