/*! 
   Download grib files from ECMWF or NOAA, METEO FRANCE, METEO CONDULT
   see synopsys : <dir> mode> [<maxStep> <topLat> <leftLon> <bottomLat> <rightLon>]
   only <mode> for METEO CONSULT (mode 5xy and 6xy)
   Compilation: gcc -o r3gribget r3gribget.c -leccodes -lcurl `pkg-config --cflags --libs glib-2.0`
   calculate automatically the run depending on UTC time and estimated DELAY 
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <time.h>
#include <curl/curl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/types.h>
#include <errno.h>
#include <dirent.h>      // DIR, opendir, readdir, closedir

#include "glibwrapper.h"
#include "r3util.h"
#include "r3types.h"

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
                                        
enum {NOAA = 1, ECMWF = 2, ARPEGE = 3, AROME = 4};

const bool verbose = false;

/*! split "prefix" to (directory, base_prefix).
 *  Ex: "/tmp/abc" -> /tmp" and "abc"
 */
static void splitPrefix(const char *input, char **out_dir, char **out_base) {
   const char *slash = strrchr(input, '/');
   if (slash) {
      size_t dir_len = (size_t)(slash - input);
      if (dir_len == 0) dir_len = 1; /* garder "/" */
      *out_dir = (char *)malloc(dir_len + 1);
      if (*out_dir) {
         memcpy(*out_dir, input, dir_len);
         (*out_dir)[dir_len] = '\0';
      }
      *out_base = strdup(slash + 1);
   } else {
      *out_dir = strdup(".");
      *out_base = strdup(input);
   }
   if (!*out_dir || !*out_base) {
      free(*out_dir); free(*out_base);
      *out_dir = *out_base = NULL;
   }
}

/*! remove all .tmp file with prefix */
static void removeAllTmpFilesWithPrefix(const char *prefix) {
   char *directory = NULL;
   char *base_prefix = NULL;

   splitPrefix (prefix, &directory, &base_prefix);
   if (!directory || !base_prefix) {
      fprintf(stderr, "removeAllTmpFilesWithPrefix: out of memory\n");
      free(directory); free(base_prefix);
      return;
   }

   DIR *dir = opendir(directory);
   if (!dir) {
      fprintf(stderr, "In removeAllTmpFilesWithPrefix: Fail opening directory: %s: %s\n",
            directory, strerror(errno));
      free(directory);
      free(base_prefix);
      return;
   }

   struct dirent *ent;
   while ((ent = readdir(dir)) != NULL) {
      const char *filename = ent->d_name;

      /* Ignore "." et ".." */
      if (filename[0] == '.' && (filename[1] == '\0' || (filename[1] == '.' && filename[2] == '\0')))
         continue;

      if (g_str_has_prefix(filename, base_prefix) && g_str_has_suffix(filename, ".tmp")) {
         size_t dir_len = strlen(directory);
         int need_slash = (dir_len > 0 && directory[dir_len - 1] != '/');
         size_t path_len = dir_len + need_slash + strlen(filename) + 1;

         char *filepath = (char *)malloc(path_len);
         if (!filepath) {
            /* pas de mémoire : on saute */
            continue;
         }

         if (need_slash)
            snprintf(filepath, path_len, "%s/%s", directory, filename);
         else
            snprintf(filepath, path_len, "%s%s", directory, filename);

         if (remove(filepath) != 0) {
            fprintf(stderr, "removeAllTmpFilesWithPrefix: failed to remove %s: %s\n",
                  filepath, strerror(errno));
         }
         free(filepath);
      }
   }

   closedir(dir);
   free(directory);
   free(base_prefix);
}

/*! Treatment for ECMWF or ARPEGE or AROME files. DO NO USE FOR NOAA: USELESS because already reduced and may bug.
   Select shortnames and subregion defined by lon and lat values and produce output file
   return true if all OK */
