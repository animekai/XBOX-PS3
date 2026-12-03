#!/bin/bash
# Descarga el log exclusivo de Yaba Saturn desde la PS3.
# Uso: tools/pull_log.sh [archivo_destino]
set -u
PS3_IP="192.168.100.82"
OUT="${1:-/tmp/opencode/sega_ps3.log}"
mkdir -p "$(dirname "$OUT")"
curl -s --ftp-pasv --connect-timeout 8 --max-time 60 \
     -o "$OUT" "ftp://${PS3_IP}:21/dev_hdd0/sega_ps3.log" || {
        echo "No se pudo descargar /dev_hdd0/sega_ps3.log" >&2
        exit 1
     }
echo "$OUT"
