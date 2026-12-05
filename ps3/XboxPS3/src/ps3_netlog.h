/*
 * ps3_netlog.h - Log remoto por UDP para homebrew PS3 (PSL1GHT).
 *
 * Envia cada linea de log a un PC en la LAN, sin bloquear el juego:
 *   - Socket UDP no bloqueante (SO_NBIO): si el PC no esta, se pierde el
 *     paquete y el juego sigue igual.
 *   - Por defecto hace broadcast a 255.255.255.255:18194, asi no hay que
 *     fijar la IP del PC ni recompilar si cambia.
 *   - Si existe /dev_hdd0/ps3_netlog.cfg se usa esa IP/puerto (unicast).
 *
 * Uso minimo (una sola vez al arrancar):
 *
 *     #define PS3_NETLOG_TAG "OpenLara"
 *     #include "ps3_netlog.h"
 *
 *     ps3NetLogInit();                 // crea socket + netInitialize()
 *     ps3NetLogf("[BOOT] hola %d", 1); // envia una linea
 *     ps3NetLogShutdown();             // al salir
 *
 * En el PC:
 *     python3 pc/ps3_netlog_listen.py --port 18194
 *
 * Formato de /dev_hdd0/ps3_netlog.cfg (opcional):
 *     # IP del PC que escucha
 *     IP=192.0.2.10
 *     PORT=18194
 *   o simplemente:
 *     192.0.2.10:18194
 *
 * Compilar/enlazar: agregar -lnet a LIBS (y -lsysmodule si no estaba).
 */

#ifndef PS3_NETLOG_H
#define PS3_NETLOG_H

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <strings.h>

#include <net/net.h>
#include <netinet/in.h>
#include <arpa/inet.h>

/*
 * newlib oculta snprintf/vsnprintf cuando se compila con -std=c++11
 * (define __STRICT_ANSI__), pero las funciones SI existen en libc.
 * Las declaramos para poder usarlas sin cambiar el estandar del proyecto.
 */
#if defined(__STRICT_ANSI__)
#ifdef __cplusplus
extern "C" {
#endif
int snprintf(char *str, size_t size, const char *format, ...);
int vsnprintf(char *str, size_t size, const char *format, va_list ap);
#ifdef __cplusplus
}
#endif
#endif

#ifndef PS3_NETLOG_PORT
#define PS3_NETLOG_PORT 18194
#endif

/* 255.255.255.255 = broadcast: el PC escucha sin configurar IP. */
#ifndef PS3_NETLOG_IP
#define PS3_NETLOG_IP "255.255.255.255"
#endif

#ifndef PS3_NETLOG_CFG
#define PS3_NETLOG_CFG "/dev_hdd0/ps3_netlog.cfg"
#endif

#ifndef PS3_NETLOG_TAG
#define PS3_NETLOG_TAG "PS3"
#endif

/* UDP seguro por debajo del MTU; lineas mas largas se truncan. */
#ifndef PS3_NETLOG_MAXLINE
#define PS3_NETLOG_MAXLINE 1200
#endif

#ifdef __cplusplus
extern "C" {
#endif

static int g_ps3NetLogFd = -1;
static int g_ps3NetLogReady = 0;

static inline void ps3NetLogCopy(char *dst, size_t n, const char *src)
{
    size_t len;
    if (!dst || n == 0) return;
    if (!src) { dst[0] = 0; return; }
    len = strlen(src);
    if (len >= n) len = n - 1;
    memcpy(dst, src, len);
    dst[len] = 0;
}

static inline char *ps3NetLogTrim(char *s)
{
    char *end;
    while (*s == ' ' || *s == '\t') s++;
    end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' ||
                       end[-1] == '\r' || end[-1] == '\n')) {
        *--end = 0;
    }
    return s;
}

