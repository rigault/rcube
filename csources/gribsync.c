#define _GNU_SOURCE
#include "gribsync.h"
#include <pthread.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <stdint.h>
#include <fcntl.h>
#include <curl/curl.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <errno.h>
#include <math.h>
#include <limits.h>
#include <dirent.h>      // DIR, opendir, readdir, closedir
                         
#include "glibwrapper.h"
#include "r3util.h"
#include "r3types.h"
#include "common.h"

#define SHORTNAMES                  "10u/10v/gust"

// NOAA parameters
#define NOAA_ROOT                   "GFS_Inter"
#define NOAA_DELAY                  4 // hours
#define NOAA_BASE_URL               "https://nomads.ncep.noaa.gov/cgi-bin/filter_gfs_0p25.pl"
#define MAX_STEP_NOAA               384 // 16 days

// ECMWF parameters
#define ECMWF_ROOT                  "ECMWF_Inter"
#define ECMWF_DELAY                 9 // hours
#define ECMWF_BASE_URL              "https://data.ecmwf.int/forecasts"
#define MAX_STEP_ECMWF              240 // 10 days

// METEO FRANCE parameters
#define METEO_FRANCE_ROOT           "METEO_FRANCE_Inter"
#define METEO_FRANCE_DELAY          5
#define METEO_FRANCE_BASE_URL       "https://meteofrance-pnt.s3.rbx.io.cloud.ovh.net/pnt/"
#define MAX_STEP_AROME              48  // 2 days
#define MAX_STEP_ARPEGE             102 // 4 days 6 hours
                                        
enum {NOAA = 1, ECMWF = 2, ARPEGE = 3, AROME = 4};
const int arpegeStepMin [] = {0, 25, 49, 73};
const int arpegeStepMax [] = {24, 48, 72, 102};

const bool verbose = false;

#define RESULT_SIZE   32768
#define SERVER_FILES  "https://rcube.ddns.net/files"
#define SERVER_API    "https://rcube.ddns.net/post-api/"
#define N_MODELS       5

#define JOB_PATH_SIZE (MAX_SIZE_DIR_NAME + MAX_SIZE_FILE_NAME + 128)
#define JOB_RESULT_SIZE 4096

/* REQ_GRIB_GET: fetch a wind forecast from its original provider. */
typedef struct {
   const char *name;
   int mode, delay, maxStep;
} GribModel;

static const GribModel windModels[] = {
   {"GFS",    NOAA,   NOAA_DELAY,         MAX_STEP_NOAA},
   {"ECMWF",  ECMWF,  ECMWF_DELAY,        MAX_STEP_ECMWF},
   {"ARPEGE", ARPEGE, METEO_FRANCE_DELAY, MAX_STEP_ARPEGE},
   {"AROME",  AROME,  METEO_FRANCE_DELAY, MAX_STEP_AROME}
};

typedef struct {
   char yyyy[5], mm[3], dd[3], hh[3];
} GribRun;

typedef struct {
   int id, requestedHours, targetStep;
   double topLat, leftLon, bottomLat, rightLon;
   char directory[JOB_PATH_SIZE];
   const GribModel *model;
   GribRun run;
} GribGetJob;

static pthread_mutex_t gribGetMutex = PTHREAD_MUTEX_INITIALIZER;
static int gribGetId = 0;
static bool gribGetRunning = false;
static char gribGetResult[JOB_RESULT_SIZE] = "{ \"state\": \"idle\"}\n";

static const char *MODELS[] = {"GFS", "ARPEGE", "AROME", "ECMWF", "RTOFS"};
static char result[RESULT_SIZE] = "null";

/* Keep curl initialized for the process lifetime: a download may be active in another thread. */
static pthread_once_t curlOnce = PTHREAD_ONCE_INIT;
static CURLcode curlInitCode;

static void initCurlOnce (void) { curlInitCode = curl_global_init (CURL_GLOBAL_DEFAULT); }
static bool ensureCurl (void) {
   return pthread_once (&curlOnce, initCurlOnce) == 0 && curlInitCode == CURLE_OK;
}

// Structure pour suivre l'écriture dans le buffer de sortie
typedef struct {
    char *buffer;
    size_t maxLen;
    size_t currentLen;
} WriteContext;

/*! check if item is in list */
static bool isInList (const char* list[], const char*item, size_t len) {
   for (size_t i = 0; i < len; i += 1)
      if (strcmp (item, list[i]) == 0) return true;
   return false;
}

/*! extracte size and file name from Json response */
static bool getNameSize (char *str, const char *model, char*name, size_t maxLen, size_t *fileSize) {
   *fileSize = 0; 
   name[0] = '\0';
   char *startName = strstr (str, model);
   if (!startName) return false;
   char *endName = strstr (startName, "\",");
   if (!endName) return false;
   *endName = '\0';
   strlcpy (name, startName, maxLen);
   *fileSize = strtol(endName + 2, NULL, 10);
   return true;
}

