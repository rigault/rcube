/*! 
   Download grib files from ECMWF or NOAA, METEO FRANCE, METEO CONDULT
   see synopsys : <dir> mode> [<maxStep> <topLat> <leftLon> <bottomLat> <rightLon>]
   only <mode> for METEO CONSULT (mode 5xy and 6xy)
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

#include "../csources/r3types.h"
#include "../csources/glibwrapper.h"
#include "../csources/gribget.h"
#include "../csources/r3types.h"
#include "../csources/r3util.h"

#define SYNOPSYS "<dir> <mode> [<maxStep> <topLat> <leftLon> <bottomLat> <rightLon>]\n\
dir: directory that will host grib file. Ex: /../../grib\n\
mode: 1 NOAA, 2 ECMWF, 3 ARPEGE, 4 AROME\n\
for METEO CONSULT WIND: mode = 50y with no other parameter,\n\
for METEO CONSULT CURRENT: mode = 60y with no other parameter.\n\
Example: ./r3getgrib grib 1 96 60 -20 10 1 # NOAA request up to 96 hours, and specified region\n\
Example: ./r3getgrib grib 1                # NOAA request with default values\n\
Example: ./r3getgrib grib 502              # METEO CONSULT Request for Wind Centre_Atlantique"

#define MAX_STEP                    384   
#define MAX_SIZE_DIR                128

// NOAA parameters
#define NOAA_DELAY                  4 // hours
#define NOAA_BASE_URL               "https://nomads.ncep.noaa.gov/cgi-bin/filter_gfs_0p25.pl"
#define MAX_STEP_NOAA               384 // 16 days

// METEO CONSULT parameters
#define N_METEO_CONSULT_WIND_URL    6
#define N_METEO_CONSULT_CURRENT_URL 6
#define METEO_CONSULT_WIND_DELAY    4  // nb hours after time run to get new grib
#define METEO_CONSULT_CURRENT_DELAY 4
#define METEO_CONSULT_ROOT_GRIB_URL "https://static1.mclcm.net/mc2020/int/cartes/marine/grib/"
#define MAX_N_TRY                   3  // max try for Meteoconsult download

enum {NOAA = 1, ECMWF = 2, ARPEGE = 3, AROME = 4, METEO_CONSULT_WIND = 5, METEO_CONSULT_CURRENT = 6};

const char *METEO_CONSULT_WIND_URL [N_METEO_CONSULT_WIND_URL * 2] = {
   "AtlN",   "%sMETEOCONSULT%02dZ_VENT_%02d%02d_Nord_Atlantique.grb",
   "AtlC",  "%sMETEOCONSULT%02dZ_VENT_%02d%02d_Centre_Atlantique.grb",
   "Anti",   "%sMETEOCONSULT%02dZ_VENT_%02d%02d_Antilles.grb",
   "Euro",     "%sMETEOCONSULT%02dZ_VENT_%02d%02d_Europe.grb",
   "Manc",     "%sMETEOCONSULT%02dZ_VENT_%02d%02d_Manche.grb",
   "Gasc",    "%sMETEOCONSULT%02dZ_VENT_%02d%02d_Gascogne.grb"
};

const char *METEO_CONSULT_CURRENT_URL [N_METEO_CONSULT_CURRENT_URL * 2] = {
   "AtlN",    "%sMETEOCONSULT%02dZ_COURANT_%02d%02d_Nord_Atlantique.grb",
   "AtlC",   "%sMETEOCONSULT%02dZ_COURANT_%02d%02d_Centre_Atlantique.grb",
   "Anti",    "%sMETEOCONSULT%02dZ_COURANT_%02d%02d_Antilles.grb",
   "Euro",      "%sMETEOCONSULT%02dZ_COURANT_%02d%02d_Europe.grb",
   "Manc",      "%sMETEOCONSULT%02dZ_COURANT_%02d%02d_Manche.grb",
   "Gasc",    "%sMETEOCONSULT%02dZ_COURANT_%02d%02d_Gascogne.grb"
};

char gribDir [MAX_SIZE_DIR];
char outFileName [MAX_SIZE_LINE];
char message [MAX_SIZE_TEXT];

/*! Equivalent to GLIB g_mkdir_with_parents.
   or bash  mkdir -p */
