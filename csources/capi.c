#include <stdbool.h>
#include <stdarg.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>
#include <locale.h>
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
#define PATTERN                "GFS"

char parameterFileName [MAX_SIZE_FILE_NAME];

static bool g_inited = false;

/*! Initialize the offline engine. Calls must be serialized: the engine uses globals. */
bool rcube_init(const char *paramRelOrAbs) {
   if (g_inited) return true;
   if (!paramRelOrAbs || !*paramRelOrAbs || strlen(paramRelOrAbs) >= sizeof parameterFileName)
      return false;
   strlcpy (parameterFileName, paramRelOrAbs, sizeof parameterFileName);
   g_inited = initContext (parameterFileName, "");
   return g_inited;
}

/*
 * Compute routing JSON from an already decoded ClientRequest.
 * Returns true if a JSON response (success or error) is written to outBuffer.
 */
bool computeRoutingJsonFromReq(const ClientRequest *reqIn, char *outBuffer, size_t maxLen) {
   char checkMessage [MAX_SIZE_TEXT];

   if (!reqIn || !outBuffer || maxLen == 0) return false;

   outBuffer[0] = '\0';
   /* Work on a local copy first */
   ClientRequest req = *reqIn;

   if (!checkParamAndUpdate (&req, checkMessage, sizeof checkMessage)) {
      snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", checkMessage);
      return true;
   }

   /* routingLaunch() reads globals => copy local req into global */
   clientReq = req;

   routingLaunch ();

   if (route.ret == ROUTING_ERROR) {
      snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", "Routing failed");
   }
   else {
      routeToJson (&route, clientReq.isoc, outBuffer, maxLen);
   }
   return true;
}

/*! Provide system information */
static void testToJson (char *out, size_t maxLen) {
   const long windMem = sizeof(FlowP) * (zone.nTimeStamp + 1) * zone.nbLat * zone.nbLon;
   const long currentMem = sizeof(FlowP) * (currentZone.nTimeStamp + 1) * currentZone.nbLat * currentZone.nbLon;
   const char *strConf = fileExists (parameterFileName) ? "Exist" : "Unfound";

   snprintf (out, maxLen,
      "{\n  \"Prog-version\": \"%s, %s, %s\",\n"
      "  \"Conf File\": \"%s: %s\",\n"
      "  \"Memory for Grib Wind\": %ld,\n"
      "  \"Memory for Grib Current\": %ld,\n"
      "  \"Compilation-date\": \"%s\"\n}\n",
      PROG_NAME, PROG_VERSION, PROG_AUTHOR, strConf, parameterFileName, windMem, currentMem, __DATE__
   );
}