/*! callback called by libcurl when data available */
static size_t writeCallback(void *contents, size_t size, size_t nmemb, void *userp) {
    size_t realsize = size * nmemb;
    WriteContext *ctx = (WriteContext *)userp;

    if (ctx->currentLen + realsize >= ctx->maxLen) {  // check room in buffer +1  for final zero
        fprintf(stderr, "In writeCallBacl, Error : Buffer 'out' too small\n");
        return 0; // interrup transfer and generate error CURLE_WRITE_ERROR
    }
    memcpy(&(ctx->buffer[ctx->currentLen]), contents, realsize); // copy received data in buffer
    ctx->currentLen += realsize;
    ctx->buffer[ctx->currentLen] = '\0';
    return realsize;
}

/*! Use curl to download remote directory using Rcube API type=6 */
static bool getRemoteDir(const char *dir, bool onlyFirst, bool sortByName, const char *model, char *out, size_t maxLen) {
    if (!dir || !out || maxLen == 0 || !ensureCurl ()) return false;

    CURL *curl = curl_easy_init();
    if (!curl) return false;

    // Initiazation writing context
    out[0] = '\0';
    WriteContext ctx = {.buffer = out, .maxLen = maxLen, .currentLen = 0 };

    // build POST string "type=6&dir=...&sortByName=..."
    char postFields[1024];
    int written = snprintf(postFields, sizeof(postFields), "type=6&dir=%s&model=%s&sortByName=%s&onlyFirst=%s",
                           dir, model, sortByName ? "true" : "false", onlyFirst ? "true": "false");
    // CheckPOST parameter are not truncated
    if (written < 0 || (size_t)written >= sizeof(postFields)) {
        curl_easy_cleanup(curl);
        return false;
    }
    // CURL request Configuration
    curl_easy_setopt(curl, CURLOPT_URL, SERVER_API);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, postFields);
    
    // Redirect output to writeCallback
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&ctx);

    // CURL request execution
    CURLcode res = curl_easy_perform(curl);

    // Check HTTP response code (ex: 200 OK)
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_easy_cleanup(curl);
    return (res == CURLE_OK && httpCode == 200);
}

/*! Check local and remote grib/currentgrib directories with last file of each model */
static void checkGet (char *res, size_t maxLen) {
   char outRemote [MAX_SIZE_TEXT_FILE];
   char locFileName [MAX_SIZE_DIR_NAME * 2 + MAX_SIZE_FILE_NAME];
   char remoteFileName [MAX_SIZE_FILE_NAME];
   char dir [MAX_SIZE_DIR_NAME];
   char str [MAX_SIZE_LINE];
   size_t fileSize, total = 0;
   int nErr = 0;

   strlcpy (res, " {\n  \"results\": [\n", maxLen);

   for (size_t i = 0; i < N_MODELS; i += 1) {
      const char *status = "error";
      fileSize = 0;
      remoteFileName[0] = '\0';

      strlcpy (dir, g_str_has_prefix (MODELS[i], "RTOFS") ? "currentgrib" : "grib", sizeof dir);

      if (!getRemoteDir (dir, true, false, MODELS[i], outRemote, sizeof outRemote)) {
         fprintf (stderr, "In checkGet: Fail to get remote directory for %s\n", MODELS[i]);
         nErr += 1;
      }
      else if (!getNameSize (outRemote, MODELS[i], remoteFileName,
         sizeof remoteFileName, &fileSize)) {
         fprintf (stderr, "In checkGet: Fail to decode remote name and size for %s\n", MODELS[i]);
         nErr += 1;
         fileSize = 0;
         remoteFileName[0] = '\0';
      }
      else {
         snprintf (locFileName, sizeof locFileName, "%s/%s/%s", par.workingDir, dir, remoteFileName);
         const bool isPresent = fileExists (locFileName);
         status = isPresent ? "present" : "available";
         if (!isPresent) total += fileSize;
      }
      snprintf (str, sizeof str,
         "    { \"model\": \"%s\", \"status\": \"%s\", \"size\": %zu, \"file\": \"%s\" }%s\n",
         MODELS[i], status, fileSize, remoteFileName,
         (i < N_MODELS - 1) ? "," : "");
      strlcat (res, str, maxLen);
   }
   strlcat (res, "  ],\n", maxLen);
   snprintf (str, sizeof str,
      "  \"downloadedBytes\": 0,\n"
      "  \"availableBytes\": %zu,\n"
      "  \"errors\": %d\n  }", total, nErr);
   strlcat (res, str, maxLen);
}

