#include <dirent.h>   // DIR, opendir, readdir, closedir
#include <sys/stat.h> // stat
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
#include <inttypes.h>
#include <limits.h>
#include <locale.h>
#include <time.h>
#include "glibwrapper.h"
#include "r3types.h"
#include "inline.h"
#include "r3util.h"
#include "engine.h"
#include "grib.h"
#include "polar.h"
#include "readgriball.h"
#include "common.h"

ClientRequest clientReq;
// global filter for REQ_DIR request
const char *filter[] = {".csv", ".pol", ".grb", ".grb2", ".log", ".txt", ".par", ".yaml", ".json", NULL}; 

/*! Structure to store file information. */
typedef struct {
   char *name;
   off_t size;
   time_t mtime;
} FileInfo;

/*! for twoMostRecentGfs */
typedef struct {
    char path[MAX_SIZE_DIR_NAME + MAX_SIZE_FILE_NAME];
    time_t cycle;
    int step;
} GfsFile;

/*! build list of short names. Only initials. Result can be uv, uvg, uvw, uvgw. 
   uv mandatory. Response is false if not u and v */
void buildInitialOfShortNameList (const Zone *zone, char *str, size_t len) {
   int i = 0;
   if (len == 0) return;
   str[0] = '\0';
   if (len < 5) return;

   if (uvPresentGrib (zone)) {
      str[i++] = 'u';
      str[i++] = 'v';
   }
   if (isPresentGrib (zone, "gust")) str[i++] = 'g';
   if (isPresentGrib (zone, "swh"))  str[i++] = 'w';

   str[i] = '\0';
}

/*! Decode GFS_YYYYMMDD_HHZ_NNN.grb */
static bool decodeGfsName(const char *name, time_t *cycle, int *step) {
    int year, month, day, hour, forecast;
    int n = 0;

    if (sscanf(name, "GFS_%4d%2d%2d_%2dZ_%3d.grb%n",
               &year, &month, &day, &hour, &forecast, &n) != 5
        || name[n] != '\0')
        return false;

    if (year < 2000 || month < 1 || month > 12 || day < 1 || day > 31 ||
        (hour != 0 && hour != 6 && hour != 12 && hour != 18) ||
        forecast < 0 || forecast > 384)
        return false;

    struct tm tm = {
        .tm_year = year - 1900,
        .tm_mon = month - 1,
        .tm_mday = day,
        .tm_hour = hour,
        .tm_isdst = 0
    };

    *cycle = timegm(&tm);  // UTC (GNU/Linux)
    *step = forecast;
    return *cycle != (time_t)-1;
}

/*! Select two consecutive GFS cycles, six hours apart.
    For each cycle, keep the file with the largest forecast step.
    Return false if no consecutive pair is found. */
static bool twoMostRecentGfs(const char *directory, char *recentFile, size_t recentSize, char *oldFile, size_t oldSize) {
    DIR *dir = opendir(directory);
    if (!dir) {
        perror(directory);
        return false;
    }

    GfsFile *files = NULL;
    size_t count = 0, capacity = 0;
    bool ok = true;
    struct dirent *entry;

    while ((entry = readdir(dir)) != NULL) {
        time_t cycle;
        int step;

        if (!decodeGfsName(entry->d_name, &cycle, &step))
            continue;

        char path[MAX_SIZE_DIR_NAME + MAX_SIZE_FILE_NAME];
        int len = snprintf(path, sizeof path, "%s%s%s",
                           directory,
                           hasSlash(directory) ? "" : "/",
                           entry->d_name);

        if (len < 0 || (size_t)len >= sizeof path)
            continue;

        struct stat st;
        if (lstat(path, &st) != 0 ||
            !S_ISREG(st.st_mode) || st.st_size <= 0)
            continue;

        // Keep only the largest forecast step for each cycle
        size_t i;
        for (i = 0; i < count; i++)
            if (files[i].cycle == cycle)
                break;

        if (i < count) {
            if (step > files[i].step) {
                snprintf(files[i].path, sizeof files[i].path, "%s", path);
                files[i].step = step;
            }
            continue;
        }

        if (count == capacity) {
            size_t newCapacity = capacity ? capacity * 2 : 8;
            GfsFile *tmp = realloc(files, newCapacity * sizeof *files);
            if (!tmp) {
                ok = false;
                break;
            }
            files = tmp;
            capacity = newCapacity;
        }

        snprintf(files[count].path, sizeof files[count].path, "%s", path);
        files[count].cycle = cycle;
        files[count].step = step;
        count++;
    }

    closedir(dir);

    if (!ok) {
        free(files);
        return false;
    }

    // Find the newest cycle that has its immediate predecessor
    size_t recent = count, old = count;

    for (size_t i = 0; i < count; i++) {
        for (size_t j = 0; j < count; j++) {
            if (files[i].cycle - files[j].cycle == 6 * 3600) {
                if (recent == count ||
                    files[i].cycle > files[recent].cycle) {
                    recent = i;
                    old = j;
                }
            }
        }
    }

    if (recent == count) {
        fprintf(stderr, "twoMostRecentGfs: no consecutive GFS cycles\n");
        free(files);
        return false;
    }

    if (strlen(files[recent].path) >= recentSize ||
        strlen(files[old].path) >= oldSize) {
        fprintf(stderr, "twoMostRecentGfs: output buffer too small\n");
        free(files);
        return false;
    }

    strcpy(recentFile, files[recent].path);
    strcpy(oldFile, files[old].path);

    printf("GFS recent: %s (f%03d)\n", recentFile, files[recent].step);
    printf("GFS old   : %s (f%03d)\n", oldFile, files[old].step);

    free(files);
    return true;
}

/*! Ensure that both GFS cycles required by VR are loaded.
    Reload only if the selected GRIB file has changed. */
static bool ensureVrGribsLoaded(char *checkMessage, size_t maxLen) {
    if (strstr(gribReaderVersion(), "ECCODES") == NULL) {
        snprintf(checkMessage, maxLen, "VR: ECCODES required");
        return false;
    }
    char directory[MAX_SIZE_DIR_NAME];
    char recentFile[MAX_SIZE_DIR_NAME + MAX_SIZE_FILE_NAME];
    char oldFile[MAX_SIZE_DIR_NAME + MAX_SIZE_FILE_NAME];

    int n = snprintf(directory, sizeof directory, "%s%sgrib", par.workingDir, hasSlash(par.workingDir) ? "" : "/");

    if (n < 0 || (size_t)n >= sizeof directory) {
        snprintf(checkMessage, maxLen, "VR: GRIB directory path too long");
        return false;
    }
    if (!twoMostRecentGfs(directory, recentFile, sizeof recentFile, oldFile, sizeof oldFile)) {
        snprintf(checkMessage, maxLen, "VR: cannot find two consecutive GFS cycles");
        return false;
    }
    // Load the recent GFS into WIND if necessary
    if (tGribData[WIND] == NULL ||
        strcmp(par.gribFileName, recentFile) != 0) {
        if (!readGribAll(recentFile, &zone, WIND)) {
           snprintf(checkMessage, maxLen, "VR: cannot load recent GFS: %.160s", recentFile);
           return false;
        }
        strlcpy(par.gribFileName, recentFile, sizeof par.gribFileName);
        printf("VR recent GFS loaded: %s\n", recentFile);
    }
    // Load the previous GFS into WIND_VR_OLD if necessary
    if (tGribData[WIND_VR_OLD] == NULL || strcmp(gribVRoldFileName, oldFile) != 0) {
        if (!readGribVRold(oldFile, &zoneVRold)) {
            gribVRoldFileName[0] = '\0';
            snprintf(checkMessage, maxLen, "VR: cannot load previous GFS: %.160s", oldFile);
            return false;
        }
        strlcpy(gribVRoldFileName, oldFile, MAX_SIZE_DIR_NAME + MAX_SIZE_FILE_NAME);
        printf("VR previous GFS loaded: %s\n", oldFile);
    }
    return true;
}

static void releaseForbiddenZones(void) {
   for (size_t i = 0; i < MAX_N_FORBID_ZONE; ++i) {
      free(forbidZones[i].points);
      forbidZones[i].points = NULL;
      forbidZones[i].n = 0;
   }
   par.nForbidZone = 0;
}

/*! Embedded shutdown of the engine-owned dynamic allocations and exposed state;
   no active routing or other engine operation is allowed. */
void closeContext(void) {
   releaseIsochrones();
   free(route.t);
   memset(&route, 0, sizeof route);
   route.ret = ROUTING_ERROR;
   memset(&lastClosest, 0, sizeof lastClosest);
   for (size_t i = 0; i < N_GRIB_DATA; ++i) {
      free(tGribData[i]);
      tGribData[i] = NULL;
   }
   memset(&zone, 0, sizeof zone);
   memset(&currentZone, 0, sizeof currentZone);
   memset(&zoneVRold, 0, sizeof zoneVRold);
   gribVRoldFileName[0] = '\0';
   free(tIsSea);
   tIsSea = NULL;
   releaseForbiddenZones();
   memset(&polMat, 0, sizeof polMat);
   memset(&sailPolMat, 0, sizeof sailPolMat);
   memset(&wavePolMat, 0, sizeof wavePolMat);
   memset(&wayPoints, 0, sizeof wayPoints);
   memset(&clientReq, 0, sizeof clientReq);
   memset(&par, 0, sizeof par);
}

/*! Make initialization  
   return false if readParam or readGribAll fail */
