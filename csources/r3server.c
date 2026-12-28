/*! RCube is a routing software for sailing. 
 * It computes the optimal route from a starting point (pOr) to a destination point (pDest) 
 * at a given START_TIME, using GRIB weather data and a boat polar diagram.
 * to launch : ./r3server <port number> [parameter file]
 */
  
#include <stdbool.h>
#include <errno.h>
#include <stdarg.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <limits.h>
#include <inttypes.h>
#include <pthread.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <signal.h>                        // for signal(SIGPIPE, SIG_IGN)
#include <curl/curl.h>
#include <sys/time.h>

#include "glibwrapper.h"
#include "r3types.h"
#include "r3util.h"
#include "engine.h"
#include "grib.h"
#include "readgriball.h"
#include "polar.h"
#include "inline.h"
#include "option.h"
#include "common.h"
#include "nmea.h"
#include "track.h"
#include "gribsync.h"

#define MAX_PRINT              10000       // Max characters printed fir bifBuffer print 
#define SYNOPSYS               "<port> | -<option> [<parameter file>]"
#define MAX_SIZE_REQUEST       16384       // Max size from request client
#define MAX_SIZE_RESOURCE_NAME 256         // Max size polar or grib name
#define PATTERN                "GFS"
#define MAX_SIZE_FEED_BACK     1024
#define ADMIN_LEVEL            10          // level of authorization for administrator
#define BIG_BUFFER_SIZE        (300*MILLION)
#define MAX_SIZE_MESS          100000
#define GPX_ROUTE_FILE_NAME    "gpxroute.tmp"

char *bigBuffer = NULL;

// level of authorization
const int typeLevel [MAX_TYPE] = {
   [REQ_TEST]         = 0,
   [REQ_ROUTING]      = 1,
   [REQ_COORD]        = 0,
   [REQ_FORBID]       = 0,
   [REQ_POLAR]        = 0,
   [REQ_GRIB]         = 0,
   [REQ_DIR]          = 0,
   [REQ_PAR_RAW]      = ADMIN_LEVEL,
   [REQ_PAR_JSON]     = 0,
   [REQ_INIT]         = ADMIN_LEVEL,
   [REQ_FEEDBACK]     = 0,
   [REQ_DUMP_FILE]    = ADMIN_LEVEL,
   [REQ_NEAREST_PORT] = 0,
   [REQ_MARKS]        = 0,
   [REQ_CHECK_GRIB]   = 0,
   [REQ_GPX_ROUTE]    = 0,
   [REQ_GRIB_DUMP]    = 0,
   [REQ_ANGLE]        = 0,
   [REQ_NMEA_GPS]     = 0,
   [REQ_NMEA_AIS]     = 0,
   [REQ_TRACK]        = 0,
   [REQ_SYNC_GRIB]    = ADMIN_LEVEL,
   [REQ_GRIB_GET]     = ADMIN_LEVEL,
   [REQ_STAMINA]      = 0
};

char parameterFileName [MAX_SIZE_FILE_NAME];

static bool stopServer = false;
static bool trackActivated = false;        // true if track storage was initialized
static double lastFeedbackTime = -60.0; // protect for Mail
                                        //
struct uploadStatus {
   const char *data;
   size_t bytes_left;
};

/*
 * normalizeNewlines:
 * Convert any of: "\n", "\r", "\r\n" into "\r\n"
 * Returns a malloc'ed string (caller must free), or NULL on OOM.
 */
static char *normalizeNewlines(const char *in){
    if (!in) return NULL;
    size_t out_len = 0;
    // 1st pass: compute output size
    for (size_t i = 0; in[i] != '\0'; ) {
        if (in[i] == '\r') {
            // "\r\n" or standalone "\r" -> "\r\n"
            out_len += 2;
            if (in[i + 1] == '\n') i += 2;
            else i += 1;
        } else if (in[i] == '\n') {
            // "\n" -> "\r\n"
            out_len += 2;
            i += 1;
        } else {
            out_len += 1;
            i += 1;
        }
    }
    char *out = (char *)malloc(out_len + 1);
    if (!out) return NULL;

    // 2nd pass: write output
    size_t j = 0;
    for (size_t i = 0; in[i] != '\0'; ) {
        if (in[i] == '\r') {
            out[j++] = '\r';
            out[j++] = '\n';
            if (in[i + 1] == '\n') i += 2;
            else i += 1;
        } else if (in[i] == '\n') {
            out[j++] = '\r';
            out[j++] = '\n';
            i += 1;
        } else {
            out[j++] = in[i++];
        }
    }
    out[j] = '\0';
    return out;
}

/*! callback function to send email content */
static size_t payloadSource (void *ptr, size_t size, size_t nmemb, void *userp) {
   struct uploadStatus *upload_ctx = (struct uploadStatus *) userp;
   size_t buffer_size = size * nmemb;

   if (upload_ctx->bytes_left) {
       size_t copy_size = buffer_size < upload_ctx->bytes_left ? buffer_size : upload_ctx->bytes_left;
       memcpy(ptr, upload_ctx->data, copy_size);
       upload_ctx->data += copy_size;
       upload_ctx->bytes_left -= copy_size;
       return copy_size;
   }
   return 0;
}

