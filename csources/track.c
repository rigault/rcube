#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <stdbool.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <ctype.h>
#include <limits.h>
#include "glibwrapper.h"
#include "r3types.h"
#include "inline.h"
#include "track.h"

#define TRACK_MIN_DIST           5.0  // minimum distance in meters
#define MAX_SIZE_FILENAME_TRACK  256// max size of file for track

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static int dir = -1, interval = 10, state; /* 0 idle, 1 recording, 2 paused */
static FILE *file;
static char active[MAX_SIZE_FILENAME_TRACK];
static size_t count;
static unsigned segment;
static double lastMono, lastFixMono, distance, sumSog, maxSog, lastLat, lastLon;
static size_t speedCount;
static time_t firstTime, lastTime;
static bool newSegment, failed;
static const char header[] = "time,lat,lon,cog,sog,segment\n";

/*! Return the current monotonic clock value in seconds.
 * @return Monotonic time in seconds.
 */
static double mono (void) {
   struct timespec t;
   clock_gettime (CLOCK_MONOTONIC, &t);
   return t . tv_sec + t . tv_nsec / 1e9;
}

/*! Check whether a file name is a permitted CSV track name.
 * @param s File name to validate.
 * @return True if the name is valid.
 */
static bool validName (const char *s) {
   size_t n = strlen (s);
   if (n < 5 || n >= sizeof active || strcmp (s + n - 4, ".csv") || s[0] == '.') return false;
   for (size_t i = 0; i < n; i++) if (!isalnum ((unsigned char) s[i]) && !strchr ("-_.", s[i])) return false;
   return true;
}

/*! Open a regular file relative to the track directory without following symbolic links.
 * @param fileName File name relative to the track directory.
 * @param flags POSIX open flags.
 * @return File stream, or NULL on failure.
 */
static FILE * openFile (const char *fileName, int flags) {
   int fd = openat (dir, fileName, flags | O_NOFOLLOW | O_NONBLOCK, 0600);
   if (fd < 0) return NULL;
   struct stat st;
   if (fstat (fd, &st) || !S_ISREG (st . st_mode)) {
      close (fd);
      return NULL;
   }
   FILE *f = fdopen (fd, (flags &O_RDWR) ? "r+": (flags &O_WRONLY) ? "w": "r");
   if (!f) close (fd);
   return f;
}

/*! Flush buffered data and synchronize the file with persistent storage.
 * @param f Open file stream.
 * @return True on success.
 */
static bool syncFile (FILE *f) {
   return fflush (f) == 0 && fsync (fileno (f)) == 0;
}

/*! Save the active recording state atomically, or remove it when idle.
 * @return True if the state and directory were synchronized.
 */
static bool persist (void) {
   if (!state) {
      if (unlinkat (dir, ".active", 0) && errno != ENOENT) return false;
      return fsync (dir) == 0;
   }
   FILE *f = openFile (".active.tmp", O_WRONLY | O_CREAT | O_TRUNC);
   if (!f) return false;
   bool ok = fprintf (f, "%d %s\n", state, active) > 0 && syncFile (f);
   if (fclose (f)) ok = false;
   return ok && renameat (dir, ".active.tmp", dir, ".active") == 0 && fsync (dir) == 0;
}

/*! Reset recording statistics and mark the next point as a new segment.
 */
static void reset (void) {
   count = speedCount = 0;
   segment = 0;
   distance = sumSog = maxSog = 0;
   firstTime = lastTime = 0;
   lastMono = lastFixMono = 0;
   newSegment = true;
   failed = false;
}

/*! Update track statistics using a recorded point. Distance is accumulated in nautical miles within each segment.
 * @param t GPS timestamp in seconds since the Unix epoch.
 * @param lat Latitude in degrees.
 * @param lon Longitude in degrees.
 * @param sog Speed over ground in knots.
 * @param seg Segment number.
 */
static void add (time_t t, double lat, double lon, double sog, unsigned seg) {
   if (!count) firstTime = t;
   if (count && seg == segment) distance += orthoDist (lastLat, lastLon, lat, lon);
   if (isfinite (sog) && sog >= 0) {
      sumSog += sog;
      speedCount++;
      if (sog > maxSog) maxSog = sog;
   }
   lastLat = lat;
   lastLon = lon;
   lastTime = t;
   segment = seg;
   count++;
}

