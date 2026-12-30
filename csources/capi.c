#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <locale.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif

#include "glibwrapper.h"
#include "r3types.h"
#include "r3util.h"
#include "common.h"
#include "readgriball.h"
#define RCUBE_CAPI_NATIVE_REQUEST
#include "capi.h"

#define SYNOPSYS               "[form] [<parameter file>]"
#define BIG_BUFFER_SIZE        (300*MILLION)

char parameterFileName [MAX_SIZE_FILE_NAME];

static bool g_inited = false;
static uint64_t g_revision = 0;
static uint64_t g_activeRevision = 0;

typedef struct {
   locale_t locale;
   locale_t previous;
} CallLocale;

/* The engine formats numbers as JSON and expects decimal dots. Never change
   the iOS app's process locale; a Swift queue may execute on different threads. */
static bool beginLocale(CallLocale *state) {
   state->locale = newlocale(LC_ALL_MASK, "C", (locale_t)0);
   if (!state->locale) return false;
   state->previous = uselocale(state->locale);
   if (!state->previous) {
      freelocale(state->locale);
      return false;
   }
   return true;
}

static void endLocale(CallLocale *state) {
   uselocale(state->previous);
   freelocale(state->locale);
}

bool rcube_is_initialized(void) {
   return g_inited;
}

static void resetEngine(void) {
   g_activeRevision = 0;
   g_inited = false;
   closeContext();
}

void rcube_close(void) {
   resetEngine();
   parameterFileName[0] = '\0';
}

/* The previous context is not retained if the reload fails. */
static bool reloadEngine(void) {
   if (!parameterFileName[0]) return false;
   resetEngine();
   g_inited = initEmbeddedContext(parameterFileName);
   if (!g_inited) resetEngine();
   return g_inited;
}

bool rcube_reload(void) {
   CallLocale state;
   if (!beginLocale(&state)) return false;
   bool ok = reloadEngine();
   endLocale(&state);
   return ok;
}

/*! Initialize the offline engine. The same parameter path is idempotent. */
bool rcube_init(const char *paramRelOrAbs) {
   if (!paramRelOrAbs || !*paramRelOrAbs || strlen(paramRelOrAbs) >= sizeof parameterFileName)
      return false;
   if (g_inited) return strcmp(parameterFileName, paramRelOrAbs) == 0;
   CallLocale state;
   if (!beginLocale(&state)) return false;
   strlcpy(parameterFileName, paramRelOrAbs, sizeof parameterFileName);
   bool ok = reloadEngine();
   endLocale(&state);
   return ok;
}

/*! Native C callers must provide a complete decoded routing request. */
static bool computeFromReq(const ClientRequest *reqIn, char *outBuffer, size_t maxLen) {
   if (!reqIn || !outBuffer || !maxLen) return false;
   outBuffer[0] = '\0';
   if (!g_inited) return errorToJson(outBuffer, maxLen, "Engine not initialized");
   if (!validateClientRequest(reqIn) || reqIn->type != REQ_ROUTING || !reqIn->hasBoat || reqIn->nWp < 1)
      return errorToJson(outBuffer, maxLen, "Invalid routing request");
   if (reqIn->VR) return errorToJson(outBuffer, maxLen, "VR not supported by C API");
   ClientRequest req = *reqIn;
   bool ok = commonRequest(&req, outBuffer, maxLen) == COMMON_REPLY;
   // The engine no longer needs its isochrones after serializing the result.
   // Preserve the smaller final route for the GPX API.
   releaseIsochrones();
   return ok;
}

/* Check loaded grid dimensions before calculating offsets and output sizes. */
static bool windDimensions(size_t *points, size_t *times) {
   if (!zone.wellDefined || !tGribData[WIND] ||
       zone.nbLat <= 0 || zone.nbLon <= 0 || !zone.nTimeStamp ||
       zone.nTimeStamp > MAX_N_TIME_STAMPS) return false;
   const size_t ny = (size_t)zone.nbLat, nx = (size_t)zone.nbLon;
   if (ny > SIZE_MAX / nx) return false;
   *points = ny * nx;
   *times = zone.nTimeStamp;
   return *points <= SIZE_MAX / sizeof(FlowP) / *times;
}