/*! send using smtp mail with object and message to toAddress */
static bool smtpSend (const char *toAddress, const char *object, const char *message) {
   CURL *curl;
   CURLcode res;
   struct curl_slist *recipients = NULL;
   char *normalizedMessage = normalizeNewlines(message);
   if (! normalizedMessage) return false;

   // email content building
   size_t payload_size = strlen(toAddress) + strlen(par.smtpUserName) + strlen(object) + strlen(normalizedMessage) + 256;
   char *payload = malloc(payload_size);
   if (payload == NULL) {
      fprintf (stderr, "In smtpSend: Error malloc\n");
      free(normalizedMessage);
      return false;
   }
   snprintf(payload, payload_size,
         "To: %s\r\n"
         "From: %s\r\n"
         "Subject: %s\r\n"
         "\r\n"
         "%s\r\n",
         toAddress, par.smtpUserName, object, normalizedMessage);
   free(normalizedMessage);
   struct uploadStatus upload_ctx = {payload, strlen(payload)};
   // CURL init
   curl = curl_easy_init();
   if (!curl) {
       fprintf (stderr, "In smtpSend: Error in CURL init\n");
       free (payload);
       return false;
   }
   // curl_easy_setopt(curl, CURLOPT_VERBOSE, 1L); // debug
   // CURL Configuration for SMTP with SSL/TLS
   curl_easy_setopt (curl, CURLOPT_URL, par.smtpServer);
   curl_easy_setopt (curl, CURLOPT_USERNAME, par.smtpUserName);
   curl_easy_setopt (curl, CURLOPT_PASSWORD, par.mailPw);
   curl_easy_setopt (curl, CURLOPT_USE_SSL, CURLUSESSL_ALL);
   curl_easy_setopt (curl, CURLOPT_MAIL_FROM, par.smtpUserName);

   // Timeouts
   curl_easy_setopt (curl, CURLOPT_CONNECTTIMEOUT, 5L);
   curl_easy_setopt (curl, CURLOPT_TIMEOUT, 15L);

   // recipent add
   recipients = curl_slist_append (recipients, toAddress);
   curl_easy_setopt (curl, CURLOPT_MAIL_RCPT, recipients);

   // Define e-mail content
   curl_easy_setopt (curl, CURLOPT_READFUNCTION, payloadSource);
   curl_easy_setopt (curl, CURLOPT_READDATA, &upload_ctx);
   curl_easy_setopt (curl, CURLOPT_UPLOAD, 1L);

   // send e-mail
   res = curl_easy_perform (curl);

   if (res != CURLE_OK) {
       fprintf (stderr, "In smtpSend: Error sending email: %s\n", curl_easy_strerror(res));
   } else {
       printf ("In smtpSend: email sent to: %s object: %s body: %s\n", toAddress, object, message);
   }
   // cleaning
   curl_slist_free_all (recipients);
   curl_easy_cleanup (curl);
   free (payload);
   return res == CURLE_OK;
}

/*!
 * @brief Retrieves the real client IP address from HTTP headers.
 * 
 * @param headers A string containing the HTTP headers.
 * @param clientAddress Buffer to store the client's IP address.
 * @param bufferSize Size of the clientAddress buffer.
 * @return true if the IP address was successfully found and stored, false if not found or error.
 */
static bool getRealIPAddress (const char* headers, char* clientAddress, size_t bufferSize) {
   const char* headerName = "X-Real-IP: ";
   const char* headerStart = strstr (headers, headerName);

   if (headerStart) {
      headerStart += strlen (headerName);
      while (*headerStart == ' ') headerStart++;  // Skip any whitepaces
        
      const char* headerEnd = strstr(headerStart, "\r\n");
      if (headerEnd) {
         size_t ipLength = headerEnd - headerStart;
         if (ipLength < bufferSize) {
            strlcpy (clientAddress, headerStart, ipLength + 1);
            g_strstrip (clientAddress); 
            return true;
         } else {
            fprintf (stderr, "In getRealIPAddress: IP address length exceeds buffer size.");
            return false;
         }
      }
   }
   clientAddress [0] = '\0';
   return false;
}

/*! extract user agent */
static char* extractUserAgent (const char* saveBuffer) {
   const char* headerName = "User-Agent: ";
   const char* userAgentStart = strstr (saveBuffer, headerName);
   if (userAgentStart) {
      userAgentStart += strlen (headerName);
      const char* userAgentEnd = strstr  (userAgentStart, "\r\n");
      if (userAgentEnd) {
         return strndup (userAgentStart, userAgentEnd - userAgentStart);
      }
   }
   return NULL;  // No user agent found
}

/*! extract level 
static int oldextractLevel (const char* buffer) {
   if (!par.authent) return ADMIN_LEVEL; // No autentication, get highest level
   const char* headerName = "X-User-Level:";
   const char* levelStart = strstr (buffer, headerName);
   if (levelStart) return atoi (levelStart + strlen (headerName));
   return 0;  // No X_User-Level found
}*/

static int extractLevel (const char *buffer) {
   if (!par.authent) return ADMIN_LEVEL;

   const char *headerName = "X-User-Level:";
   const size_t len = strlen (headerName);

   const char *p = strstr (buffer, "\r\n");
   if (!p) return 0;
   p += 2;

   int level = 0;
   bool found = false;

   while (true) {
      const char *end = strstr (p, "\r\n");
      if (!end) return 0;
      if (end == p) return level;

      if ((size_t)(end - p) >= len && strncasecmp (p, headerName, len) == 0) {
         if (found) return 0;
         found = true;
         const char *v = p + len;
         while (v < end && (*v == ' ' || *v == '\t')) v++;
         if (v == end || *v < '0' || *v > '9') return 0;
         char *tail;
         long n = strtol (v, &tail, 10);
         while (tail < end && (*tail == ' ' || *tail == '\t')) tail++;
         if (tail != end || n < 0 || n > ADMIN_LEVEL) return 0;
         level = (int) n;
      }
      p = end + 2;
   }
}

/*! compare level of authorization with request */
static bool allowedLevel (ClientRequest *clientReq) {
   if (clientReq->level < 0 || clientReq->level > ADMIN_LEVEL)
      return false;

   if (clientReq->type == REQ_KILL)
      return clientReq->level == ADMIN_LEVEL;

   if (clientReq->type < 0 || clientReq->type >= MAX_TYPE)
      return false;

   if (clientReq->type == REQ_ROUTING && strstr (clientReq->model, "GFS") != NULL) {
      printf ("GFS allowed whatever the level for routing request\n");
      return true;
   }
   return clientReq->level >= typeLevel [clientReq->type];
}

