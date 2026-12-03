# Reglas y Contexto: XboxPS3 (frontend PS3 del port de xbased)

> Fuente de verdad del proyecto: `/mnt/f/XBOXPS3/AGENTS.md`.
> Este archivo describe solo el subproyecto `ps3/XboxPS3` (frontend GCM/RSX).

## 1. Entorno y Rutas (WSL + Disco F:)
- **Proyecto:** `/mnt/f/XBOXPS3/` (clon de https://github.com/crazyriddler/xbased, rama `master`).
- **Frontend PS3:** `/mnt/f/XBOXPS3/ps3/XboxPS3/` (este árbol). Solo `src/main.cpp` + `src/ps3_log.cpp`.
- **Toolchain PS3:** `/usr/local/ps3dev` (GCC 13.2 `powerpc64-ps3-elf-*`, PSL1GHT y portlibs).
  ```bash
  export PS3DEV=/usr/local/ps3dev
  export PSL1GHT=/usr/local/ps3dev
  export PORTLIBS=$PS3DEV/portlibs/ppu
  export PATH=$PATH:$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin
  ```
- **Carpeta de datos en PS3:** `/dev_hdd0/ROMS/XBOX/` para imágenes de juego.
  Saves/caché en `/dev_hdd0/xboxps3/`.
- **Log exclusivo del proyecto:** `/dev_hdd0/xboxps3.log`.
  **NUNCA** escribir ni rotar logs de otros proyectos (`openlara_ps3.log`, `pcfx4ps3.log`,
  `sega_ps3.log`, `opentesarena_ps3.log`).
- **Independencia:** este PKG es `XBOXPS300`. No debe tocar ni sobrescribir
  `/dev_hdd0/game/SATURNPS0/` (emulador Saturn instalado).

## 2. Reglas de Compilación, Versionado y Respaldo
- **Versión base actual:** `v0.1` (prohibido subir de versión sin autorización explícita).
- **Nomenclatura obligatoria de cada PKG:**
  - Formato: `XboxPS3_v0.1_MMDD-HHMM.pkg` (fecha y hora de compilación).
  - `TITLE` en `PARAM.SFO`: `XboxPS3 v0.1 (MMDD-HHMM)`.
  - `TITLE_ID` / `APPID`: `XBOXPS300` (9 caracteres).
  - `CONTENTID`: `UP0001-XBOXPS300_00-0000000000000000`.
- **Respaldo automático:** cada `.pkg` se copia a `backups/` antes de enviarlo.

## 3. Reglas de Código y Diagnóstico (C/C++ / PS3)
- **Logs obligatorios** en `/dev_hdd0/xboxps3.log`:
  - Timestamp exacto por línea (`%Y-%m-%d %H:%M:%S.%03d`, timebase PPU).
  - Nombre exacto del PKG en la primera línea (detectar log viejo).
  - Heartbeat cada 500 ms con pantalla/fase/estado.
  - Rotación en deploy: el log vigente pasa a `.bak` (y `.bak.1`, `.bak.2`).
- **Frontend RSX/GCM directo:** 1280x720, doble buffer, fuente bitmap 5x7, sin SDL3.
- **Sin core de emulación:** este árbol no contiene libretro, BIOS Saturn, audio ni
  el core Beetle. El frontend solo escanea `/dev_hdd0/ROMS/XBOX` y dibuja la UI.
- **Navegación:** L1/R1 cambian de pestaña; cruceta/analógico mueven la selección;
  **arriba/abajo** navegan; `X` (CROSS) confirma; `O` (CIRCLE) vuelve.
- **Salida de emergencia:** `START + SELECT` cierra el dashboard desde cualquier pantalla.
- **Big-Endian:** el Cell PPU es BE y el Xbox es **Little-Endian**. Cuando llegue el
  núcleo, toda lectura de datos huésped (XBE/XDVDFS, memoria, texturas) debe usar
  helpers explícitos (`rd16le`, `rd32le`, `wr32le`), nunca `memcpy`+cast.

## 4. Despliegue a PS3 (FTP + webMAN MOD)
- **Consola:** PS3 Super Slim con HEN en `192.168.100.82`, FTP puerto `21`.
- Flujo obligatorio tras `make pkg` (sin pedir permiso):
  1. Rotar `/dev_hdd0/xboxps3.log` → `.bak` → `.bak.1` → `.bak.2`.
  2. Subir el PKG a `/dev_hdd0/packages/` con `curl -T`.
  3. Instalar con webMAN MOD: `http://192.168.100.82/install.ps3/dev_hdd0/packages/<pkg>`.
  4. Confirmar que `PARAM.SFO` instalado en `/dev_hdd0/game/XBOXPS300/PARAM.SFO`
     contiene el sello `MMDD-HHMM` del build.
  5. Solo entonces borrar el PKG de `/dev_hdd0/packages/`.
  6. Si la instalación no se confirma, conservar el PKG y avisar.
- Atajo: `bash tools/deploy.sh [out/<pkg>]` hace los pasos 1-5.

## 5. Modo de Trabajo Autónomo
- Tras editar `.c`/`.cpp`/`.h`, compilar con `make pkg` y corregir errores sin pedir permiso.
- Bloques de código cortos (máx. 20 líneas) al explicar cambios.
- Tomar decisiones de arquitectura de forma autónoma; documentarlas en `PORTING.md`.

## 6. Estado del port
- **Fase actual:** 0 — interfaz interactiva sin funciones de emulación.
- Pantallas: Dashboard, Games, Memory, Settings (Video/Audio/System/Interface),
  Online, About. El logo Xbox late en la esquina inferior derecha como indicador de vida.
- El escaneo detecta `.iso`/`.xiso` y carpetas con `default.xbe` bajo `/dev_hdd0/ROMS/XBOX`.
- **Siguiente:** Fase 1 (intérprete x86, memoria huésped, GPU software).
- No borrar `native/` ni `hw/` del repo xbased: son la referencia de comportamiento.