static bool initContextImpl(const char *parameterFileName, const char *pattern, bool embedded) {
   char directory [MAX_SIZE_DIR_NAME];
   char str [MAX_SIZE_LINE];
   char errMessage [MAX_SIZE_TEXT] = "";
   if (!embedded && setlocale (LC_ALL, "C") == NULL) {                // very important for printf decimal numbers
      fprintf (stderr, "In main, Error: setlocale failed");
      return false;
   }
   if (! readParam (parameterFileName)) {
      fprintf (stderr, "In initContext, Error readParam: %s\n", parameterFileName);
      return false;
   }
   printf ("Parameters File: %s\n", parameterFileName);
   printf ("StaticFile Path: %s\n", par.web);

   if (embedded && par.VR) {
      fprintf(stderr, "VR not supported by C API\n");
      return false;
   }
   if (par.VR) {
       if (!ensureVrGribsLoaded(errMessage, sizeof errMessage)) {
           fprintf(stderr, "In initContext: %s\n", errMessage);
           return false;
       }
   }
   else {
      if (par.mostRecentGrib) {  // most recent grib will replace existing grib
         snprintf (directory, sizeof directory, "%s%sgrib", par.workingDir, hasSlash (par.workingDir) ? "" : "/"); 
         mostRecentFile (directory, ".gr", pattern, par.gribFileName, sizeof par.gribFileName);
      }
      if (par.gribFileName [0] != '\0') {
         if (!readGribAll (par.gribFileName, &zone, WIND)) {
            fprintf (stderr, "In initContext, Error: Unable to read Grib file: %s\n ", par.gribFileName);
            return false;
         }
         printf ("Grib loaded    : %s\n", par.gribFileName);
         printf ("Grib DateTime0 : %s\n", gribDateTimeToStr (zone.dataDate [0], zone.dataTime [0], str, sizeof str));
      }
      else initZone (&zone); // no file found. Zone provides arbitrary limits

      if (par.currentGribFileName [0] != '\0') {
         if (readGribAll(par.currentGribFileName, &currentZone, CURRENT)) {
            printf ("Cur grib loaded: %s\n", par.currentGribFileName);
            printf ("Grib DateTime0 : %s\n", gribDateTimeToStr (currentZone.dataDate [0], currentZone.dataTime [0], str, sizeof str));
         }
         else  {
           fprintf(stderr, "Unable to read current Grib file: %s\n", par.currentGribFileName);
         }
      }
   }
   //strlcpy (par.polarFileName, "", 1);
   if (readPolar (par.polarFileName, &polMat, &sailPolMat, errMessage, sizeof errMessage)) {
      printf ("Polar loaded   : %s\n", par.polarFileName);
   }
   else {
      fprintf (stderr, "In initContext, Error readPolar: %s\n", errMessage);
      if (embedded && par.polarFileName[0]) return false;
   }
   if (readPolar (par.wavePolFileName, &wavePolMat, NULL, errMessage, sizeof errMessage)) {
      printf ("Polar loaded   : %s\n", par.wavePolFileName);
   }
   else {
      fprintf (stderr, "In initContext, Error readPolar: %s\n", errMessage);
   }

   if (par.forbidFileName [0] != '\0') {
      // readGeoJson replaces (does not append to) the list of polygons.
      if (embedded) releaseForbiddenZones();
      if (readGeoJson(par.forbidFileName, forbidZones, MAX_N_FORBID_ZONE, &par.nForbidZone)) {
         printf ("Loaded         : %d forbid zones from: %s\n", par.nForbidZone, par.forbidFileName);
      }
      else {
         fprintf(stderr, "In initContext, Error reading geojson %s\n", par.forbidFileName);
         if (embedded) return false;
      }
   }
   nIsoc = 0;
   route.n = 0;
   route.destinationReached = false;
   if (par.isSeaFileName [0] != '\0') {
      SeaMask *bitmap = readIsSea (par.isSeaFileName);
      if (bitmap == NULL) {
         fprintf(stderr, "In initContext, Error reading isSeaFile %s\n", par.isSeaFileName);        
         return false;
      }
      free (tIsSea);
      tIsSea = bitmap;
   }
   updateIsSeaWithForbiddenAreas ();
   return true;
}

/*! HTTP/CLI retain the historical process locale; CAPI sets only its thread locale. */
bool initContext(const char *parameterFileName, const char *pattern) {
   return initContextImpl(parameterFileName, pattern, false);
}

bool initEmbeddedContext(const char *parameterFileName) {
   return initContextImpl(parameterFileName, "", true);
}

/*! store feedback information */
void handleFeedbackRequest (const char *fileName, const char *date, const char *clientIPAddress, const char *string) {
   FILE *file = fopen (fileName, "a");
   if (file == NULL) {
      fprintf (stderr, "handleFeedbackRequest, Error opening file: %s\n", fileName);
      return;
   }
   fprintf (file, "%s; %s; \n%s\n\n", date, clientIPAddress, string);
   fclose (file);
}

/*! Escape JSON string ; malloc(), to free() */
char *jsonEscapeStrdup(const char *s) {
   if (!s) return strdup("");
   const size_t len = strlen(s);
   // worst case: every byte become \u00XX (6 chars) */
   if (len > (SIZE_MAX - 1) / 6) return NULL;
   const size_t cap = len * 6 + 1;
   char *out = (char*)malloc(cap);
   if (!out) return NULL;
   char *p = out;

   for (size_t i = 0; i < len; i++) {
      unsigned char c = (unsigned char)s[i];
      switch (c) {
         case '\"': *p++='\\'; *p++='\"'; break;
         case '\\': *p++='\\'; *p++='\\'; break;
         case '\b': *p++='\\'; *p++='b';  break;
         case '\f': *p++='\\'; *p++='f';  break;
         case '\n': *p++='\\'; *p++='n';  break;
         case '\r': *p++='\\'; *p++='r';  break;
         case '\t': *p++='\\'; *p++='t';  break;
         default:
            if (c < 0x20) { // control -> \u00XX
               static const char hex[] = "0123456789ABCDEF";
               *p++='\\'; *p++='u'; *p++='0'; *p++='0';
               *p++=hex[(c>>4)&0xF]; *p++=hex[c&0xF];
            } else {
               *p++=(char)c;
            }
     }
   }
   *p = '\0';
   return out;
}

/*! Return a JSON error; false means there was not enough space for a reply. */
bool errorToJson (char *out, size_t maxLen, const char *message) {
   if (!out || maxLen == 0) return false;
   char *escaped = jsonEscapeStrdup (message);
   int n = snprintf (out, maxLen, "{\"_Error\":\"%s\"}\n", escaped ? escaped : "Internal error");
   free (escaped);
   if (n < 0 || (size_t)n >= maxLen) {
      out[0] = '\0';
      return false;
   }
   return true;
}

/*! Comparator to sort by name (ascending order) */
static int compareByName (const void *a, const void *b) {
    const FileInfo *fa = (const FileInfo*) a, *fb = (const FileInfo*) b;
    return strcmp (fa->name, fb->name);
}

/*! Comparator to sort by modification date (most recent first) */
static int compareByMtime (const void *a, const void *b) {
    const FileInfo *fa = (const FileInfo*)a, *fb = (const FileInfo*)b;
    if (fa->mtime > fb->mtime) return -1;
    if (fa->mtime < fb->mtime) return  1;
    return strcmp(fa->name, fb->name);    // tie-breaker stable-ish
}

/*! Checks if the filename matches one of the suffixes in the filter */
static bool matchFilter (const char *filename, const char **filter) {
   if (filter == NULL) return true;
   for (int i = 0; filter[i] != NULL; i++) {
      if (g_str_has_suffix (filename, filter[i])) return true;
   }
   return false;
}

/*! 
 * return neareAst port to lat, lon
 */
char *nearestPortToStrJson (double lat, double lon, char *out, size_t maxLen) {
   char selectedPort [MAX_SIZE_NAME];
   int idPort = nearestPort (lat, lon, par.tidesFileName, selectedPort, sizeof selectedPort);
   if (idPort != 0) {
      snprintf (out, maxLen, "{\n  \"nearestPort\": \"%s\",\n  \"idPort\": %d\n}\n", selectedPort, idPort);
   }
   else snprintf (out, maxLen, "{\"error\": \"Tide File %s not found\"}\n", par.tidesFileName);
   return out;
}

/*!
 * Function: listDirToStrJson
 * -----------------------
 * Lists the regular files in the directory constructed from root/dir,
 * applies a pattern filter and a suffix filter if provided, sorts the list either by name or by
 * modification date (most recent first), and generates a JSON string containing
 * an array of arrays in the format [filename, size, modification date].
 *
 * In case of an error (e.g., unable to open the directory), the error is printed
 * to the console and a corresponding JSON error response is returned.
 */
char *listDirToStrJson (char *root, const char *dir, bool onlyFirst, bool sortByName, const char *pattern, const char **filter, char *out, size_t maxLen) {
   char line [MAX_SIZE_LINE];
   char fullPath [MAX_SIZE_LINE];
   char filePath [MAX_SIZE_LINE * 2];
   const char *sep = (dir && dir [0] != '/') ? "/" : "";
   if (maxLen == 0) return out;
   out[0] = '\0';

   // Path directory
   snprintf (fullPath, sizeof fullPath, "%s%s%s", root ? root : "", sep,  dir ? dir : "");

   DIR *d = opendir(fullPath);
   if (!d) {
      fprintf(stderr, "In listDirToStrJson Error opening directory '%s': %s\n", fullPath, strerror(errno));
      snprintf (out, maxLen, "{\"error\":\"Error opening directory\"}");
      return out;
   }

   // file  Collect
   FileInfo *arr = NULL;
   size_t n = 0, cap = 0;

   struct dirent *ent;
   while ((ent = readdir(d)) != NULL) {
      const char *fileName = ent->d_name;
      if (strcmp(fileName, ".") == 0 || strcmp(fileName, "..") == 0) continue;

      // suffix filter
      if (!matchFilter(fileName, filter)) continue;
      // prefix (pattern) filter
      if (pattern && ! g_str_has_prefix(fileName, pattern)) continue;
      snprintf (filePath, sizeof filePath, "%s/%s", fullPath, fileName);
      
      struct stat st;
      if (stat(filePath, &st) != 0) {
         fprintf(stderr, "In listDirToStrJson Error retrieving info for '%s': %s\n", filePath, strerror(errno));
         continue;
      }

      if (!S_ISREG(st.st_mode)) continue;

      /* push_back */
      if (n == cap) {
         size_t newcap = cap ? cap * 2 : 32;
         FileInfo *tmp = (FileInfo*)realloc(arr, newcap * sizeof(*arr));
         if (!tmp) {
            fprintf(stderr, "listDirToStrJson: realloc échouée\n");
            break;
         }
         arr = tmp; cap = newcap;
      }
      arr[n].name  = strdup(fileName);
      arr[n].size  = st.st_size;
      arr[n].mtime = st.st_mtime;
      if (!arr[n].name) { fprintf(stderr, "OOM on strdup\n"); continue; }
      n++;
   }
   closedir(d);

   if (n > 1) qsort(arr, n, sizeof(*arr), sortByName ? compareByName : compareByMtime);

   /* JSON */
   snprintf (out, maxLen, "[\n");
   for (size_t i = 0; i < n; i++) {
      char strTime[MAX_SIZE_DATE] = "1970-01-01 00:00:00";
      epochToStr (arr[i].mtime, true, strTime, sizeof strTime);
      char *escaped = jsonEscapeStrdup(arr[i].name);
      snprintf (line, sizeof line,"  [\"%s\", %lld, \"%s\"]%s\n",
                escaped ? escaped : "", (long long)arr[i].size, strTime, ((i + 1 < n) && !onlyFirst) ? "," : "");
      strlcat (out, line, maxLen);
      free(escaped);
      if (onlyFirst) break;
   }
   strlcat (out, "]\n", maxLen);

   for (size_t i = 0; i < n; i++) free(arr[i].name);
   free(arr);
   return out;
}

/*! Check geographical coordinates */
static bool validCoordinates (double lat, double lon) {
   return isfinite (lat) && isfinite (lon) && lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 360.0;
}