/*! Download a file using cURL and return its size in bytes */
static bool downloadFile (const char *url, const char *output, size_t *fileSize) {
   if (!ensureCurl ()) return false;
   CURL *curl = curl_easy_init ();
   bool verbose = false;
   curl_off_t size = 0;
   if (fileSize != NULL) *fileSize = 0;
   if (!curl) {
      fprintf (stderr, "❌ Error: Unable to initialize cURL.\n");
      return false;
   }
   if (verbose) printf ("📥 Downloading: %s\n", url);
   FILE *fp = fopen (output, "wb");
   if (!fp) {
      fprintf (stderr, "❌ Error: Unable to create file %s\n", output);
      curl_easy_cleanup (curl);
      return false;
   }
   curl_easy_setopt (curl, CURLOPT_URL, url);
   curl_easy_setopt (curl, CURLOPT_NOSIGNAL, 1L);
   curl_easy_setopt (curl, CURLOPT_CONNECTTIMEOUT, 15L);
   curl_easy_setopt (curl, CURLOPT_TIMEOUT, 300L);
   curl_easy_setopt (curl, CURLOPT_LOW_SPEED_LIMIT, 128L);
   curl_easy_setopt (curl, CURLOPT_LOW_SPEED_TIME, 45L);
   curl_easy_setopt (curl, CURLOPT_WRITEFUNCTION, NULL);
   curl_easy_setopt (curl, CURLOPT_WRITEDATA, fp);
   curl_easy_setopt (curl, CURLOPT_FOLLOWLOCATION, 1L);
   curl_easy_setopt (curl, CURLOPT_FAILONERROR, 1L);

   CURLcode res = curl_easy_perform (curl);
   CURLcode infoRes = curl_easy_getinfo (curl, CURLINFO_SIZE_DOWNLOAD_T, &size);

   int closeRes = fclose (fp);
   curl_easy_cleanup (curl);

   if (res != CURLE_OK || closeRes != 0 || infoRes != CURLE_OK || size <= 0 || (uintmax_t) size > SIZE_MAX) {
      fprintf (stderr, "⚠️ Download failed: %s\n", url);
      remove (output);
      return false;
   }
   if (fileSize != NULL) *fileSize = (size_t) size;
   if (verbose) printf ("✅ Download successful: %s (%zu bytes)\n", output, (size_t) size);
   return true;
}

/*! Download last fime with model */
static bool downLoad (const char *model, char *res, size_t maxLen) {
   char outRemote [MAX_SIZE_TEXT_FILE], remoteFileName [MAX_SIZE_FILE_NAME];
   char dir [MAX_SIZE_DIR_NAME]; 
   char str [MAX_SIZE_LINE];
   char fileUrl [2048], outputFile [2048], tempFile [2080];
   size_t fileSize = 0, total = 0;
   int nErr = 0;
   if (!model || model[0] == '\0') {
      snprintf (res, maxLen, "{ \"Error\":  \"No model\" }");    
      return false;
   }
   strlcpy (dir, g_str_has_prefix (model, "RTOFS") ? "currentgrib" : "grib", sizeof dir);      
   if (! getRemoteDir(dir, true, false, model, outRemote, sizeof outRemote)) {
      snprintf (res, maxLen,"{ \"Error\":  \"model: %s\" }", model);
      return false;
   }
   if (!getNameSize (outRemote, model, remoteFileName, sizeof remoteFileName, &fileSize)) {
      snprintf (res, maxLen,"{ \"Error\":  \"model: %s\" }", model);
      return false;
   }
   snprintf (fileUrl, sizeof (fileUrl), "%s/%s/%s", SERVER_FILES, dir, remoteFileName);
   printf ("FileUrl: %s\n", fileUrl);
   snprintf (outputFile, sizeof (outputFile), "%s/%s/%s", par.workingDir, dir, remoteFileName);
   char tempDir[2048];
   int tempLen = snprintf (tempDir, sizeof tempDir, "%s/%s/.sync-XXXXXX", par.workingDir, dir);
   bool saved = false;
   if (tempLen >= 0 && (size_t)tempLen < sizeof tempDir && mkdtemp(tempDir)) {
      snprintf (tempFile, sizeof tempFile, "%s/download.tmp", tempDir);
      saved = downloadFile (fileUrl, tempFile, &fileSize) && rename (tempFile, outputFile) == 0;
      unlink(tempFile);
      rmdir(tempDir);
   }
   if (!saved) {
       fprintf (stderr, "In downLoad; Error with: %s\n", fileUrl);
       snprintf (res, maxLen, " {\n  \"results\": [],\n   \"downloadedBytes\": 0,\n  \"availableBytes\": 0,\n  \"errors\": %d\n  }", ++nErr);
      return false;
   }
   snprintf (res, maxLen, " {\n  \"results\": [\n    {\"model\": \"%s\", \"status\": \"%s\", \"size\": %zu,  \"file\": \"%s\"}\n  ],\n", 
       model, "downloaded", fileSize, remoteFileName); 
   total += fileSize;
   snprintf (str, sizeof str, "  \"downloadedBytes\": %zu,\n  \"availableBytes\": 0,\n  \"errors\": %d\n  }", total, nErr);
   strlcat (res, str, maxLen);
   return true;
}

