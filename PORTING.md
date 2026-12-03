# XboxPS3 — análisis de viabilidad y plan de port

Base: **xbased** (https://github.com/crazyriddler/xbased), emulador de Xbox
original para Windows/Linux x86-64. Licencia GPL-3.0.

Este documento es la referencia técnica del port a PS3. Se actualiza al cerrar
cada hito.

---

## 1. Qué es xbased (lo que hay en `native/` y `hw/`)

| Subsistema | Dónde | Tamaño aprox. | Depende de |
|---|---|---|---|
| CPU huésped (x86-32) | `native/cpu/cpu_x86.cpp` | ~2.6k líneas | JIT x86-64, Zydis, memoria en VA 0 |
| Emulador de fallos x64 | `native/cpu/x64emu.cpp` | ~0.35k | re-ejecuta instrucciones x86-64 |
| Núcleo Xbox (kernel HLE) | `native/kernel/` | ~17.7k | JIT, hilos, memoria, SEH |
| VM / memoria | `native/core/vm*.c` | ~1k | `mmap` en dirección 0 |
| Dispositivos (NV2A, USB, XID, red) | `native/dev/` | ~19.3k | RSX/Vulkan para NV2A |
| GPU HLE (NV2A alto nivel) | `hw/xbox/hle/` | ~43k | **Vulkan 1.3**, glslang, SPIR-V |
| APU MCPX | `native/dev/apu/` | ~5k | recompilador x86-64 del DSP |
| Frontend / dashboard | `native/app/` | ~31k | SDL3, Vulkan, librashader |
| Red (Insignia/XLink/System Link) | `native/net/` | ~1.6k | libslirp, sockets |

Total del núcleo: **~90k líneas C/C++**. El frontend (dashboard) es otro
proyecto de ~31k líneas que asume SDL3 + Vulkan.

**Dato clave del README:** xbased no necesita BIOS, ni ROM MCPX, ni imagen de
disco duro: reimplementa el kernel de Xbox y renderiza NV2A en alto nivel.

---

## 2. Los cuatro bloqueos del port a PS3

### Bloqueo A — Ejecución del código x86-32 (el más grave)
xbased **traduce x86-32 a x86-64** y ejecuta el resultado en el host. La PS3 es
PowerPC64 (Cell PPE), así que ese JIT es inservible: no se puede ejecutar código
x86-64 generado.

Opciones:
1. **Intérprete x86-32 en C** (nuevo, ~5–10k líneas). Portable, correcto, pero
   lento: típicamente 20–100 ciclos host por instrucción huésped. El Xbox corre a
   733 MHz; el PPE a 3.2 GHz. En la práctica, un intérprete da **1–10 % de
   velocidad** en juegos 3D y quizá 10–30 % en juegos 2D muy simples.
2. **JIT x86-32 → PowerPC64** (nuevo, ~15–30k líneas). Es el único camino a
   velocidades jugables (30–70 % de un PC modesto). Es un proyecto comparable al
   backend TCG de QEMU: meses de trabajo y muchos casos límite.
3. Híbrido: intérprete primero + JIT por bloques calientes después.

**Decisión:** empezar por intérprete (fase 1) y añadir JIT PPC solo si la
compatibilidad 2D lo justifica (fase 3). No prometer velocidad completa.

### Bloqueo B — GPU: Vulkan → RSX/GCM
El HLE de NV2A está construido sobre **Vulkan 1.3** (dynamic rendering, bindless,
descriptor indexing, push descriptors, compute, shaders GLSL compilados con
glslang a SPIR-V). La PS3 **no tiene Vulkan**: tiene RSX con GCM/OpenGL ES 2.0
aproximado (shaders CG/binarios RSX, sin compute moderno).

Opciones:
1. **Rasterizador software** + shaders de vértice/píxel en CPU. Portable y
   depurable. El repo ya trae `nv2a_vsh_cpu` (emulador de vertex shader en CPU);
   faltaría el pixel shader. Lento, pero suficiente para 2D y 3D simple a baja
   resolución.
2. **Backend GCM**: traducir el estado NV2A a draws RSX, con shaders RSX
   generados/compilados. Mucho trabajo y muy acoplado al hardware.
3. Híbrido: software para compatibilidad, GCM para los draws caros.

**Decisión:** rasterizador software primero (fase 2), GCM después (fase 3).

### Bloqueo C — APU MCPX
El DSP del audio usa un **recompilador x86-64** (`dsp_rec.cpp`). Hay que usar el
intérprete del DSP (`dsp_cpu.c`) o escribir uno. El resto de la APU (resampler,
VP, mezcla) es C portable. La salida de audio en PS3 puede hacerse por
`audio`/`libaudio` de PSL1GHT o por PPU con doble buffer.

### Bloqueo D — Sistema operativo y endianness
- `mmap` en la dirección 0 (para que VA huésped == dirección host) **no existe**
  en PS3. Hay que traducir VA→host explícitamente en el intérprete.
- El JIT usa señales/ucontext para fallos de página y protección de memoria; PS3
  no ofrece ese modelo. El intérprete puede comprobar límites por software.
- SDL3 no existe en PS3: el frontend se reescribe en GCM (este repo).
- **Endianness:** el Xbox es little-endian; el PPE es big-endian. Cada acceso a
  memoria huésped (código, datos, XBE, XDVDFS, texturas, audio) necesita
  byte-swap. Los helpers `hle_rd16/32` ya son endian-safe; `nc_rd32` no.

---

## 3. Conclusión de viabilidad

- **Port directo “recompilar xbased para PS3”: NO es viable.** El JIT x86-64 y
  Vulkan son el corazón del proyecto; ninguno existe en PS3.
- **Port por capas con intérprete + rasterizador software: viable pero largo.**
  Permite arrancar el kernel HLE, cargar un XBE y dibujar juegos 2D simples.
- **Velocidad:** no se debe prometer “Xbox a velocidad completa”. El objetivo
  realista es *compatibilidad de una selección de juegos 2D/simples*, con
  optimización posterior (JIT PPC, GCM, SPU) para acercarse a jugable.
- **Esfuerzo:** proyecto de varios meses, no de una sesión. La fase 0 (este
  repo) deja el pipeline PS3 funcionando y medible.

### Estimación (una persona, dedicación parcial)
| Fase | Contenido | Tiempo |
|---|---|---|
| 0 | Frontend GCM, inspector XBE/XISO, log, PKG, deploy | 1–2 semanas |
| 1 | Intérprete x86-32, VM, loader XBE, kernel HLE mínimo, boot hasta primer frame | 2–4 meses |
| 2 | GPU software (NV2A 2D/simple 3D), APU intérprete, input | 2–3 meses |
| 3 | JIT PPC, backend GCM, optimización, compatibilidad | 3–6 meses |
| 4 | Compatibilidad amplia / 3D | 6–12+ meses (incierto) |

**Hito “2D jugable”: ~6–12 meses.** **3D jugable: 12–24+ meses, sin garantía.**

---

## 4. Arquitectura del port

```
/mnt/f/XBOXPS3/
  native/  hw/        árbol original de xbased (referencia, no se compila en PS3)
  core/               núcleo portable nuevo para PS3
    xbox_core.c       API pública: create/load/run_frame/framebuffer/input
    cpu_interp.c      intérprete x86-32 (fase 1)
    vm_ps3.c          RAM huésped 64 MB + traducción VA→host
    xbe_ps3.c         loader XBE (fase 1)
    kernel_ps3/       kernel HLE adaptado (fase 1)
    gpu_sw/           rasterizador software NV2A (fase 2)
    apu_ps3/          APU/DSP intérprete (fase 2)
  ps3/                frontend PS3 (GCM, input, ROM scan, log)
  tools/deploy.sh     FTP + webMAN
```

Reglas de diseño:
- `core/` no incluye headers de PS3 salvo en `*_ps3.c`; así se puede probar en PC.
- Toda la memoria huésped se accede con `vm_read8/16/32` y `vm_write*` (LE).
- El frontend nunca bloquea: `xbox_core_run_frame()` tiene un presupuesto de ms.
- El log es la fuente de verdad para depurar: cada subsistema registra su estado.

---

## 5. Juegos recomendados para probar (de más fácil a más difícil)

Criterio: 2D, poca geometría, texturas pequeñas, sin red, sin HDD, XBE pequeño.
Siempre imágenes dump de discos propios.

1. **Tetris Worlds** — 2D, XBE pequeño, menu simple. Ideal para el primer boot.
2. **Atari Anthology** — colección 2D de arcade; muchos juegos simples en un XBE.
3. **Capcom Classics Collection Vol. 1** — colección 2D; buena variedad de pruebas.

Extra (no esperar jugable al principio): **Halo: Combat Evolved** como prueba de
estrés 3D, y **Midway Arcade Treasures** como otra colección 2D.

**Formato recomendado:** XISO/ISO con la partición de juego en offset 0
(extraído con `extract-xiso` o similar). xbased también acepta dumps completos
XGD1/2/3 (offsets `0x18300000`, `0x0FD90000`, `0x02080000`) y CHD
(`chdman createdvd`). En PS3 empezamos por **XISO**, que es el más rápido de leer.

**BIOS:** no hace falta. xbased reimplementa el kernel/MCPX; no pide BIOS, ni
ROM MCPX, ni imagen de HDD. Solo la imagen del juego.

Ubicación en la consola: `/dev_hdd0/ROMS/XBOX/`.

---

## 6. Estado y siguientes pasos

- [x] Fase 0: frontend GCM interactivo, scan de `/dev_hdd0/ROMS/XBOX`, log, PKG/deploy.
- [ ] Fase 1: intérprete x86-32 + VM + loader + kernel HLE mínimo.
- [ ] Fase 2: GPU software + APU.
- [ ] Fase 3: JIT PPC + GCM.
- [ ] Fase 4: compatibilidad.

### Fase 0 — decisiones tomadas

- **Base:** se partió de `SaturnPS3` (RSX/GCM ya funcionando en la consola) y se
  eliminó todo el núcleo Saturn: libretro, BIOS embebidas, audio, rthreads y el
  core Beetle. Solo quedan `src/main.cpp` (UI) y `src/ps3_log.cpp` (telemetría).
- **UI:** dashboard propio con pestañas **Dashboard / Games / Memory / Settings /
  Online / About**, tema verde Xbox, tipografía bitmap 5x7 y logo Xbox latiendo
  en la esquina inferior derecha (indicador de vida, en lugar del corazón).
- **Settings** con sub-pestañas Video / Audio / System / Interface, como xbased.
- **Navegación:** L1/R1 cambian pestaña, cruceta/analógico mueven la selección,
  X confirma, O vuelve. Sin funciones de emulación: los toasts lo indican.
- **Salida de emergencia:** START + SELECT en cualquier pantalla.
- **Escaneo:** `.iso`/`.xiso` y carpetas con `default.xbe`; se muestran nombre,
  tipo, tamaño y ruta en la ficha del juego.
- **Independencia:** `TITLE_ID` `XBOXPS300`; nunca toca `/dev_hdd0/game/SATURNPS0/`.

La fase 0 permite instalar el PKG, ver la interfaz en la PS3 y listar los juegos
de `/dev_hdd0/ROMS/XBOX/` con telemetría en `/dev_hdd0/xboxps3.log`. Es la base
de medición para las fases siguientes.