/*! Check directory access according to user level */
static bool allowedDir (const char *dir, int level) {
   if (dir == NULL) return false;
   if (level == ADMIN_LEVEL) return true;

   static const char * const dirs [] = {
      "grib",
      "currentgrib",
      "pol",
      "wavepol",
      "track",
      "par",
      NULL
   };

   for (int i = 0; dirs [i] != NULL; i++) {
      if (strcmp (dir, dirs [i]) == 0)
         return true;
   }
   return false;
}

/*! log client Request 
    side effect: dataReq is modified */
static void logRequest (const char* fileName, const char *date, int serverPort, const char *remote_addr, \
   char *dataReq, const char *userAgent, ClientRequest *client, double duration) {

   char *startAgent = NULL;
   char newUserAgent [MAX_SIZE_LINE] = "";
   if (userAgent) {
      strlcpy (newUserAgent, userAgent, sizeof newUserAgent);
      g_strdelimit (newUserAgent, ";", ':'); // to avoid ";" the CSV delimiter inside field
      startAgent = strchr (newUserAgent, '('); // we delete what is before ( if exist
      if (startAgent == NULL) startAgent = newUserAgent;
   }

   FILE *logFile = fopen (fileName, "a");
   if (logFile == NULL) {
      fprintf (stderr, "In logRequest, Error opening log file: %s\n", fileName);
      return;
   }
   g_strstrip (dataReq);
   g_strdelimit (dataReq, "\r\n", ' ');
   
   fprintf (logFile, "%s; %d; %-16.16s; %-40.40s; %2d; %6.2lf; %.50s\n", 
      date, serverPort, remote_addr, startAgent, client->type, duration, dataReq);
   fclose (logFile);
}

/*! Translate extension in MIME type */
static const char *getMimeType (const char *path) {
   const char *ext = strrchr(path, '.');
   if (!ext) return "application/octet-stream";
   if (strcmp(ext, ".html") == 0)   return "text/html";
   if (strcmp(ext, ".css") == 0)    return "text/css";
   if (strcmp(ext, ".js") == 0)     return "application/javascript";
   if (strcmp(ext, ".png") == 0)    return "image/png";
   if (strcmp(ext, ".jpg") == 0)    return "image/jpeg";
   if (strcmp(ext, ".gif") == 0)    return "image/gif";
   if (strcmp(ext, ".txt") == 0)    return "text/plain";
   if (strcmp(ext, ".par") == 0)    return "text/plain";
   if (strcmp(ext, "geojson") == 0) return "application/geo+json; charset=utf-8";
   return "application/octet-stream";
}

/*! serve static file */
static void serveStaticFile (int client_socket, const char *requested_path) {
   char filepath [2048];
   snprintf (filepath, sizeof filepath, "%s%s", par.web, requested_path);

   char *q = strchr(filepath, '?'); // cut after ? to avoid issue with path/r3.js?v=0.2
   if (q) *q = '\0';
   printf ("File Path: %s\n", filepath);

   // Check if file exist
   struct stat st;
   if (stat (filepath, &st) == -1 || S_ISDIR(st.st_mode)) {
      const char *not_found = "HTTP/1.1 404 Not Found\r\nContent-Length: 13\r\n\r\n404 Not Found";
      send (client_socket, not_found, strlen(not_found), 0);
      fprintf (stderr, "In serveStaticFile, Error 404\n");
      return;
   }

   // File open
   const int file = open (filepath, O_RDONLY);
   if (file == -1) {
      const char *error = "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 21\r\n\r\n500 Internal Server Error";
      send (client_socket, error, strlen(error), 0);
      fprintf (stderr, "In serveStaticFile, Error 500\n");
      return;
   }

   // send HTTP header and MIME type
   char header [256];
   snprintf (header, sizeof header, "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %ld\r\n\r\n",
          getMimeType(filepath), st.st_size);
   send (client_socket, header, strlen(header), 0);

   // Read end send file
   char buffer [1024];
   ssize_t bytesRead;
   while ((bytesRead = read(file, buffer, sizeof buffer)) > 0) {
      ssize_t totalSent = 0;
      while (totalSent < bytesRead) {
         ssize_t sent = send(client_socket, buffer + totalSent, bytesRead - totalSent, 0);
         if (sent <= 0) {
            perror("send"); // we stop in a clean way if client disconnects
            close(file);
            fprintf(stderr, "In serveStaticFile, Client disconnected while sending file\n");
            return;
         }
         totalSent += sent;
      }
   }
   close (file);
   printf ("✅ serveStaticFile OK\n");
}

/*!
 * @brief Return the current memory usage (resident set size) in bytes.
 * @return int64_t Memory usage in bytes, or -1 on error.
 */
static int64_t memoryUsage (void) {
   FILE *fp = fopen("/proc/self/status", "r");
   if (!fp) return -1;
   char line[256];
   int64_t mem = -1;

   while (fgets (line, sizeof line, fp)) {
      if (strncmp (line, "VmRSS:", 6) == 0) {
         // Example line: "VmRSS:      12345 kB"
         printf ("Status: %s\n", line);
         if (sscanf (line + 6, "%" SCNd64, &mem) != 1) mem = -1;  // skip "VmRSS:"
         break;
      }
   }
   fclose(fp);
   if (mem < 0 || mem > INT64_MAX / 1024) return -1;
   return mem * 1024; // in bytes
}