static bool gribGetIsRunning (void) {
   pthread_mutex_lock(&gribGetMutex);
   bool running = gribGetRunning;
   pthread_mutex_unlock(&gribGetMutex);
   return running;
}

/*! Manage Resquest with action: status | check | start. If start, model is required */
void gribSyncRequest (const char *action, const char *model, char *out, size_t maxLen) {
   int exitCode = 0;
   const char *state = "idle";
   const char *operation = "";

   strcpy (result, "null");
   if (strcmp (action, "check") == 0) { 
        checkGet (result, sizeof result);
        operation = "check";
        state = "done";   
   }
   else if (strcmp (action, "start") == 0) {
      if (gribGetIsRunning ()) {
         snprintf (out, maxLen, "{\"_Error\":\"A GRIB GET download is already running\"}\n");
         return;
      }
      if ((! model [0]) || ! isInList (MODELS, model, N_MODELS)) {
         snprintf (out, maxLen, "{\"_Error\":\"Unknown GRIB model\"}\n");
         return;
      }
      downLoad (model, result, sizeof result);
      operation = "start";
      state = "done";
   }
   else if (strcmp (action, "status") != 0) {
      snprintf (out, maxLen, "{\"_Error\":\"Unknown GRIB synchronization action\"}\n");
      return;
   }
   snprintf (out, maxLen, "{\n  \"state\": \"%s\",\n  \"operation\": \"%s\",\n  \"exitCode\": %d,\n  \"result\": %s\n}\n", state, operation, exitCode, result);
}

static const GribModel *findWindModel (const char *name) {
   if (!name) return NULL;
   for (size_t i = 0; i < sizeof windModels / sizeof windModels[0]; i++)
      if (strcmp (name, windModels[i].name) == 0) return &windModels[i];
   return NULL;
}

/* The model delays are estimates, not evidence that the files have been published. */
static bool getRunDatetime (const GribModel *model, time_t now, GribRun *run) {
   struct tm t;
   now -= (time_t)model->delay * 3600;
   if (!gmtime_r (&now, &t)) return false;
   int cycleHours = model->mode == ECMWF ? 12 : 6;
   t.tm_hour = (t.tm_hour / cycleHours) * cycleHours;
   return strftime (run->yyyy, sizeof run->yyyy, "%Y", &t) == 4 &&
          strftime (run->mm, sizeof run->mm, "%m", &t) == 2 &&
          strftime (run->dd, sizeof run->dd, "%d", &t) == 2 &&
          strftime (run->hh, sizeof run->hh, "%H", &t) == 2;
}

static void formatRun (const GribRun *run, char *out, size_t maxLen) {
   snprintf (out, maxLen, "%s-%s-%s %sZ", run->yyyy, run->mm, run->dd, run->hh);
}

/* Use the smallest published forecast step/block covering the requested duration. */
static int nextForecastStep (const GribModel *model, int step) {
   switch (model->mode) {
      case NOAA: return step + (step >= 120 ? 3 : 1);
      case ECMWF: return step + (step >= 144 ? 6 : 3);
      default: return step + 1;
   }
}
static int targetForecastStep (const GribModel *model, int hours) {
   if (model->mode == ARPEGE) {
      for (size_t i = 0; i < sizeof arpegeStepMax / sizeof arpegeStepMax[0]; i++)
         if (arpegeStepMax[i] >= hours) return arpegeStepMax[i];
      return model->maxStep;
   }
   int step = 0;
   while (step < hours && step < model->maxStep) step = nextForecastStep (model, step);
   return step;
}

