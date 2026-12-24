#include <stdbool.h>
#include <stddef.h>
extern int gribget (const char *gribDir, const char *model, int maxStep, double topLat, double leftLon, double bottomLat, double rightLon,
             char *fileName, size_t fileNameLen, char *message, size_t maxLen);