static bool reduce (const char *dir, const char *inFile, const char *shortNames, double latMax, double lonLeft, double latMin, double lonRight, const char *outFile) {
   char toRemove [MAX_SIZE_LINE];
   const char* tempCompact = "compacted.tmp";
   char command [MAX_SIZE_LINE];
   char fullFileName [MAX_SIZE_LINE];
   snprintf (toRemove, sizeof (toRemove),"%s/%s", dir, tempCompact);
   snprintf (command, MAX_SIZE_LINE, "grib_copy -w shortName=%s %s %s/%s", shortNames, inFile, dir, tempCompact);
   if (system(command) != 0) {
      fprintf (stderr, "In reduce, Error call: %s\n", command);
      remove (toRemove);
      return false;
   }
   if (verbose) {
      printf ("command; %s\n", command);
      if (fileExists (toRemove)) printf ("toRemove exist: %s\n", toRemove); 
      else printf ("toRemove does not exist: %s\n", toRemove); 
   }
   snprintf (fullFileName, MAX_SIZE_LINE, "%s/%s", dir, tempCompact);
   if (access (fullFileName, F_OK) != 0) {
      fprintf (stderr, "In reduce, Error: file does no exist: %s\n", fullFileName);
      remove (toRemove);
      return false;
   }

   snprintf (command, MAX_SIZE_LINE, "wgrib2 %s/%s -small_grib %.0lf:%.0lf %.0lf:%.0lf %s >/dev/null",
      dir, tempCompact, lonLeft, lonRight, latMin, latMax, outFile);
   
   if (verbose) printf ("wgrib2: %s\n", command);
   if (system (command) != 0) {
      fprintf (stderr, "In reduce, Error call: %s\n", command);
      remove (toRemove);
      return false;
   }
   if (verbose) printf ("remove: %s\n", toRemove);
   remove (toRemove);
   return true;
}

/*! Download a file using cURL */
static bool downloadFile (const char *url, const char *output) {
   CURL *curl = curl_easy_init();
   if (!curl) {
       fprintf(stderr, "❌ Error: Unable to initialize cURL.\n");
       return false;
   }

   if (verbose) printf("📥 Downloading: %s\n", url);

   FILE *fp = fopen(output, "wb");
   if (!fp) {
       fprintf(stderr, "❌ Error: Unable to create file %s\n", output);
       curl_easy_cleanup(curl);
       return false;
   }

   curl_easy_setopt (curl, CURLOPT_URL, url);
   curl_easy_setopt (curl, CURLOPT_WRITEFUNCTION, NULL);
   curl_easy_setopt (curl, CURLOPT_WRITEDATA, fp);
   curl_easy_setopt (curl, CURLOPT_FOLLOWLOCATION, 1L);
   curl_easy_setopt (curl, CURLOPT_FAILONERROR, 1L);

   CURLcode res = curl_easy_perform(curl);
   fclose (fp);
   curl_easy_cleanup (curl);

   if (res != CURLE_OK) {
      fprintf (stderr, "⚠️ Download failed: %s\n", url);
      remove (output); // Remove empty or broken file
      return false;
   }

   if (verbose) printf ("✅ Download successful: %s\n", output);
   return true;
}

/*! Get the latest run datetime according to mode (NOAA, etc) */
static void getRunDatetime (int mode, int delay, char *yyyy, char *mm, char *dd, char *hh) {
   char strDate [64];
   time_t now = time (NULL);
   struct tm t = *gmtime(&now); // Copie locale de la structure tm
   strftime (strDate, sizeof (strDate), "%Y-%m-%d %H:%M:%S UTC", &t);
   printf ("%s\n", strDate);
    
   // Apply delay
   t.tm_hour -= delay;
    
   // Normalize timegm() to manage day month year change
   time_t adj_time = timegm(&t);
   t = *gmtime (&adj_time);
   
   // Calculate last run available
   if (mode == ECMWF) 
      t.tm_hour = (t.tm_hour / 12) * 12; // ECMWF : 0 ou 12
   else 
      t.tm_hour = (t.tm_hour / 6) * 6;   // NOAA : 0, 6, 12 ou 18
                                         //
   strftime (yyyy, 5, "%Y", &t);
   strftime (mm, 3, "%m", &t);
   strftime (dd, 3, "%d", &t);
   strftime (hh, 3, "%H", &t);
}

