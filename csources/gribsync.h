#ifndef GRIBSYNC_H
#define GRIBSYNC_H
#include <stddef.h>
void gribSyncRequest (const char *action, const char *model, char *out, size_t maxLen);
#endif
