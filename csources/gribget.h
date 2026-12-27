#include <stdbool.h>
#include <stddef.h>
extern bool downloadFile (const char *url, const char *output);
extern void getRunDatetime (int mode, int delay, char *yyyy, char *mm, char *dd, char *hh);
extern int fetchNoaa (const char *gribDir, int maxStep, double topLat, double leftLon, double bottomLat, double rightLon,
                      char *outFileName, size_t fileNameLen, char *message, size_t maxLen);
extern int fetchEcmwf (const char *gribDir, int maxStep, double topLat, double leftLon, double bottomLat, double rightLon, 
                       char *outFileName, size_t fileNameLen, char *message, size_t maxLen);
extern int fetchArpege (const char *gribDir, int maxStep, double topLat, double leftLon, double bottomLat, double rightLon, 
                        char *outFileName, size_t fileNameLen, char *message, size_t maxLen);
extern int fetchArome (const char* gribDir, int maxStep, double topLat, double leftLon, double bottomLat, double rightLon, 
                       char *outFileName, size_t fileNameLen, char *message, size_t maxLen);
extern int gribget (const char *gribDir, const char *model, int maxStep, double topLat, double leftLon, double bottomLat, double rightLon,
                    char *fileName, size_t fileNameLen, char *message, size_t maxLen);