/*! Check client request parameters */
bool validateClientRequest (const ClientRequest *req) {
   if (!req || req->nWp < 0 || req->nWp > MAX_N_WAY_POINT ||
       req->nCmd < 0 || req->nCmd > MAX_N_CMD) return false;
   #define TERMINATED(field) memchr(req->field, '\0', sizeof req->field)
   if (!TERMINATED(boat.name) || !TERMINATED(model) || !TERMINATED(gribName) ||
       !TERMINATED(currentGribName) || !TERMINATED(polarName) || !TERMINATED(wavePolName) ||
       !TERMINATED(fileName) || !TERMINATED(dirName) || !TERMINATED(action) ||
       !TERMINATED(newFileName) || !TERMINATED(feedback)) return false;
   #undef TERMINATED
   for (int i = 0; i < req->nCmd; i++)
      if (!isfinite(req->cmd[i].angle)) return false;
   if (req->type != REQ_KILL && (req->type < 0 || req->type >= MAX_TYPE)) return false;

   // Routing parameters
   if (req->timeStep <= 0) return false;
   if (req->cogStep <= 0 || req->cogStep > 30) return false;
   if (req->cogRange < 0 || req->cogRange > 180) return false;
   if (req->nSectors <= 0 || req->nSectors > MAX_N_SECTORS) return false;
   if (req->penalty0 < 0 || req->penalty1 < 0 || req->penalty2 < 0) return false;

   // Floating point parameters
   const double values [] = {
      req->staminaVR,
      req->alphaVR,
      req->motorSpeed,
      req->threshold,
      req->nightEfficiency,
      req->dayEfficiency,
      req->xWind,
      req->maxWind,
      req->constWindTws,
      req->constWindTwd,
      req->constWave,
      req->constCurrentS,
      req->constCurrentD
   };

   for (size_t i = 0; i < sizeof values / sizeof values [0]; i++) {
      if (!isfinite (values [i])) return false;
   }

   // Boat coordinates
   if (req->hasBoat && !validCoordinates (req->boat.lat, req->boat.lon)) return false;

   // Waypoint coordinates
   for (int i = 0; i < req->nWp; i++) {
      if (!validCoordinates (req->wp [i].lat, req->wp [i].lon)) return false;
   }

   return true;
}

/*! API 22 requires strict decimal coordinates and integer hours. */
static bool validateGribGetForm (char **parts, const ClientRequest *req) {
   int nCount = 0, wpCount = 0, modelCount = 0, actionCount = 0;
   for (int i = 0; parts[i]; i++) {
      const char *p = parts[i];
      if (g_str_has_prefix (p, "n=")) {
         if (++nCount != 1) return false;
         char *end;
         errno = 0;
         long n = strtol (p + 2, &end, 10);
         if (end == p + 2 || *end || errno == ERANGE || n < 0 || n > INT_MAX || n != req->n)
            return false;
      }
      else if (g_str_has_prefix (p, "model=")) {
         if (++modelCount != 1 || strcmp(p + 6, req->model) != 0) return false;
      }
      else if (g_str_has_prefix (p, "action=")) {
         if (++actionCount != 1 || strcmp(p + 7, req->action) != 0) return false;
      }
      else if (g_str_has_prefix (p, "waypoints=")) {
         if (++wpCount != 1) return false;
         const char *value = p + 10;
         for (int j = 0; j < 2; j++) {
            double lat, lon;
            int used = 0;
            if (sscanf(value, "%lf , %lf %n", &lat, &lon, &used) != 2 || used <= 0 ||
                !validCoordinates(lat, lon)) return false;
            value += used;
            if (j == 0) {
               if (*value != ';') return false;
               value++;
            }
         }
         if (*value || req->nWp != 2) return false;
      }
   }
   if (strcmp(req->action, "start") == 0)
      return nCount == 1 && modelCount == 1 && wpCount == 1 && actionCount == 1;
   return actionCount == 1; // check/status do not need a bounding box
}

/*! decode request from client and fill ClientRequest structure 
   return true if correct false if impossible to decode */
bool decodeFormReq (const char *req, ClientRequest *clientReq) {
   char strLat [MAX_SIZE_NAME] = "", strLon [MAX_SIZE_NAME] = "";
   memset (clientReq, 0, sizeof (ClientRequest));
   clientReq->type = -1;              // default unknown
   clientReq->timeStep = 3600;   
   clientReq->cogStep = 5;
   clientReq->cogRange = 90;
   clientReq->nSectors = 720;
   clientReq->algo = 1;
   clientReq->staminaVR = 100.0;
   clientReq->motorSpeed = 6.0;
   clientReq->nightEfficiency = 1.0;
   clientReq->dayEfficiency = 1.0;
   clientReq->xWind = 1.0;
   clientReq->maxWind = 100.0;

   char **parts = g_strsplit (req, "&", -1);
   if (parts == NULL) return false;

   for (int i = 0; parts[i]; i++) {
      // printf ("part %d %s\n", i, parts [i]);
      g_strstrip (parts [i]);      
      if (sscanf(parts[i], "type=%d", &clientReq->type) == 1);// type extraction
      else if (g_str_has_prefix (parts[i], "boat=")) {
         char **boatsCoords = g_strsplit (parts[i] + strlen("boat="), ";", -1);
         if (!boatsCoords) {
            g_strfreev(parts);
            return false;
         }
         bool valid = !clientReq->hasBoat;
         for (int j = 0; valid && boatsCoords[j]; j++) {
            if (!*boatsCoords[j]) continue; // optional trailing semicolon
            if (clientReq->hasBoat ||
                sscanf(boatsCoords[j], "%63[^,],%63[^,],%63[^,]", clientReq->boat.name, strLat, strLon) != 3) {
               valid = false;
               break;
            }
            clientReq->boat.lat = getCoord(strLat, MIN_LAT, MAX_LAT);
            clientReq->boat.lon = getCoord(strLon, MIN_LON, MAX_LON);
            clientReq->hasBoat = true;
         }
         g_strfreev(boatsCoords);
         if (!valid || !clientReq->hasBoat) {
            g_strfreev(parts);
            return false; // exactly one boat per request
         }
      }
      else if (g_str_has_prefix (parts[i], "waypoints=")) {
         char *wpPart = parts[i] + strlen ("waypoints="); // After "waypoints="
         if (*wpPart == '\0') {
            g_strfreev(parts);
            return false;  // parsing error
         }
         // waypoints parsing
         char **wpCoords = g_strsplit (wpPart, ";", -1);
         if (! wpCoords) {
            fprintf (stderr, "In decodeFormReq, Error parsing waypoints\n");
            return false;
         }
         for (int i = 0; wpCoords[i] && clientReq->nWp < MAX_N_WAY_POINT; i++) {
            double lat, lon;
            if (sscanf(wpCoords[i], "%lf,%lf", &lat, &lon) == 2) {
               clientReq->wp [clientReq->nWp].lat = lat;
               clientReq->wp [clientReq->nWp].lon = lon;
               clientReq->nWp += 1;
            }
         }
         g_strfreev(wpCoords);
      }
      else if (g_str_has_prefix (parts[i], "cmd=")) {
         char *cmdPart = parts[i] + strlen ("cmd="); // After cmd="
         if (*cmdPart == '\0') { 
            g_strfreev(parts);
            return false;  // parsing error
         }
         // cmd parsing
         char **cmdCoords = g_strsplit (cmdPart, ";", -1);
         if (! cmdCoords) {
            fprintf (stderr, "In decodeFormReq, Error parsing cmd\n");
            return false;
         }
         for (int i = 0; cmdCoords[i] && clientReq->nCmd < MAX_N_CMD; i++) {
            int fromTwa;
            double angle, duration;
            if (sscanf(cmdCoords[i], "%lf, %lf, %d", &angle, &duration, &fromTwa) == 3) {
               clientReq->cmd [clientReq->nCmd].angle = angle;
               clientReq->cmd[clientReq->nCmd].duration = duration;               
               clientReq->cmd[clientReq->nCmd].fromTwa = fromTwa;
               clientReq->nCmd += 1;
            }
         }
         g_strfreev(cmdCoords);
      }
      else if (sscanf (parts[i], "timeStep=%d", &clientReq->timeStep) == 1);                    // time step extraction
      else if (sscanf (parts[i], "cogStep=%d",  &clientReq->cogStep) == 1);                     // cog step extraction
      else if (sscanf (parts[i], "cogRange=%d", &clientReq->cogRange) == 1);                    // range sog  extraction
      else if (sscanf (parts[i], "nSectors=%d", &clientReq->nSectors) == 1);                    // nSectors extraction      
      else if (sscanf (parts[i], "algo=%d",     &clientReq->algo) == 1);                        // algo extraction
      else if (sscanf (parts[i], "penalty0=%d", &clientReq->penalty0) == 1);                    // penalty0 extraction
      else if (sscanf (parts[i], "penalty1=%d", &clientReq->penalty1) == 1);                    // penalty1 extraction
      else if (sscanf (parts[i], "penalty2=%d", &clientReq->penalty2) == 1);                    // penalty2 (sail change)  extraction
      else if (sscanf (parts[i], "initialAmure=%d", &clientReq->initialAmure) == 1);            // initial Amure extraction
      else if (sscanf (parts[i], "epochStart=%ld",  &clientReq->epochStart) == 1);              // time start extraction
      else if (sscanf (parts[i], "polar=%255s", clientReq->polarName) == 1);                    // polar name
      else if (sscanf (parts[i], "wavePolar=%255s", clientReq->wavePolName) == 1);              // wave polar name
      else if (g_str_has_prefix (parts[i], "action=")) {
         if (strlen (parts[i]+7) >= sizeof clientReq->action) { g_strfreev(parts); return false; }
         strlcpy (clientReq->action, parts[i]+7, sizeof clientReq->action);
      }
      else if (g_str_has_prefix (parts[i], "newFile=")) {
         const char *value = parts[i] + strlen ("newFile=");
         if (strlen (value) >= sizeof clientReq->newFileName) {
            g_strfreev (parts);
            return false;
         }
         strcpy (clientReq->newFileName, value);
      }
      else if (g_str_has_prefix (parts[i], "from=")) {
         char *end; const char *value = parts[i]+5;
         if (*value < '0' || *value > '9') { g_strfreev(parts); return false; }
         unsigned long long n = strtoull (value, &end, 10);
         if (*end || n > 100000000ULL) { g_strfreev(parts); return false; }
         clientReq->trackFrom = (size_t)n;
      }
      else if (g_str_has_prefix (parts[i], "file=")) {
         const char *value = parts[i] + strlen ("file=");
         if (strlen (value) >= sizeof clientReq->fileName) {
            g_strfreev (parts);
            return false;
         }
         strcpy (clientReq->fileName, value);
      }
      else if (sscanf (parts[i], "model=%255s", clientReq->model) == 1);                        // grib model
      else if (sscanf (parts[i], "grib=%255s", clientReq->gribName) == 1);                      // grib name
      else if (g_str_has_prefix (parts[i], "mostComplete=true")) clientReq->mostComplete = true;   // choice of most complete Grib
      else if (g_str_has_prefix (parts[i], "mostComplete=false")) clientReq->mostComplete = false; // default is most recent
      else if (sscanf (parts[i], "currentGrib=%255s", clientReq->currentGribName) == 1);        // current grib name may be empty
      else if (sscanf (parts[i], "dir=%255s",   clientReq->dirName) == 1);                      // directory name
      else if (g_str_has_prefix (parts[i], "dir=")) 
         strlcpy (clientReq->dirName, parts [i] + strlen ("dir="), sizeof clientReq->dirName);  // default empty works
      else if (g_str_has_prefix (parts[i], "feedback=")) 
         strlcpy (clientReq->feedback, parts [i] + strlen ("feedback="), sizeof clientReq->feedback);
      else if (g_str_has_prefix (parts[i], "onlyUV=true")) clientReq->onlyUV = true;            // Default false
      else if (g_str_has_prefix (parts[i], "onlyUV=false")) clientReq->onlyUV = false;          // Default false
      else if (g_str_has_prefix (parts[i], "isoc=true")) clientReq->isoc = true;                // Default false
      else if (g_str_has_prefix (parts[i], "isoc=false")) clientReq->isoc = false;              // Default false
      else if (g_str_has_prefix (parts[i], "forbid=true")) clientReq->forbid = true;            // Default false
      else if (g_str_has_prefix (parts[i], "forbid=false")) clientReq->forbid = false;          // Default false
      else if (g_str_has_prefix (parts[i], "withWaves=true")) clientReq->withWaves = true;      // Default false
      else if (g_str_has_prefix (parts[i], "withWaves=false")) clientReq->withWaves = false;    // Default false
      else if (g_str_has_prefix (parts[i], "withCurrent=true")) clientReq->withCurrent = true;  // Default false
      else if (g_str_has_prefix (parts[i], "withCurrent=false")) clientReq->withCurrent = false;// Default false
      else if (g_str_has_prefix (parts[i], "sortByName=true")) clientReq->sortByName = true;    // Default false
      else if (g_str_has_prefix (parts[i], "sortByName=false")) clientReq->sortByName = false;  // Default false
      else if (g_str_has_prefix (parts[i], "onlyFirst=true")) clientReq->onlyFirst = true;      // Default false
      else if (g_str_has_prefix (parts[i], "onlyFirst=false")) clientReq->onlyFirst = false;    // Default false/
      else if (g_str_has_prefix (parts[i], "VR=false"))  clientReq->VR = false;                 // Default false
      else if (g_str_has_prefix (parts[i], "VR=true"))   clientReq->VR = true;                  // Default false      
      else if (sscanf (parts[i], "alphaVR=%lf",          &clientReq->alphaVR) == 1);            // For VR: blending GFS coefficient       
      else if (sscanf (parts[i], "staminaVR=%lf",        &clientReq->staminaVR) == 1);          // stamina Virtual Regatta
      else if (sscanf (parts[i], "motorSpeed=%lf",       &clientReq->motorSpeed) == 1);         // motor speed
      else if (sscanf (parts[i], "threshold=%lf",        &clientReq->threshold) == 1);          // threshold for motor
      else if (sscanf (parts[i], "nightEfficiency=%lf",  &clientReq->nightEfficiency) == 1);    // efficiency at night
      else if (sscanf (parts[i], "dayEfficiency=%lf",    &clientReq->dayEfficiency) == 1);      // efficiency daylight
      else if (sscanf (parts[i], "xWind=%lf",            &clientReq->xWind) == 1);              // xWind factor
      else if (sscanf (parts[i], "maxWind=%lf",          &clientReq->maxWind) == 1);            // max Wind
      else if (sscanf (parts[i], "constWindTws=%lf",     &clientReq->constWindTws) == 1);       // const Wind TWS
      else if (sscanf (parts[i], "constWindTwd=%lf",     &clientReq->constWindTwd) == 1);       // const Wind TWD
      else if (sscanf (parts[i], "constWave=%lf",        &clientReq->constWave) == 1);          // const Waves
      else if (sscanf (parts[i], "constCurrentS=%lf",    &clientReq->constCurrentS) == 1);      // const current speed
      else if (sscanf (parts[i], "constCurrentD=%lf",    &clientReq->constCurrentD) == 1);      // const current direction 
      else if (sscanf (parts[i], "constCurrentD=%lf",    &clientReq->constCurrentD) == 1);      // const current direction      
      else if (sscanf (parts[i], "constCurrentD=%lf",    &clientReq->constCurrentD) == 1);      // const current direction 
      else if (g_str_has_prefix (parts[i], "n=")) {
         char *end;
         errno = 0;
         long n = strtol (parts[i] + 2, &end, 10);
         if (end == parts[i] + 2 || *end || errno == ERANGE || n < INT_MIN || n > INT_MAX) {
            g_strfreev(parts);
            return false;
         }
         clientReq->n = (int)n; // Type 2 or 22
      }
      else fprintf (stderr, "In decodeFormReq Unknown value: %s\n", parts [i]);
   }
   const bool validGribGet = clientReq->type != REQ_GRIB_GET || validateGribGetForm(parts, clientReq);
   g_strfreev (parts);
   return validGribGet && validateClientRequest (clientReq);
}