/*! Provide system information */
static char *testToJson (int serverPort, const char *clientIP, const char *userAgent, int level, char *out, size_t maxLen) {
   const long windMem = sizeof(FlowP) * (zone.nTimeStamp + 1) * zone.nbLat * zone.nbLon;
   const long oldWindMem = sizeof(FlowP) * (zoneVRold.nTimeStamp + 1) * zoneVRold.nbLat * zoneVRold.nbLon;
   const long currentMem = sizeof(FlowP) * (currentZone.nTimeStamp + 1) * currentZone.nbLat * currentZone.nbLon;
   const char *strConf = fileExists (parameterFileName) ? "Exist" : "Unfound";

   snprintf (out, maxLen,
      "{\n  \"Prog-version\": \"%s, %s, %s\",\n"
      "  \"Conf File\": \"%s: %s\",\n"
      "  \"API server port\": %d,\n"
      "  \"Grib Reader\": \"%s\",\n"
      "  \"Memory for Grib Wind\": %ld,\n"
      "  \"Memory for GribVrOld\": %ld,\n"
      "  \"Memory for Grib Current\": %ld,\n"
      "  \"Sea mask resolution (arcmin)\": %.1f,\n"
      "  \"Sea mask bitmap bytes\": %zu,\n"
      "  \"Compilation-date\": \"%s\",\n"
      "  \"PID\": %d,\n"
      "  \"Memory usage in bytes\": %" PRId64 ",\n"
      "  \"Client IP Address\": \"%s\",\n"
      "  \"User Agent\": \"%s\",\n"
      "  \"Authorization-Level\": %d,\n"
      "  \"authent\": %s,\n"
      "  \"gpsActivated\": %s,\n"
      "  \"aisActivated\": %s,\n"
      "  \"trackActivated\": %s,\n"
      "  \"gribSyncActivated\": %s\n}\n",
      PROG_NAME, PROG_VERSION, PROG_AUTHOR, strConf, parameterFileName, serverPort, 
      gribReaderVersion (), 
      windMem, oldWindMem, currentMem,
      tIsSea ? 60.0 / tIsSea->resolution : 0.0, tIsSea ? tIsSea->nBytes : (size_t) 0, __DATE__, getpid (), 
      memoryUsage(), clientIP, userAgent, level,
      par.authent ? "true" : "false",
      par.nNmea > 0 ? "true" : "false",
      par.nNmea > 0 ? "true" : "false",
      trackActivated ? "true" : "false",
      par.gribSync ? "true" : "false"
   );
   return out;
}

/*! send over network binary data */
static void sendBinaryResponse(int sock, const void *data, size_t len, const char *shortnames) {
   char header[512];
   const char *corsHeaders =
      "Access-Control-Allow-Origin: *\r\n"
      "Access-Control-Allow-Methods: POST, GET, OPTIONS\r\n"
      "Access-Control-Allow-Headers: Content-Type\r\n"
      "Access-Control-Expose-Headers: X-Shortnames\r\n"; // Important to read X-Shortnames

   int n = snprintf(header, sizeof header,
              "HTTP/1.1 200 OK\r\n"
              "Content-Type: application/octet-stream\r\n"
              "X-Shortnames: %s\r\n"
              "%s"
              "Content-Length: %zu\r\n"
              "Connection: close\r\n"
              "\r\n",
              shortnames, corsHeaders, len);

   if ((n < 0)  || (size_t)n >= sizeof header) {
      fprintf (stderr, "In sendBinaryResponse, Error n:%d\n", n);
      return;
   }
   send(sock, header, (size_t)n, 0);
   send(sock, data, len, 0);
}