/*! Translate legacy GRIB export to a binary file in bounded chunks.
 * Same native float layout as the HTTP dump, without a full duplicate cube.
 */
static bool gribDump(ClientRequest *req, char *outBuffer, size_t maxLen) {
   char names[MAX_SIZE_NAME];
   char fileName[MAX_SIZE_FILE_NAME], filePath[MAX_SIZE_FILE_NAME];
   char temporary[MAX_SIZE_FILE_NAME];
   size_t points, times;
   if (!loadRequestedWindGrib(req, outBuffer, maxLen)) return outBuffer[0] != '\0';
   if (!windDimensions(&points, &times))
      return errorToJson(outBuffer, maxLen, "Invalid wind grid");
   if (req->onlyUV) strlcpy(names, "uv", sizeof names);
   else buildInitialOfShortNameList(&zone, names, sizeof names);
   const bool hasG = strchr(names, 'g') != NULL, hasW = strchr(names, 'w') != NULL;
   const size_t components = 2 + hasG + hasW;
   if (!strchr(names, 'u') || !strchr(names, 'v') ||
       points > SIZE_MAX / times / components / sizeof(float))
      return errorToJson(outBuffer, maxLen, "Invalid GRIB dump size");
   const size_t count = points * times * components;
   int n = snprintf(fileName, sizeof fileName, "gribdata_%s.bin", names);
   if (n < 0 || (size_t)n >= sizeof fileName ||
       !buildRootName(fileName, filePath, sizeof filePath))
      return errorToJson(outBuffer, maxLen, "Invalid GRIB dump path");
   n = snprintf(temporary, sizeof temporary, "%s.XXXXXX", filePath);
   if (n < 0 || (size_t)n >= sizeof temporary)
      return errorToJson(outBuffer, maxLen, "Invalid temporary dump path");
   // Build response before writing so a too-small reply buffer has no side effect.
   char *escaped = jsonEscapeStrdup(filePath);
   if (!escaped) return errorToJson(outBuffer, maxLen, "Cannot encode GRIB dump path");
   n = snprintf(outBuffer, maxLen, "{\"fileName\":\"%s\",\"shortnames\":\"%s\",\"length\":%zu}\n",
                escaped, names, count);
   free(escaped);
   if (n < 0 || (size_t)n >= maxLen)
      return errorToJson(outBuffer, maxLen, "Output buffer too small for GRIB dump response");
   const int fd = mkstemp(temporary);
   if (fd < 0) return errorToJson(outBuffer, maxLen, "Cannot create GRIB dump");
   FILE *f = fdopen(fd, "wb");
   if (!f) {
      close(fd);
      unlink(temporary);
      return errorToJson(outBuffer, maxLen, "Cannot open GRIB dump");
   }
   float chunk[4096];
   size_t used = 0;
   bool ok = true;
   for (size_t i = 0; i < points * times && ok; ++i) {
      const FlowP *v = &tGribData[WIND][i];
      chunk[used++] = v->u;
      chunk[used++] = v->v;
      if (hasG) chunk[used++] = v->g;
      if (hasW) chunk[used++] = v->w;
      if (used + components > sizeof chunk / sizeof chunk[0]) {
         ok = fwrite(chunk, sizeof(float), used, f) == used;
         used = 0;
      }
   }
   if (ok && used) ok = fwrite(chunk, sizeof(float), used, f) == used;
   if (fclose(f) != 0) ok = false;
   if (!ok || rename(temporary, filePath) != 0) {
      unlink(temporary);
      return errorToJson(outBuffer, maxLen, "Cannot write GRIB dump");
   }
   return true;
}

