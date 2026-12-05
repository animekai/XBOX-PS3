#!/bin/bash
# Despliegue a PS3 HEN. Uso: PS3_IP=<ip> tools/deploy.sh [archivo.pkg]
set -u
PS3_IP="${PS3_IP:-}"
if [ -z "$PS3_IP" ]; then
    echo "Define la IP de la PS3: PS3_IP=<ip> tools/deploy.sh" >&2
    exit 1
fi
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PKG="${1:-$(ls -1t "$ROOT"/out/XboxPS3_v0.1_*.pkg 2>/dev/null | head -1)}"

if [ -z "$PKG" ] || [ ! -f "$PKG" ]; then
    echo "No se encontró PKG para desplegar." >&2
    exit 1
fi
NAME="$(basename "$PKG")"
# Rotación: el log vigente pasa a .bak antes de subir el PKG nuevo.
# Así se conserva la sesión anterior aunque el emulador viejo siga abierto:
# ese proceso seguirá escribiendo en el inode renombrado (.bak) y el nuevo
# creará un .log limpio al arrancar.
echo "Rotando logs en la PS3 (actual -> .bak -> .bak.1 -> .bak.2)..."
for log in /dev_hdd0/xboxps3.log; do
    url="ftp://${PS3_IP}:21$(dirname "$log")/"
    curl -s --ftp-pasv --connect-timeout 5 "$url" \
         -Q "DELE ${log}.bak.2" >/dev/null 2>&1 || true
    curl -s --ftp-pasv --connect-timeout 5 "$url" \
         -Q "RNFR ${log}.bak.1" -Q "RNTO ${log}.bak.2" >/dev/null 2>&1 || true
    curl -s --ftp-pasv --connect-timeout 5 "$url" \
         -Q "RNFR ${log}.bak" -Q "RNTO ${log}.bak.1" >/dev/null 2>&1 || true
    curl -s --ftp-pasv --connect-timeout 5 "$url" \
         -Q "RNFR ${log}" -Q "RNTO ${log}.bak" >/dev/null 2>&1 || true
done
echo "Subiendo $NAME..."
curl -s --ftp-pasv --connect-timeout 5 -T "$PKG" \
     "ftp://${PS3_IP}:21/dev_hdd0/packages/$NAME" || {
        echo "FTP no disponible; el PKG queda en $PKG" >&2
        exit 2
     }
echo "PKG subido: $NAME"

# Instalación automática vía webMAN MOD y limpieza del PKG en la consola.
STAMP="${NAME#XboxPS3_v0.1_}"
STAMP="${STAMP%.pkg}"
INSTALL_URL="http://${PS3_IP}/install.ps3/dev_hdd0/packages/${NAME}"
RESP="$(curl -s --connect-timeout 5 --max-time 180 "$INSTALL_URL" || true)"

# webMAN responde en cuanto empieza; esperamos a que el PARAM.SFO instalado
# contenga el sello del build antes de borrar el PKG.
INSTALLED=0
for i in $(seq 1 60); do
    if curl -s --connect-timeout 3 --max-time 10 \
        "http://${PS3_IP}/dev_hdd0/game/XBOXPS300/PARAM.SFO" \
        | grep -a -q "$STAMP"; then
        INSTALLED=1
        break
    fi
    sleep 3
done
if [ "$INSTALLED" -ne 1 ]; then
    echo "No se confirmó la instalación de $NAME; se conserva en /dev_hdd0/packages/" >&2
    printf '%s\n' "$RESP" >&2
    exit 4
fi
echo "Instalado vía webMAN: $NAME"

curl -s --ftp-pasv --connect-timeout 5 "ftp://${PS3_IP}:21/dev_hdd0/packages/" \
     -Q "DELE /dev_hdd0/packages/$NAME" >/dev/null 2>&1 || {
        echo "No se pudo borrar $NAME de /dev_hdd0/packages/" >&2
        exit 5
    }
echo "PKG borrado de la PS3: $NAME"