static int mkdir_p(const char *path, mode_t mode) {
   if (!path || !*path) { errno = EINVAL; return -1; }

   char *tmp = strdup(path);
   if (!tmp) { errno = ENOMEM; return -1; }

   // delete filals //
   size_t len = strlen(tmp);
   while (len > 1 && tmp[len - 1] == '/') {
      tmp[--len] = '\0';
   }

   // create every level
   for (char *p = tmp + 1; *p; ++p) {
      if (*p == '/') {
         *p = '\0';
         if (mkdir(tmp, mode) != 0) {
            if (errno != EEXIST) { free(tmp); return -1; }
            struct stat st;
            if (stat(tmp, &st) != 0 || !S_ISDIR(st.st_mode)) {
               free(tmp); errno = ENOTDIR; return -1;
            }
         }
         *p = '/';
      }
   }

   // create last level
   if (mkdir(tmp, mode) != 0) {
      if (errno != EEXIST) {
         free(tmp);
         return -1;
      }
      struct stat st;
      if (stat(tmp, &st) != 0 || !S_ISDIR(st.st_mode)) {
         free(tmp); errno = ENOTDIR; return -1;
      }
   }

   free(tmp);
   return 0;
}

/* Keep only the two newest NOAA cache cycles.
   Never follow symlinks and never remove unexpected files. */
static bool cleanupNoaaCache(const char *cacheRoot, int keepCycles) {
   DIR *dir = opendir(cacheRoot);
   if (!dir) {
      perror("NOAA auto: cache cleanup opendir");
      return false;
   }

   char (*cycles)[64] = NULL;
   size_t count = 0, capacity = 0;
   bool ok = true;
   struct dirent *entry;

   while ((entry = readdir(dir)) != NULL) {
      char date[9], hour[3], extra;
      /* Strictly accept GFS_YYYYMMDD_HHZ directory names. */
      if (strlen(entry->d_name) != 16 ||
          sscanf(entry->d_name, "GFS_%8[0-9]_%2[0-9]Z%c",
                 date, hour, &extra) != 2 ||
          strlen(date) != 8 || strlen(hour) != 2 ||
          atoi(hour) > 23) continue;

      char full[MAX_SIZE_LINE];
      struct stat st;
      int n = snprintf(full, sizeof(full), "%s/%s", cacheRoot, entry->d_name);
      if (n < 0 || (size_t)n >= sizeof(full) ||
          lstat(full, &st) != 0 || !S_ISDIR(st.st_mode)) continue;

      if (count == capacity) {
         size_t newCapacity = capacity ? capacity * 2 : 8;
         void *tmp = realloc(cycles, newCapacity * sizeof(*cycles));
         if (!tmp) { ok = false; break; }
         cycles = tmp;
         capacity = newCapacity;
      }
      snprintf(cycles[count++], sizeof(*cycles), "%s", entry->d_name);
   }
   closedir(dir);
   if (!ok) { free(cycles); return false; }

   /* ISO-like names sort chronologically in descending order. */
   for (size_t i = 0; i < count; ++i)
      for (size_t j = i + 1; j < count; ++j)
         if (strcmp(cycles[i], cycles[j]) < 0) {
            char tmp[64];
            memcpy(tmp, cycles[i], sizeof(tmp));
            memcpy(cycles[i], cycles[j], sizeof(tmp));
            memcpy(cycles[j], tmp, sizeof(tmp));
         }

   for (size_t i = (size_t)keepCycles; i < count; ++i) {
      char cycleDir[MAX_SIZE_LINE];
      int n = snprintf(cycleDir, sizeof(cycleDir), "%s/%s", cacheRoot, cycles[i]);
      if (n < 0 || (size_t)n >= sizeof(cycleDir)) { ok = false; continue; }

      DIR *old = opendir(cycleDir);
      if (!old) { perror("NOAA auto: cache cleanup cycle"); ok = false; continue; }

      /* Verify every entry before deleting anything. */
      bool safe = true;
      struct dirent *item;
      while ((item = readdir(old)) != NULL) {
         if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, "..")) continue;
         int step = -1;
         char suffix;
         if (!((sscanf(item->d_name, "f%3d.grb%c", &step, &suffix) == 1 &&
                strlen(item->d_name) == 8) ||
               (sscanf(item->d_name, "f%3d.grb.part%c", &step, &suffix) == 1 &&
                strlen(item->d_name) == 13)) ||
             step < 0 || step > MAX_STEP_NOAA) { safe = false; break; }

         char full[MAX_SIZE_LINE];
         struct stat st;
         n = snprintf(full, sizeof(full), "%s/%s", cycleDir, item->d_name);
         if (n < 0 || (size_t)n >= sizeof(full) ||
             lstat(full, &st) != 0 || !S_ISREG(st.st_mode)) { safe = false; break; }
      }
      closedir(old);
      if (!safe) {
         fprintf(stderr, "NOAA auto: skip unsafe cache directory %s\n", cycleDir);
         ok = false;
         continue;
      }

      old = opendir(cycleDir);
      if (!old) { ok = false; continue; }
      while ((item = readdir(old)) != NULL) {
         if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, "..")) continue;
         char full[MAX_SIZE_LINE];
         n = snprintf(full, sizeof(full), "%s/%s", cycleDir, item->d_name);
         if (n < 0 || (size_t)n >= sizeof(full) || unlink(full) != 0) {
            perror("NOAA auto: cache cleanup unlink");
            ok = false;
         }
      }
      closedir(old);
      if (rmdir(cycleDir) == 0)
         printf("NOAA auto: removed old cache %s\n", cycles[i]);
      else { perror("NOAA auto: cache cleanup rmdir"); ok = false; }
   }
   free(cycles);
   return ok;
}

