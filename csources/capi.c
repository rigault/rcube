#include <stdbool.h>
#include <stdarg.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>
#include <inttypes.h>
#include <math.h>
#include "glibwrapper.h"
#include "r3types.h"
#include "r3util.h"
#include "engine.h"
#include "polar.h"
#include "grib.h"
#include "common.h"
#include "readgriball.h"

#define SYNOPSYS               "[form] [<parameter file>]"
#define BIG_BUFFER_SIZE        (300*MILLION)
#define GPX_ROUTE_FILE_NAME    "gpxroute-XXXXXX"

char parameterFileName [MAX_SIZE_FILE_NAME];

static bool g_inited = false;

/*! Initialize the offline engine. Calls must be serialized: the engine uses globals. */
bool rcube_init(const char *paramRelOrAbs) {
   if (!paramRelOrAbs || !*paramRelOrAbs || strlen(paramRelOrAbs) >= sizeof parameterFileName)
      return false;
   if (g_inited) return strcmp (parameterFileName, paramRelOrAbs) == 0;
   strlcpy (parameterFileName, paramRelOrAbs, sizeof parameterFileName);
   g_inited = initContext (parameterFileName, "");
   return g_inited;
}

/*! Escape a string for use inside JSON quotes (caller owns the buffer). */
static char *capiJsonEscape (const char *str) {
   size_t len = strlen (str);
   if (len > (SIZE_MAX - 1) / 6) return NULL;
   char *escaped = malloc (6 * len + 1);
   if (!escaped) return NULL;
   char *p = escaped;
   for (const unsigned char *s = (const unsigned char *)str; *s; ++s) {
      if (*s == '"' || *s == '\\') {
         *p++ = '\\'; *p++ = (char)*s;
      }
      else if (*s < 0x20) {
         snprintf (p, 7, "\\u%04x", (unsigned int)*s);
         p += 6;
      }
      else *p++ = (char)*s;
   }
   *p = '\0';
   return escaped;
}

/*! Return a JSON error; false means there was not enough space for a reply. */
static bool capiError (char *out, size_t maxLen, const char *message) {
   char *escaped = capiJsonEscape (message);
   int n = snprintf (out, maxLen, "{\"_Error\":\"%s\"}\n", escaped ? escaped : "Internal error");
   free (escaped);
   if (n < 0 || (size_t)n >= maxLen) {
      if (maxLen > 0) out[0] = '\0';
      return false;
   }
   return true;
}

/*! Direct callers (Swift/C) bypass decodeFormReq(); validate before using array indices. */
static bool validDirectRoutingReq (const ClientRequest *req) {
   if (req->type != REQ_ROUTING || !req->hasBoat ||
       req->nWp < 1 || req->nWp > MAX_N_WAY_POINT ||
       req->timeStep <= 0 || req->cogStep <= 0 || req->cogStep > 30 ||
       req->cogRange < 0 || req->cogRange > 180 ||
       req->nSectors <= 0 || req->nSectors > MAX_N_SECTORS ||
       req->penalty0 < 0 || req->penalty1 < 0 || req->penalty2 < 0) return false;
   if (!memchr (req->boat.name, '\0', sizeof req->boat.name) ||
       !memchr (req->model, '\0', sizeof req->model) ||
       !memchr (req->gribName, '\0', sizeof req->gribName) ||
       !memchr (req->currentGribName, '\0', sizeof req->currentGribName) ||
       !memchr (req->polarName, '\0', sizeof req->polarName) ||
       !memchr (req->wavePolName, '\0', sizeof req->wavePolName)) return false;
   if (!isfinite (req->boat.lat) || !isfinite (req->boat.lon) ||
       req->boat.lat < -90.0 || req->boat.lat > 90.0 ||
       req->boat.lon < -180.0 || req->boat.lon > 360.0) return false;
   for (int i = 0; i < req->nWp; ++i) {
      if (!isfinite (req->wp[i].lat) || !isfinite (req->wp[i].lon) ||
          req->wp[i].lat < -90.0 || req->wp[i].lat > 90.0 ||
          req->wp[i].lon < -180.0 || req->wp[i].lon > 360.0) return false;
   }
   const double values[] = {req->staminaVR, req->alphaVR, req->motorSpeed,
      req->threshold, req->nightEfficiency, req->dayEfficiency, req->xWind,
      req->maxWind, req->constWindTws, req->constWindTwd, req->constWave,
      req->constCurrentS, req->constCurrentD};
   for (size_t i = 0; i < sizeof values / sizeof values[0]; ++i) {
      if (!isfinite (values[i])) return false;
   }
   return true;
}