/*! launch action and returns outBuffer after execution */
static bool launchAction (int serverPort, int sock, ClientRequest *clientReq, 
            const char *date, const char *clientIPAddress, const char *userAgent, char *outBuffer, size_t maxLen) {
   char polarPath [MAX_SIZE_FILE_NAME];
   char gribPath [MAX_SIZE_FILE_NAME];
   char tempFileName [MAX_SIZE_FILE_NAME], tempFileName1 [MAX_SIZE_FILE_NAME]; 
   double topLat = 0.0, leftLon = 0.0, bottomLat = 0.0, rightLon = 0.0; // used only for GRIB GET start
   char checkMessage [MAX_SIZE_TEXT];
   char errMessage [MAX_SIZE_TEXT] = "";
   char directory [MAX_SIZE_DIR_NAME];
   char str [MAX_SIZE_NAME];
   char cmd [MAX_SIZE_TEXT];
   char *strTemp = NULL;
   int  len;
   double now;
   bool resp = true;
   bigBuffer [0] = '\0';
   // printf ("client.req = %d\n", clientReq->type);
   switch (clientReq->type) {
   case REQ_KILL:
      printf ("Killed on port: %d, At: %s, By: %s\n", serverPort, date, clientIPAddress);
      snprintf (outBuffer, maxLen, "{\n  \"killed_on_port\": %d,\n  \"date\": \"%s\",\n  \"by\": \"%s\"\n}\n", serverPort, date, clientIPAddress);
      stopServer = true;
      break;
   case REQ_TEST:
      testToJson (serverPort, clientIPAddress, userAgent, clientReq->level, outBuffer, maxLen);
      break;
   case REQ_ROUTING:
      if (checkParamAndUpdate (clientReq, checkMessage, sizeof checkMessage)) {
         routingLaunch ();
         if (route.ret == ROUTING_ERROR) {
            snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", "Routing failed");
         }
         else {
            routeToJson (&route, clientReq->isoc, outBuffer, maxLen);
         }
      }
      else {
         snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", checkMessage);
      }
      break;
   case REQ_COORD:
      if (clientReq->hasBoat) {
         infoCoordToJson (clientReq->boat.lat, clientReq->boat.lon, clientReq, outBuffer, maxLen);
      }
      else {
         snprintf (outBuffer, maxLen, "{\"_Error\": \"No Boat\"\n}\n");
      }
      break;
   case REQ_FORBID:
      forbidToJson (outBuffer, maxLen);
      break;
   case REQ_POLAR:
      if (clientReq->polarName [0] == '\0') polToStrJson (true, par.polarFileName, "polarName", outBuffer, maxLen);
      else if (buildSafeRootName ("pol", clientReq->polarName, polarPath, sizeof polarPath)) {
         polToStrJson (true, polarPath, "polarName", outBuffer, maxLen);
      }
      else if (buildSafeRootName ("wavepol", clientReq->polarName, polarPath, sizeof polarPath)) {
         polToStrJson (false, polarPath, "wavePolarName", outBuffer, maxLen);
      }
      else {
         snprintf (outBuffer, maxLen, "{\"_Error\": \"Invalid Polar file\"}\n");
      }
      break;
   case REQ_GRIB:
      if (clientReq->model [0] != '\0' && clientReq->gribName [0] == '\0') {
         printf ("model: %s\n", clientReq->model);
         snprintf (directory, sizeof directory, "%s%sgrib", par.workingDir, hasSlash (par.workingDir) ? "" : "/");

         if (!selectModelGrib (directory, clientReq->model, clientReq->mostComplete, clientReq->gribName, sizeof clientReq->gribName)) {
            snprintf (outBuffer, maxLen, "{\"_Error\": \"No %sgrib with requested model\"}\n",
                      clientReq->mostComplete ? "dated forecast " : "");
            break;
         }
      }
      if (clientReq->gribName [0] == '\0') { 
         snprintf (outBuffer, maxLen, "{\"_Error\": \"No Grib\"}\n");
      }
      else if (buildSafeRootName ("grib", clientReq->gribName, gribPath, sizeof gribPath) 
           || buildSafeRootName ("currentgrib", clientReq->gribName, gribPath, sizeof gribPath)) {
         gribToStrJson (gribPath, outBuffer, maxLen);
      }
      else {
         snprintf (outBuffer, maxLen, "{\"_Error\": \"Invalid Grib file\"}\n");
      }
      break;
   case REQ_DIR:
      if (!allowedDir (clientReq->dirName, clientReq->level)) {
         snprintf (outBuffer, maxLen, "{\n  \"_Error\": \"Directory not allowed\"\n}\n");
         break;
      }
      listDirToStrJson (par.workingDir, clientReq->dirName, clientReq->onlyFirst, clientReq->sortByName, clientReq->model, NULL, outBuffer, maxLen);
      break;
   case REQ_PAR_RAW:
      // yaml style if model = 1
      bool yaml = clientReq->model [0] == 'y' || clientReq->model[0] == 'j';
      buildRootName (TEMP_FILE_NAME, tempFileName, sizeof tempFileName);
      writeParam (tempFileName, false, false, yaml);
      if (clientReq->model[0] == 'j') {
          printf ("yaml file: %s\n", tempFileName); 
          buildRootName (TEMP_FILE_NAME1, tempFileName1, sizeof tempFileName1);      
          printf ("json file: %s\n", tempFileName1);
          snprintf (cmd, sizeof cmd, "yq . %s > %s", tempFileName, tempFileName1);  
          int status = system(cmd);
          if (status == -1) {
             snprintf (outBuffer, maxLen, "{\n  \"_Error\": \"%s\"\n}\n", "Translation yaml to Json. Check yq install");             
             break;
          }
          else strTemp = readTextFile (tempFileName1, errMessage, sizeof errMessage);
      }
      else strTemp = readTextFile (tempFileName, errMessage, sizeof errMessage);
      if (strTemp == NULL) {
         snprintf (outBuffer, maxLen, "{\n  \"_Error\": \"%s\"\n}\n", errMessage);
         break;
      }
      strlcat (outBuffer, strTemp, maxLen);
      free (strTemp);
      if (clientReq->model[0] == 'y') normalizeSpaces (outBuffer);
      break;
   case REQ_PAR_JSON:
      paramToStrJson (&par, outBuffer, maxLen);
      break;
   case REQ_INIT:
      if (! initContext (parameterFileName, PATTERN))
         snprintf (outBuffer, maxLen, "{\n  \"_Error\": \"Init failed\",\n  \"serverPort\": %d\n}\n", serverPort);
      else
         snprintf (outBuffer, maxLen, "{\n  \"message\": \"Init done\",\n  \"serverPort\": %d\n}\n", serverPort);
      break;
   case REQ_FEEDBACK:
      now = monotonic (); // check deny of service attack
      if (clientReq->feedback [0] == '\0') { 
         snprintf (outBuffer, maxLen, "{\"_Error\": \"Empty feedback\"}\n");
         break;
      }
      if (now - lastFeedbackTime < 60.0) {
         snprintf (outBuffer, maxLen, "{\"_Error\": \"Please wait before sending another feedback\"}\n");
         break;
      }
      lastFeedbackTime = now;
      handleFeedbackRequest (par.feedbackFileName, date, clientIPAddress, clientReq->feedback);
      if (!smtpSend (par.smtpTo, "feedback", clientReq->feedback))
         fprintf (stderr, "Feedback: SMTP notification failed\n");
      snprintf (outBuffer, maxLen, "{\"_Feedback\": \"%s\"}\n", "OK");
   break;
   case REQ_DUMP_FILE:  // raw dump
      buildRootName (clientReq->fileName, tempFileName, sizeof tempFileName);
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
      if (clientReq->nWp > 0)
         nearestPortToStrJson (clientReq->wp[0].lat, clientReq->wp[0].lon, outBuffer, maxLen);
      else snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", "No coordinates found");
      break;
   case REQ_CHECK_GRIB: 
      len = strlen (clientReq->gribName);
      bool hasGrib = len > 0 && clientReq->gribName [len - 1] != '/';
      len = strlen (clientReq->currentGribName);
      bool hasCurrentGrib = len > 0 && clientReq->currentGribName [len - 1] != '/';
      if (!hasGrib  && !hasCurrentGrib) {
         snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", "Either wind grib or current grib required");
         break;
      }
      if (hasGrib && !(updateWindGrib (clientReq, outBuffer, maxLen))) break;
      clientReq->withCurrent = hasCurrentGrib; // necessary for updateCurrentGrib 
      if (hasCurrentGrib && !(updateCurrentGrib (clientReq, outBuffer, maxLen))) break;
      checkGribToStr (hasCurrentGrib, outBuffer, maxLen);
      if (outBuffer [0] == '\0') {
        snprintf (outBuffer, maxLen, "All is OK for: %s %s\n", clientReq->gribName, clientReq->currentGribName);
      }
      break;
   case REQ_GPX_ROUTE:
      buildRootName(GPX_ROUTE_FILE_NAME, tempFileName, sizeof tempFileName);
      if (route.n == 0 || !exportRouteToGpx (&route, tempFileName)) {
         snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", "No route");
         break;
      }
      strTemp = readTextFile (tempFileName, errMessage, sizeof errMessage);
      if (strTemp == NULL) {
         snprintf (outBuffer, maxLen, "{\n  \"_Error\": \"%s\"\n}\n", errMessage);
         break;
      }
      strlcat (outBuffer, strTemp, maxLen);
      free (strTemp);
      break;
   case REQ_GRIB_DUMP:
      if (clientReq->model [0] != '\0' && clientReq->gribName [0] == '\0') { // there is a model specified but no grib file
         printf ("model: %s\n", clientReq->model);
         snprintf (directory, sizeof directory, "%s%sgrib", par.workingDir, hasSlash (par.workingDir) ? "" : "/"); 
         if (!selectModelGrib (directory, clientReq->model, clientReq->mostComplete,
                               clientReq->gribName, sizeof clientReq->gribName)) {
            snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n",
                      clientReq->mostComplete ? "No dated forecast grib with requested model" : "No Grib");
            break;
         }
      }
      if (clientReq->gribName [0] == '\0') {
         snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", "No Grib");
         break;
      }
      if (!updateWindGrib (clientReq, checkMessage, sizeof checkMessage)) {
           snprintf (outBuffer, maxLen, "{\"_Error\": \"Cannot load requested Grib\"}\n");
           break;
      }
      size_t dataLen = 0;

      if (clientReq->onlyUV) strlcpy (str, "uv", 3);
      else buildInitialOfShortNameList(&zone, str, sizeof str);

      float *buf = buildUVGWarray (&zone, str, tGribData[WIND], &dataLen);
      if (buf == NULL || dataLen == 0) {
         free (buf);
         snprintf (outBuffer, maxLen, "{\"_Error\": \"Cannot build Grib array\"}\n");
         break;
      }
      sendBinaryResponse(sock, buf, dataLen * sizeof(float), str);
      printf("✅ Send Binary float array with: Len=%zu, Bytes=%zu, Shortnames=%s\n\n",
         dataLen, dataLen * sizeof(float), str);

      free(buf);
      resp = false;
      break;
   case REQ_ANGLE:
      if (checkParamAndUpdate (clientReq, checkMessage, sizeof checkMessage)) {       
          routeAtAngle (clientReq, outBuffer, maxLen);
      }
      else {
         snprintf (outBuffer, maxLen, "{\"_Error\": \"%s\"}\n", checkMessage);
      }
      break;
   case REQ_SYNC_GRIB:
      if (!par.gribSync) {
         snprintf (outBuffer, maxLen, "{\"_Error\":\"GRIB synchronization disabled\"}\n");
         break;
      }
      gribSyncRequest (clientReq->action, clientReq->model, outBuffer, maxLen);
      break;
   case REQ_GRIB_GET:
      if (strcmp (clientReq->action, "start") == 0 && clientReq->nWp != 2) {
         snprintf (outBuffer, maxLen, "{\"_Error\":\"Exactly two GRIB rectangle corners are required\"}\n");
         break;
      }
      if (clientReq->nWp == 2) {
         topLat = clientReq->wp[0].lat;
         leftLon = clientReq->wp[0].lon;
         bottomLat = clientReq->wp[1].lat;
         rightLon = clientReq->wp[1].lon;
      }
      gribGet (clientReq->action, clientReq->model, clientReq->n, topLat, leftLon, bottomLat, rightLon, outBuffer, maxLen);
      break;
   case REQ_TRACK:
      trackRequest (clientReq->action, clientReq->fileName, clientReq->newFileName, clientReq->trackFrom, outBuffer, maxLen);
      break;
   case REQ_NMEA_GPS:
      gpsToJson(outBuffer, maxLen);
      break;
   case REQ_NMEA_AIS:
      aisToJson(outBuffer, maxLen);
      break;  
   case REQ_STAMINA:
      // shipIndex, tws, energy, fullPack
      staminaRequest (clientReq->n, clientReq->constWindTws, clientReq->staminaVR, clientReq->VR, outBuffer, maxLen);
      break;
   default:
      fprintf (stderr, "In launchAction, unknown type: %d\n", clientReq->type);
      snprintf (outBuffer, maxLen, "{ \"_Error\": unknown type: %d\" }\n", clientReq->type);
   }
   return resp;
}