static void cleanupNoaaCacheForGribDir(void) {
   char root[MAX_SIZE_LINE];
   int n = snprintf(root, sizeof(root), "%s/.noaa-auto-cache", gribDir);
   if (n < 0 || (size_t)n >= sizeof(root) || !cleanupNoaaCache(root, 2))
      fprintf(stderr, "NOAA auto: warning: cache cleanup incomplete\n");
}

/* NOAA automatic mode: incrementally publish available forecast steps.
   Return 0 = new GRIB, 2 = no change / not yet available, 1 = local error.
   The hourly forecast steps are cached per run for subsequent attempts. */
static int fetchNoaaAuto(int maxStep, double topLat, double leftLon,
                         double bottomLat, double rightLon) {
   char yyyy[5], mm[3], dd[3], hh[3];
   char runName[64], cacheDir[MAX_SIZE_LINE], finalFile[MAX_SIZE_LINE];
   char stagingFile[MAX_SIZE_LINE], path[MAX_SIZE_LINE], url[2048];
   getRunDatetime(NOAA, NOAA_DELAY, yyyy, mm, dd, hh);
   maxStep = MIN(maxStep, MAX_STEP_NOAA);
   if (maxStep < 0) return 1;

   snprintf(runName, sizeof(runName), "GFS_%s%s%s_%sZ", yyyy, mm, dd, hh);
   if (snprintf(cacheDir, sizeof(cacheDir), "%s/.noaa-auto-cache/%s", gribDir, runName) >= (int)sizeof(cacheDir)) return 1;

   if (mkdir_p(cacheDir, 0755) != 0) {        // create cache directory
      perror("NOAA auto: cache directory");
      return 1;
   }
   if (access(cacheDir, W_OK | X_OK) != 0) {  // check access to directory created
      perror("NOAA auto: cache directory access");
      return 1;
   }

   // Discover the most advanced already published file for this run.
   int publishedStep = -1;
   DIR *dir = opendir(gribDir);
   if (!dir) { perror("NOAA auto: opendir"); return 1; }
   struct dirent *entry;
   while ((entry = readdir(dir)) != NULL) {
      int step = -1;
      char extra;
      char pattern[100];
      snprintf(pattern, sizeof(pattern), "%s_%%3d.grb%%c", runName);
      if (sscanf(entry->d_name, pattern, &step, &extra) == 1 &&
          step >= 0 && step <= maxStep) {
         char candidate[MAX_SIZE_LINE];
         if (snprintf(candidate, sizeof(candidate), "%s/%s", gribDir,
                      entry->d_name) < (int)sizeof(candidate) &&
             fileExists(candidate) && step > publishedStep) publishedStep = step;
      }
   }
   closedir(dir);
   if (publishedStep == maxStep) {
      printf("NOAA auto: complete cycle already present: %s (f%03d)\n", runName, publishedStep);
      cleanupNoaaCacheForGribDir();
      return 2;
   }

   int lastStep = -1;
   for (int step = 0; step <= maxStep; step += (step >= 120 ? 3 : 1)) {
      if (snprintf(path, sizeof(path), "%s/f%03d.grb", cacheDir, step) >= (int)sizeof(path)) return 1;

      if (!fileExists(path)) {          // if fil already in cache, no needto download
         char temp[MAX_SIZE_LINE];
         if (snprintf(temp, sizeof(temp), "%s.part", path) >= (int)sizeof(temp)) return 1;
         snprintf(url, sizeof(url),
                  "%s?file=gfs.t%sz.pgrb2.0p25.f%03d&dir=/gfs.%s%s%s/%s/atmos"
                  "&subregion=&toplat=%.2f&leftlon=%.2f&rightlon=%.2f&bottomlat=%.2f"
                  "&var_GUST=on&var_UGRD=on&var_VGRD=on"
                  "&lev_10_m_above_ground=on&lev_surface=on&lev_mean_sea_level=on",
                  NOAA_BASE_URL, hh, step, yyyy, mm, dd, hh,
                  topLat, leftLon, rightLon, bottomLat);
         if (!downloadFile(url, temp) || !fileExists(temp)) {
            remove(temp);
            printf("NOAA auto: last available step f%03d; f%03d unavailable\n", lastStep, step);
            break;
         }
         if (rename(temp, path) != 0) {
            perror("NOAA auto: cache rename");
            remove(temp);
            return 1;
         }
      }
      lastStep = step;
   }
   if (lastStep <= publishedStep) {
      printf("NOAA auto: no new forecast step for %s (published f%03d)\n", runName, publishedStep);
      cleanupNoaaCacheForGribDir();
      return 2;
   }

   if (snprintf(finalFile, sizeof(finalFile), "%s/%s_%03d.grb",  gribDir, runName, lastStep) >= (int)sizeof(finalFile)) return 1;

   if (snprintf(stagingFile, sizeof(stagingFile), "%s.part", finalFile) >= (int)sizeof(stagingFile)) return 1;
   FILE *out = fopen(stagingFile, "wb");
   if (!out) { perror("NOAA auto: staging fopen"); return 1; }
   int error = 0;
   for (int step = 0; step <= lastStep; step += (step >= 120 ? 3 : 1)) {
      char input[MAX_SIZE_LINE];
      if (snprintf(input, sizeof(input), "%s/f%03d.grb", cacheDir, step) >= (int)sizeof(input)) { error = 1; break; }

      FILE *in = fopen(input, "rb");
      if (!in) { perror("NOAA auto: cache fopen"); error = 1; break; }
      char buffer[65536];
      size_t n;
      while ((n = fread(buffer, 1, sizeof(buffer), in)) > 0) {
         if (fwrite(buffer, 1, n, out) != n) { error = 1; break; }
      }
      if (ferror(in)) error = 1;
      if (fclose(in) != 0) error = 1;
      if (error) break;
   }
   if (fclose(out) != 0) error = 1;
   if (error) {
      perror("NOAA auto: assembly failed");
      remove(stagingFile);
      return 1;
   }
   if (rename(stagingFile, finalFile) != 0) {
      perror("NOAA auto: publish rename");
      remove(stagingFile);
      return 1;
   }
   /* Remove obsolete partial versions of this SAME run only. */
   if (publishedStep >= 0 && publishedStep != lastStep) {
      char oldFile[MAX_SIZE_LINE];
      if (snprintf(oldFile, sizeof(oldFile), "%s/%s_%03d.grb",
                   gribDir, runName, publishedStep) < (int)sizeof(oldFile))
         remove(oldFile);
   }
   printf("NOAA auto: published %s (f%03d)\n", finalFile, lastStep);
   cleanupNoaaCacheForGribDir();
   return 0;
}