/*
 * Compute routing JSON from an already decoded ClientRequest.
 * Returns true if a JSON response (success or error) is written to outBuffer.
 */
bool computeRoutingJsonFromReq(const ClientRequest *reqIn, char *outBuffer, size_t maxLen) {
   char checkMessage [MAX_SIZE_TEXT];

   if (!reqIn || !outBuffer || maxLen == 0) return false;

   outBuffer[0] = '\0';
   if (!g_inited) return capiError (outBuffer, maxLen, "Engine not initialized");
   if (!validDirectRoutingReq (reqIn))
      return capiError (outBuffer, maxLen, "Invalid routing request");
   /* Work on a local copy first */
   ClientRequest req = *reqIn;

   if (!checkParamAndUpdate (&req, checkMessage, sizeof checkMessage)) {
      return capiError (outBuffer, maxLen, checkMessage);
   }

   /* routingLaunch() reads globals => copy local req into global */
   clientReq = req;

   routingLaunch ();

   if (route.ret == ROUTING_ERROR)
      return capiError (outBuffer, maxLen, "Routing failed");
   routeToJson (&route, clientReq.isoc, outBuffer, maxLen);
   return true;
}

/*! Current RSS in bytes on Linux; -1 when unavailable (including iOS). */
static int64_t memoryUsage (void) {
#ifdef __linux__
   FILE *fp = fopen ("/proc/self/status", "r");
   if (!fp) return -1;
   char line[256];
   int64_t mem = -1;
   while (fgets (line, sizeof line, fp)) {
      if (strncmp (line, "VmRSS:", 6) == 0) {
         if (sscanf (line + 6, "%" SCNd64, &mem) != 1) mem = -1;
         break;
      }
   }
   fclose (fp);
   if (mem < 0 || mem > INT64_MAX / 1024) return -1;
   return mem * 1024;
#else
   return -1;
#endif
}

/*! Provide system information, including numeric fields expected by the Web client. */
static bool testToJson (char *out, size_t maxLen) {
   const size_t windMem = sizeof (FlowP) * (zone.nTimeStamp + 1) * (size_t)zone.nbLat * (size_t)zone.nbLon;
   const size_t oldWindMem = sizeof (FlowP) * (zoneVRold.nTimeStamp + 1) * (size_t)zoneVRold.nbLat * (size_t)zoneVRold.nbLon;
   const size_t currentMem = sizeof (FlowP) * (currentZone.nTimeStamp + 1) * (size_t)currentZone.nbLat * (size_t)currentZone.nbLon;
   const char *strConf = fileExists (parameterFileName) ? "Exist" : "Unfound";
   char *conf = capiJsonEscape (parameterFileName);
   const int n = snprintf (out, maxLen,
      "{\n  \"Prog-version\": \"%s, %s, %s\",\n"
      "  \"Conf File\": \"%s: %s\",\n"
      "  \"Grib Reader\": \"%s\",\n"
      "  \"Memory for Grib Wind\": %zu,\n"
      "  \"Memory for GribVrOld\": %zu,\n"
      "  \"Memory for Grib Current\": %zu,\n"
      "  \"Sea mask resolution (arcmin)\": %.1f,\n"
      "  \"Sea mask bitmap bytes\": %zu,\n"
      "  \"Compilation-date\": \"%s\",\n"
      "  \"Memory usage in bytes\": %" PRId64 ",\n"
      "  \"API server port\": 0,\n"
      "  \"Authorization-Level\": 0,\n"
      "  \"Client IP Address\": \"Local\",\n"
      "  \"User Agent\": \"C API\"\n}\n",
      PROG_NAME, PROG_VERSION, PROG_AUTHOR, strConf, conf ? conf : "",
      gribReaderVersion (), windMem, oldWindMem, currentMem,
      tIsSea ? 60.0 / tIsSea->resolution : 0.0, tIsSea ? tIsSea->nBytes : (size_t) 0, __DATE__, memoryUsage ());
   free (conf);
   if (n < 0 || (size_t)n >= maxLen)
      return capiError (out, maxLen, "Output buffer too small for system information");
   return true;
}