/*! New embedded display API, no temporary file or owned UV array. */
bool rcube_load_wind_grid(const char *formReq, RCubeWindGrid *grid,
                         char *errorBuffer, size_t errorCapacity) {
   g_activeRevision = 0;
   if (grid) memset(grid, 0, sizeof *grid);
   if (!errorBuffer || !errorCapacity) return false;
   errorBuffer[0] = '\0';
   if (!g_inited || !formReq || !grid) {
      errorToJson(errorBuffer, errorCapacity, "Engine not initialized or invalid arguments");
      return false;
   }
   CallLocale state;
   if (!beginLocale(&state)) {
      errorToJson(errorBuffer, errorCapacity, "Cannot set C thread locale");
      return false;
   }
   ClientRequest req;
   bool ok = false;
   size_t points, times;
   if (!decodeFormReq(formReq, &req) || req.type != REQ_GRIB_DUMP || req.VR)
      errorToJson(errorBuffer, errorCapacity, "Expected wind dump request (type=16, no VR)");
   else if (loadRequestedWindGrib(&req, errorBuffer, errorCapacity)) {
      if (!windDimensions(&points, &times) || points > SIZE_MAX / 2 / sizeof(float))
         errorToJson(errorBuffer, errorCapacity, "Invalid wind grid dimensions");
      else {
         g_revision = (g_revision == UINT64_MAX) ? 1 : g_revision + 1;
         g_activeRevision = g_revision;
         *grid = (RCubeWindGrid){
            .revision = g_activeRevision,
            .nLat = (size_t)zone.nbLat, .nLon = (size_t)zone.nbLon,
            .nTimes = times, .floatsPerSlice = 2 * points,
            .latMin = zone.latMin, .latMax = zone.latMax,
            .lonLeft = zone.lonLeft, .lonRight = zone.lonRight,
            .latStep = zone.latStep, .lonStep = zone.lonStep,
            .anteMeridian = zone.anteMeridian
         };
         ok = true;
      }
   }
   endLocale(&state);
   return ok;
}

static bool validRevision(uint64_t revision) {
   return g_inited && revision != 0 && revision == g_activeRevision;
}

bool rcube_wind_times(uint64_t revision, int64_t *epochs, size_t capacity) {
   size_t points, times;
   if (!validRevision(revision) || !epochs || !windDimensions(&points, &times) ||
       capacity < times) return false;
   const int64_t start = (int64_t)gribDateTimeToEpoch(zone.dataDate[0], zone.dataTime[0]);
   // Check every value before writing to the caller's array.
   for (size_t i = 0; i < times; ++i) {
      const int64_t step = (int64_t)zone.timeStamp[i];
      if (step < 0 || step > INT64_MAX / 3600 || start > INT64_MAX - step * 3600)
         return false;
   }
   for (size_t i = 0; i < times; ++i)
      epochs[i] = start + (int64_t)zone.timeStamp[i] * 3600;
   return true;
}

bool rcube_wind_uv_slice(uint64_t revision, size_t timeIndex,
                        float *uv, size_t capacity) {
   size_t points, times;
   if (!validRevision(revision) || !uv || !windDimensions(&points, &times) ||
       timeIndex >= times || points > SIZE_MAX / 2 / sizeof(float) ||
       capacity < 2 * points) return false;
   const FlowP *src = tGribData[WIND] + timeIndex * points;
   for (size_t i = 0; i < points; ++i) {
      uv[2*i] = src[i].u;
      uv[2*i+1] = src[i].v;
   }
   return true;
}

/*! Reply with text (JSON, GPX, or raw file), using the caller-owned buffer. */
static bool computeFromForm(const char *formReq, char *outBuffer, size_t maxLen) {
   ClientRequest req;
   if (!formReq || !outBuffer || !maxLen) return false;
   outBuffer[0] = '\0';
   if (!decodeFormReq(formReq, &req))
      return errorToJson(outBuffer, maxLen, "Bad request");
   if (!g_inited && req.type != REQ_TEST && req.type != REQ_INIT)
      return errorToJson(outBuffer, maxLen, "Engine not initialized");
   if (req.VR) return errorToJson(outBuffer, maxLen, "VR not supported by C API");
   if (req.type == REQ_ROUTING) return computeFromReq(&req, outBuffer, maxLen);
   // 'j' requires yq on the server; historically the C API returned plain parameters.
   if (req.type == REQ_PAR_RAW && req.model[0] == 'j') req.model[0] = '\0';
   CommonRequestResult result = commonRequest(&req, outBuffer, maxLen);
   if (result != COMMON_UNHANDLED) return result == COMMON_REPLY;
   switch (req.type) {
   case REQ_TEST:
      return systemInfoToJson(parameterFileName, 0, "Local", "C API", 0, false, outBuffer, maxLen);
   case REQ_DIR:
      listDirToStrJson(par.workingDir, req.dirName, req.onlyFirst, req.sortByName, req.model, filter, outBuffer, maxLen);
      break;
   case REQ_INIT:
      if (!parameterFileName[0]) return errorToJson(outBuffer, maxLen, "Call rcube_init first");
      if (!reloadEngine()) return errorToJson(outBuffer, maxLen, "Init failed");
      snprintf(outBuffer, maxLen, "{\"message\": \"Init done\"}\n");
      break;
   case REQ_FEEDBACK: {
      char date[MAX_SIZE_DATE];
      epochToStr(0, true, date, sizeof date);
      handleFeedbackRequest(par.feedbackFileName, date, "no ip", req.feedback);
      snprintf(outBuffer, maxLen, "{\"_Feedback\": \"OK\"}\n");
      break;
   }
   case REQ_GRIB_DUMP:
      return gribDump(&req, outBuffer, maxLen);
   default: {
      char message[MAX_SIZE_NAME];
      snprintf(message, sizeof message, "Unknown request type: %d", req.type);
      return errorToJson(outBuffer, maxLen, message);
   }
   }
   if (strlen(outBuffer) == maxLen - 1)
      return errorToJson(outBuffer, maxLen, "Output buffer too small");
   return true;
}