/*! Parse and validate a complete CSV track row.
 * @param line CSV row including its terminating newline.
 * @param t Output GPS timestamp.
 * @param lat Output latitude in degrees.
 * @param lon Output longitude in degrees.
 * @param cog Output course over ground in degrees.
 * @param sog Output speed over ground in knots.
 * @param seg Output segment number.
 * @return True if the row is valid.
 */
static bool parse (const char *line, time_t *t, double *lat, double *lon, double *cog, double *sog, unsigned *seg) {
   long long stamp;
   int end = 0;
   if (sscanf (line, "%lld,%lf,%lf,%lf,%lf,%u%n", &stamp, lat, lon, cog, sog, seg, &end) != 6 || line[end] != '\n' || line[end + 1]) return false;
   *t = (time_t) stamp;
   return isfinite (*lat) && isfinite (*lon) && fabs (*lat) <= 90 && fabs (*lon) <= 180;
}

/*! Reopen an existing track, rebuild its statistics and discard an incomplete final row if present.
 * @param fileName Existing CSV track file name.
 * @return True on success.
 */
static bool reopen (const char *fileName) {
   if (!validName (fileName)) return false;
   FILE *f = openFile (fileName, O_RDWR);
   if (!f) return false;
   char line[512];
   if (!fgets (line, sizeof line, f) || strcmp (line, header)) {
      fclose (f);
      return false;
   }
   reset ();
   off_t good = ftello (f);
   while (fgets (line, sizeof line, f)) {
      time_t t;
      double lat, lon, cog, sog;
      unsigned seg;
      if (!parse (line, &t, &lat, &lon, &cog, &sog, &seg)) {
         if (strchr (line, '\n') || !feof (f)) {
            fclose (f);
            return false;
         }
         if (ftruncate (fileno (f), good)) {
            fclose (f);
            return false;
         }
         break;
      }
      add (t, lat, lon, sog, seg);
      good = ftello (f);
   }
   if (ferror (f) || fseeko (f, 0, SEEK_END)) {
      fclose (f);
      return false;
   }
   file = f;
   snprintf (active, sizeof active, "%s", fileName);
   return true;
}

/*! Initialize track storage and recover a previously active recording, if present. Call before starting NMEA threads.
 * @param directory Track storage directory.
 * @param seconds Recording interval in seconds (1 to 3600).
 * @return True if the storage directory was initialized.
 */
bool trackInit (const char *directory, int seconds) {
   if (seconds < 1 || seconds > 3600) return false;
   if (mkdir (directory, 0700) && errno != EEXIST) return false;
   dir = open (directory, O_RDONLY | O_DIRECTORY);
   if (dir < 0) return false;
   interval = seconds;
   state = 0;
   active[0] = 0;
   reset ();
   FILE *f = openFile (".active", O_RDONLY);
   if (f) {
      int saved;
      char fileName[MAX_SIZE_FILENAME_TRACK];
      bool ok = fscanf (f, "%d %255s", &saved, fileName) == 2;
      fclose (f);
      if (ok && (saved == 1 || saved == 2) && reopen (fileName)) state = saved;
      else {
         failed = true;
         fprintf (stderr, "Track: cannot recover active trace\n");
      }
   }
   return true;
}

/*! Record a valid GPS fix when both the sampling interval
 * and the minimum distance are reached.
 * Start a new segment after a GPS gap or resume.
 * @param t GPS timestamp in seconds since the Unix epoch.
 * @param lat Latitude in degrees.
 * @param lon Longitude in degrees.
 * @param cog Course over ground in degrees.
 * @param sog Speed over ground in knots.
 */