/* Build URLs exactly as in the original download code, using the job's fixed run. */
static bool gribDownloadUrl (const GribGetJob *job, int step, char *url, size_t maxLen) {
   const GribRun *r = &job->run;
   int len = -1;
   switch (job->model->mode) {
   case NOAA:
      len = snprintf (url, maxLen,
         "%s?file=gfs.t%sz.pgrb2.0p25.f%03d&dir=/gfs.%s%s%s/%s/atmos"
         "&subregion=&toplat=%.6f&leftlon=%.6f&rightlon=%.6f&bottomlat=%.6f"
         "&var_GUST=on&var_UGRD=on&var_VGRD=on"
         "&lev_10_m_above_ground=on&lev_surface=on&lev_mean_sea_level=on",
         NOAA_BASE_URL, r->hh, step, r->yyyy, r->mm, r->dd, r->hh,
         job->topLat, job->leftLon, job->rightLon, job->bottomLat);
      break;
   case ECMWF:
      len = snprintf (url, maxLen, "%s/%s%s%s/%sz/ifs/0p25/oper/%s%s%s%s0000-%dh-oper-fc.grib2",
         ECMWF_BASE_URL, r->yyyy, r->mm, r->dd, r->hh, r->yyyy, r->mm, r->dd, r->hh, step);
      break;
   case ARPEGE:
      /* Here step is the block index. */
      len = snprintf (url, maxLen,
         "%s%s-%s-%sT%s:00:00Z/arpege/025/SP1/arpege__025__SP1__%03dH%03dH__%s-%s-%sT%s:00:00Z.grib2",
         METEO_FRANCE_BASE_URL, r->yyyy, r->mm, r->dd, r->hh, arpegeStepMin[step], arpegeStepMax[step],
         r->yyyy, r->mm, r->dd, r->hh);
      break;
   case AROME:
      len = snprintf (url, maxLen,
         "%s%s-%s-%sT%s:00:00Z/arome/001/HP1/arome__001__HP1__%02dH__%s-%s-%sT%s:00:00Z.grib2",
         METEO_FRANCE_BASE_URL, r->yyyy, r->mm, r->dd, r->hh, step, r->yyyy, r->mm, r->dd, r->hh);
      break;
   }
   return len >= 0 && (size_t)len < maxLen;
}

/* Validate all GRIB2 message lengths and end markers. In particular, reject HTML,
   empty, truncated, and malformed downloads even if the HTTP status was 200. */
static bool validGribFile (const char *path) {
   FILE *f = fopen (path, "rb");
   if (!f) return false;
   struct stat st;
   bool ok = fstat (fileno(f), &st) == 0 && S_ISREG(st.st_mode) && st.st_size >= 20;
   off_t pos = 0;
   while (ok && pos < st.st_size) {
      unsigned char header[16], trailer[4];
      if (st.st_size - pos < 20 || fseeko(f, pos, SEEK_SET) != 0 ||
          fread(header, 1, sizeof header, f) != sizeof header ||
          memcmp(header, "GRIB", 4) != 0 || header[7] != 2) {
         ok = false;
         break;
      }
      uint64_t len = 0;
      for (int i = 8; i < 16; i++) len = (len << 8) | header[i];
      if (len < 20 || len > (uint64_t)(st.st_size - pos)) { ok = false; break; }
      pos += (off_t)len;
      if (fseeko(f, pos - 4, SEEK_SET) != 0 || fread(trailer, 1, sizeof trailer, f) != sizeof trailer ||
          memcmp(trailer, "7777", 4) != 0) ok = false;
   }
   if (fclose(f) != 0) ok = false;
   return ok && pos == st.st_size;
}

