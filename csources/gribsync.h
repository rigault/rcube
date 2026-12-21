#ifndef GRIBSYNC_H
#define GRIBSYNC_H
#include <stddef.h>
#include <stdbool.h>
extern void gribSyncRequest (const char *action, const char *model, char *out, size_t maxLen);
extern void gribGet (const char *action, const char *model, int n, double topLat, double leftLon, double bottomLat, double rightLon, char *out, size_t maxLen);
#endif