/*! Concatenate reduced GRIB files into a single file */
static void concatenateGrib (const char *gribDir, const char *root, const char *prefix, const char *yyyy, 
                             const char *mm, const char *dd, const char *hh, int lastStep, char *finalFile, size_t finalFileSizeName) {
   char toRemove [MAX_SIZE_LINE];
   struct stat st;
   snprintf (finalFile, finalFileSizeName, "%s/%s_%s%s%s_%sZ_%03d.grb", gribDir, prefix, yyyy, mm, dd, hh, lastStep);

   FILE *fOut = fopen (finalFile, "wb");
   if (!fOut) {
      fprintf(stderr, "❌ Error: Unable to create final file %s\n", finalFile);
      return;
   }

   for (int step = 0; step <= lastStep; step++) {
      char inputFile [MAX_SIZE_LINE];
      snprintf (inputFile, sizeof (inputFile), "%s/%s_reduced_%03d.tmp", gribDir, root, step);
      if (verbose && stat (inputFile, &st) == 0)
         printf ("concat: %s, size: %ld\n", inputFile, st.st_size);

      FILE *fIn = fopen (inputFile, "rb");
      if (!fIn) {
         if (verbose) fprintf (stderr, "⚠️ In concantenateGrib Warning: Could not open %s\n", inputFile);
         continue;
      }
      char buffer [4096];
      size_t bytes;
      while ((bytes = fread (buffer, 1, sizeof (buffer), fIn)) > 0) {
         fwrite (buffer, 1, bytes, fOut);
      }
      fclose (fIn);
   }

   fclose (fOut);
   snprintf (toRemove, sizeof (toRemove),"%s/%s", gribDir, root);
   removeAllTmpFilesWithPrefix (toRemove);
   if (stat (finalFile, &st) == 0)
      printf ("✅ Concatenation completed: %s, size: %ld\n", finalFile, st.st_size);
   else 
      printf ("In concatenateGrib, Error: no finalFile: %s\n", finalFile);
}

/*! Process NOAA GRIB downloads with maxStep limit */
static int fetchNoaa (const char *gribDir, int maxStep, double topLat, double leftLon, double bottomLat, double rightLon,
                      char *outFileName, size_t fileNameLen, char *message, size_t maxLen) {
   char yyyy [5], mm [3], dd [3], hh [3], tmpPrefix [MAX_SIZE_LINE];
   int lastStep = -1;
   getRunDatetime (NOAA, NOAA_DELAY, yyyy, mm, dd, hh);
   maxStep = MIN (maxStep, MAX_STEP_NOAA);
   printf ("📅 NOAA Run selected: %s-%s-%s %sZ (Max Step: %d)\n", yyyy, mm, dd, hh, maxStep);

   // Remove temporary files left by previous executions
   snprintf (tmpPrefix, sizeof (tmpPrefix), "%s/%s", gribDir, NOAA_ROOT);
   removeAllTmpFilesWithPrefix (tmpPrefix);

   for (int step = 0; step <= maxStep; step += (step >= 120 ? 3 : 1)) {
      char fileUrl [1024], outputFile [MAX_SIZE_LINE], reducedFile [MAX_SIZE_LINE];

      snprintf (fileUrl, sizeof (fileUrl),
                "%s?file=gfs.t%sz.pgrb2.0p25.f%03d&dir=/gfs.%s%s%s/%s/atmos"
                "&subregion=&toplat=%.2f&leftlon=%.2f&rightlon=%.2f&bottomlat=%.2f"
                "&var_GUST=on&var_UGRD=on&var_VGRD=on"
                "&lev_10_m_above_ground=on&lev_surface=on&lev_mean_sea_level=on",
                NOAA_BASE_URL, hh, step, yyyy, mm, dd, hh, topLat, leftLon, rightLon, bottomLat);

      snprintf (outputFile, sizeof (outputFile), "%s/%s_%03d.tmp", gribDir, NOAA_ROOT, step);

      snprintf (reducedFile, sizeof (reducedFile), "%s/%s_reduced_%03d.tmp", gribDir, NOAA_ROOT, step);


      if (!downloadFile (fileUrl, outputFile)) {
         fprintf (stderr, "⚠️ NOAA: download failed at step %d\n", step);
         remove (outputFile);
         break;
      }
      // Check downloaded file
      //
      if (!fileExists (outputFile)) {
         fprintf (stderr, "❌ NOAA: downloaded file missing or empty: %s\n", outputFile);
         remove (outputFile);
         break;
      }
      // Rename downloaded file to reduced file
      if (rename (outputFile, reducedFile) != 0) {
         perror ("❌ NOAA: rename failed");
         remove (outputFile);
         break;
      }
      lastStep = step;
      if (verbose) printf ("✅ NOAA step %d h\n", step);
   }

   // No valid GRIB: do not create an empty file
   if (lastStep < 0) {
      fprintf (stderr, "❌ NOAA: no valid GRIB downloaded\n");
      removeAllTmpFilesWithPrefix (tmpPrefix);
      return 0;
   }
   printf ("📦 NOAA: concatenating GRIB up to %d h\n", lastStep);
   concatenateGrib (gribDir, NOAA_ROOT, "GFS", yyyy, mm, dd, hh, lastStep, outFileName, fileNameLen);
   snprintf (message, maxLen, "%s-%s-%s %sZ (Max Step: %d)", yyyy, mm, dd, hh, maxStep);
   return lastStep;
}