/* Lee IP/puerto opcionales del cfg. No falla si no existe. */
static inline void ps3NetLogReadCfg(char *ip, size_t ipSize, int *port)
{
    FILE *f;
    char line[192];
    int foundIp = 0;

    if (!ip || ipSize == 0 || !port) return;
    f = fopen(PS3_NETLOG_CFG, "r");
    if (!f) return;

    while (fgets(line, sizeof(line), f)) {
        char *p = ps3NetLogTrim(line);
        char *sep;

        if (*p == 0 || *p == '#') continue;

        sep = strchr(p, '=');
        if (sep) {
            *sep = 0;
            {
                char *key = ps3NetLogTrim(p);
                char *val = ps3NetLogTrim(sep + 1);

                if (strcasecmp(key, "IP") == 0 ||
                    strcasecmp(key, "HOST") == 0) {
                    char *colon = strrchr(val, ':');
                    if (colon) {
                        int pv = atoi(colon + 1);
                        if (pv > 0 && pv < 65536) { *port = pv; *colon = 0; }
                    }
                    ps3NetLogCopy(ip, ipSize, val);
                    foundIp = 1;
                } else if (strcasecmp(key, "PORT") == 0) {
                    int pv = atoi(val);
                    if (pv > 0 && pv < 65536) *port = pv;
                }
            }
        } else if (!foundIp) {
            /* Formato corto: "192.0.2.10" o "192.0.2.10:18194" */
            char *colon = strrchr(p, ':');
            if (colon) {
                int pv = atoi(colon + 1);
                if (pv > 0 && pv < 65536) { *port = pv; *colon = 0; }
            }
            ps3NetLogCopy(ip, ipSize, p);
            foundIp = 1;
        }
    }
    fclose(f);
}

/*
 * Inicializa el socket UDP. Es idempotente y nunca aborta el juego:
 * devuelve 1 si quedo listo, 0 si no hay red / fallo el socket.
 */
static inline int ps3NetLogInit(void)
{
    char ip[64];
    int port = PS3_NETLOG_PORT;
    int fd;
    int one = 1;
    struct sockaddr_in addr;

    if (g_ps3NetLogReady) return 1;

    ps3NetLogCopy(ip, sizeof(ip), PS3_NETLOG_IP);
    ps3NetLogReadCfg(ip, sizeof(ip), &port);

    /* PSL1GHT no inicializa la pila de red sola: hay que llamarla.
     * Si el juego ya la inicializo, el error se ignora. */
    (void)netInitialize();

    fd = netSocket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return 0;

    (void)netSetSockOpt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
    /* No bloqueante: un PC apagado nunca debe congelar la PS3. */
    (void)netSetSockOpt(fd, SOL_SOCKET, SO_NBIO, &one, sizeof(one));

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1) {
        netClose(fd);
        return 0;
    }

    if (netConnect(fd, (struct sockaddr *)&addr, (socklen_t)sizeof(addr)) < 0) {
        netClose(fd);
        return 0;
    }

    g_ps3NetLogFd = fd;
    g_ps3NetLogReady = 1;

    {
        char banner[160];
        snprintf(banner, sizeof(banner),
                 "[NETLOG] " PS3_NETLOG_TAG " -> %s:%d (udp)\n", ip, port);
        (void)netSend(fd, banner, (int)strlen(banner), 0);
    }

    return 1;
}

static inline void ps3NetLogShutdown(void)
{
    if (g_ps3NetLogFd >= 0) {
        netClose(g_ps3NetLogFd);
        g_ps3NetLogFd = -1;
    }
    g_ps3NetLogReady = 0;
}

/* Envia texto crudo (sin agregar nada). */
static inline void ps3NetLogRaw(const char *text)
{
    size_t len;
    if (!g_ps3NetLogReady || g_ps3NetLogFd < 0 || !text) return;
    len = strlen(text);
    if (len == 0) return;
    (void)netSend(g_ps3NetLogFd, text, (int)len, 0);
}

/* Envia una linea formateada; agrega '\n' si falta. */
static inline void ps3NetLogf(const char *fmt, ...)
{
    char buf[PS3_NETLOG_MAXLINE];
    va_list ap;
    int n;

    if (!g_ps3NetLogReady || g_ps3NetLogFd < 0 || !fmt) return;

    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n >= (int)sizeof(buf)) n = (int)sizeof(buf) - 1;

    if (n == 0 || buf[n - 1] != '\n') {
        if (n > (int)sizeof(buf) - 2) n = (int)sizeof(buf) - 2;
        buf[n++] = '\n';
        buf[n] = 0;
    }
    (void)netSend(g_ps3NetLogFd, buf, n, 0);
}

#ifdef __cplusplus
}
#endif

#endif /* PS3_NETLOG_H */