/*! Resolve an optional model selection, keeping an explicit filename first. */
static bool selectRequestedGrib (ClientRequest *req, char *outBuffer, size_t maxLen) {
   if (req->gribName[0]) return true;
   if (!req->model[0]) {
      capiError (outBuffer, maxLen, "No Grib");
      return false;
   }
   char directory[MAX_SIZE_DIR_NAME];
   if (!buildRootName ("grib", directory, sizeof directory) ||
       !selectModelGrib (directory, req->model, req->mostComplete,
                         req->gribName, sizeof req->gribName)) {
      capiError (outBuffer, maxLen, req->mostComplete ?
          "No dated forecast grib with requested model" : "No Grib with requested model");
      return false;
   }
   return true;
}

/*! Translate a GRIB into a binary file containing the uv[gw] float array. */
static bool gribDump (ClientRequest *req, char *outBuffer, size_t maxLen) {
   char checkMessage[MAX_SIZE_TEXT] = "";
   char str[MAX_SIZE_NAME];
   char fileName[MAX_SIZE_FILE_NAME], filePath[MAX_SIZE_FILE_NAME];
   size_t dataLen = 0;
   if (!selectRequestedGrib (req, outBuffer, maxLen)) return outBuffer[0] != '\0';
   if (!updateWindGrib (req, checkMessage, sizeof checkMessage))
      return capiError (outBuffer, maxLen, checkMessage[0] ? checkMessage : "Cannot load requested Grib");
   if (req->onlyUV) strlcpy (str, "uv", sizeof str);
   else buildInitialOfShortNameList (&zone, str, sizeof str);
   int n = snprintf (fileName, sizeof fileName, "gribdata_%s.bin", str);
   if (n < 0 || (size_t)n >= sizeof fileName ||
       !buildRootName (fileName, filePath, sizeof filePath))
      return capiError (outBuffer, maxLen, "Invalid GRIB dump path");
   float *buf = buildUVGWarray (&zone, str, tGribData[WIND], &dataLen);
   if (!buf || !dataLen) {
      free (buf);
      return capiError (outBuffer, maxLen, "Cannot build Grib array");
   }
   FILE *f = fopen (filePath, "wb");
   if (!f) {
      free (buf);
      return capiError (outBuffer, maxLen, "Cannot open GRIB dump in working directory");
   }
   size_t written = fwrite (buf, sizeof (float), dataLen, f);
   const int closeRet = fclose (f);
   free (buf);
   if (written != dataLen || closeRet != 0) {
      unlink (filePath);
      return capiError (outBuffer, maxLen, "Cannot write GRIB dump");
   }
   char *escaped = capiJsonEscape (filePath);
   if (!escaped) return capiError (outBuffer, maxLen, "Cannot encode GRIB dump path");
   n = snprintf (outBuffer, maxLen, "{\"fileName\":\"%s\",\"shortnames\":\"%s\",\"length\":%zu}\n",
                 escaped, str, dataLen);
   free (escaped);
   if (n < 0 || (size_t)n >= maxLen)
      return capiError (outBuffer, maxLen, "Output buffer too small for GRIB dump response");
   return true;
}

/*! Return GPX text using a private temporary file in the working directory. */
static bool exportGpx (char *outBuffer, size_t maxLen) {
   char fileName[MAX_SIZE_FILE_NAME], errMessage[MAX_SIZE_TEXT] = "";
   if (route.n <= 0 || !route.t)
      return capiError (outBuffer, maxLen, "No route");
   if (!buildRootName (GPX_ROUTE_FILE_NAME, fileName, sizeof fileName))
      return capiError (outBuffer, maxLen, "Invalid GPX path");
   int fd = mkstemp (fileName);
   if (fd < 0) return capiError (outBuffer, maxLen, "Cannot create GPX file in working directory");
   if (close (fd) != 0 || !exportRouteToGpx (&route, fileName)) {
      unlink (fileName);
      return capiError (outBuffer, maxLen, "Cannot export GPX route");
   }
   char *text = readTextFile (fileName, errMessage, sizeof errMessage);
   unlink (fileName);
   if (!text || !strstr (text, "</gpx>")) {
      free (text);
      return capiError (outBuffer, maxLen, errMessage[0] ? errMessage : "Empty or incomplete GPX route");
   }
   if (strlen (text) >= maxLen) {
      free (text);
      return capiError (outBuffer, maxLen, "Output buffer too small for GPX route");
   }
   strlcpy (outBuffer, text, maxLen);
   free (text);
   return true;
}

