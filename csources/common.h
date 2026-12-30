#pragma once
#include "r3types.h"

extern void   buildInitialOfShortNameList(const Zone *zone, char *str, size_t len);
extern bool   initContext (const char *parameterFileName, const char *pattern);
extern void   forbidToJson (char *res, size_t maxLen);
extern bool   decodeFormReq (const char *req, ClientRequest *clientReq);
extern void   infoCoordToJson (double lat, double lon, ClientRequest *clientReq, char *res, size_t maxLen);
extern bool   updateWindGrib (ClientRequest *clientReq, char *checkMessage, size_t maxLen);
extern bool   updateCurrentGrib (ClientRequest *clientReq, char *checkMessage, size_t maxLen);
extern bool   checkParamAndUpdate (ClientRequest *clientReq, char *checkMessage, size_t maxLen);
extern char   *routeToJson (SailRoute *route, bool isoc, char *res, size_t maxLen);
extern char   *nearestPortToStrJson (double lat, double lon, char *out, size_t maxLen);
extern char   *listDirToStrJson (char *root, const char *dir, bool onlyFirst, bool sortByName, const char *pattern, const char **filter, char *out, size_t maxLen);
extern void   handleFeedbackRequest (const char *fileName, const char *date, const char *clientIPAddress, const char *string);

extern ClientRequest clientReq;
extern const char *filter[];

/* Shared actions, independent of HTTP. Errors are returned as JSON when possible. */
typedef enum { COMMON_UNHANDLED, COMMON_REPLY, COMMON_NO_REPLY } CommonRequestResult;
extern bool validateClientRequest(const ClientRequest *req);
extern char *jsonEscapeStrdup(const char *s); // free() by caller
extern bool errorToJson(char *out, size_t maxLen, const char *message);
extern CommonRequestResult commonRequest(ClientRequest *req, char *out, size_t maxLen);
extern float *buildRequestedGribDump(ClientRequest *req, char *names, size_t namesLen,
                                    size_t *dataLen, char *out, size_t maxLen);
extern bool systemInfoToJson(const char *config, int port, const char *ip, const char *agent,
                            int level, bool trackActive, char *out, size_t maxLen);

/* CAPI lifecycle; only use after all engine calls have completed. */
extern bool initEmbeddedContext(const char *parameterFileName);
/* Search history is compact: no fixed-stride indexing of isocArray.
   Access only after routing; returned pointer invalidated by routing/release. */
extern const Pp *isochroneAt(int index);
extern size_t isochroneStorageBytes(void);
extern void releaseIsochrones(void);  // keep final track for GPX
extern void closeContext(void);       // engine-owned allocations and exposed state
extern bool loadRequestedWindGrib(ClientRequest *req, char *out, size_t maxLen);