/*! Process ECMWF GRIB downloads with maxStep limit */
static int fetchEcmwf (const char *gribDir, int maxStep, double topLat, double leftLon, double bottomLat, double rightLon, 
                      char *outFileName, size_t fileNameLen, char *message, size_t maxLen) {
   char yyyy [5], mm [3], dd [3], hh [3];
   char tmpPrefix [MAX_SIZE_LINE];
   int lastStep = -1;
   getRunDatetime (ECMWF, ECMWF_DELAY, yyyy, mm, dd, hh);
   maxStep = MIN (maxStep, MAX_STEP_ECMWF);
   printf ("📅 ECMWF Run selected: %s-%s-%s %sZ (Max Step: %d)\n", yyyy, mm, dd, hh, maxStep);

   // Remove temporary files left by previous executions
   snprintf (tmpPrefix, sizeof (tmpPrefix), "%s/%s", gribDir, ECMWF_ROOT);
   removeAllTmpFilesWithPrefix (tmpPrefix);

   for (int step = 0; step <= maxStep; step += (step >= 144 ? 6 : 3)) {
      char fileUrl [1024], outputFile [MAX_SIZE_LINE], reducedFile [MAX_SIZE_LINE];

      snprintf (fileUrl, sizeof (fileUrl),
                "%s/%s%s%s/%sz/ifs/0p25/oper/%s%s%s%s0000-%dh-oper-fc.grib2",
                ECMWF_BASE_URL, yyyy, mm, dd, hh, yyyy, mm, dd, hh, step);

      snprintf (outputFile, sizeof (outputFile), "%s/%s_%03d.tmp", gribDir, ECMWF_ROOT, step);
      snprintf (reducedFile, sizeof (reducedFile), "%s/%s_reduced_%03d.tmp", gribDir, ECMWF_ROOT, step);

      if (!downloadFile (fileUrl, outputFile)) {
         fprintf (stderr, "⚠️ ECMWF: download failed at step %d\n", step);
         break;
      }

      if (!reduce (gribDir, outputFile, SHORTNAMES, topLat, leftLon, bottomLat, rightLon, reducedFile)) {
         fprintf (stderr, "❌ ECMWF: reduction failed at step %d\n", step);
         break;
      }

      if (!fileExists (reducedFile)) {
         fprintf (stderr, "❌ ECMWF: reduced file missing or empty: %s\n", reducedFile);
         break;
      }

      lastStep = step;

      if (verbose) printf ("✅ ECMWF step %d h\n", step);
   }

   if (lastStep < 0) {
      fprintf (stderr, "❌ ECMWF: no valid GRIB downloaded\n");
      removeAllTmpFilesWithPrefix (tmpPrefix);
      return 0;
   }

   printf ("📦 ECMWF: concatenating GRIB up to %d h\n", lastStep);
   concatenateGrib (gribDir, ECMWF_ROOT, "ECMWF", yyyy, mm, dd, hh, lastStep, outFileName, fileNameLen);
   snprintf (message, maxLen, "%s-%s-%s %sZ (Max Step: %d)", yyyy, mm, dd, hh, maxStep);
   return lastStep;
}