/*!
 * Compute routing JSON from a form-urlencoded request body:
 * "type=1&boat=...&waypoints=...&model=GFS&..."
 * Returns true if a JSON response (success or error) is written to outBuffer.
 */
bool computeRoutingJsonFromForm(const char *formReq, char *outBuffer, size_t maxLen) {
   char date[MAX_SIZE_DATE];
   epochToStr (0, true, date, sizeof date);   
   char errMessage [MAX_SIZE_TEXT] = "";
   bool resp = true;
   bool yaml = true;
   char resourcePath [MAX_SIZE_FILE_NAME];
   ClientRequest req;
   char tempFileName [MAX_SIZE_FILE_NAME];
   char *strTemp = NULL;
   size_t len = 0;
   if (!formReq || !outBuffer || maxLen == 0) return false;
   outBuffer[0] = '\0';
   if (!decodeFormReq (formReq, &req))
      return capiError (outBuffer, maxLen, "Bad request");
   if (!g_inited && req.type != REQ_TEST && req.type != REQ_INIT)
      return capiError (outBuffer, maxLen, "Engine not initialized");
   switch (req.type) {
   case REQ_TEST:
      resp = testToJson (outBuffer, maxLen);
      break;
   case REQ_ROUTING:
      resp = computeRoutingJsonFromReq(&req, outBuffer, maxLen);
      break;
   case REQ_COORD:
      if (req.hasBoat) {
         infoCoordToJson (req.boat.lat, req.boat.lon, &req, outBuffer, maxLen);
      }
      else {
         snprintf (outBuffer, maxLen, "{\"_Error\": \"No Boat\"\n}\n");
      }
      break;
   case REQ_FORBID:
      forbidToJson (outBuffer, maxLen);
      break;
   case REQ_POLAR:
      if (!req.polarName[0])
         polToStrJson (true, par.polarFileName, "polarName", outBuffer, maxLen);
      else if (buildSafeRootName ("pol", req.polarName, resourcePath, sizeof resourcePath))
         polToStrJson (true, resourcePath, "polarName", outBuffer, maxLen);
      else if (buildSafeRootName ("wavepol", req.polarName, resourcePath, sizeof resourcePath))
         polToStrJson (false, resourcePath, "wavePolarName", outBuffer, maxLen);
      else resp = capiError (outBuffer, maxLen, "Invalid Polar file");
      break;
   case REQ_GRIB:
      if (!selectRequestedGrib (&req, outBuffer, maxLen)) {
         resp = outBuffer[0] != '\0';
         break;
      }
      if (buildSafeRootName ("grib", req.gribName, resourcePath, sizeof resourcePath) ||
          buildSafeRootName ("currentgrib", req.gribName, resourcePath, sizeof resourcePath))
         gribToStrJson (resourcePath, outBuffer, maxLen);
      else resp = capiError (outBuffer, maxLen, "Invalid Grib file");
      break;

   case REQ_DIR:
      listDirToStrJson (par.workingDir, req.dirName, req.onlyFirst, req.sortByName, req.model, filter, outBuffer, maxLen);
      break;
   case REQ_PAR_RAW:
      // yaml style if model = 1
      yaml = (req.model [0] == 'y');
      if (!buildRootName (TEMP_FILE_NAME, tempFileName, sizeof tempFileName) ||
          !writeParam (tempFileName, false, false, yaml)) {
         resp = capiError (outBuffer, maxLen, "Cannot write parameter file");
         break;
      }
      strTemp = readTextFile (tempFileName, errMessage, sizeof errMessage);
      if (strTemp == NULL) {
         resp = capiError (outBuffer, maxLen, errMessage);
         break;
      }
      if (strlen (strTemp) >= maxLen) {
         free (strTemp);
         resp = capiError (outBuffer, maxLen, "Output buffer too small for file contents");
         break;
      }
      strlcpy (outBuffer, strTemp, maxLen);
      free (strTemp);
      if (yaml) normalizeSpaces (outBuffer);
      break;
   case REQ_PAR_JSON:
      paramToStrJson (&par, outBuffer, maxLen);
      break;
   case REQ_INIT:
      if (!parameterFileName[0])
         return capiError (outBuffer, maxLen, "Call rcube_init first");
      g_inited = initContext (parameterFileName, "");
      if (!g_inited)
         snprintf (outBuffer, maxLen, "{\n  \"_Error\": \"Init failed\"\n}\n");
      else
         snprintf (outBuffer, maxLen, "{\n  \"message\": \"Init done\"\n}\n");
      break;
   case REQ_FEEDBACK:
      handleFeedbackRequest (par.feedbackFileName, date, "no ip", req.feedback);
      snprintf (outBuffer, maxLen, "{\"_Feedback\": \"%s\"}\n", "OK");
      break;
   case REQ_DUMP_FILE:  // raw dump
      if (!req.fileName[0] || !buildRootName (req.fileName, tempFileName, sizeof tempFileName)) {
         resp = capiError (outBuffer, maxLen, "Invalid file name");
         break;
      }
      strTemp = readTextFile (tempFileName, errMessage, sizeof errMessage);
      if (strTemp == NULL) {
         resp = capiError (outBuffer, maxLen, errMessage);
         break;
      }
      if (strlen (strTemp) >= maxLen) {
         free (strTemp);
         resp = capiError (outBuffer, maxLen, "Output buffer too small for file contents");
         break;
      }
      strlcpy (outBuffer, strTemp, maxLen);
      free (strTemp);
      break;
   case REQ_MARKS: 
      if (! readMarkCSVToJson (par.marksFileName, outBuffer, maxLen)) {
         snprintf (outBuffer, maxLen, "{\"_Error\": \"Reading Mark File %s\"}\n", par.marksFileName);
      }
      break;
   case REQ_NEAREST_PORT:
      if (req.nWp > 0)
         nearestPortToStrJson (req.wp[0].lat, req.wp[0].lon, outBuffer, maxLen);
      else snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", "No coordinates found");
      break;
   
   case REQ_CHECK_GRIB: 
      len = strlen (req.gribName);
      bool hasGrib = len > 0 && req.gribName [len - 1] != '/';
      len = strlen (req.currentGribName);
      bool hasCurrentGrib = len > 0 && req.currentGribName [len - 1] != '/';
      if (!hasGrib  && !hasCurrentGrib) {
         snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", "Either wind grib or current grib required");
         break;
      }
      if (hasGrib && !(updateWindGrib (&req, outBuffer, maxLen))) break;
      req.withCurrent = hasCurrentGrib;
      if (hasCurrentGrib && !(updateCurrentGrib (&req, outBuffer, maxLen))) {
         if (!outBuffer[0]) resp = capiError (outBuffer, maxLen, "Cannot check current GRIB in current mode");
         break;
      }

      checkGribToStr (hasCurrentGrib, outBuffer, maxLen);
      if (outBuffer [0] == '\0')
         snprintf (outBuffer, maxLen, "All is OK for: %s %s\n", req.gribName, req.currentGribName);
      break;
   case REQ_GPX_ROUTE:
      resp = exportGpx (outBuffer, maxLen);
      break;
   case REQ_GRIB_DUMP:
      resp = gribDump (&req, outBuffer, maxLen);
      break;
   case REQ_ANGLE:
      if (checkParamAndUpdate (&req, errMessage, sizeof errMessage))
         routeAtAngle (&req, outBuffer, maxLen);
      else snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", errMessage);
      break;
   default:
      snprintf (outBuffer, maxLen, "{\"_Error\": \"Unknown request type: %d\"}\n", req.type);
      break;
   }
   return resp;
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
   return EXIT_SUCCESS;
}
#endif
