# XboxPS3

> **Dashboard GCM/RSX interactivo para PlayStation 3** — Fase 0 del port de **xbased** (Xbox original) a PS3.

**TITLE_ID:** `XBOXPS300`  
**Versión actual:** `v0.1` (fase 0 — solo frontend)  
**Log exclusivo:** `/dev_hdd0/xboxps3.log`  
**Juegos:** `/dev_hdd0/ROMS/XBOX/` (ISO/XISO + carpetas con `default.xbe`)

---

## 🎯 Objetivo

Crear un emulador de la **Xbox original** (2001) en PlayStation 3 con HEN, usando el código base de **[xbased](https://github.com/crazyriddler/xbased)** (GPL-3.0).  
Este repositorio contiene **solo el frontend PS3** (Fase 0): dashboard interactivo, escaneo de juegos, telemetría completa y pipeline de compilación/despliegue.  
El núcleo de emulación (intérprete x86, GPU software NV2A, APU, kernel HLE) se implementará en fases posteriores.

---

## ✨ Estado actual (Fase 0 — completada)

| Componente | Estado |
|------------|--------|
| **RSX/GCM init + doble buffer 1280×720** | ✅ Funcionando |
| **Fuente bitmap 5×7 (big-endian OK)** | ✅ Funcionando |
| **Navegación por pestañas (L1/R1)** | ✅ Dashboard / Games / Memory / Settings / Online / About |
| **Escaneo recursivo `/dev_hdd0/ROMS/XBOX/`** | ✅ `.iso`, `.xiso`, carpetas con `default.xbe` |
| **Lista de juegos con detalle (nombre, tipo, tamaño, ruta)** | ✅ |
| **Settings con sub-pestañas Video/Audio/System/Interface** | ✅ Toggles VSYNC, FPS, Animación, Mute |
| **Pantalla Memory: Xbox RAM 64 MB / PS3 RAM 256 MB + almacenamiento** | ✅ |
| **Pantalla Online: preparada para Insignia / System Link** | ✅ |
| **Pantalla About: versión, build, créditos, hoja de ruta** | ✅ |
| **Logo Xbox latiendo (heartbeat visual 500 ms)** | ✅ |
| **Salida de emergencia START+SELECT en cualquier pantalla** | ✅ |
| **Telemetría completa en `/dev_hdd0/xboxps3.log`** | ✅ Rotación 3 generaciones, timestamps exactos, etapas, FPS |
| **PKG firmado (TITLE_ID `XBOXPS300`)** | ✅ |
| **Deploy automatizado: FTP → webMAN → verificación SFO → limpieza** | ✅ |

> **No hay emulación todavía.** La Fase 0 valida el pipeline PS3, la UI y la telemetría.  
> Al seleccionar un juego, el dashboard muestra "INTERFAZ SIN FUNCIONES EN FASE 0".

---

## 📦 Estructura del repositorio

```
├── core/                 # Núcleo portable (compilable en PC/PS3)
│   ├── cpu_interp.c/h    # Intérprete x86→PPU (MOV, PUSH/POP, CALL/RET, JMP/Jcc, ADD/SUB, etc.)
│   ├── vm_ps3.c/h        # VM 64 MB UMA, helpers LE, guest-to-host translation
│   ├── xbe_ps3.c/h       # Loader XBE 5 estrategias (directo, XISO std, extract-xiso, DVD offsets, full scan)
│   ├── xbox_core.c/h     # API portable: create/load/run_frame/framebuffer/input
│   └── kernel_ps3/       # Kernel HLE + 520 ordinals xboxkrnl desde Xenia
├── ps3/XboxPS3/          # Frontend PS3 (Fase 0)
│   ├── Makefile          # Build system (linka core/ + frontend)
│   ├── src/
│   │   ├── main.cpp      # Dashboard completo (RSX/GCM, input, UI, escaneo)
│   │   ├── ps3_log.cpp   # Telemetría: log rotativo, heartbeat 500 ms, etapas
│   │   └── ps3_log.h
│   ├── pkg/
│   │   ├── ICON0.PNG     # Icono Xbox (140×140)
│   │   └── PIC1.PNG      # Banner Xbox (1920×1080)
│   ├── tools/
│   │   └── deploy.sh     # FTP + webMAN install + verificación SFO + limpieza
│   └── AGENTS.md         # Reglas del proyecto (rutas, versionado, deploy, BE)
├── Makefile              # Build system raíz (opcional)
├── PORTING.md            # Análisis de viabilidad, fases, decisiones de arquitectura
└── README.md             # Este archivo
```

**Excluidos deliberadamente:** `out/`, `backups/`, `build/`, `*.o`, `.build_timestamp`, `EBOOT.BIN`, PKGs generados.

---

## 🛠️ Compilación

### Requisitos
- **PS3 toolchain** (GCC 13.2 `powerpc64-ps3-elf-*`) en `/usr/local/ps3dev`
- PSL1GHT + portlibs
- PS3 con HEN (Super Slim testeada) en IP `192.168.100.82`, FTP puerto 21, webMAN MOD 1.47.50+

### Variables de entorno
```bash
export PS3DEV=/usr/local/ps3dev
export PSL1GHT=/usr/local/ps3dev
export PORTLIBS=$PS3DEV/portlibs/ppu
export PATH=$PATH:$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin
```

### Compilar
```bash
cd ps3/XboxPS3
make -j$(nproc)     # ELF + SELF en out/
make pkg            # PKG firmado en out/ + copia en backups/
```

**Salida esperada:** `out/XboxPS3_v0.1_MMDD-HHMM.pkg`  
**TITLE en PARAM.SFO:** `XboxPS3 v0.1 (MMDD-HHMM)`  
**CONTENTID:** `UP0001-XBOXPS300_00-0000000000000000`

---

## 🎮 Uso en consola

1. **Copiar juegos** a `/dev_hdd0/ROMS/XBOX/`:
   - Imágenes `.iso` / `.xiso` (XISO recomendado: offset 0, lectura más rápida)
   - O carpetas con `default.xbe` dentro

2. **Instalar PKG** (método automático):
   ```bash
   tools/deploy.sh
   ```
   Sube por FTP, instala vía webMAN, verifica `PARAM.SFO` y borra el PKG de la consola.

   O manual:
   ```bash
   curl -T out/XboxPS3_v0.1_*.pkg "ftp://192.168.100.82:21/dev_hdd0/packages/"
   # Luego en navegador: http://192.168.100.82/install.ps3/dev_hdd0/packages/<pkg>
   ```

3. **Abrir "XboxPS3" desde el XMB**.

### Controles del dashboard
| Botón | Acción |
|-------|--------|
| **L1 / R1** | Cambiar pestaña (Dashboard ↔ Games ↔ Memory ↔ Settings ↔ Online ↔ About) |
| **↑ / ↓ / Analógico** | Navegar listas / opciones |
| **X (Cross)** | Confirmar / abrir ficha / toggle en Settings |
| **O (Circle)** | Volver / cerrar ficha |
| **△ (Triangle)** | Reescanear biblioteca (en Games) |
| **START + SELECT** | **Salida de emergencia** (cierra limpio desde cualquier pantalla) |

---

## 📊 Telemetría y logs

- **Archivo:** `/dev_hdd0/xboxps3.log` (exclusivo de este proyecto)
- **Rotación automática en deploy:** `.log` → `.bak` → `.bak.1` → `.bak.2`
- **Formato por línea:** `[YYYY-MM-DD HH:MM:SS.mmm] [STAGE] [TAG] mensaje`
- **Heartbeat:** hilo dedicado cada 500 ms → `[HEARTBEAT] stage=MAIN_LOOP`
- **Etapas:** `RSX_INIT`, `DATA_DIRS`, `ROM_SCAN`, `MAIN_LOOP`, `EXIT`
- **Eventos UI:** cambio de pestaña, selección, toggles, reescaneo, salida emergencia
- **Escaneo:** cuenta de títulos + lista de los 10 primeros (tipo, tamaño, ruta)
- **FPS real:** calculado cada segundo, visible en pantalla si `MOSTRAR FPS = ON`

---

## 🗺️ Hoja de ruta (Roadmap)

| Fase | Contenido | Estimación |
|------|-----------|------------|
| **0** | Frontend GCM, escaneo ROMs, telemetría, PKG/deploy | ✅ Completada |
| **1** | Intérprete x86-32, VM 64 MB, loader XBE, kernel HLE mínimo, boot a primer frame | 2–4 meses |
| **2** | GPU software NV2A (2D/3D simple), APU intérprete, input | 2–3 meses |
| **3** | JIT PPC, backend GCM, optimización, compatibilidad | 3–6 meses |
| **4** | Compatibilidad amplia / 3D complejo | 6–12+ meses (incierto) |

**Hito "2D jugable": ~6–12 meses.** **3D jugable: 12–24+ meses, sin garantía.**

Juegos objetivo para validación temprana:
1. **Tetris Worlds** — 2D, XBE pequeño, menú simple
2. **Atari Anthology** — colección 2D arcade
3. **Capcom Classics Collection Vol. 1** — variedad 2D

---

## 🏗️ Arquitectura técnica

- **Frontend:** RSX/GCM directo (sin SDL3, no existe en PS3), tipografía bitmap 5×7, 1280×720, doble buffer.
- **Big-Endian:** Cell PPU es BE; Xbox es LE. Todo acceso a datos huésped (XBE, XDVDFS, memoria, texturas) usa helpers explícitos `rd16le/rd32le/wr32le`. **Nunca `memcpy`+cast**.
- **Memoria:** PS3 = 256 MB XDR. Xbox = 64 MB unificados (UMA). Reservar bloque contiguo huésped una vez; traducir VA→host por offset.
- **Núcleo futuro:** API `xbox_core_create/load/run_frame/framebuffer/input`, portable (compilable en PC para test), sin headers PS3 salvo en `*_ps3.c`.
- **Sin BIOS:** xbased reimplementa kernel/MCPX; no pide BIOS, ni ROM MCPX, ni imagen HDD.

---

## 🙏 Créditos

| Componente | Autor / Fuente | Licencia |
|------------|----------------|----------|
| **xbased** (core de referencia, dashboard, kernel HLE, GPU, APU) | [crazyriddler/xbased](https://github.com/crazyriddler/xbased) | GPL-3.0 |
| **PSL1GHT / librsx / toolchain** | PS3 homebrew community | Varias (BSD/MIT/GPL) |
| **webMAN MOD** (instalación remota) | deank / aldostools | Propietario (uso personal) |

> Este proyecto es un **port por capas** de xbased a PS3.  
> El árbol `native/` de xbased (x86-64, Vulkan, SDL3, JIT) **no se compila en PS3** y se mantiene solo como referencia de comportamiento.

---

## ⚖️ Licencia

Este frontend PS3 se distribuye bajo **GPL-3.0** (heredado de xbased).  
Ver `COPYING` en la raíz de xbased para el texto completo.

**Uso personal únicamente.** Requiere imágenes de juegos propias (dumps de discos originales).  
No se incluyen BIOS, claves, ni material protegido.

---

## 📝 Notas para desarrolladores

- **Versión fija `v0.1`** — no subir a `v0.2` sin autorización explícita.
- **Nomenclatura PKG:** `XboxPS3_v0.1_MMDD-HHMM.pkg` (timestamp de compilación).
- **Trabajo autónomo:** tras editar `.cpp/.h`, compilar con `make pkg` y corregir errores sin pedir permiso.
- **Decisiones de arquitectura:** documentadas en `PORTING.md` y `AGENTS.md`.
- **Big-Endian first:** cualquier nuevo código que toque datos huésped debe usar helpers LE.

---

## 🔗 Enlaces

- **xbased (upstream):** https://github.com/crazyriddler/xbased
- **PSL1GHT:** https://github.com/ps3dev/PSL1GHT
- **webMAN MOD:** https://github.com/aldostools/webMAN-MOD

---

*Generado como parte de la Fase 0 — dashboard XboxPS3 v0.1 (2026-12-03)*