/*! Process ARPEGE GRIB downloads with maxStep limit */
static int fetchArpege (const char *gribDir, int maxStep, double topLat, double leftLon, double bottomLat, double rightLon, 
                        char *outFileName, size_t fileNameLen, char *message, size_t maxLen) {
   char yyyy [5], mm [3], dd [3], hh [3];
   char tmpPrefix [MAX_SIZE_LINE];

   const int arpegeStepMin [] = {0, 25, 49, 73};
   const int arpegeStepMax [] = {24, 48, 72, 102};

   const int maxI = (maxStep >= 73) ? 4 :
                    (maxStep >= 49) ? 3 :
                    (maxStep >= 25) ? 2 : 1;

   const int resolution = 25; // 0.25 degree
   int lastStep = -1;
   getRunDatetime (ARPEGE, METEO_FRANCE_DELAY, yyyy, mm, dd, hh);
   printf ("📅 ARPEGE Run selected: %s-%s-%s %sZ (Max Step: %d)\n", yyyy, mm, dd, hh, arpegeStepMax [maxI - 1]);

   // Remove temporary files left by previous executions
   snprintf (tmpPrefix, sizeof (tmpPrefix), "%s/%s", gribDir, METEO_FRANCE_ROOT);
   removeAllTmpFilesWithPrefix (tmpPrefix);

   for (int i = 0; i < maxI; i++) {
      char fileName [512], fileUrl [1024], outputFile [MAX_SIZE_LINE], reducedFile [MAX_SIZE_LINE];

      const int stepMin = arpegeStepMin [i];
      const int stepMax = arpegeStepMax [i];

      snprintf (fileName, sizeof (fileName), "arpege__%03d__SP1__%03dH%03dH__%s-%s-%sT%s:00:00Z.grib2", resolution, stepMin, stepMax, yyyy, mm, dd, hh);
      snprintf (fileUrl, sizeof (fileUrl), "%s%s-%s-%sT%s:00:00Z/arpege/%03d/SP1/%s", METEO_FRANCE_BASE_URL, yyyy, mm, dd, hh, resolution, fileName);
      snprintf (outputFile, sizeof (outputFile), "%s/%s_%03d.tmp", gribDir, METEO_FRANCE_ROOT, i);
      snprintf (reducedFile, sizeof (reducedFile), "%s/%s_reduced_%03d.tmp", gribDir, METEO_FRANCE_ROOT, i);

      if (!downloadFile (fileUrl, outputFile)) {
         fprintf (stderr, "⚠️ ARPEGE: download failed for block %d (%d-%d h)\n", i, stepMin, stepMax);
         break;
      }

      if (!reduce (gribDir, outputFile, SHORTNAMES, topLat, leftLon, bottomLat, rightLon, reducedFile)) {
         fprintf (stderr, "❌ ARPEGE: reduction failed for block %d (%d-%d h)\n", i, stepMin, stepMax);
         break;
      }

      if (!fileExists (reducedFile)) {
         fprintf (stderr, "❌ ARPEGE: reduced file missing or empty: %s\n", reducedFile);
         break;
      }

      lastStep = stepMax;

      if (verbose) printf ("✅ ARPEGE block %d: %d-%d h\n", i, stepMin, stepMax);
   }

   if (lastStep < 0) {
      fprintf (stderr, "❌ ARPEGE: no valid GRIB downloaded\n");
      removeAllTmpFilesWithPrefix (tmpPrefix);
      return 0;
   }

   printf ("📦 ARPEGE: concatenating GRIB up to %d h\n", lastStep);
   concatenateGrib (gribDir, METEO_FRANCE_ROOT, "ARPEGE", yyyy, mm, dd, hh, lastStep, outFileName, fileNameLen);
   snprintf (message, maxLen, "%s-%s-%s %sZ (Max Step: %d)", yyyy, mm, dd, hh, maxStep);
   return lastStep;
}