/*! Generate Json array for polygon */
static void polygonToJson (MyPolygon *po, char *str, size_t maxLen) {
   const int n = po->n;
   char temp [128];
   double lat, lon;

   strlcpy (str, "  [", maxLen);
   for (int k = 0; k < n; k++) {
      lat = (po->points [k].lat);
      lon = (po->points [k].lon);
      snprintf (temp, sizeof temp, "[%.4lf, %.4lf]%s", lat, lon, (k < n-1) ? ", " : "");
      strlcat (str,temp, maxLen); 
   }
   strlcat (str, "]", maxLen);
}

/*! Exclusion zone is an array of polygons */
void forbidToJson (char *res, size_t maxLen) {
   char str [1000];
   strlcpy (res, "[\n", maxLen);
   printf ("Number of polygon: %d\n", par.nForbidZone);
   
   for (int i = 0; i < par.nForbidZone; i++) {
      polygonToJson (&forbidZones [i], str, sizeof str);
      strlcat (res, str, maxLen);
      if (i < par.nForbidZone -1) strlcat (res, ",", maxLen);
      strlcat (res, "\n", maxLen);
   }
   strlcat (res, "]\n", maxLen);
}

static inline double round4(double x) {
   return round(x * 10000.0) / 10000.0;
}

/*!
 * update Grib file if required 
 */
bool updateWindGrib (ClientRequest *clientReq, char *checkMessage, size_t maxLen) {
   char strGrib [MAX_SIZE_FILE_NAME];
   if (clientReq->gribName [0] == '\0') return false;
   // change grib if requested MAY TAKE TIME !!!!
   if (!buildSafeRootName ("grib", clientReq->gribName, strGrib, sizeof strGrib)) {
      snprintf (checkMessage, maxLen, "Invalid Wind Grib file");
      return false;
   }
   printf ("Grib Found: %s\n", strGrib);
   if (strcmp (par.gribFileName, strGrib) != 0 || !zone.wellDefined || !tGribData[WIND]) {
      if (readGribAll (strGrib, &zone, WIND)) {
         strlcpy (par.gribFileName, strGrib, sizeof par.gribFileName);
         printf ("Grib loaded   : %s\n", strGrib);
      }
      else {
         snprintf (checkMessage, maxLen, "3: Error reading Grib: %s", clientReq->gribName);
         printf ("In updateWindGrib: Error reading Grib: %s\n", clientReq->gribName);
         return false;
      }
   }  
   return true;
}

/*!
 * update current file if required 
 */
bool updateCurrentGrib (ClientRequest *clientReq, char *checkMessage, size_t maxLen) {
   char strGrib [MAX_SIZE_FILE_NAME];
   char directory [MAX_SIZE_DIR_NAME];
   if (par.VR) return false;
   if (! clientReq->withCurrent) return false;
   if (clientReq->currentGribName [0] == '\0') {
      snprintf (directory, sizeof directory, "%s%scurrentgrib", par.workingDir, hasSlash (par.workingDir) ? "" : "/"); 
      if (!mostRecentFile (directory, ".gr", "", clientReq->currentGribName, sizeof clientReq->currentGribName)) {
         snprintf (checkMessage, maxLen, "4: No current grib file");
         return false;
      };
   }
   if (!buildSafeRootName ("currentgrib", clientReq->currentGribName, strGrib, sizeof strGrib)) {
      snprintf (checkMessage, maxLen, "Invalid Current Grib file");
      return false;
   }
   printf ("Current Grib Found: %s\n", strGrib);
   if (strcmp (par.currentGribFileName, strGrib) != 0 || !currentZone.wellDefined || !tGribData[CURRENT]) {
      printf ("current readGrib: %s\n", strGrib);
      if (readGribAll (strGrib, &currentZone, CURRENT)) {
         strlcpy (par.currentGribFileName, strGrib, sizeof par.currentGribFileName);
         printf ("Current Grib loaded   : %s\n", strGrib);
      }
      else {
         snprintf (checkMessage, maxLen, "4bis: Error reading Current Grib: %s", clientReq->currentGribName);
         return false;
      }
   }
   return true;
}

/*! 
 * information associated to coord (lat lon)
 * isSea, isSeaTolerant, grib wind and current
 */
