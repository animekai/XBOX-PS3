#include "ps3_log.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/mutex.h>
#include <sys/systime.h>
#include <sys/thread.h>

#define PS3_NETLOG_TAG "XBOXPS3"
#include "ps3_netlog.h"

#ifndef PKG_FILE_NAME
#define PKG_FILE_NAME "XboxPS3_v0.1.pkg"
#endif
#ifndef PKG_BUILD_STAMP
#define PKG_BUILD_STAMP "v0.1 (dev)"
#endif

/* Log exclusivo de XboxPS3: NUNCA tocar los logs de OpenLara. */
static const char *const LOG_PATHS[] = {
    "/dev_hdd0/xboxps3.log"
};
#define LOG_COUNT (sizeof(LOG_PATHS) / sizeof(LOG_PATHS[0]))

static FILE *g_logs[LOG_COUNT];
static sys_mutex_t g_mutex;
static int g_mutexReady = 0;
static int g_running = 0;
static sys_ppu_thread_t g_heartbeatThread;
static char g_stage[64] = "BOOT";
static char g_pkgName[128] = PKG_FILE_NAME;

static void logTimestamp(char *out, size_t n) {
    u64 sec = 0, nsec = 0;
    sysGetCurrentTime(&sec, &nsec);
    time_t t = (time_t)sec;
    struct tm tmv;
    localtime_r(&t, &tmv);
    snprintf(out, n, "%04d-%02d-%02d %02d:%02d:%02d.%03d",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
             tmv.tm_hour, tmv.tm_min, tmv.tm_sec, (int)(nsec / 1000000ULL));
}

static int logsOpen(void) {
    for (unsigned i = 0; i < LOG_COUNT; i++)
        if (g_logs[i]) return 1;
    return 0;
}

static void logWrite(const char *line) {
    for (unsigned i = 0; i < LOG_COUNT; i++) {
        if (g_logs[i]) { fputs(line, g_logs[i]); fflush(g_logs[i]); }
    }
}

void ps3LogInit(const char *pkgFileName, const char *buildId) {
    if (pkgFileName) snprintf(g_pkgName, sizeof(g_pkgName), "%s", pkgFileName);
    sys_mutex_attr_t attr;
    memset(&attr, 0, sizeof(attr));
    attr.attr_protocol = SYS_MUTEX_PROTOCOL_PRIO_INHERIT;
    attr.attr_recursive = SYS_MUTEX_ATTR_RECURSIVE;
    attr.attr_pshared = SYS_MUTEX_ATTR_NOT_PSHARED;
    sysMutexCreate(&g_mutex, &attr);
    g_mutexReady = 1;

    for (unsigned i = 0; i < LOG_COUNT; i++)
        g_logs[i] = fopen(LOG_PATHS[i], "w");
    char line[768];
    char ts[48];
    if (logsOpen()) {
        logTimestamp(ts, sizeof(ts));
        snprintf(line, sizeof(line), "[%s] PKG EN EJECUCION: %s\n", ts, g_pkgName);
        logWrite(line);
        snprintf(line, sizeof(line), "[%s] BUILD: %s\n", ts, buildId ? buildId : PKG_BUILD_STAMP);
        logWrite(line);
    }
    ps3NetLogInit();
    ps3Log("INICIO - %s", buildId ? buildId : PKG_BUILD_STAMP);
}

void ps3Log(const char *fmt, ...) {
    if (!logsOpen()) return;
    if (g_mutexReady) sysMutexLock(g_mutex, 1000000ULL);
    char ts[48];
    char line[2048];
    int n;
    logTimestamp(ts, sizeof(ts));
    n = snprintf(line, sizeof(line), "[%s] [%s] ", ts, g_stage);
    if (n > 0 && (size_t)n < sizeof(line)) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(line + n, sizeof(line) - (size_t)n, fmt, ap);
        va_end(ap);
        size_t len = strlen(line);
        if (len + 2 <= sizeof(line)) {
            line[len++] = '\n';
            line[len] = '\0';
            logWrite(line);
            ps3NetLogf("%s", line);
        }
    }
    if (g_mutexReady) sysMutexUnlock(g_mutex);
}

void ps3SetStage(const char *stage) {
    if (!stage) return;
    if (g_mutexReady) sysMutexLock(g_mutex, 1000000ULL);
    snprintf(g_stage, sizeof(g_stage), "%s", stage);
    if (g_mutexReady) sysMutexUnlock(g_mutex);
}

static void heartbeatEntry(void *arg) {
    (void)arg;
    while (g_running) {
        sysUsleep(500000);
        if (!g_running) break;
        ps3Log("[HEARTBEAT] stage=%s", g_stage);
    }
    sysThreadExit(0);
}

void ps3HeartbeatStart(void) {
    g_running = 1;
    sysThreadCreate(&g_heartbeatThread, heartbeatEntry, NULL, 1000, 0x10000, 0,
                    (char *)"saturn_heartbeat");
}

void ps3HeartbeatStop(void) {
    g_running = 0;
}

void ps3LogFlush(void) {
    if (!logsOpen()) return;
    if (g_mutexReady) sysMutexLock(g_mutex, 1000000ULL);
    for (unsigned i = 0; i < LOG_COUNT; i++)
        if (g_logs[i]) fflush(g_logs[i]);
    if (g_mutexReady) sysMutexUnlock(g_mutex);
}
