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

#include "glibwrapper.h"
#include "r3types.h"
#include "common.h"
#include "r3util.h"

#define RESULT_SIZE   32768
#define SERVER_FILES  "https://rcube.ddns.net/files"
#define SERVER_API    "https://rcube.ddns.net/post-api/"

static char result[RESULT_SIZE] = "null";
static const char *MODELS[] = {"GFS", "ARPEGE", "ECMWF", "RTOFS"};
static const size_t N_MODELS = 4;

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
    if (!dir || !out || maxLen == 0)  return false;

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

   curl_global_init (CURL_GLOBAL_DEFAULT);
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
   curl_global_cleanup ();
}

/*! Download a file using cURL and return its size in bytes */
static bool downloadFile (const char *url, const char *output, size_t *fileSize) {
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
   curl_easy_setopt (curl, CURLOPT_WRITEFUNCTION, NULL);
   curl_easy_setopt (curl, CURLOPT_WRITEDATA, fp);
   curl_easy_setopt (curl, CURLOPT_FOLLOWLOCATION, 1L);
   curl_easy_setopt (curl, CURLOPT_FAILONERROR, 1L);

   CURLcode res = curl_easy_perform (curl);
   CURLcode infoRes = curl_easy_getinfo (curl, CURLINFO_SIZE_DOWNLOAD_T, &size);

   int closeRes = fclose (fp);
   curl_easy_cleanup (curl);

   if (res != CURLE_OK || closeRes != 0 || infoRes != CURLE_OK || size < 0 || (uintmax_t) size > SIZE_MAX) {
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
   char fileUrl [2048], outputFile [2048];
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
   if (!downloadFile (fileUrl, outputFile, &fileSize)) {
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