/*! robust send */
static int sendAll (int fd, const void *buf, size_t len) {
   const unsigned char *p = buf;
   while (len > 0) {
      const ssize_t n = send (fd, p, len, 0);
      if (n < 0) {
         if (errno == EINTR) continue;
         return -1;
      }
      if (n == 0) {
         errno = EPIPE;
         return -1;
      }
      p += (size_t) n;
      len -= (size_t) n;
   }
   return 0;
}

/*! Receive a complete HTTP request within buffer and time limits.
 */
static bool receiveHttpRequest (int fd, char *buffer, size_t maxLen) {
   size_t used = 0;
   size_t expected = 0;
   bool headerComplete = false;
   const double start = monotonic ();

   if (maxLen < 2) return false;
   buffer [0] = '\0';

   while (used < maxLen - 1) {
      if (monotonic () - start > 5.0) return false;

      ssize_t n = recv (fd, buffer + used, maxLen - used - 1, 0);

      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) return false;

      // Reject embedded null characters
      if (memchr (buffer + used, '\0', (size_t) n)) return false;

      used += (size_t) n;
      buffer [used] = '\0';

      if (!headerComplete) {
         const char *body = strstr (buffer, "\r\n\r\n");
         if (!body) continue;

         body += 4;
         headerComplete = true;

         size_t contentLength = 0;
         bool found = false;

         const char *p = strstr (buffer, "\r\n");
         if (!p) return false;
         p += 2;

         while (p < body - 2) {
            const char *end = strstr (p, "\r\n");
            if (!end) return false;

            // Chunked encoding is not supported
            if (strncasecmp (p, "Transfer-Encoding:", 18) == 0)
               return false;

            if (strncasecmp (p, "Content-Length:", 15) == 0) {
               if (found) return false;
               found = true;

               const char *v = p + 15;
               while (v < end && (*v == ' ' || *v == '\t')) v++;

               if (v == end || *v < '0' || *v > '9')
                  return false;

               char *tail;
               errno = 0;
               unsigned long long value = strtoull (v, &tail, 10);

               while (tail < end && (*tail == ' ' || *tail == '\t'))
                  tail++;

               if (errno || tail != end || value >= maxLen)
                  return false;

               contentLength = (size_t) value;
            }
            p = end + 2;
         }

         if (strncmp (buffer, "POST ", 5) == 0 && !found)
            return false;

         size_t headerLength = (size_t) (body - buffer);

         if (contentLength > maxLen - 1 - headerLength)
            return false;

         expected = headerLength + contentLength;
      }

      if (headerComplete && used >= expected) {
         if (used != expected) return false;
         return true;
      }
   }
   return false;
}