/* Keep public entry points compatible; restore thread locale after every call. */
bool computeRoutingJsonFromReq(const ClientRequest *reqIn, char *outBuffer, size_t maxLen) {
   g_activeRevision = 0;
   if (!outBuffer || !maxLen) return false;
   CallLocale state;
   if (!beginLocale(&state)) return errorToJson(outBuffer, maxLen, "Cannot set C thread locale");
   bool ok = computeFromReq(reqIn, outBuffer, maxLen);
   endLocale(&state);
   return ok;
}

bool computeRoutingJsonFromForm(const char *formReq, char *outBuffer, size_t maxLen) {
   g_activeRevision = 0;
   if (!outBuffer || !maxLen) return false;
   CallLocale state;
   if (!beginLocale(&state)) return errorToJson(outBuffer, maxLen, "Cannot set C thread locale");
   bool ok = computeFromForm(formReq, outBuffer, maxLen);
   endLocale(&state);
   return ok;
}

/* Define RCUBE_NO_MAIN when linking into an iOS application. */
#ifndef RCUBE_NO_MAIN
int main (int argc, char *argv[]) {
   char *bigBuffer = NULL;
   const double start = monotonic ();

   if (argc <= 1 || argc > 3) {
      fprintf (stderr, "Synopsys: %s %s\n", argv [0], SYNOPSYS);
      return EXIT_FAILURE;
   }
   
   if (!rcube_init (argc > 2 ? argv[2] : PARAMETERS_FILE))
      return EXIT_FAILURE;

   if ((bigBuffer =malloc (BIG_BUFFER_SIZE)) == NULL) {
      fprintf (stderr, "In main, Error: Malloc: %d,", BIG_BUFFER_SIZE);
      rcube_close();
      return EXIT_FAILURE;
   }

   const double elapsed = monotonic () - start; 
   printf ("✅ Loaded in...: %.2lf seconds.\n\n", elapsed);
   
   const char *reqStr = "type=1&boat=banane,41.244772222222224,-16.787108333333336;&initialAmure=1&waypoints=41.068888,-17;41.707594,-17.953125&model=GFS&timeStep=7200&polar=pol/class40-2021.json&wavePolar=wavepol/polwave.csv&forbid=false&isoc=false&withWaves=false&withCurrent=false&xWind=1&maxWind=100&penalty0=180&penalty1=180&penalty2=180&motorSpeed=0&threshold=0&dayEfficiency=1&nightEfficiency=1&cogStep=5&cogRange=90&algo=8&nSectors=720&constWindTws=0&constWindTwd=0&constWave=0&constCurrentS=0&constCurrentD=0";

   if (argv[1][0] == '-') {
      if (computeRoutingJsonFromForm(reqStr, bigBuffer, BIG_BUFFER_SIZE)) {
         printf("%s\n", bigBuffer);
      }
   }
   else {
      if (computeRoutingJsonFromForm(argv [1], bigBuffer, BIG_BUFFER_SIZE)) {
         printf("%s\n", bigBuffer);
      }
   }
   free (bigBuffer);
   rcube_close();
   return EXIT_SUCCESS;
}
#endif