/*! Process AROME GRIB downloads with maxStep limit */
static int fetchArome (const char* gribDir, int maxStep, double topLat, double leftLon, double bottomLat, double rightLon, 
                       char *outFileName, size_t fileNameLen, char *message, size_t maxLen) {
   char yyyy [5], mm [3], dd [3], hh [3];
   char tmpPrefix [MAX_SIZE_LINE];
   const int resolution = 1; // 0.1 degree
   int lastStep = -1;

   getRunDatetime (AROME, METEO_FRANCE_DELAY, yyyy, mm, dd, hh);
   maxStep = MIN (maxStep, MAX_STEP_AROME);
   printf ("📅 AROME Run selected: %s-%s-%s %sZ (Max Step: %d)\n", yyyy, mm, dd, hh, maxStep);

   // Remove temporary files left by previous executions
   snprintf (tmpPrefix, sizeof (tmpPrefix), "%s/%s", gribDir, METEO_FRANCE_ROOT);
   removeAllTmpFilesWithPrefix (tmpPrefix);

   for (int step = 0; step <= maxStep; step++) {
      char fileUrl [1024], outputFile [MAX_SIZE_LINE], reducedFile [MAX_SIZE_LINE];
      snprintf (fileUrl, sizeof (fileUrl),
                "%s%s-%s-%sT%s:00:00Z/arome/%03d/HP1/arome__%03d__HP1__%02dH__%s-%s-%sT%s:00:00Z.grib2",
                METEO_FRANCE_BASE_URL, yyyy, mm, dd, hh,
                resolution, resolution, step, yyyy, mm, dd, hh);

      snprintf (outputFile, sizeof (outputFile), "%s/%s_%03d.tmp", gribDir, METEO_FRANCE_ROOT, step);
      snprintf (reducedFile, sizeof (reducedFile), "%s/%s_reduced_%03d.tmp", gribDir, METEO_FRANCE_ROOT, step);

      if (!downloadFile (fileUrl, outputFile)) {
         fprintf (stderr, "⚠️ AROME: download failed at step %d\n", step);
         break;
      }

      if (!reduce (gribDir, outputFile, SHORTNAMES, topLat, leftLon, bottomLat, rightLon, reducedFile)) {
         fprintf (stderr, "❌ AROME: reduction failed at step %d\n", step);
         break;
      }

      if (!fileExists (reducedFile)) {
         fprintf (stderr, "❌ AROME: reduced file missing or empty: %s\n", reducedFile);
         break;
      }
      lastStep = step;
   }

   if (lastStep < 0) {
      fprintf (stderr, "❌ AROME: no valid GRIB downloaded\n");
      removeAllTmpFilesWithPrefix (tmpPrefix);
      return 0;
   }
   printf ("📦 AROME: concatenating GRIB up to %d h\n", lastStep);
   concatenateGrib (gribDir, METEO_FRANCE_ROOT, "AROME", yyyy, mm, dd, hh, lastStep, outFileName, fileNameLen);
   snprintf (message, maxLen, "%s-%s-%s %sZ (Max Step: %d)", yyyy, mm, dd, hh, maxStep);
   return lastStep;}


/*! download Grib files */
int gribget (const char *gribDir, const char *model, int maxStep, double topLat, double leftLon, double bottomLat, double rightLon,
             char *fileName, size_t fileNameLen, char *message, size_t maxLen) {

   if (strcmp (model, "GFS") == 0)         return fetchNoaa (gribDir, maxStep, topLat, leftLon, bottomLat, rightLon, fileName, fileNameLen, message, maxLen);
   else if (strcmp (model, "ECMWF") == 0)  return fetchEcmwf (gribDir, maxStep, topLat, leftLon, bottomLat, rightLon, fileName, fileNameLen, message, maxLen);
   else if (strcmp (model, "ARPEGE") == 0) return fetchArpege (gribDir, maxStep, topLat, leftLon, bottomLat, rightLon, fileName, fileNameLen, message, maxLen);
   else if (strcmp (model, "AROME") == 0)  return fetchArome (gribDir, maxStep, topLat, leftLon, bottomLat, rightLon, fileName, fileNameLen, message, maxLen);
   else return 0;
}