void trackUpdate (time_t t, double lat, double lon, double cog, double sog) {
   if (t <= 0 || !isfinite (lat) || !isfinite (lon) || fabs (lat) > 90.0 || fabs (lon) > 180.0) return;
   pthread_mutex_lock (&mutex);
   double now = mono ();
   if (state == 1 && !failed) {
      // Detect a GPS reception gap
      if (lastFixMono > 0 && now - lastFixMono > interval * 2 + 5) newSegment = true;

      if (count && t < lastTime) newSegment = true;

      lastFixMono = now;

      // Check time and distance since last recorded point
      bool record = newSegment || !count;

      if (!record && now - lastMono >= interval) {
         double distMeters = NM_TO_M * orthoDist (lastLat, lastLon, lat, lon);
         record = distMeters >= TRACK_MIN_DIST;
      }

      if (record) {
         unsigned seg = segment;
         if (count && newSegment) seg++;
         if (!isfinite (cog) || cog < 0 || cog >= 360) cog = -1;
         if (!isfinite (sog) || sog < 0) sog = -1;

         if (fprintf (file, "%lld,%.7f,%.7f,%.2f,%.2f,%u\n",
            (long long) t, lat, lon, cog, sog, seg) < 0
            || !syncFile (file)) {
            failed = true;
            state = 2;
            persist ();
         }
         else {
            add (t, lat, lon, sog, seg);
            lastMono = now;
            newSegment = false;
         }
      }
   }
   pthread_mutex_unlock (&mutex);
}

/*! Write a JSON error response.
 * @param out Output buffer.
 * @param len Output buffer capacity in bytes.
 * @param msg Error message.
 */
static void error (char *out, size_t len, const char *msg) {
   snprintf (out, len, "{\"_Error\":\"%s\"}\n", msg);
}

/*! Write the current recording state and statistics as JSON.
 * @param out Output buffer.
 * @param len Output buffer capacity in bytes.
 */
static void status (char *out, size_t len) {
   snprintf (out, len, 
       "{\n"
          "  \"state\": \"%s\",\n  \"file\": \"%s\",\n  \"nPoints\": %zu,\n  \"interval\": %d,\n  \"startTime\": %lld,\n"
          "  \"lastTime\": %lld,\n  \"distance\": %.3f,\n  \"avgSog\": %.2f,\n  \"maxSog\": %.2f,\n  \"error\": %s\n"
        "}\n", 
       state == 1 ? "recording": state == 2 ? "paused": "idle", 
       active, 
       count, 
       interval, 
       (long long) firstTime, 
       (long long) lastTime, 
       distance, 
       speedCount ? sumSog / speedCount: 0, 
       maxSog, 
       failed ? "true": "false");
}

/*! Read a page of track points and serialize it as JSON.
 * @param fileName CSV file name, or an empty string for the active track.
 * @param from Zero-based index of the first requested point.
 * @param out Output buffer.
 * @param len Output buffer capacity in bytes.
 */
static void points (const char *fileName, size_t from, char *out, size_t len) {
   if (!*fileName) fileName = active;
   if (!validName (fileName)) {
      error (out, len, "Invalid fileName");
      return;
   }
   FILE *f = openFile (fileName, O_RDONLY);
   if (!f) {
      error (out, len, "Cannot open trace");
      return;
   }
   char line[512], item[256];
   size_t i = 0, n = 0;
   int k = snprintf (out, len, "{\n  \"file\": \"%s\",\n  \"from\": %zu,\n  \"points\": [", fileName, from);
   if (k < 0 || (size_t) k >= len || !fgets (line, sizeof line, f) || strcmp (line, header)) {
      fclose (f);
      error (out, len, "Invalid trace");
      return;
   }
   size_t used = k;
   bool more = false;
   while (fgets (line, sizeof line, f)) {
      time_t t;
      double lat, lon, cog, sog;
      unsigned seg;
      if (!parse (line, &t, &lat, &lon, &cog, &sog, &seg)) {
         fclose (f);
         error (out, len, "Invalid trace row");
         return;
      }
      if (i++ < from) continue;
      if (n >= 2000) {
         more = true;
         break;
      }
      k = snprintf (item, sizeof item, "%s\n    [%lld,%.7f,%.7f,%.2f,%.2f,%u]", n ? ",": "", (long long) t, lat, lon, cog, sog, seg);
      if (k < 0 || (size_t) k >= sizeof item || used + (size_t) k + 100 >= len) {
         more = true;
         break;
      }
      memcpy (out + used, item, k);
      used += k;
      n++;
   }
   if (ferror (f)) {
      fclose (f);
      error (out, len, "Read error");
      return;
   }
   fclose (f);
   snprintf (out + used, len - used, "\n  ],\n  \"next\": %zu,\n  \"more\": %s\n}\n", from + n, more ? "true": "false");
}