/*! Handle client connection and launch actions */
static bool handleClient (int serverPort, int clientFd, struct sockaddr_in *client_addr) {
   char saveBuffer [MAX_SIZE_REQUEST];
   char buffer [MAX_SIZE_REQUEST] = "";
   char clientIPAddress [MAX_SIZE_LINE];
   bool resp = true;

   // Set socket timeouts
   struct timeval recvTimeout = {1, 0};
   struct timeval sendTimeout = {10, 0};

   if (setsockopt (clientFd, SOL_SOCKET, SO_RCVTIMEO, &recvTimeout, sizeof recvTimeout) < 0)
      return false;
   if (setsockopt (clientFd, SOL_SOCKET, SO_SNDTIMEO, &sendTimeout, sizeof sendTimeout) < 0)
      return false;
   // Receive complete HTTP request
   if (!receiveHttpRequest (clientFd, buffer, sizeof buffer)) return false;                             //
   // printf ("Client Request: %s\n", buffer);
   strlcpy (saveBuffer, buffer, sizeof buffer);

   if (! getRealIPAddress (buffer, clientIPAddress, sizeof clientIPAddress)) { // try if proxy 
      // Get client IP address if IP address not found with proxy
      char remoteAddr [INET_ADDRSTRLEN];
      inet_ntop (AF_INET, &(client_addr->sin_addr), remoteAddr, INET_ADDRSTRLEN); // not used
      strlcpy (clientIPAddress, remoteAddr, INET_ADDRSTRLEN);
   }

   // Extract HTTP first line request
   char *requestLine = strtok (buffer, "\r\n");
   if (!requestLine) return false;
   
   // Check if REST API (POST) or static file (GET)
   if (strncmp(requestLine, "POST", 4) != 0) {
       printf("📥 GET Request, static file: %s\n", requestLine);
   
       // Find the beginning of the requested path
       char *requested_path = strchr(requestLine, ' ');
       if (!requested_path) return false;
   
       requested_path++; // Skip space after GET
   
       // Terminate path before HTTP version
       char *end_path = strchr(requested_path, ' ');
       if (end_path) *end_path = '\0';
   
       // Default page
       const char *path = requested_path;
       if (strcmp(path, "/") == 0) path = "/index.html";
   
       serveStaticFile(clientFd, path);
       return true;
   }

   // Extract request body
   char *postData = strstr (saveBuffer, "\r\n\r\n");
   if (postData == NULL) {
      return false;
   }
   char* userAgent = extractUserAgent (saveBuffer);
   postData += 4; // Ignore HTTP request separators

   // data for log
   const double start = monotonic (); 
   char date[MAX_SIZE_DATE];
   epochToStr (0, true, date, sizeof date);

   if (! decodeFormReq (postData, &clientReq)) {
      const char *errorResponse = "HTTP/1.1 400 Bad Request\r\nContent-Type: text/plain\r\n\r\nError 400\n";
      fprintf (stderr, "In handleClient, Error: %s", errorResponse);
      strlcpy (bigBuffer, "{ \"_Error\": \"Incorrect Request\" }\n", BIG_BUFFER_SIZE);
   }
   else {
      clientReq.level = extractLevel (saveBuffer);
      if ((clientReq.type != REQ_NMEA_GPS && clientReq.type != REQ_NMEA_AIS && clientReq.type != REQ_TRACK) || par.special == 2) { // avoid log polution
         printf ("🟠 POST Request:\n%s\n", postData);
         printf ("user level: %d\n", clientReq.level);
      }
      if (! allowedLevel (&clientReq)) {
        strlcpy (bigBuffer, "{\"_Error\": \"Too low level of authorization\"}\n", BIG_BUFFER_SIZE);
      }
      else {
        resp = launchAction (serverPort, clientFd, &clientReq, date, clientIPAddress, userAgent, bigBuffer, BIG_BUFFER_SIZE);
      }
   }
   if (resp) {
      const char *corsHeaders = "Access-Control-Allow-Origin: *\r\n"
              "Access-Control-Allow-Methods: POST, GET, OPTIONS\r\n"
              "Access-Control-Allow-Headers: Content-Type\r\n";

      char header [512];
      const size_t bigBufferLen = strlen (bigBuffer);
      const int headerLen = snprintf (header, sizeof header,
         "HTTP/1.1 200 OK\r\n"
         "Content-Type: application/json\r\n"
         "%s"
         "Content-Length: %zu\r\n"
         "\r\n",
         corsHeaders, bigBufferLen);

      const char *sendError = NULL;

      if (sendAll (clientFd, header, (size_t) headerLen) < 0) sendError = "HTTP header";
      else if (sendAll (clientFd, bigBuffer, bigBufferLen) < 0) sendError = "HTTP body";
      if (sendError) {
         const int err = errno;
         fprintf (stderr,"In handleClient, Type: %d, Error sending %s after %.2lf s: %s\n", clientReq.type, sendError, monotonic () - start, strerror (err));
         free (userAgent);
         return false;
      }

      if ((clientReq.type != REQ_NMEA_GPS && clientReq.type != REQ_NMEA_AIS && clientReq.type != REQ_TRACK) || par.special == 2) { // avoid log polution
                                                                                                                                   //
         const double duration = monotonic () - start;
         printf ("✅ Response sent to client. Date: %s, Size: %zu, Time: %.2lf s\n\n", date, headerLen + bigBufferLen, duration);                                                                                                               if (par.special) {
            printf ("%.*s\n", MAX_PRINT, bigBuffer);
            if (bigBufferLen >= MAX_PRINT) printf ("...\nTruncated to: %d characters.\n", MAX_PRINT);
         }
         logRequest (par.logFileName, date, serverPort, clientIPAddress, postData, userAgent, &clientReq, duration);
      }
   }
   if (userAgent) free (userAgent);
   return true;
}