void infoCoordToJson (double lat, double lon, ClientRequest *clientReq, char *res, size_t maxLen) {
   const int MIN_TIME_STEP = 3600 / 10;
   const int MAX_TIME_STEP = 3600 * 24;
   char str [MAX_SIZE_MESS] = "";
   const bool sea = isSea (tIsSea, lat, lon);
   const bool seaTolerant = isSeaTolerant (tIsSea, lat, lon);
   double durationInHours;
   time_t epochStart;
   double u, v, g, w, uCurr, vCurr, twd, tws, tcd, tcs;
   char directory [MAX_SIZE_DIR_NAME];
   int timeStep = clientReq->timeStep == 0 ? 3600 : clientReq->timeStep; // default value 1 hour
                                                                              
   par.VR = clientReq->VR;
   if (par.VR) par.alphaVR = clientReq->alphaVR; 
   if ((timeStep < MIN_TIME_STEP || timeStep > MAX_TIME_STEP)) {
      snprintf (res, maxLen, "{\"_Error\": \"Invalid timeStep: %d\"}\n", timeStep);
      return;
   }

   if (par.VR && (!isfinite(par.alphaVR) || par.alphaVR < 0.0 || par.alphaVR > 1.0)) {
      snprintf (res, maxLen, "{\"_Error\": \"VR: Invalid alphaVR: %f\"}\n", par.alphaVR);
      return;
   }
   if (par.VR && strstr (gribReaderVersion (), "ECCODES") == NULL) {   
      snprintf(res, maxLen, "{\"_Error\": \"VR: ECCODES required\"}\n");
      return;
   }
   if (par.VR) {
      if (!ensureVrGribsLoaded(str, sizeof str)) {
         snprintf (res, maxLen, "{\"_Error\": \"%s\"}\n", str);         
         return;
      }
   }
   else {
      if (clientReq->model [0] != '\0' && clientReq->gribName [0] == '\0') { // there is a model specified but no grib file
         snprintf (directory, sizeof directory, "%s%sgrib", par.workingDir, hasSlash (par.workingDir) ? "" : "/"); 
         if (!selectModelGrib (directory, clientReq->model, clientReq->mostComplete, clientReq->gribName, sizeof clientReq->gribName)) {
             snprintf (res, maxLen, "{\"_Error\": \"No %sgrib file with model: %s\"}\n",
                       clientReq->mostComplete ? "dated forecast " : "", clientReq->model);
             return;
         };
       }
       updateWindGrib(clientReq, str, sizeof str);
       if (str[0] != '\0') {
         snprintf (res, maxLen, "{\"_Error\": \"%s\"}\n", str);                  
         return;
       };
   }
   if (zone.nTimeStamp == 0) {
      errorToJson(res, maxLen, "No wind GRIB loaded");
      return;
   }
   const bool wind = isInZone (lat, lon, &zone);
   const bool current = isInZone (lat, lon, &currentZone);
   // start time, duration and end time  calculation
   const time_t epochGribStart = gribDateTimeToEpoch (zone.dataDate [0], zone.dataTime [0]);

   if (clientReq->epochStart == 0) epochStart = epochGribStart; // default value if empty is beginning of grib
   else if (clientReq->epochStart < 0) epochStart = time (NULL); // now 
   else epochStart = clientReq->epochStart;
   if (epochStart < epochGribStart) {
      snprintf (res, maxLen, "{\"_Error\": \"Start Time should be after Grib beginning\"}\n"); 
      return;
   }
   if (epochStart > epochGribStart + 3600.0 * zone.timeStamp[zone.nTimeStamp - 1]) {
    snprintf(res, maxLen,
        "{\"_Error\": \"Start Time should be before Grib end\"}\n");
    return;
   }

   double startTimeInHours = (epochStart - epochGribStart) / 3600.0;
   printf ("Start Time in Hours after Grib: %.2lf\n", startTimeInHours);

   double availableHours = floor(zone.timeStamp[zone.nTimeStamp - 1] - startTimeInHours) + 1;

   durationInHours = clientReq->n <= 0
       ? availableHours
       : MIN(clientReq->n, availableHours);

   double endTimeInHours = startTimeInHours + durationInHours;

   // get grib file and old grib (for VR)
   char *gribBaseName = g_path_get_basename (par.gribFileName);
   char *gribVRoldBaseName = par.VR ? g_path_get_basename(gribVRoldFileName) : g_strdup("");

   snprintf (res, maxLen, "{\n"
      "  \"lat\": %lf, \"lon\": %lf,\n" 
      "  \"isSea\": %s,\n  \"isSeaTolerant\": %s,\n  \"inWind\": %s,\n  \"inCurrent\": %s,\n"
      "  \"epochStart\": %ld,\n  \"epochGribStart\": %ld,\n  \"epochEnd\": %ld,\n  \"timesStep\": %d,\n"
      "  \"VR\": %s,\n  \"alphaVR\": %.2lf,\n"
      "  \"grib\": \"%s\",\n  \"gribVRold\": \"%s\",\n"
      "  \"comment\": \"[u, v, g, w, ucurr, vcurr, twd, tws]\",\n"
      "  \"meteoArray\": [\n", 
      lat, lon, sea ? "true" : "false", seaTolerant ? "true": "false", wind ? "true": "false", current ? "true": "false", 
      epochStart, epochGribStart, epochStart + (long) ((durationInHours - 1) * 3600.0), timeStep,
      par.VR ? "true" : "false", par.VR ? par.alphaVR : 0.0,
      gribBaseName, gribVRoldBaseName); 

   double tDeltaCurrent = zoneTimeDiff (&currentZone, &zone); // global variable
   const double timeStepInHours = timeStep / 3600.0;

   for (double t = startTimeInHours; t < endTimeInHours; t += timeStepInHours) {   
      findWindGrib (lat, lon, t, &u, &v, &g, &w, &twd, &tws);
      findCurrentGrib (lat, lon, t - tDeltaCurrent, &uCurr, &vCurr, &tcd, &tcs);      
      snprintf(str, sizeof str, "    [%g, %g, %g, %g, %g, %g, %g, %g]%s\n", 
          round4(u), round4(v), round4(g), round4(w), round4(uCurr), round4(vCurr), round4(twd), round4(tws), (t < endTimeInHours - timeStepInHours) ? "," : "");
      strlcat (res, str, maxLen);
   }
   strlcat (res, "  ]\n}\n", maxLen);
   free(gribBaseName);
   free(gribVRoldBaseName);
}

/*! check validity of parameters */
bool checkParamAndUpdate (ClientRequest *clientReq, char *checkMessage, size_t maxLen) {
   char strPolar [MAX_SIZE_FILE_NAME];
   char directory [MAX_SIZE_DIR_NAME];
   checkMessage  [0] = '\0';
   // printf ("startInfo after: %s, startTime: %lf\n", asctime (&startInfo), par.startTimeInHours);
   if (!clientReq->hasBoat) {
      snprintf (checkMessage, maxLen, "1: No boat");
      return false;
   }
   if (clientReq->nWp == 0  && clientReq->type == REQ_ROUTING) {
      snprintf (checkMessage, maxLen, "1bis: no Waypoints");
      return false;
   }

   if (clientReq->type == REQ_ROUTING) {
      if (!validRoutingAlgo(clientReq->algo)) {
         snprintf(checkMessage, maxLen, "Unsupported routing algorithm %d (allowed: 1, 2, 3, 4, 7, 8)", clientReq->algo);
         return false;
      }
      const long long maxPenalty = (long long) MAX (clientReq->penalty0, clientReq->penalty1) + clientReq->penalty2;
      if (clientReq->timeStep <= maxPenalty) {
         snprintf (checkMessage, maxLen,
            "Time step (%d s) must be greater than maximum maneuver penalty (%lld s)", clientReq->timeStep, maxPenalty);
         return false;
      }
   }
   par.allwaysSea = !clientReq->forbid;
   par.cogStep = MAX (1, clientReq->cogStep);
   par.cogRange = clientReq->cogRange;
   par.algo = clientReq->algo; 
   par.nSectors = clientReq->nSectors; 
   par.penalty0 = clientReq->penalty0;  // seconds
   par.penalty1 = clientReq->penalty1;  // seconds 
   par.penalty2 = clientReq->penalty2;  // seconds
   par.motorSpeed = clientReq->motorSpeed;
   par.threshold = clientReq->threshold;
   par.nightEfficiency = clientReq->nightEfficiency;
   par.dayEfficiency = clientReq->dayEfficiency;
   par.xWind = clientReq->xWind;
   par.maxWind = clientReq->maxWind;
   par.withWaves = clientReq->withWaves;
   par.withCurrent = clientReq->withCurrent;
   par.constWindTws = clientReq->constWindTws;
   par.constWindTwd = clientReq->constWindTwd;
   par.constWave = clientReq->constWave;
   par.constCurrentS = clientReq->constCurrentS;
   par.constCurrentD = clientReq->constCurrentD;
   par.staminaVR = clientReq->staminaVR;   
   par.VR = clientReq->VR;
   par.alphaVR = clientReq->alphaVR;
   par.shipIndexVR = clientReq->n;

   if (par.VR && (par.withCurrent || par.withWaves)) { 
       snprintf (checkMessage, maxLen, "VR: Error incompatibe parameter with VR mode");
       return false;
   }

   if (par.VR && (!isfinite(par.alphaVR) || par.alphaVR < 0.0 || par.alphaVR > 1.0)) {
       snprintf (checkMessage, maxLen, "VR: Invalid alphaVR: %f", par.alphaVR);
       return false;
   }
   if (par.VR && strstr (gribReaderVersion (), "ECCODES") == NULL) {   
       snprintf (checkMessage, maxLen, "VR: ECCODES required");
       return false;
   }
   // change polar if requested
   if (clientReq->polarName [0] != '\0') {
      if (!buildSafeRootName ("pol", clientReq->polarName, strPolar, sizeof strPolar)) {
         snprintf (checkMessage, maxLen, "Invalid Polar file");
        return false;
      }
      printf ("polar found: %s\n", strPolar);
      if (strcmp (par.polarFileName, strPolar) != 0) {
         printf ("read polar: %s\n", strPolar);
         if (readPolar (strPolar, &polMat, &sailPolMat, checkMessage, maxLen)) {
            strlcpy (par.polarFileName, strPolar, sizeof par.polarFileName);
            printf ("Polar loaded   : %s\n", strPolar);
         }
         else {
            snprintf (checkMessage, maxLen, "2: Error reading Polar: %s", clientReq->polarName);
            return false;
         }
      }  
   }
   if ((clientReq->wavePolName [0] != '\0') && (clientReq-> withWaves)) {
      buildRootName (clientReq->wavePolName, strPolar, sizeof strPolar);
      if (!buildSafeRootName ("wavepol", clientReq->wavePolName, strPolar, sizeof strPolar)) {
         snprintf (checkMessage, maxLen, "Invalid Wave Polar file");
         return false;
      }
      printf ("wave polar found: %s\n", strPolar);
      if (strcmp (par.wavePolFileName, strPolar) != 0) {
         printf ("read wave polar: %s\n", strPolar);
         if (readPolar (strPolar, &wavePolMat, NULL, checkMessage, maxLen)) {
            strlcpy (par.wavePolFileName, strPolar, sizeof par.wavePolFileName);
            printf ("Wave Polar loaded : %s\n", strPolar);
         }
         else {
            snprintf (checkMessage, maxLen, "2: Error reading Wave Polar: %s", clientReq->wavePolName);
            return false;
         }
      }  
   }
   if (par.VR) {
      if (!ensureVrGribsLoaded(checkMessage, maxLen)) return false;
   }
   else {
      if (clientReq->model [0] != '\0' && clientReq->gribName [0] == '\0') { // there is a model specified but no grib file
         snprintf (directory, sizeof directory, "%s%sgrib", par.workingDir, hasSlash (par.workingDir) ? "" : "/"); 
         if (!selectModelGrib (directory, clientReq->model, clientReq->mostComplete, clientReq->gribName, sizeof clientReq->gribName)) {
             snprintf (checkMessage, maxLen, "0: No %sgrib file with model: %s",
                       clientReq->mostComplete ? "dated forecast " : "", clientReq->model);
             return false;
         };
       }
       updateWindGrib(clientReq, checkMessage, maxLen);
       if (checkMessage[0] != '\0') return false;

       updateCurrentGrib(clientReq, checkMessage, maxLen);
       if (checkMessage[0] != '\0') return false;  
   }

   if (clientReq->epochStart <= 0) clientReq->epochStart = time (NULL); // default value if empty is now
   const time_t theTime0 = gribDateTimeToEpoch (zone.dataDate [0], zone.dataTime [0]);
   par.startTimeInHours = (clientReq->epochStart - theTime0) / 3600.0;
   printf ("Start Time Epoch: %ld, theTime0: %ld\n", clientReq->epochStart, theTime0);
   printf ("Start Time in Hours after Grib: %.2lf\n", par.startTimeInHours);
   char *gribBaseName = g_path_get_basename (par.gribFileName);

   if (!par.allwaysSea && !isSeaTolerant(tIsSea, clientReq->boat.lat, clientReq->boat.lon)) {
      snprintf(checkMessage, maxLen,
         "5: Competitor not in sea., name: %s, lat: %.6lf, lon: %.6lf",
         clientReq->boat.name, clientReq->boat.lat, clientReq->boat.lon);
      free(gribBaseName);
      return false;
   }
   if (!isInZone(clientReq->boat.lat, clientReq->boat.lon, &zone) && par.constWindTws == 0.0) {
      snprintf(checkMessage, maxLen,
         "6: Competitor not in Grib wind zone., grib: %s, bottomLat: %.2lf, leftLon: %.2lf, topLat: %.2lf, rightLon: %.2lf",
         gribBaseName, zone.latMin, zone.lonLeft, zone.latMax, zone.lonRight);
      free(gribBaseName);
      return false;
   }

   for (int i = 0; i < clientReq->nWp; i += 1) {
      if (! par.allwaysSea && ! isSeaTolerant (tIsSea, clientReq->wp [i].lat, clientReq->wp [i].lon)) {
         snprintf (checkMessage, maxLen, 
            "7: WP or Dest. not in sea, lat: %.2lf, lon: %.2lf",
            clientReq->wp [i].lat, clientReq->wp [i].lon);
         free (gribBaseName);
         return false;
      }
      if (! isInZone (clientReq->wp [i].lat , clientReq->wp [i].lon , &zone) && (par.constWindTws == 0.0)) {
         snprintf (checkMessage, maxLen, 
            "8: WP or Dest. not in Grib wind zone:  %s, bottomLat: %.2lf, leftLon: %.2lf, topLat: %.2lf, rightLon: %.2lf",
            gribBaseName, zone.latMin, zone.lonLeft, zone.latMax, zone.lonRight);
         free (gribBaseName);
         return false;
      }
   }
   for (int i = 0; i < clientReq->nWp -1; i += 1) {
      wayPoints.t[i].lat = clientReq->wp [i].lat; 
      wayPoints.t[i].lon = clientReq->wp [i].lon; 
   }
   wayPoints.n = MAX(0, clientReq->nWp - 1);
   
   if ((par.constWindTws == 0.0) && ((par.startTimeInHours < 0) || (par.startTimeInHours > zone.timeStamp [zone.nTimeStamp -1]))) {
         snprintf (checkMessage, maxLen, "9: start Time not in Grib time window");
      free (gribBaseName);
      return false;
   }

   if (par.constWindTws > 0) {
      par.gribFileName [0] = '\0';
      gribVRoldFileName[0] = '\0';
   }

   par.tStep = clientReq->timeStep / 3600.0;
   strlcpy(par.boatName, clientReq->boat.name, sizeof par.boatName);
   par.pOr.lat = clientReq->boat.lat;
   par.pOr.lon = clientReq->boat.lon;
   par.pOr.amure = clientReq->initialAmure;
   if (clientReq->nWp > 0) {
      par.pDest.lat = clientReq->wp [clientReq->nWp-1].lat;
      par.pDest.lon = clientReq->wp [clientReq->nWp-1].lon;
   }
   free (gribBaseName);
   return true;
}