/* No shell: arguments are passed literally (including paths with spaces). */
static bool runCommand (char *const argv[]) {
   pid_t pid;
   posix_spawn_file_actions_t actions;
   if (posix_spawn_file_actions_init (&actions) != 0) return false;
   int err = posix_spawn_file_actions_addopen (&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
   if (!err) err = posix_spawnp (&pid, argv[0], &actions, NULL, argv, environ);
   posix_spawn_file_actions_destroy (&actions);
   if (err) {
      fprintf (stderr, "In runCommand: %s: %s\n", argv[0], strerror(err));
      return false;
   }
   int status;
   pid_t ret;
   do { ret = waitpid(pid, &status, 0); } while (ret == -1 && errno == EINTR);
   return ret == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

/* Reduce ECMWF/Meteo France GRIBs to the requested area and wind fields. */
static bool reduceGrib (const GribGetJob *job, char *source, char *compact, char *reduced) {
   char names[] = "shortName=" SHORTNAMES;
   char lon[64], lat[64];
   snprintf (lon, sizeof lon, "%.6f:%.6f", job->leftLon, job->rightLon);
   snprintf (lat, sizeof lat, "%.6f:%.6f", job->bottomLat, job->topLat);
   char copyCmd[] = "grib_copy";
   char copyOpt[] = "-w";
   char cropCmd[] = "wgrib2";
   char cropOpt[] = "-small_grib";
   char *copyArgs[] = {copyCmd, copyOpt, names, source, compact, NULL};
   char *cropArgs[] = {cropCmd, compact, cropOpt, lon, lat, reduced, NULL};
   return runCommand(copyArgs) && validGribFile(compact) && runCommand(cropArgs) && validGribFile(reduced);
}

static bool appendGrib (FILE *out, const char *path) {
   FILE *in = fopen (path, "rb");
   if (!in) return false;
   char buf[65536];
   size_t n;
   bool ok = true;
   while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
      if (fwrite(buf, 1, n, out) != n) { ok = false; break; }
   }
   if (ferror(in)) ok = false;
   if (fclose(in) != 0) ok = false;
   return ok;
}

static void formatGetError (const GribGetJob *job, const char *message, char *out, size_t maxLen) {
   /* All messages passed here are constant strings, not unescaped provider data. */
   snprintf (out, maxLen,
      "{\n  \"state\": \"error\",\n  \"status\": \"ERROR\",\n  \"jobId\": %d,\n  \"model\": \"%s\",\n  \"_Error\": \"%s\"}\n",
      job->id, job->model->name, message);
}

static void gribGetProgress (const GribGetJob *job, int lastStep) {
   pthread_mutex_lock (&gribGetMutex);
   snprintf (gribGetResult, sizeof gribGetResult,
      "{\n  \"state\": \"running\",\n  \"status\": \"RUNNING\",\n  \"jobId\": %d,\n  \"model\": \"%s\",\n"
      "  \"requestedHours\": %d,\n  \"targetStep\": %d,\n  \"lastStep\": %d\n}\n",
      job->id, job->model->name, job->requestedHours, job->targetStep, lastStep);
   pthread_mutex_unlock (&gribGetMutex);
}

/* Keep the standard RCube filename, and check both supported extensions. */
static bool gribDestination (const GribGetJob *job, int horizon, char *baseName, size_t baseLen,
                             char *path, size_t pathLen) {
   int len = snprintf(baseName, baseLen, "%s_%s%s%s_%sZ_%03d.grb",
      job->model->name, job->run.yyyy, job->run.mm, job->run.dd, job->run.hh, horizon);
   if (len < 0 || (size_t)len >= baseLen) return false;
   len = snprintf(path, pathLen, "%s/%s", job->directory, baseName);
   return len >= 0 && (size_t)len < pathLen;
}
static const char *checkDestination (const char *path) {
   struct stat st;
   char alt[JOB_PATH_SIZE + 1];
   snprintf(alt, sizeof alt, "%s2", path);
   if (lstat(path, &st) == 0) return "A GRIB with this model, run and horizon already exists";
   if (errno != ENOENT) return "Cannot check destination GRIB file";
   if (lstat(alt, &st) == 0) return "A GRIB with this model, run and horizon already exists";
   if (errno != ENOENT) return "Cannot check destination GRIB file";
   return NULL;
}

/* Execute a job in a private directory. Only a complete, validated GRIB is
   published under its final name, atomically, on the same filesystem. */
static void downloadWindGrib (const GribGetJob *job, char *out, size_t maxLen) {
   char staging[JOB_PATH_SIZE], source[JOB_PATH_SIZE], compact[JOB_PATH_SIZE],
        reduced[JOB_PATH_SIZE], combined[JOB_PATH_SIZE], finalFile[JOB_PATH_SIZE],
        baseName[MAX_SIZE_FILE_NAME], url[2048], runText[64];
   const GribRun *run = &job->run;
   int lastStep = -1;
   bool complete = true, ioOk = true;
   FILE *f = NULL;
   const char *error = NULL;
   int len = snprintf(staging, sizeof staging, "%s/.gribget-XXXXXX", job->directory);
   if (len < 0 || (size_t)len >= sizeof staging || !mkdtemp(staging)) {
      formatGetError(job, "Cannot create GRIB temporary directory", out, maxLen);
      return;
   }
   /* Validate lengths before using the paths. */
   if (strlen(staging) + sizeof "/compacted.tmp" > sizeof compact ||
       strlen(staging) + sizeof "/combined.part" > sizeof combined) {
      formatGetError(job, "GRIB path too long", out, maxLen);
      rmdir(staging);
      return;
   }
   strcpy(source, staging); strcat(source, "/source.tmp");
   strcpy(compact, staging); strcat(compact, "/compacted.tmp");
   strcpy(reduced, staging); strcat(reduced, "/reduced.tmp");
   strcpy(combined, staging); strcat(combined, "/combined.part");

   f = fopen(combined, "wb");
   if (!f) { error = "Cannot create temporary GRIB file"; goto cleanup; }
   printf("GRIB GET %s, target %d h\n", job->model->name, job->targetStep);
   for (int step = 0; ; step = nextForecastStep(job->model, step)) {
      bool blocks = job->model->mode == ARPEGE;
      int horizon = blocks ? arpegeStepMax[step] : step;
      if (!gribDownloadUrl(job, step, url, sizeof url) ||
          !downloadFile(url, source, NULL) || !validGribFile(source) ||
          (job->model->mode != NOAA && !reduceGrib(job, source, compact, reduced))) {
         fprintf(stderr, "GRIB GET %s: unavailable or invalid step %d h\n", job->model->name, horizon);
         complete = false;
         break;
      }
      if (!appendGrib(f, job->model->mode == NOAA ? source : reduced)) {
         ioOk = false;
         break;
      }
      lastStep = horizon;
      unlink(source); unlink(compact); unlink(reduced);
      gribGetProgress(job, lastStep);
      if (horizon >= job->targetStep) break;
   }

   if (fflush(f) != 0 || fsync(fileno(f)) != 0) ioOk = false;
   if (fclose(f) != 0) ioOk = false;
   f = NULL;
   if (!ioOk) { error = "Cannot write GRIB file"; goto cleanup; }
   if (lastStep <= 0) { error = "No usable forecast downloaded"; goto cleanup; }
   if (!validGribFile(combined)) { error = "Invalid or incomplete GRIB file"; goto cleanup; }

   if (!gribDestination(job, lastStep, baseName, sizeof baseName, finalFile, sizeof finalFile)) {
      error = "GRIB path too long";
      goto cleanup;
   }
   /* A name does not encode the geographical area: never clobber another forecast. */
   error = checkDestination(finalFile);
   if (error) goto cleanup;
   struct stat st;
   if (stat(combined, &st) != 0 || st.st_size <= 0) { error = "Cannot stat temporary GRIB file"; goto cleanup; }
   if (link(combined, finalFile) != 0) {
      error = errno == EEXIST ? "A GRIB with this model, run and horizon already exists" : "Cannot publish GRIB file";
      goto cleanup;
   }
   formatRun(run, runText, sizeof runText);
   snprintf(out, maxLen,
      "{\n  \"state\": \"done\",\n  \"status\": \"%s\",\n  \"jobId\": %d,\n  \"model\": \"%s\",\n"
      "  \"requestedHours\": %d,\n  \"targetStep\": %d,\n  \"lastStep\": %d,\n  \"fileName\": \"%s\",\n"
      "  \"fileSize\": %ju,\n  \"run\": \"%s\"\n}\n",
      complete ? "OK" : "PARTIAL", job->id, job->model->name, job->requestedHours, job->targetStep,
      lastStep, baseName, (uintmax_t)st.st_size, runText);
   printf("GRIB GET %s: %s (%d h, %ju bytes)\n", complete ? "completed" : "partial", baseName, lastStep, (uintmax_t)st.st_size);

cleanup:
   if (f) fclose(f);
   unlink(source); unlink(compact); unlink(reduced); unlink(combined);
   if (rmdir(staging) != 0) perror("GRIB GET: cannot remove temporary directory");
   if (error) formatGetError(job, error, out, maxLen);
}

static void *gribGetWorker (void *arg) {
   GribGetJob *job = arg;
   char response[JOB_RESULT_SIZE];
   downloadWindGrib(job, response, sizeof response);
   pthread_mutex_lock(&gribGetMutex);
   strlcpy(gribGetResult, response, sizeof gribGetResult);
   gribGetRunning = false;
   pthread_mutex_unlock(&gribGetMutex);
   free(job);
   return NULL;
}

/* REQ_GRIB_GET protocol: check = model limits and estimated cycles;
   start = enqueue one download; status = read its progress/result (n = optional job ID). */
void gribGet (const char *action, const char *model, int n, double topLat, double leftLon,
              double bottomLat, double rightLon, char *out, size_t maxLen) {
   if (!out || !maxLen) return;
   if (!action) action = "";
   if (!model) model = "";

   if (strcmp(action, "check") == 0) {
      if (*model && !findWindModel(model)) {
         snprintf(out, maxLen, "{\"_Error\":\"Unknown wind GRIB model\"}\n");
         return;
      }
      time_t now = time(NULL);
      snprintf(out, maxLen, "{\n  \"status\":\"OK\",\n  \"availability\": \"estimated\",\n  \"flowPointBytes\": %zu,\n  \"models\": [", sizeof (FlowP));
      for (size_t i = 0; i < sizeof windModels / sizeof windModels[0]; i++) {
         const GribModel *m = &windModels[i];
         GribRun run;
         char text[64], item[256];
         if (!getRunDatetime(m, now, &run)) {
            snprintf(out, maxLen, "{\"_Error\":\"Cannot determine GRIB cycle\"}\n");
            return;
         }
         formatRun(&run, text, sizeof text);
         snprintf(item, sizeof item, "%s{\"model\":\"%s\",\"run\":\"%s\",\"maxStep\":%d}",
            i ? "," : "", m->name, text, m->maxStep);
         strlcat(out, item, maxLen);
      }
      strlcat(out, "]\n", maxLen);
      strlcat(out, "}\n", maxLen);
      return;
   }
   if (strcmp(action, "status") == 0) {
      pthread_mutex_lock(&gribGetMutex);
      if (n != 0 && n != gribGetId)
         snprintf(out, maxLen, "{\"_Error\":\"GRIB download job no longer available\"}\n");
      else strlcpy(out, gribGetResult, maxLen);
      pthread_mutex_unlock(&gribGetMutex);
      return;
   }
   if (strcmp(action, "start") != 0) {
      snprintf(out, maxLen, "{\"_Error\":\"Unknown GRIB GET action\"}\n");
      return;
   }
   const GribModel *m = findWindModel(model);
   if (!m) {
      snprintf(out, maxLen, "{\"_Error\":\"Unknown wind GRIB model\"}\n");
      return;
   }
   if (n <= 0 || n > m->maxStep) {
      snprintf(out, maxLen, "{\"_Error\":\"Forecast hours must be between 1 and %d\"}\n", m->maxStep);
      return;
   }
   if (!isfinite(topLat) || !isfinite(bottomLat) || !isfinite(leftLon) || !isfinite(rightLon) ||
       topLat > 90 || bottomLat < -90 || topLat <= bottomLat ||
       leftLon < -180 || rightLon > 180 || leftLon >= rightLon) {
       snprintf(out, maxLen, "{\"_Error\":\"Invalid GRIB bounding box (north > south, east > west)\"}\n");
       return;
   }

   if (!ensureCurl ()) {
      snprintf(out, maxLen, "{\"_Error\":\"Cannot initialize cURL\"}\n");
      return;
   }
   pthread_mutex_lock(&gribGetMutex);
   if (gribGetRunning) {
      snprintf(out, maxLen, "{\"_Error\":\"A GRIB download is already running\",\"jobId\":%d}\n", gribGetId);
      pthread_mutex_unlock(&gribGetMutex);
      return;
   }
   GribGetJob *job = calloc(1, sizeof *job);
   if (!job) {
      snprintf(out, maxLen, "{\"_Error\":\"Cannot allocate GRIB job\"}\n");
      pthread_mutex_unlock(&gribGetMutex);
      return;
   }
   job->model = m;
   job->requestedHours = n;
   job->targetStep = targetForecastStep(m, n);
   job->topLat = topLat; job->leftLon = leftLon;
   job->bottomLat = bottomLat; job->rightLon = rightLon;
   int len = snprintf(job->directory, sizeof job->directory, "%s%sgrib",
      par.workingDir, hasSlash(par.workingDir) ? "" : "/");
   struct stat st;
   if (!par.workingDir[0] || len < 0 || (size_t)len >= sizeof job->directory ||
       stat(job->directory, &st) != 0 || !S_ISDIR(st.st_mode) ||
       !getRunDatetime(m, time(NULL), &job->run)) {
      free(job);
      snprintf(out, maxLen, "{\"_Error\":\"Invalid GRIB directory or run\"}\n");
      pthread_mutex_unlock(&gribGetMutex);
      return;
   }
   char baseName[MAX_SIZE_FILE_NAME], targetFile[JOB_PATH_SIZE];
   const char *conflict = NULL;
   if (!gribDestination(job, job->targetStep, baseName, sizeof baseName, targetFile, sizeof targetFile))
      conflict = "GRIB path too long";
   else conflict = checkDestination(targetFile);
   if (conflict) {
      free(job);
      snprintf(out, maxLen, "{\"_Error\":\"%s\"}\n", conflict);
      pthread_mutex_unlock(&gribGetMutex);
      return;
   }
   if (gribGetId == INT_MAX) gribGetId = 0;
   job->id = ++gribGetId;
   gribGetRunning = true;
   snprintf(gribGetResult, sizeof gribGetResult,
      "{\n  \"state\": \"running\",\n  \"status\": \"RUNNING\",\n  \"jobId\":%d,\n  \"model\":\"%s\",\n"
      "  \"requestedHours\": %d,\n  \"targetStep\": %d,\n  \"lastStep\": -1\n}\n",
      job->id, model, n, job->targetStep);
   pthread_attr_t attr;
   int rc = pthread_attr_init(&attr);
   if (!rc) {
      rc = pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
      if (!rc) {
         pthread_t thread;
         rc = pthread_create(&thread, &attr, gribGetWorker, job);
      }
      pthread_attr_destroy(&attr);
   }
   if (rc) {
      formatGetError(job, "Cannot start GRIB download thread", gribGetResult, sizeof gribGetResult);
      gribGetRunning = false;
      free(job);
   }
   strlcpy(out, gribGetResult, maxLen);
   pthread_mutex_unlock(&gribGetMutex);
}
