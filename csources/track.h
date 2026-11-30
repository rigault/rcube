#ifndef TRACK_H
#define TRACK_H
#include <stdbool.h>
#include <stddef.h>
#include <time.h>
bool trackInit(const char *directory, int interval);
void trackUpdate(time_t stamp, double lat, double lon, double cog, double sog);
void trackRequest(const char *action, const char *fileName, const char *newFileName, size_t from, char *out, size_t len);
void trackClose(void);
#endif