/*!
 * \brief Approximate great-circle segment length in nautical miles.
 *
 * This function estimates the distance between two geographic points
 * (lat0, lon0) and (lat1, lon1) in nautical miles (NM) using a local
 * equirectangular projection. For routing validation this is accurate
 * enough and cheaper than a full haversine.
 * Latitudes and longitudes are expressed in decimal degrees.
 * \return Approximate distance in nautical miles.
 */
static double approxSegmentLengthNm(double lat0, double lon0, double lat1, double lon1) {
   const double dlatDeg = lat1 - lat0;
   const double dlonDeg = lon1 - lon0;
   const double latMidRad = ((lat0 + lat1) * 0.5) * DEG_TO_RAD;
   const double dlatNm = dlatDeg * 60.0;
   const double dlonNm = dlonDeg * 60.0 * cos(latMidRad);
   return hypot(dlatNm, dlonNm);
}
/*!
 * \brief Check if the straight segment between (lat0, lon0) and (lat1, lon1)
 *        stays entirely over allowed sea areas.
 *
 * The function samples intermediate points along the geodesic segment
 * (approximated as a straight interpolation in lat/lon space) and calls
 * isSea(lat, lon) on each sample.
 *
 * Rationale:
 * - Each endpoint is already supposed to be valid water, but in practice
 *   a straight line between two valid nodes may cross land (e.g. cutting
 *   across a headland or an island).
 * - We discretize the segment into small steps in nautical miles (NM).
 *   Finer step -> safer, but more calls to isSea().
 *
 * Assumptions:
 * - isSea(lat, lon) is fast (array lookup).
 * - Lat/lon variations between the two points are small enough that
 *   linear interpolation in degrees is acceptable for validation.
 *
 * \param lat0 start latitude  in decimal degrees
 * \param lon0 start longitude in decimal degrees
 * \param lat1 end latitude    in decimal degrees
 * \param lon1 end longitude   in decimal degrees
 *
 * \return true  if all sampled points are at sea (and not in forbidden areas)
 * \return false if any sampled point is on land / forbidden
 */
static bool segmentOverSea(double lat0, double lon0, double lat1, double lon1) {
   // 1. Defensive check on endpoints */
   const double epsilon = 1e-12;
   if (!isSea (tIsSea, lat0, lon0)) return false;
   if (!isSea (tIsSea, lat1, lon1)) return false;

   // 2. Degenerate segment (same point or extremely close) */
   const double dlat = lat1 - lat0;
   const double dlon = lon1 - lon0;
   if (fabs(dlat) < epsilon  && fabs(dlon) < epsilon) return true; // Same point, already tested */

   // 3. Estimate segment length in NM */
   double lengthNm = approxSegmentLengthNm(lat0, lon0, lat1, lon1);

   // 4. Choose max spacing between checks.
   const double stepNm = 1.0;

   // 5. Compute how many intervals we need.
   int steps = (int)ceil(lengthNm / stepNm);
   steps = CLAMP (steps, 1, 2000); // hard cap to avoid crazy loops
   
   //Sample intermediate points.  We skip i=0 and i=steps because those are endpoints, already checked.
   for (int i = 1; i < steps; i++) {
      const double t = (double)i / (double)steps;
      const double lat = lat0 + t * (lat1 - lat0);   // Linear interpolation in lat/lon space.
      const double lon = lon0 + t * (lon1 - lon0);
      if (!isSea(tIsSea, lat, lon)) return false;
   }
   return true;
}

/*!
 * \brief Check that every consecutive segment of a route is fully over sea.
 *
 * The route is assumed to be an ordered list of waypoints. For each pair
 * of consecutive waypoints, segmentOverSea() is called. If any segment
 * crosses land or a forbidden area, the function returns false.
 *
 * \param route pointer to SailRoute.
 * \return -1 if all segments are OK (sea only)
 * \return i  index of the first invalid segment [i -> i+1]
 */
static int checkRoute(const SailRoute *route) {
   if (!route || route->n < 3) return -1;
   for (int i = 0; i < route->n - 2; i++) {
      if (!segmentOverSea (route->t[i].lat, route->t[i].lon, route->t[i+1].lat, route->t[i+1].lon)) return i;
   }
   return -1;
}

/*! Generate JSON description of isochrones.
 *  Concatenate it to res.
 */
static char *isochronesToStrCatJson(char *res, size_t maxLen, bool forwardOnly) {
    const size_t initialLen = strnlen(res, maxLen);
    if (initialLen >= maxLen) return NULL;
    size_t pos = initialLen;
    const size_t limit = maxLen > 2 ? maxLen - 2 : 0;

    if (pos >= limit) return NULL;
    Pp *newIsoc = malloc(MAX_SIZE_ISOC_OPT * sizeof(Pp));
    if (newIsoc == NULL) { 
        fprintf(stderr,"isochronesToStrCatJson: allocation failed\n");
        return NULL;
    }

    // Macro locale : écriture directe à la fin du tampon
    #define APPEND_JSON(...) do {                         \
        if (pos >= limit) goto too_big;                   \
        int n = snprintf(res + pos, limit - pos,          \
                         __VA_ARGS__);                    \
        if (n < 0 || (size_t)n >= limit - pos)             \
            goto too_big;                                 \
        pos += (size_t)n;                                  \
    } while (0)

    const double axis = directCap(par.pOr.lat, par.pOr.lon, par.pDest.lat, par.pDest.lon);
    APPEND_JSON(",\n\"_isoc\": [\n");
    for (int i = 0; i < nIsoc; i++) {
        APPEND_JSON("  [\n");
        const int max = isocSize[i];
        if (max < 0 || max > MAX_SIZE_ISOC_OPT) goto too_big;

        const Pp *src = isochroneAt(i);
        if (!src) goto too_big;
        int nDisplay = max;
        int first = 0;
        const Pp *display = src;

        // The first isochrone is already in cap generation order.
        if (i > 0) {
            int best[MAX_N_SECTORS];

            // Select the best point in each sector
            for (int s = 0; s < par.nSectors; s++)
                best[s] = -1;

            for (int j = 0; j < max; j++) {
                // Hide points behind the origin for display only.
                if (forwardOnly) {
                    const double cap = orthoCap(par.pOr.lat, par.pOr.lon, src[j].lat, src[j].lon);
                    if (cos(DEG_TO_RAD * (cap - axis)) < -1e-12) continue;
                }
                const int s = src[j].sector;
                if (s < 0 || s >= par.nSectors) continue;

                if (best[s] < 0 || src[j].score > src[best[s]].score)
                    best[s] = j;
            }

            // Build display isochrone in sector order
            nDisplay = 0;
            for (int s = 0; s < par.nSectors; s++) {
                if (best[s] >= 0)
                    newIsoc[nDisplay++] = src[best[s]];
            }

            // Preserve single-point isochrones
            if (max == 1 && !forwardOnly) {
                newIsoc[0] = src[0];
                nDisplay = 1;
            }

            // Find largest gap for angular sectors
            first = 0;
            if (par.algo != 7 && par.algo != 8 && nDisplay > 1) {
                double maxDist = -1.0;

                for (int j = 0; j < nDisplay; j++) {
                    const int next = (j + 1) % nDisplay;
                    const double d = orthoDist(
                        newIsoc[j].lat, newIsoc[j].lon,
                        newIsoc[next].lat, newIsoc[next].lon);

                    if (d > maxDist) {
                        maxDist = d;
                        first = next;
                    }
                }
            }

            display = newIsoc;
        }

        // Serialize display isochrone
        for (int k = 0; k < nDisplay; k++) {
            const Pp *pt = &display[(first + k) % nDisplay];

            APPEND_JSON("    [%.6lf, %.6lf, %" PRId64 ", %" PRId64 ", %d, %d]%s\n",
               pt->lat, pt->lon, pt->id, pt->father, k, pt->amure, (k < nDisplay - 1) ? "," : "");
        }   
        APPEND_JSON("  ]%s\n", (i < nIsoc - 1) ? "," : "");
    }

    APPEND_JSON("]");
    free(newIsoc);

    #undef APPEND_JSON
    return res;