/*! translate grib in a  binary file containing array of uv[gw] float */
static bool gribDump (ClientRequest *req, char *outBuffer, size_t maxLen) {
   char directory [MAX_SIZE_DIR_NAME];
   char checkMessage [MAX_SIZE_TEXT];
   char str [MAX_SIZE_NAME];
   const char* prefix = "gribdata_";
   size_t dataLen = 0;

   printf ("Dump try...\n");
   if (req->model [0] != '\0' && req->gribName [0] == '\0') { // there is a model specified but no grib file
      printf ("model: %s\n", req->model);
      snprintf (directory, sizeof directory, "%s%sgrib", par.workingDir, hasSlash (par.workingDir) ? "" : "/"); 
      mostRecentFile (directory, ".gr", req->model, req->gribName, sizeof req->gribName);
   }
   if (req->gribName [0] == '\0') {
      snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", "No Grib");
      return false;
   }
   if (!updateWindGrib (req, checkMessage, sizeof checkMessage)) {
      snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", checkMessage);
      return false;
   }
   buildInitialOfShortNameList(&zone, str, sizeof str);
   if (req->onlyUV) strlcpy (str, "uv", sizeof str);
   float *buf = buildUVGWarray(&zone, str, tGribData[WIND], &dataLen); // dataLen in number of float
   if (!buf || dataLen == 0) {
      free (buf);
      snprintf (outBuffer, maxLen, "{\"_Error\": \"Cannot build Grib array\"}\n");
      return false;
   }
   char fileName [MAX_SIZE_FILE_NAME]; 
   snprintf (fileName, sizeof fileName, "%s%s.bin", prefix, str);
   printf("✅ Available Binary float array with: Len=%zu, Bytes=%zu, Shortnames=%s, fileName=%s\n\n",
      dataLen, dataLen * sizeof(float), str, fileName);
   FILE *f = fopen(fileName, "wb");
   if (!f) {
      perror("fopen");
      free (buf);
      return false;
   }
   size_t written = fwrite(buf, sizeof(float), dataLen, f);
   if (written != dataLen) {
      perror("fwrite");
      fclose(f);
      free (buf);
      return false;
   }
   const int closeRet = fclose(f);
   free(buf);
   if (closeRet != 0) return false;
   snprintf (outBuffer, maxLen, "{\"fileName\": \"%s\", \"shortnames\": \"%s\", \"length\": %zu}\n", fileName, str, dataLen);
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
   char directory [MAX_SIZE_DIR_NAME];
   ClientRequest req;
   char tempFileName [MAX_SIZE_FILE_NAME];
   char *strTemp = NULL;
   size_t len = 0;
   if (!formReq || !outBuffer || maxLen == 0) return false;
   outBuffer[0] = '\0';
   if (!decodeFormReq (formReq, &req)) {
      snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", "Bad request");
      return true;
   }
   switch (req.type) {
   case REQ_TEST:
      testToJson (outBuffer, maxLen);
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
      if (req.polarName [0] != '\0') {
         if (strstr (req.polarName, "wavepol")) {
            polToStrJson (false, req.polarName, "wavePolarName", outBuffer, maxLen);
         }
         else {
            polToStrJson (true, req.polarName , "polarName", outBuffer, maxLen);
         }
         break;
      }
      polToStrJson (true, par.polarFileName, "polarName", outBuffer, maxLen);
      break;
   case REQ_GRIB:
      if (req.model [0] != '\0' && req.gribName [0] == '\0') { // there is a model specified but no grib file
         printf ("model: %s\n", req.model);
         snprintf (directory, sizeof directory, "%s%sgrib", par.workingDir, hasSlash (par.workingDir) ? "" : "/"); 
         if (!mostRecentFile (directory, ".gr", req.model, req.gribName, sizeof req.gribName)) {
            snprintf (outBuffer, maxLen, "{\"_Error\": \"No grib with model: %s\"}\n", req.model);
            break;
         }
      }
      if (req.gribName [0] != '\0') gribToStrJson (req.gribName, outBuffer, maxLen);
      else snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", "No Grib");
      break;
   case REQ_DIR:
      listDirToStrJson (par.workingDir, req.dirName, req.onlyFirst, req.sortByName, req.model, filter, outBuffer, maxLen);
      break;
   case REQ_PAR_RAW:
      // yaml style if model = 1
      yaml = (req.model [0] == 'y');
      buildRootName (TEMP_FILE_NAME, tempFileName, sizeof tempFileName);
      writeParam (tempFileName, false, false, yaml);
      strTemp = readTextFile (tempFileName, errMessage, sizeof errMessage);
      if (strTemp == NULL) {
         snprintf (outBuffer, maxLen, "{\n  \"_Error\": \"%s\"\n}\n", errMessage);
         break;
      }
      strlcat (outBuffer, strTemp, maxLen);
      free (strTemp);
      if (yaml) normalizeSpaces (outBuffer);
      break;
   case REQ_PAR_JSON:
      paramToStrJson (&par, outBuffer, maxLen);
      break;
   case REQ_INIT:
      g_inited = initContext (parameterFileName, PATTERN);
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
      buildRootName (req.fileName, tempFileName, sizeof tempFileName);
      strTemp = readTextFile (tempFileName, errMessage, sizeof errMessage);
      if (strTemp == NULL) {
         snprintf (outBuffer, maxLen, "{\n  \"_Error\": \"%s\"\n}\n", errMessage);
         break;
      }
      strlcat (outBuffer, strTemp, maxLen);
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
      if (hasCurrentGrib && !(updateCurrentGrib (&req, outBuffer, maxLen))) break;

      checkGribToStr (hasCurrentGrib, outBuffer, maxLen);
      if (outBuffer [0] == '\0') strlcpy (outBuffer, "All is OK\n", maxLen);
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
   
   const char *reqStr = "type=1&boat=banane,41.244772222222224,-16.787108333333336;&initialAmure=1&waypoints=41.068888,-17;41.707594,-17.953125&model=GFS&timeStep=7200&polar=pol/class40-2021.json&wavePolar=wavepol/polwave.csv&forbid=false&isoc=false&withWaves=false&withCurrent=false&xWind=1&maxWind=100&penalty0=180&penalty1=180&penalty2=180&motorSpeed=0&threshold=0&dayEfficiency=1&nightEfficiency=1&cogStep=5&cogRange=90&jFactor=0&kFactor=1&nSectors=720&constWindTws=0&constWindTwd=0&constWave=0&constCurrentS=0&constCurrentD=0";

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