/*! main server 
  * first argument (mandatory): port number
  * second argument (optionnal): parameter file
  */
int main (int argc, char *argv[]) {
   int serverFd, clientFd;
   struct sockaddr_in address;
   int addrlen = sizeof address;
   int serverPort, opt = 1;
   char str [MAX_SIZE_LINE];
   pthread_t thread;
   const double start = monotonic (); 
   signal(SIGPIPE, SIG_IGN);   // Ignore SIGPIPE globally

   if ((bigBuffer =malloc (BIG_BUFFER_SIZE)) == NULL) {
      fprintf (stderr, "In main, Error: Malloc: %d,", BIG_BUFFER_SIZE);
      return EXIT_FAILURE;
   }

   if (argc <= 1 || argc > 3) {
      fprintf (stderr, "Synopsys: %s %s\n", argv [0], SYNOPSYS);
      return EXIT_FAILURE;
   }
   
   if (argc > 2) strlcpy (parameterFileName, argv [2], sizeof parameterFileName);
   else strlcpy (parameterFileName, PARAMETERS_FILE, sizeof parameterFileName);

   if (! initContext (parameterFileName, "")) return EXIT_FAILURE;

   // option case, launch optionManage
   if (argv[1][0] == '-') {
      optionManage (argv [1][1]);
      return EXIT_SUCCESS;
   }

   // No option, normal case, launch of server
   serverPort = atoi (argv [1]);
   if (serverPort < 80 || serverPort > 9000) {
      fprintf (stderr, "In main, Error: port server not in range\n");
      return EXIT_FAILURE;
   }

   // Socket 
   serverFd = socket (AF_INET, SOCK_STREAM, 0);
   if (serverFd < 0) {
      perror ("In main, Error: socket failed");
      return EXIT_FAILURE;
   }

   // Allow adress reuse juste after closing
   if (setsockopt (serverFd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof opt) < 0) {
      perror ("In main, Error setsockopt");
      close (serverFd);
      return EXIT_FAILURE;
   }

   // Define server parameters address port
   address.sin_family = AF_INET;
   // address.sin_addr.s_addr = INADDR_ANY; FORMER VERSION NOT SECURE ENOUGH
   // Security: listen on loopback only. Remote clients must use the NGINX reverse proxy.
   // Direct LAN access is intentionally disabled.
   address.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
   address.sin_port = htons (serverPort);

   // Bind socket with port
   if (bind (serverFd, (struct sockaddr *)&address, sizeof address) < 0) {
      perror ("In main, Error socket bind"); 
      close (serverFd);
      return EXIT_FAILURE;
   }

   // Listen connexions
   if (listen (serverFd, 3) < 0) {
      perror ("In main: Error listening");
      close (serverFd);
      return EXIT_FAILURE;
   }
   const double elapsed = monotonic () - start;
   if (par.trackDir[0] != '\0' && par.trackInterval > 0) {
      char trackPath[MAX_SIZE_FILE_NAME];
      trackActivated = buildRootName (par.trackDir, trackPath, sizeof trackPath) &&
                       trackInit (trackPath, par.trackInterval);
      if (!trackActivated) fprintf (stderr, "Track initialization failed\n");
   }
   // GPS thread
   for (int i = 0; i < par.nNmea; i++) {
      int ret = pthread_create (&thread, NULL, getNmea, (void *)(intptr_t)i);
      if (ret != 0) fprintf (stderr, "Cannot create NMEA thread: %s\n", strerror (ret));
      else pthread_detach (thread);
   }
   nmeaInfo (str, sizeof str);
   printf ("%s\n", str);
   printf ("✅ Loaded in...: %.2lf seconds. Server listen on port: %d, Pid: %d\n", elapsed, serverPort, getpid ());
   printf ("Security: server listening on 127.0.0.1 only.\nRemote access requires NGINX reverse proxy.\n");

   while (! stopServer) {
      if ((clientFd = accept (serverFd, (struct sockaddr *)&address, (socklen_t *)&addrlen)) < 0) {
         perror ("In main: Error accept");
         close (serverFd);
         return EXIT_FAILURE;
      }
      handleClient (serverPort, clientFd, &address);
      fflush (stdout);
      fflush (stderr);
      close (clientFd);
   }
   trackClose ();
   close (serverFd);
   free (tIsSea);
   free (isocSize);
   free (isocArray);
   free (route.t);
   for (int i = 0; i < N_GRIB_DATA; i++) free (tGribData [i]); 
   free (bigBuffer);
   for (int i = 0; i < par.nForbidZone; i++) {
      free(forbidZones[i].points);
      forbidZones[i].points = NULL;
      forbidZones[i].n = 0;
   }
   return EXIT_SUCCESS;
}