/*! Uncompress Grib file received from METOCONSULT to Template 5.0 */
static bool uncompress (const char *in, const char *out) {
   char command [MAX_SIZE_LINE * 4];
   snprintf (command, sizeof (command), "wgrib2 %s -set_scaling same same -set_grib_type simple -grib_out %s >/dev/null", in, out);
   return (system (command) == 0);
}

/*! Process METEOCONSULT Wind grib download */
static void fetchMeteoConsult (int type, int region) {
   char yyyy [5], mm [3], dd [3], hh [3], url [1024] = "";
   char fileName [MAX_SIZE_LINE];
   char uncompressedFile [MAX_SIZE_LINE];

   int nTry = 0;
   int delay = (type == METEO_CONSULT_WIND) ? METEO_CONSULT_WIND_DELAY : METEO_CONSULT_CURRENT_DELAY;
   do {
      getRunDatetime (type, delay, yyyy, mm, dd, hh);
      int mmInt = atoi (mm);
      int ddInt = atoi (dd);      
      int hhInt = atoi (hh);
      printf ("📅 MC Run selected: %s-%s-%s %sZ Try: %d\n", yyyy, mm, dd, hh, nTry);

      if (type == METEO_CONSULT_WIND)
         snprintf (url, sizeof (url), METEO_CONSULT_WIND_URL [region *2 + 1], METEO_CONSULT_ROOT_GRIB_URL, hhInt, mmInt, ddInt);
      else
         snprintf (url, sizeof (url), METEO_CONSULT_CURRENT_URL [region *2 + 1], METEO_CONSULT_ROOT_GRIB_URL, hhInt, mmInt, ddInt);
      printf ("url: %s\n", url);
      
      char *baseName= g_path_get_basename (url);
      snprintf (fileName, sizeof(fileName), "%s/%s", gribDir, baseName);

      snprintf (uncompressedFile, sizeof(uncompressedFile), "%s/UCMC_%s%s%s_%sZ_%s.grb", 
         gribDir, yyyy, mm, dd, hh, METEO_CONSULT_WIND_URL [region *2]);

      free (baseName);

      if (downloadFile (url, fileName)) break; // success
      else {
         printf ("In fetchMeteoConsult Try Failed : %s\n", url); 
         delay += 6; // try another time with 6 hour older run
         nTry += 1;
      }
   } while (nTry < MAX_N_TRY);

   if (nTry >=  MAX_N_TRY)
      fprintf (stderr, "⚠️ Download failed after: %d try. Check subscription...\n", nTry);
   else  {// creation of uncompressed file
      if (!uncompress(fileName, uncompressedFile)) {
        fprintf(stderr, "⚠️ Uncompress failed for: %s\n", fileName);
      }
      printf ("fileName Uncompressed: %s\n", uncompressedFile);
      remove (fileName);
   }
}