/*! Process a track API request while holding the track mutex.
 * @param action Requested track operation.
 * @param fileName Track file name, or an empty string where supported.
 * @param newFileName Destination file name for rename.
 * @param from Zero-based point offset for pagination.
 * @param out JSON response buffer.
 * @param len Output buffer capacity in bytes.
 */
void trackRequest (const char *action, const char *fileName, const char *newFileName, size_t from, char *out, size_t len) {
   pthread_mutex_lock (&mutex);
   const char *err = NULL;
   char generated[MAX_SIZE_FILENAME_TRACK];
   if (dir < 0) {
      err = "Track unavailable";
      goto done;
   }
   if (!strcmp (action, "status")) {
   } else if (!strcmp (action, "points")) {
      points (fileName, from, out, len);
      goto unlock;
   } else if (!strcmp (action, "start")) {
      if (state) {
         err = "Track already active";
         goto done;
      }
      if (!*fileName) {
         time_t t = time (NULL);
         struct tm tm;
         gmtime_r (&t, &tm);
         strftime (generated, sizeof generated, "%Y%m%d_%H%M%S.csv", &tm);
         fileName = generated;
      }
      if (!validName (fileName)) {
         err = "Invalid fileName";
         goto done;
      }
      file = openFile (fileName, O_WRONLY | O_CREAT | O_EXCL);
      if (!file) {
         err = "Cannot create trace";
         goto done;
      }
      if (fputs (header, file) < 0 || !syncFile (file)) {
         fclose (file);
         file = NULL;
         unlinkat (dir, fileName, 0);
         err = "Cannot write trace";
         goto done;
      }
      reset ();
      snprintf (active, sizeof active, "%s", fileName);
      state = 1;
      if (!persist ()) {
         fclose (file);
         file = NULL;
         state = 0;
         active[0] = 0;
         err = "Cannot save active state";
      }
   } else if (!strcmp (action, "pause")) {
      if (state != 1) {
         err = "Not recording";
         goto done;
      }
      state = 2;
      if (!persist ()) {
         state = 1;
         err = "Cannot save state";
      }
   } else if (!strcmp (action, "resume")) {
      if (state == 1 || (state == 2 && failed) || (state == 2 && *fileName && strcmp (fileName, active))) {
         err = "Cannot resume active trace";
         goto done;
      }
      if (!state && !reopen (fileName)) {
         err = "Cannot reopen trace";
         goto done;
      }
      state = 1;
      newSegment = true;
      if (!persist ()) {
         state = 2;
         err = "Cannot save state";
      }
   } else if (!strcmp (action, "stop")) {
      if (!state) {
         err = "No active trace";
         goto done;
      }
      int old = state;
      state = 0;
      if (!persist ()) {
         state = old;
         err = "Cannot clear active state";
         goto done;
      }
      if (fclose (file)) err = "Close failed";
      file = NULL;
      active[0] = 0;
      reset ();
   } else if (!strcmp (action, "rename") || !strcmp (action, "delete")) {
      if (!validName (fileName) || !strcmp (fileName, active)) {
         err = "Invalid or active trace";
         goto done;
      }
      struct stat st;
      if (fstatat (dir, fileName, &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG (st . st_mode)) {
         err = "Trace not found";
         goto done;
      }
      if (!strcmp (action, "delete")) {
         if (unlinkat (dir, fileName, 0)) err = "Delete failed";
      } else if (!validName (newFileName) || linkat (dir, fileName, dir, newFileName, 0)) err = "Rename failed (destination may exist)";
      else if (unlinkat (dir, fileName, 0)) {
         unlinkat (dir, newFileName, 0);
         err = "Rename failed";
      }
      if (!err && fsync (dir)) err = "Directory sync failed";
   } else err = "Unknown track action";
done:
   if (err) error (out, len, err);
   else status (out, len);
unlock:
   pthread_mutex_unlock (&mutex);
}

/*! Close track storage while preserving the persisted active state for recovery at the next startup.
 */
void trackClose (void) {
   pthread_mutex_lock (&mutex);
   if (file) {
      syncFile (file);
      fclose (file);
      file = NULL;
   }
   state = 0;
   if (dir >= 0) {
      close (dir);
      dir = -1;
   }
   pthread_mutex_unlock (&mutex);
}
