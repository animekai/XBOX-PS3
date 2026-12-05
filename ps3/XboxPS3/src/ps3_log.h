#ifndef XBOXPS3_PS3_LOG_H
#define XBOXPS3_PS3_LOG_H

#ifdef __cplusplus
extern "C" {
#endif

void ps3LogInit(const char *pkgFileName, const char *buildId);
void ps3Log(const char *fmt, ...);
void ps3SetStage(const char *stage);
void ps3HeartbeatStart(void);
void ps3HeartbeatStop(void);
void ps3LogFlush(void);

#ifdef __cplusplus
}
#endif

#endif