int main (int argc, char *argv[]) {
   double topLat = 60.0, leftLon = -80.0, bottomLat = -20.0, rightLon = 10.0; // default values
   int maxStep = MAX_STEP;
   double start = monotonic ();
   int ret = EXIT_SUCCESS;

   bool noaaAuto = (argc == 9 && strcmp(argv[8], "--auto") == 0);
   if (argc != 8 && argc != 3 && argc != 4 && !noaaAuto) {
      fprintf (stderr, "Usage: %s %s\n", argv[0], SYNOPSYS);
      return EXIT_FAILURE;
   }
   strlcpy (gribDir, argv [1], sizeof (gribDir)); // Store  grib dir in global variable

   int mode = atoi (argv[2]);

   if (noaaAuto && atoi(argv[2]) != NOAA) {
      fprintf(stderr, "--auto is supported only for NOAA (mode 1)\n");
      return EXIT_FAILURE;
   }
   if (argc == 4) maxStep = atoi (argv[3]);

   if (argc != 3 && argc != 4 && mode > 0 && mode < 5) {
      maxStep = atoi (argv[3]);
      topLat = atof (argv[4]);
      leftLon = atof (argv[5]);
      bottomLat = atof (argv[6]);
      rightLon = atof (argv[7]);
   }

   if (mkdir_p (gribDir, 0755) != 0) {
      fprintf (stderr, "mkdir_p(%s) failed: %s\n", gribDir, strerror(errno));
   }

   switch (mode) {
   case 1:
      if (noaaAuto) ret = fetchNoaaAuto(maxStep, topLat, leftLon, bottomLat, rightLon);
      else {
        fetchNoaa (gribDir, maxStep, topLat, leftLon, bottomLat, rightLon, outFileName, sizeof outFileName, message, sizeof message);
        printf ("outFileName: %s\n", outFileName);
        printf ("Message: %s\n", message);
      }
      break;
   case 2:
      fetchEcmwf (gribDir, maxStep, topLat, leftLon, bottomLat, rightLon, outFileName, sizeof outFileName, message, sizeof message);
      printf ("outFileName: %s\n", outFileName);
      printf ("Message: %s\n", message);
      break;
   case 3:
      fetchArpege (gribDir, maxStep, topLat, leftLon, bottomLat, rightLon, outFileName, sizeof outFileName, message, sizeof message);
      printf ("outFileName: %s\n", outFileName);
      printf ("Message: %s\n", message);
      break;
   case 4:
      fetchArome (gribDir, maxStep, topLat, leftLon, bottomLat, rightLon, outFileName, sizeof outFileName, message, sizeof message);
      printf ("outFileName: %s\n", outFileName);
      printf ("Message: %s\n", message);
      break;
    case 500: case 501: case 502: case 503: case 504: case 505:
      fetchMeteoConsult (METEO_CONSULT_WIND, mode % 100);
      break;
   case 600: case 601: case 602: case 603: case 604: case 605:
      fetchMeteoConsult (METEO_CONSULT_CURRENT, mode % 100);
      break;
   default:
      fprintf (stderr, "Invalid mode: Use 1 for NOAA, 2 for ECMWF, 3 for ARPEGE, 4 for AROME, 5xy or 6xy for METEO_CONSULT.\n");
      return EXIT_FAILURE;
   }  
   double elapsed = monotonic () - start; 
   printf ("✅ Processing completed in: %.2lf seconds.\n\n", elapsed);
   return ret;
}