too_big:
    // avoid Isochone add
    res[initialLen] = '\0';
    free(newIsoc);
    int n = snprintf(res + initialLen, maxLen - initialLen, ",\n\"_Warning_1\": \"No isochrone sent because too big!\"\n");
    if (n < 0 || (size_t)n >= maxLen - initialLen) return NULL;
    #undef APPEND_JSON
    return res;
}

/*! generate json description of track boats 
 * note: no boat Key if boat name is "noname" 
 */
char  *routeToJson (SailRoute *route, bool isoc, char *res, size_t maxLen) {
   char str [MAX_SIZE_MESS] = "";
   char boatKey [MAX_SIZE_LINE] = "";
   double twa, cog, twd;
   int nSeg = -1; // for checkRoute
   if (!res || maxLen < 4 || route->n <= 0 || !route->t) return NULL;

   char *gribBaseName = g_path_get_basename (par.gribFileName);
   char *gribVRoldBaseName = par.VR ? g_path_get_basename(gribVRoldFileName) : g_strdup("");
   char *gribCurrentBaseName = g_path_get_basename (par.currentGribFileName);
   char *polarBaseName = g_path_get_basename (par.polarFileName);
   char *wavePolarBaseName = g_path_get_basename (par.wavePolFileName);
   const bool hasBoatKey = par.boatName[0] && strcmp(par.boatName, "noname") != 0;
   snprintf (boatKey, sizeof boatKey, "\"%s\": {\n", par.boatName); 
 
   snprintf (res, maxLen, 
      "{\n" 
      "%s" // boat key if hasBoatKey
      "  \"duration\": %d,\n"
      "  \"totDist\": %.2lf,\n"
      "  \"epochStart\": %ld,\n"
      "  \"routingRet\": %d,\n"
      "  \"isocTimeStep\": %.2lf,\n"
      "  \"calculationTime\": %.4lf,\n"
      "  \"algo\": %d,\n"
      "  \"destinationReached\": %s,\n" 
      "  \"distToDest\": %.2lf,\n"
      "  \"lastPointInfo\": %s,\n"      
      "  \"lastStepDuration\": [",
      hasBoatKey ? boatKey : "", 
      (int) (route->duration * 3600), 
      route->totDist,
      clientReq.epochStart,
      route->ret,
      route->isocTimeStep * 3600,
      route->calculationTime,
      par.algo,
      (route->destinationReached) ? "true" : "false",
      route->distToDest,
      route->lastPointInfo
   );
   for (int i = 0; i < route->nWayPoints; i += 1) {
      snprintf (str, sizeof str, "%.4lf, ", route->lastStepWpDuration [i] * 3600.0);
      strlcat (res, str, maxLen);
   }
   const bool waves = isPresentGrib(&zone,"swh") && par.withWaves;
   snprintf (str, sizeof str,
      "%.4f],\n"
      "  \"motorDist\": %.2lf, \"starboardDist\": %.2lf, \"portDist\": %.2lf,\n"
      "  \"nSailChange\": %d, \"nAmureChange\": %d,\n" 
      "  \"bottomLat\": %.2lf, \"leftLon\": %.2lf, \"topLat\": %.2lf, \"rightLon\": %.2lf,\n"
      "  \"polar\": \"%s\",\n"
      "  \"wavePolar\": \"%s\",\n"
      "  \"grib\": \"%s\",\n"
      "  \"VR\": %s,\n"
      "  \"alphaVR\": %.4f,\n"
      "  \"gribVRold\": \"%s\",\n" 
      "  \"currentGrib\": \"%s\",\n"
      "  \"comment\": \"[wp, lat, lon, t, dist, sog, twd, tws, cog, twa, g, w, stamina, sail, motor, id, father]\",\n" 
      "  \"track\": [\n",
      route->lastStepDuration * 3600.0,
      route->motorDist, route->tribordDist, route->babordDist,
      route->nSailChange, route->nAmureChange,
      zone.latMin, zone.lonLeft, zone.latMax, zone.lonRight,
      polarBaseName, 
      (waves) ? wavePolarBaseName : "",  
      gribBaseName, 
      par.VR ? "true" : "false",
      par.VR ? par.alphaVR : 0.0,
      gribVRoldBaseName,   
      (par.withCurrent) ? gribCurrentBaseName : ""
   );
   strlcat (res, str, maxLen);
   free(polarBaseName);
   free(wavePolarBaseName);
   free(gribBaseName);
   free(gribCurrentBaseName);
   free(gribVRoldBaseName);

   for (int i = 0; i < route->n; i++) {
      if (route->t[i].sog > LIMIT_SOG)
         fprintf (stderr, "In routeToJson sog > LIMIT_SOG, lat = %.6lf, lon = %.6lf, sog = %.6lf, od = %.6lf\n",
            route->t[i].lat, route->t[i].lon, route->t[i].sog, route->t[i].od);

      twa = fTwa (route->t[i].lCap, route->t[i].twd);
      cog = norm360(route->t [i].oCap);
      twd = norm360(route->t[i].twd);
      if ((route->t[i].toIndexWp < -1) || (route->t[i].toIndexWp >= route->nWayPoints)) {
         printf ("In routeToJson, Error: toIndexWp outside range; %d\n", route->t[i].toIndexWp);
      } 
      char strStamina[32];

      if (par.VR) snprintf(strStamina, sizeof strStamina, "%.6f", route->t[i].stamina);
      else snprintf(strStamina, sizeof strStamina, "null");

      snprintf (str, sizeof str, 
         "    [%d, %.6f, %.6f, %.6f, %.6f, %.6f, %.6f, %.6f, %.6f, %.6f, %.6f, %.6f, %s, \"%s\", %s, %" PRId64 ", %" PRId64 "]%s\n",
         route->t[i].toIndexWp,
         route->t[i].lat, route->t[i].lon,
         route->t[i].time * 3600.0,
         route->t[i].od, route->t[i].sog, 
         twd ,route->t[i].tws, 
         cog, twa,
         route->t[i].g, route->t[i].w ,
         strStamina, 
         fSailName(route->t[i].sail), (route->t[i].motor) ? "true" : "false",
         route->t[i].id, route->t[i].father,
         (i < route-> n - 1) ? "," :""
      );
      strlcat (res, str, maxLen);
   }

   strlcat (res, "  ]", maxLen);   
   if (hasBoatKey) strlcat (res, "\n}", maxLen);

   nSeg = checkRoute (route);
   if (nSeg != -1) { // route is not OK
      fprintf (stderr, "In routeToSrJson, checkRoute warns bad segment (no sea): %d\n", nSeg);
      snprintf (str, sizeof str, ",\n\"_Warning_0\": \"route over sea or forbidden zone on segment: %d (%.2lf, %.2lf) to (%.2lf, %.2lf)\"\n", 
         nSeg, route->t[nSeg].lat, route->t[nSeg].lon, route->t[nSeg + 1].lat, route->t[nSeg + 1].lon);
      strlcat (res, str, maxLen);
   }
   if (isoc) {
      if (!isochronesToStrCatJson (res, maxLen - 2, route->nWayPoints == 0)) return NULL; // concat in res the isochrones
   }
   if (strlcat (res, "\n}\n", maxLen) >= maxLen) return NULL;
   return res;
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


/*! Size of allocated FlowP data with the current readers (no allocator overhead). */
static size_t gribMemoryBytes(const Zone *z, int flow) {
   if (!tGribData[flow] || z->nTimeStamp == 0 || z->nbLat <= 0 || z->nbLon <= 0) return 0;
   const size_t nTime = (size_t)z->nTimeStamp + (strstr(gribReaderVersion(), "ECCODES") != NULL);
   return sizeof(FlowP) * nTime * (size_t)z->nbLat * (size_t)z->nbLon;
}

/*! Shared diagnostics. port == 0 denotes the embedded C API. */
bool systemInfoToJson(const char *config, int port, const char *ip, const char *agent,
                      int level, bool trackActive, char *out, size_t maxLen) {
   if (!out || !maxLen) return false;
   const size_t windMem = gribMemoryBytes(&zone, WIND);
   const size_t oldWindMem = gribMemoryBytes(&zoneVRold, WIND_VR_OLD);
   const size_t currentMem = gribMemoryBytes(&currentZone, CURRENT);
   char *conf = jsonEscapeStrdup(config);
   char *client = jsonEscapeStrdup(ip);
   char *ua = jsonEscapeStrdup(agent);
   if (!conf || !client || !ua) {
      free(conf); free(client); free(ua);
      return errorToJson(out, maxLen, "Cannot encode system information");
   }
   int n = snprintf(out, maxLen,
      "{\n  \"Prog-version\": \"%s, %s, %s\",\n"
      "  \"Conf File\": \"%s: %s\",\n"
      "  \"API server port\": %d,\n"
      "  \"Grib Reader\": \"%s\",\n"
      "  \"Memory for Grib Wind\": %zu,\n"
      "  \"Memory for GribVrOld\": %zu,\n"
      "  \"Memory for Grib Current\": %zu,\n"
      "  \"Sea mask resolution (arcmin)\": %.1f,\n"
      "  \"Sea mask bitmap bytes\": %zu,\n"
      "  \"Compilation-date\": \"%s\",\n"
      "  \"Memory usage in bytes\": %" PRId64 ",\n"
      "  \"Client IP Address\": \"%s\",\n"
      "  \"User Agent\": \"%s\",\n"
      "  \"Authorization-Level\": %d",
      PROG_NAME, PROG_VERSION, PROG_AUTHOR, fileExists(config) ? "Exist" : "Unfound", conf,
      port, gribReaderVersion(), windMem, oldWindMem, currentMem,
      tIsSea ? 60.0 / tIsSea->resolution : 0.0, tIsSea ? tIsSea->nBytes : (size_t)0,
      __DATE__, memoryUsage(), client, ua, level);
   free(conf); free(client); free(ua);
   if (n < 0 || (size_t)n >= maxLen)
      return errorToJson(out, maxLen, "Output buffer too small for system information");
   if (port != 0) {
      size_t pos = (size_t)n;
      n = snprintf(out + pos, maxLen - pos,
         ",\n  \"PID\": %d,\n"
         "  \"authent\": %s,\n"
         "  \"gpsActivated\": %s,\n"
         "  \"aisActivated\": %s,\n"
         "  \"trackActivated\": %s,\n"
         "  \"gribSyncActivated\": %s", (int)getpid(),
         par.authent ? "true" : "false", par.nNmea > 0 ? "true" : "false",
         par.nNmea > 0 ? "true" : "false", trackActive ? "true" : "false",
         par.gribSync ? "true" : "false");
      if (n < 0 || (size_t)n >= maxLen - pos)
         return errorToJson(out, maxLen, "Output buffer too small for system information");
   }
   if (strlcat(out, "\n}\n", maxLen) >= maxLen)
      return errorToJson(out, maxLen, "Output buffer too small for system information");
   return true;
}

/*! Resolve an optional model selection, keeping an explicit filename first. */
static bool selectRequestedGrib (ClientRequest *req, char *outBuffer, size_t maxLen) {
   if (req->gribName[0]) return true;
   if (!req->model[0]) {
      errorToJson (outBuffer, maxLen, "No Grib");
      return false;
   }
   char directory[MAX_SIZE_DIR_NAME];
   if (!buildRootName ("grib", directory, sizeof directory) ||
       !selectModelGrib (directory, req->model, req->mostComplete,
                         req->gribName, sizeof req->gribName)) {
      errorToJson (outBuffer, maxLen, req->mostComplete ?
          "No dated forecast grib with requested model" : "No Grib with requested model");
      return false;
   }
   return true;
}


/*! Load the actual forecast even after a constant-wind simulation.
   A synthetic Zone must never be used to index a previous FlowP allocation.
   Error output is JSON; success leaves out empty. */
bool loadRequestedWindGrib(ClientRequest *req, char *out, size_t maxLen) {
   char message[MAX_SIZE_TEXT] = "";
   if (!req || !out || !maxLen) return false;
   out[0] = '\0';
   if (!selectRequestedGrib(req, out, maxLen)) return false;
   const double savedConstant = par.constWindTws;
   if (savedConstant != 0.0) par.gribFileName[0] = '\0'; // force real reload
   par.constWindTws = 0.0;
   const bool loaded = updateWindGrib(req, message, sizeof message);
   par.constWindTws = savedConstant;
   if (!loaded || !zone.wellDefined || !tGribData[WIND] ||
       zone.nbLat <= 0 || zone.nbLon <= 0 || !zone.nTimeStamp || !uvPresentGrib(&zone)) {
      errorToJson(out, maxLen, message[0] ? message : "Cannot load requested wind GRIB");
      return false;
   }
   return true;
}

/*! Returned array belongs to the caller. dataLen counts floats, not bytes. */
float *buildRequestedGribDump(ClientRequest *req, char *names, size_t namesLen,
                              size_t *dataLen, char *out, size_t maxLen) {
   *dataLen = 0;
   if (!loadRequestedWindGrib(req, out, maxLen)) return NULL;
   if (namesLen < 5) {
      errorToJson(out, maxLen, "Shortnames buffer too small");
      return NULL;
   }
   if (req->onlyUV) strlcpy(names, "uv", namesLen);
   else buildInitialOfShortNameList(&zone, names, namesLen);
   float *buf = buildUVGWarray(&zone, names, tGribData[WIND], dataLen);
   if (!buf || !*dataLen || *dataLen > SIZE_MAX / sizeof(float)) {
      free(buf);
      *dataLen = 0;
      errorToJson(out, maxLen, "Cannot build Grib array");
      return NULL;
   }
   return buf;
}

/*! Return GPX text using a private temporary file in the working directory. */
static bool exportGpx (char *outBuffer, size_t maxLen) {
   char fileName[MAX_SIZE_FILE_NAME], errMessage[MAX_SIZE_TEXT] = "";
   if (route.n <= 0 || !route.t)
      return errorToJson (outBuffer, maxLen, "No route");
   if (!buildRootName ("gpxroute-XXXXXX", fileName, sizeof fileName))
      return errorToJson (outBuffer, maxLen, "Invalid GPX path");
   int fd = mkstemp (fileName);
   if (fd < 0) return errorToJson (outBuffer, maxLen, "Cannot create GPX file in working directory");
   if (close (fd) != 0 || !exportRouteToGpx (&route, fileName)) {
      unlink (fileName);
      return errorToJson (outBuffer, maxLen, "Cannot export GPX route");
   }
   char *text = readTextFile (fileName, errMessage, sizeof errMessage);
   unlink (fileName);
   if (!text || !strstr (text, "</gpx>")) {
      free (text);
      return errorToJson (outBuffer, maxLen, errMessage[0] ? errMessage : "Empty or incomplete GPX route");
   }
   if (strlen (text) >= maxLen) {
      free (text);
      return errorToJson (outBuffer, maxLen, "Output buffer too small for GPX route");
   }
   strlcpy (outBuffer, text, maxLen);
   free (text);
   return true;
}


/*! Read text without silently truncating the response. */
static bool fileToBuffer(const char *path, char *out, size_t maxLen) {
   char message[MAX_SIZE_TEXT] = "";
   char *body = readTextFile(path, message, sizeof message);
   if (!body) return errorToJson(out, maxLen, message[0] ? message : "Cannot read file");
   if (strlen(body) >= maxLen) {
      free(body);
      return errorToJson(out, maxLen, "Output buffer too small for file contents");
   }
   strlcpy(out, body, maxLen);
   free(body);
   return true;
}

/*! Parameter export without an external program, used by either front end. */
static bool parametersRawToBuffer(bool yaml, char *out, size_t maxLen) {
   char path[MAX_SIZE_FILE_NAME];
   if (!buildRootName("routing-XXXXXX", path, sizeof path))
      return errorToJson(out, maxLen, "Invalid parameter file path");
   int fd = mkstemp(path);
   if (fd < 0) return errorToJson(out, maxLen, "Cannot create parameter file");
   if (close(fd) != 0 || !writeParam(path, false, false, yaml)) {
      unlink(path);
      return errorToJson(out, maxLen, "Cannot write parameter file");
   }
   bool ok = fileToBuffer(path, out, maxLen);
   unlink(path);
   if (ok && yaml && strncmp(out, "{\"_Error\"", 9) != 0) normalizeSpaces(out);
   return ok;
}

/*! Common application actions. No HTTP, authorization, mail or GPS/AIS here.
 * Caller must validate authorization (HTTP) and serialize access to globals.
 */
CommonRequestResult commonRequest(ClientRequest *req, char *out, size_t maxLen) {
   if (!req || !out || !maxLen) return COMMON_NO_REPLY;
   out[0] = '\0';
   bool ok = true;
   char path[MAX_SIZE_FILE_NAME];
   char message[MAX_SIZE_TEXT] = "";
   switch (req->type) {
   case REQ_ROUTING:
      if (!checkParamAndUpdate(req, message, sizeof message)) {
         ok = errorToJson(out, maxLen, message);
         break;
      }
      clientReq = *req;
      routingLaunch();
      if (route.ret == ROUTING_ERROR)
         ok = errorToJson(out, maxLen, "Routing failed");
      else if (!routeToJson(&route, clientReq.isoc, out, maxLen))
         ok = errorToJson(out, maxLen, "No route or output buffer too small");
      break;
   case REQ_ANGLE:
      if (!checkParamAndUpdate(req, message, sizeof message))
         ok = errorToJson(out, maxLen, message);
      else {
         clientReq = *req;
         routeAtAngle(&clientReq, out, maxLen);
      }
      break;
   case REQ_COORD:
      if (req->hasBoat) infoCoordToJson(req->boat.lat, req->boat.lon, req, out, maxLen);
      else ok = errorToJson(out, maxLen, "No Boat");
      break;
   case REQ_FORBID:
      forbidToJson(out, maxLen);
      break;
   case REQ_POLAR:
      if (!req->polarName[0]) polToStrJson(true, par.polarFileName, "polarName", out, maxLen);
      else if (buildSafeRootName("pol", req->polarName, path, sizeof path))
         polToStrJson(true, path, "polarName", out, maxLen);
      else if (buildSafeRootName("wavepol", req->polarName, path, sizeof path))
         polToStrJson(false, path, "wavePolarName", out, maxLen);
      else ok = errorToJson(out, maxLen, "Invalid Polar file");
      break;
   case REQ_GRIB:
      if (!selectRequestedGrib(req, out, maxLen)) {
         ok = out[0] != '\0';
         break;
      }
      if (buildSafeRootName("grib", req->gribName, path, sizeof path) ||
          buildSafeRootName("currentgrib", req->gribName, path, sizeof path))
         gribToStrJson(path, out, maxLen);
      else ok = errorToJson(out, maxLen, "Invalid Grib file");
      break;
   case REQ_PAR_RAW:
      if (req->model[0] == 'j') return COMMON_UNHANDLED; // server-specific yq conversion
      return parametersRawToBuffer(req->model[0] == 'y', out, maxLen) ? COMMON_REPLY : COMMON_NO_REPLY;
   case REQ_PAR_JSON:
      paramToStrJson(&par, out, maxLen);
      break;
   case REQ_DUMP_FILE:
      if (!req->fileName[0] || !buildRootName(req->fileName, path, sizeof path))
         ok = errorToJson(out, maxLen, "Invalid file name");
      else return fileToBuffer(path, out, maxLen) ? COMMON_REPLY : COMMON_NO_REPLY;
      break;
   case REQ_MARKS:
      if (!readMarkCSVToJson(par.marksFileName, out, maxLen)) {
         snprintf(message, sizeof message, "Reading Mark File %s", par.marksFileName);
         ok = errorToJson(out, maxLen, message);
      }
      break;
   case REQ_NEAREST_PORT:
      if (req->nWp > 0) nearestPortToStrJson(req->wp[0].lat, req->wp[0].lon, out, maxLen);
      else ok = errorToJson(out, maxLen, "No coordinates found");
      break;
   case REQ_CHECK_GRIB: {
      size_t len = strlen(req->gribName);
      bool hasGrib = len > 0 && req->gribName[len - 1] != '/';
      len = strlen(req->currentGribName);
      bool hasCurrent = len > 0 && req->currentGribName[len - 1] != '/';
      if (!hasGrib && !hasCurrent) {
         ok = errorToJson(out, maxLen, "Either wind grib or current grib required");
         break;
      }
      if (hasGrib && !updateWindGrib(req, out, maxLen)) break;
      req->withCurrent = hasCurrent;
      if (hasCurrent && !updateCurrentGrib(req, out, maxLen)) {
         if (!out[0]) ok = errorToJson(out, maxLen, "Cannot check current GRIB in current mode");
         break;
      }
      checkGribToStr(hasCurrent, out, maxLen);
      if (!out[0]) snprintf(out, maxLen, "All is OK for: %s %s\n", req->gribName, req->currentGribName);
      break;
   }
   case REQ_GPX_ROUTE:
      return exportGpx(out, maxLen) ? COMMON_REPLY : COMMON_NO_REPLY;
   default:
      return COMMON_UNHANDLED;
   }
   // Legacy serializers may fill the buffer without reporting a short write.
   // Reject such replies instead of returning potentially truncated JSON.
   if (ok && strlen(out) == maxLen - 1)
      ok = errorToJson(out, maxLen, "Output buffer too small");
   return ok ? COMMON_REPLY : COMMON_NO_REPLY;
}
