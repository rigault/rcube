/*! compilation: gcc -c r3util.c */
#include <float.h>   
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <limits.h>
#include <time.h>
#include <math.h>
#include "glibwrapper.h"
#include "r3types.h"
#include "grib.h"
#include "inline.h"

#define MAX_N_SHIP_TYPE 4       // for Virtual Regatta Stamina calculation
/*i! For virtual regatta Stamina calculation */
/* DO NOT diffeentiate tack or gybe. Same treatment */
struct {
   char name [MAX_SIZE_NAME];
   double cShip;  
   double tMin [3]; // tack, gybe, sail change
   double tMax [3];
} shipParam [MAX_N_SHIP_TYPE] = {
   {"Normal", 1.0, {300, 300, 336}, {660, 660, 480}},    
   {"Imoca", 1.2, {300, 300, 420}, {660, 660, 600}},  
   {"Ultim", 1.5, {300, 300, 420}, {660, 660, 600}}, 
   {"Unknown", 2.0, {300, 300, 420}, {660, 660, 600}}
};

/*! forbid ones is a set of polygons */
MyPolygon forbidZones [MAX_N_FORBID_ZONE];

/*! dictionnary of meteo services */
const struct MeteoElmt meteoTab [N_METEO_ADMIN] = {{7, "Weather service US"}, {78, "DWD Germany"}, {85, "Meteo France"}, {98,"ECMWF European"}};

/*! sail attributes */
const size_t sailNameSize = 7;
const char *sailName [] = {"C0", "HG", "Jib", "LG", "LJ", "Spi", "SS"}; // for sail polars

/*! list of wayPoint */
WayPointList wayPoints;

/*! polar matrix description */
PolMat polMat;

/*! polar matrix for sails */
PolMat sailPolMat;

/*! polar matrix for waves */
PolMat wavePolMat;

/*! parameter */
Par par;

/*! table describing if sea or earth */
SeaMask *tIsSea = NULL; 

/*! geographic zone covered by grib file */
Zone zone;                             // wind
Zone currentZone;                      // current
Zone zoneVRold;                        // previous wind (for Virtual Regatta)

/*! return seconds with decimals */
double monotonic (void) {
   struct timespec ts;
   clock_gettime(CLOCK_MONOTONIC, &ts);
   return (double) ts.tv_sec + (double) ts.tv_nsec * 1e-9;
}

/*! Check if a file exists and is non-empty and is a file not a directory */
bool fileExists (const char *filename) {
   struct stat buffer;
   return ((stat (filename, &buffer) == 0) && (buffer.st_size > 0));
}

/* Size of file */
size_t getFileSize (const char *filename) {
    struct stat st;
    if (stat(filename, &st) == 0) {
        return st.st_size; // Taille en octets
    }
    return 0; // Error
}

/*! wipe all spaces within str */
void wipeSpace(char *str) {
   if (!str) return;
   char *src = str, *dst = str;
   while (*src) {
      if (!isspace((unsigned char)*src)) *dst++ = *src;
      src++;
   }
   *dst = '\0';
}

/*! replace multiple spaces by just one */
void normalizeSpaces(char *s) {
   char *src = s;
   char *dst = s;
   bool inSpace = false;
   while (*src) {
      if (*src == ' ') {
         if (!inSpace) {
            *dst++ = ' ';
            inSpace = true;
         }
      } else {
         *dst++ = *src;
         inSpace = false;
      }
      src++;
   }
   *dst = '\0';
}

/*! formatted float print with simplified 0 */
void printFloat(char *buf, size_t len, double v) {
   const double epsilon = 0.00005;  // half 10⁻⁴ → consistent with %.4f 
   if (fabs(v) < epsilon) strlcpy(buf, "0", len);
   else snprintf(buf, len, "%.4f", v);
}

/*! Return the name of the sail */
const char *fSailName (int val) {
   return (val > 0 && val <= (int) polMat.nSail) ? polMat.tSail[val - 1].name : "--";
}

/*! replace former suffix (after last dot) by suffix 
   example : "pol/bibi.toto.csv" with suffix "sailpol" will give: "pol/bibi.toto.sailpol" */
char *newFileNameSuffix (const char *fileName, const char *suffix, char *newFileName, size_t maxLen) {
   const char *lastDot = strrchr(fileName, '.'); // find last point position
   const size_t baseLen = (lastDot == NULL) ? strlen (fileName) : (size_t) (lastDot - fileName); // lenght of base

   // check resulting lenght is in maxLen
   if (baseLen + strlen (suffix) + 1 >= maxLen) { // for the  '.'
      return NULL; // not enough space
   }
   strlcpy (newFileName, fileName, baseLen + 1);
   strlcat (newFileName, ".", maxLen);
   strlcat (newFileName, suffix, maxLen);
   return newFileName;
}

/*! true if name terminates with slash */
bool hasSlash(const char *name) {
   if (!name || !*name) return false;
   const size_t len = strlen(name);         
   return name[len - 1] == '/';
}

/*! select most recent file in "directory" that contains "pattern0" and "pattern1" in name 
  return true if found with name of selected file */
bool mostRecentFile (const char *directory, const char *pattern0, const char *pattern1, char *name, size_t maxLen) {
   DIR *dir = opendir (directory);
   if (dir == NULL) {
      fprintf (stderr, "In mostRecentFile, Error opening: %s\n", directory);
      return false;
   }
   struct dirent *entry;
   struct stat statbuf;
   time_t latestTime = 0;
   char filepath [MAX_SIZE_DIR_NAME + MAX_SIZE_FILE_NAME];

   while ((entry = readdir(dir)) != NULL) {
      snprintf (filepath, sizeof (filepath), "%s%s%s", directory, hasSlash(directory) ? "" : "/", entry->d_name);
      if ((strstr (entry->d_name, pattern0) != NULL) 
         && (strstr (entry->d_name, pattern1) != NULL)
         && (stat(filepath, &statbuf) == 0) 
         && (S_ISREG(statbuf.st_mode) 
         && (statbuf.st_size > 0)  // select file only if not empty
         && statbuf.st_mtime > latestTime)) {

         latestTime = statbuf.st_mtime;
         if (strlen (entry->d_name) < maxLen)
            snprintf (name, maxLen, "%s/%s", directory, entry->d_name);
         else {
            fprintf (stderr, "In mostRecentFile, Error File name:%s size is: %zu and exceed Max Size: %zu\n", \
               entry->d_name, strlen (entry->d_name), maxLen);
            break;
         }
      }
   }
   closedir(dir);
   return (latestTime > 0);
}

/*! Decode MODEL_YYYYMMDD_HHZ_NNN.grb[2] (forecast horizon in hours). */
static bool decodeModelGribName (const char *name, const char *model, time_t *cycle, time_t *end) {
   const size_t modelLen = strlen (model);
   if (modelLen == 0 || strncmp (name, model, modelLen) != 0 || name[modelLen] != '_') return false;
   const char *date = name + modelLen + 1;
   if (strlen (date) < 18 || strspn (date, "0123456789") != 8 || date[8] != '_' ||
       strspn (date + 9, "0123456789") != 2 || date[11] != 'Z' || date[12] != '_') return false;
   const size_t nDigits = strspn (date + 13, "0123456789");
   if (nDigits == 0 || nDigits > 4) return false;
   const char *suffix = date + 13 + nDigits;
   if (strcmp (suffix, ".grb") != 0 && strcmp (suffix, ".grb2") != 0) return false;

   int year, month, day, hour, horizon;
   if (sscanf (date, "%4d%2d%2d_%2dZ_%4d", &year, &month, &day, &hour, &horizon) != 5 ||
       year < 2000 || month < 1 || month > 12 || day < 1 || day > 31 || hour > 23) return false;
   struct tm utc = {.tm_year = year - 1900, .tm_mon = month - 1, .tm_mday = day, .tm_hour = hour};
   *cycle = timegm (&utc);
   if (*cycle == (time_t) -1 || utc.tm_year != year - 1900 || utc.tm_mon != month - 1 ||
       utc.tm_mday != day || utc.tm_hour != hour) return false;
   *end = *cycle + (time_t) horizon * 3600;
   return true;
}

/*! Select a model GRIB. Most recent preserves the existing mtime-based selection.
 * Most complete compares absolute forecast ends; ties favor the newest cycle.
 * Only recognized filenames, regular non-empty files and paths fitting the output are eligible.
 */
bool selectModelGrib (const char *directory, const char *model, bool mostComplete, char *name, size_t maxLen) {
   if (!directory || !model || !*model || !name || maxLen == 0) return false;
   if (!mostComplete) return mostRecentFile (directory, ".gr", model, name, maxLen);
   name[0] = '\0';
   DIR *dir = opendir (directory);
   if (dir == NULL) {
      fprintf (stderr, "In selectModelGrib, Error opening: %s\n", directory);
      return false;
   }
   struct dirent *entry;
   struct stat st;
   char filepath [MAX_SIZE_DIR_NAME + MAX_SIZE_FILE_NAME];
   time_t bestEnd = 0, bestCycle = 0, bestMtime = 0;
   bool found = false;
   while ((entry = readdir (dir)) != NULL) {
      time_t cycle, end;
      if (!decodeModelGribName (entry->d_name, model, &cycle, &end)) continue;
      const int len = snprintf (filepath, sizeof filepath, "%s%s%s", directory,
                                hasSlash (directory) ? "" : "/", entry->d_name);
      if (len < 0 || (size_t) len >= sizeof filepath || (size_t) len >= maxLen ||
          lstat (filepath, &st) != 0 || !S_ISREG (st.st_mode) || st.st_size <= 0) continue;
      if (!found || end > bestEnd || (end == bestEnd && (cycle > bestCycle ||
          (cycle == bestCycle && (st.st_mtime > bestMtime ||
           (st.st_mtime == bestMtime && strcmp (filepath, name) > 0)))))) {
         strcpy (name, filepath);  // length checked above
         bestEnd = end;
         bestCycle = cycle;
         bestMtime = st.st_mtime;
         found = true;
      }
   }
   closedir (dir);
   return found;
}

/*! true if name contains a number */
bool isNumber (const char *name) {
   return (name != NULL) && (strpbrk (name, "0123456789") != NULL);
}

/*! translate str in double for latitude longitude */
double getCoord (const char *str, double minLimit, double maxLimit) {
   if (str == NULL) return 0.0;
   double deg = 0.0, min = 0.0, sec = 0.0;
   bool minFound = false;
   const char *neg = "SsWwOo";            // value returned is negative if south or West
   int sign = (strpbrk (str, neg) == NULL) ? 1 : -1; // -1 if neg found
   const char *pt = NULL;

   // find degrees
   while (*str && (! (isdigit (*str) || (*str == '-') || (*str == '+')))) 
      str++;
   deg  = strtod (str, NULL);
   if (deg < 0) sign = -1;                // force sign if negative value found 
   deg = fabs (deg);
   // find minutes
   if ((strchr (str, '\'') != NULL)) {
      minFound = true;
      if ((pt = strstr (str, "°")) != NULL) pt += 2;// degree ° is UTF8 coded with 2 bytes
      else 
         if ((pt = strpbrk (str, neg)) != NULL) pt += 1;
            
      if (pt != NULL) min = strtod (pt, NULL);
   }
   if (minFound && ((strchr (str, '"') != NULL) || (strstr (str, "″") != NULL))) {  // works both for Ascii and Unicode "
      sec = strtod (strchr (str, '\'') + 1, NULL);
   }
   return CLAMP (sign * (deg + min/60.0 + sec/3600.0), minLimit, maxLimit);
}

/*! Build root name if not already a root name.
 * Combines the working directory with the file name if it is not absolute.
 * Stores the result in `rootName` and ensures it does not exceed `maxLen`.
 *
 * @param fileName  The name of the file (absolute or relative).
 * @param rootName  The buffer to store the resulting root name.
 * @param maxLen    The maximum length of the buffer `rootName`.
 * @return          A pointer to `rootName`, or NULL on error.
 */
/*char *buildRootName (const char *fileName, char *rootName, size_t maxLen) {
   const char *workingDir = par.workingDir[0] != '\0' ? par.workingDir : WORKING_DIR;
   char *fullPath = (g_path_is_absolute (fileName)) ? g_strdup (fileName) : g_build_filename (workingDir, fileName, NULL);
   if (!fullPath) return NULL;
   strlcpy (rootName, fullPath, maxLen);
   g_free (fullPath);
   return rootName;
}
*/
/*! abolute path POSIX : begin with '/' */ 
char *buildRootName(const char *fileName, char *rootName, size_t maxLen) {
   if (!fileName || !rootName || maxLen == 0) return NULL;
   const char *workingDir = (par.workingDir[0] != '\0') ? par.workingDir : WORKING_DIR;
   int n;

   if (fileName [0] == '/') n = snprintf(rootName, maxLen, "%s", fileName);
   else n = snprintf(rootName, maxLen, "%s%s%s", workingDir, hasSlash (workingDir) ? "" : "/", fileName);

   if (n < 0 || (size_t)n >= maxLen) {
      // overflow or writing error
      rootName[0] = '\0';
      return NULL;
   }
   return rootName;
}

/*!
 * Build an absolute file name and ensure that the file
 * belongs to the specified allowed directory.
 * Only existing regular files are accepted.
 */
bool buildSafeRootName (const char *allowedDir, const char *fileName, char *rootName, size_t maxLen) {
   char dirPath [MAX_SIZE_FILE_NAME];
   char filePath [MAX_SIZE_FILE_NAME];
   struct stat st;
   bool ok = false;

   if (!rootName || maxLen == 0) return false;
   rootName [0] = '\0';

   if (!allowedDir || !fileName || !fileName [0]) return false;

   if (!buildRootName (allowedDir, dirPath, sizeof dirPath)) return false;

   if (!buildRootName (fileName, filePath, sizeof filePath)) return false;

   char *realDir = realpath (dirPath, NULL);
   char *realFile = realpath (filePath, NULL);

   if (realDir && realFile) {
      size_t len = strlen (realDir);

      if (strncmp (realFile, realDir, len) == 0
          && realFile [len] == '/'
          && stat (realFile, &st) == 0
          && S_ISREG (st.st_mode)
          && strlen (realFile) < maxLen) {

         strlcpy (rootName, realFile, maxLen);
         ok = true;
      }
   }
   free (realDir);
   free (realFile);
   return ok;
}

/*! Format epoch time according to format, in UTC */
static char *formatEpoch (time_t t, const char *format, char *str, size_t maxLen) {
   struct tm utc;
   if (!str || maxLen == 0) return NULL;
   str[0] = '\0';
   if (!gmtime_r (&t, &utc)) return NULL;
   if (!strftime (str, maxLen, format, &utc)) {
      str[0] = '\0';
      return NULL;
   }
   return str;
}

/*! Convert epoch time to UTC string. If t == 0, use current time */
char *epochToStr (time_t t, bool seconds, char *str, size_t maxLen) {
   if (t == 0) t = time (NULL);
   return formatEpoch (t, seconds ? "%Y-%m-%d %H:%M:%S UTC" : "%Y-%m-%d %H:%M UTC", str, maxLen);
}

/*! Return local UTC offset in seconds */
double offsetLocalUTC (void) {
   const time_t now = time (NULL);
   struct tm local;
   if (!localtime_r (&now, &local)) return NAN;
   return local.tm_gmtoff;
}

/*! Return current UTC GRIB date time and latest 6-hour cycle 
 *  Minutes are allways 00. Hours are 00, 06, 12 or 18 
 */
 static void gribDateTimeNowUtc (long *dataDate, long *dataTime) {
   const time_t now = time (NULL);
   struct tm utc;
   if (!gmtime_r (&now, &utc)) {
      *dataDate = *dataTime = 0;
      return;
   }
   *dataDate = (utc.tm_year + 1900L) * 10000 + (utc.tm_mon + 1) * 100 + utc.tm_mday;
   *dataTime = (utc.tm_hour / 6) * 600; // to 00, 06, 12 18
}

/*! convert long date/time from GRIB to time_t (UTC, via timegm) */
time_t gribDateTimeToEpoch(long date, long hhmm) {
   struct tm tm_utc = {0}; // UTC time with tm_utc.tm_isdst = 0;
   tm_utc.tm_year = (int)(date / 10000) - 1900;          // YYYY -> tm_year
   tm_utc.tm_mon  = (int)((date % 10000) / 100) - 1;     // MM   -> 0..11
   tm_utc.tm_mday = (int)(date % 100);                   // DD
   tm_utc.tm_hour = (int)(hhmm / 100);                   // HH
   tm_utc.tm_min  = (int)(hhmm % 100);                   // MM
   return timegm(&tm_utc);
}

/*! Return string representing GRIB date */
char *gribDateTimeToStr (long date, long time, char *str, size_t maxLen) {
   return formatEpoch (gribDateTimeToEpoch (date, time), "%Y-%m-%d %H:%M", str, maxLen);
}

/*! Convert GRIB date plus decimal hours to UTC epoch */
static time_t gribHoursToEpoch (long date, double nHours) {
   return gribDateTimeToEpoch (date, 0) + lround (nHours * 60.0) * 60;
}

/*! Return date and time in ISO notation */
char *newDate (long date, double nHours, char *res, size_t maxLen) {
   return formatEpoch (gribHoursToEpoch (date, nHours), "%Y-%m-%d %H:%M", res, maxLen);
}

/*! reinit zone describing geographic meta data */
void initZone (Zone *zone) {
   //char buffer [1000000];
   const int tInterval = 3;
   const int nbDays = 16;
   //gribToStr (zone, buffer, MAX_SIZE_BUFFER);
   //printf ("%s\n", buffer);
   memset(zone, 0, sizeof(*zone));
   zone->editionNumber = 2;
   zone->centreId = 7;     // GFS NOAA
   zone->stepUnits = 1;    // hours
   zone->wellDefined = true;
   zone->allTimeStepOK = true;
   zone->latMin = -85.0;
   zone->latMax = 85.0;
   zone->lonRight = -179.0;
   zone->lonLeft = 180.0;
   zone->latStep = 1.00;
   zone->lonStep = 1.0;
   
   zone->nbLat = zone->latMax - zone->latMin + 1;
   zone->nbLon = zone->lonLeft - zone->lonRight + 1;
   zone->nDataDate = 1;
   zone->nDataTime = 1;
   gribDateTimeNowUtc(&zone->dataDate[0], &zone->dataTime[0]);

   zone->nShortName = 2;
   strncpy(zone->shortName[0], "10u", 4);
   strncpy(zone->shortName[1], "10v", 4);
   zone->nTimeStamp = (int ) (24 * nbDays / tInterval);
   zone->intervalBegin = tInterval;
   zone->intervalEnd = tInterval;
   for (size_t i = 0; i < zone->nTimeStamp; i += 1) {
      zone->timeStamp [i] = tInterval * i;
   }
   zone->nMessage = zone->nShortName * zone->nTimeStamp;
   zone->numberOfValues = zone->nbLat * zone->nbLon;
   //gribToStr (zone, buffer, MAX_SIZE_BUFFER);
   //printf ("%s\n", buffer);
}

/*! convert lat to str according to type */
char *latToStr (double lat, int type, char* str, size_t maxLen) {
   const double mn = 60 * lat - 60 * (int) lat;
   const double sec = 3600 * lat - (3600 * (int) lat) - (60 * (int) mn);
   const char c = (lat > 0) ? 'N' : 'S';

   if (lat > 90.0 || lat < -90.0) {
      strlcpy (str, "Lat Error", maxLen);
      return str;
   }
   switch (type) {
   case BASIC: snprintf (str, maxLen, "%.6lf", lat); break;
   case DD: snprintf (str, maxLen, "%06.2lf°%c", fabs (lat), c); break;
   case DM: snprintf (str, maxLen, "%02d°%05.2lf'%c", (int) fabs (lat), fabs(mn), c); break;
   case DMS: 
      snprintf (str, maxLen, "%02d°%02d'%02.0lf\"%c", (int) fabs (lat), (int) fabs(mn), fabs(sec), c);
      break;
   default:;
   }
   return str;
}

/*! convert lon to str according to type */
char *lonToStr (double lon, int type, char *str, size_t maxLen) {
   const double mn = 60 * lon - 60 * (int) lon;
   const double sec = 3600 * lon - (3600 * (int) lon) - (60 * (int) mn);
   const char c = (lon > 0) ? 'E' : 'W';

   if (lon > 180.0 || lon < -180.0) {
      strlcpy (str, "Lon Error", maxLen);
      return str;
   }
   switch (type) {
   case BASIC: snprintf (str, maxLen, "%.6lf", lon); break;
   case DD: snprintf (str, maxLen, "%06.2lf°%c", fabs (lon), c); break;
   case DM: snprintf (str, maxLen, "%03d°%05.2lf'%c", (int) fabs (lon), fabs(mn), c); break;
   case DMS:
      snprintf (str, maxLen, "%03d°%02d'%02.0lf\"%c", (int) fabs (lon), (int) fabs(mn), fabs(sec), c);
      break;
   default:;
   }
   return str;
}

/*! Read the text issea file and detect its resolution from the file size. */
SeaMask *readIsSea (const char *fileName) {
   FILE *f = fopen (fileName, "rb");
   if (f == NULL) {
      fprintf (stderr, "In readIsSea, Error cannot open: %s\n", fileName);
      return NULL;
   }
   SeaMask *mask = NULL;
   struct stat st;
   if (fstat (fileno (f), &st) != 0 || !S_ISREG (st.st_mode) || st.st_size < 0) {
      fprintf (stderr, "In readIsSea, cannot determine file size: %s\n", fileName);
      goto error;
   }

   const size_t size = (size_t) st.st_size;
   const size_t n6min = IS_SEA_NPOINTS (IS_SEA_RES_6MIN);
   const size_t n1min = IS_SEA_NPOINTS (IS_SEA_RES_1MIN);
   const size_t n30sec = IS_SEA_NPOINTS (IS_SEA_RES_30SEC);
   int r;
   if (size == n6min || size == n6min + 1) r = IS_SEA_RES_6MIN;
   else if (size == n1min || size == n1min + 1) r = IS_SEA_RES_1MIN;
   else if (size == n30sec || size == n30sec + 1) r= IS_SEA_RES_30SEC;
   else {
      fprintf (stderr, "In readIsSea, unsupported file size: %zu bytes (%s)\n", size, fileName);
      goto error;
   }
   const size_t nPoints = IS_SEA_NPOINTS (r);
   const size_t nBytes = IS_SEA_NBYTES (nPoints);
   mask = calloc (1, sizeof *mask + nBytes);
   if (mask == NULL) {
      fprintf (stderr, "In readIsSea, error Calloc\n");
      goto error;
   }
   mask->resolution = r;
   mask->nLon = IS_SEA_NLON (r);
   mask->nLat = IS_SEA_NLAT (r);
   mask->nPoints = nPoints;
   mask->nBytes = nBytes;

   size_t nSea = 0;
   for (size_t i = 0; i < nPoints; i++) {
      int c = fgetc (f);
      if (c == '1') {
         setBit (mask->bits, i);
         nSea++;
      }
      else if (c != '0') {
         fprintf (stderr, "In readIsSea, invalid or missing point at index %zu\n", i);
         goto error;
      }
   }
   /* Validate the optional final LF, the exact length and read status. */
   int c = fgetc (f);
   if (size == nPoints + 1) {
      if (c != '\n') {
         fprintf (stderr, "In readIsSea, expected final LF: %s\n", fileName);
         goto error;
      }
      c = fgetc (f);
   }
   if (c != EOF || ferror (f)) {
      fprintf (stderr, "In readIsSea, invalid file size or read error: %s\n", fileName);
      goto error;
   }
   fclose (f);
   printf ("isSea file     : %s, Resolution: %.1f arcmin,  Grid: %d x %d, Points: %zu, Bitmap bytes: %zu, nIsea: %zu, Proportion sea: %lf\n",
        fileName, 60.0 / r, mask->nLon, mask->nLat, nPoints, nBytes, nSea, (double) nSea / nPoints);
   return mask;

error:
   fclose (f);
   free (mask);
   return NULL;
}

/*! fill str with polygon information */
/*! return true if p is in polygon po
  Ray casting algorithm */ 
static bool isInPolygon (double lat, double lon, const MyPolygon *po) {
   int i, j;
   bool inside = false;
   // printf ("isInPolygon lat:%.2lf lon: %.2lf\n", p.lat, p.lon);
   for (i = 0, j = po->n - 1; i < po->n; j = i++) {
      if ((po->points[i].lat > lat) != (po->points[j].lat > lat) &&
         (lon < (po->points[j].lon - po->points[i].lon) * (lat - po->points[i].lat) / (po->points[j].lat - po->points[i].lat) + po->points[i].lon)) {
         inside = !inside;
      }
   }
   return inside;
}

/*! complement according to forbidden areas.
 * Rasterize only the bounding rectangle of each polygon, retaining the
 * original ray-casting test and grid coordinate formulas.
 */
void updateIsSeaWithForbiddenAreas (void) {
   if (tIsSea == NULL || par.nForbidZone <= 0) return;
   const int r = tIsSea->resolution;
   const int nLon = tIsSea->nLon;
   const int nLat = tIsSea->nLat;

   for (int i = 0; i < par.nForbidZone; i++) {
      const MyPolygon *po = &forbidZones [i];
      if (po->n <= 0 || po->points == NULL) continue;

      double minLat = 90.0, maxLat = -90.0;
      double minLon = 180.0, maxLon = -180.0;
      bool finite = true;
      for (int j = 0; j < po->n; j++) {
         const Point *p = &po->points [j];
         if (!isfinite (p->lat) || !isfinite (p->lon)) {
            finite = false;
            break;
         }
         minLat = fmin (minLat, p->lat);
         maxLat = fmax (maxLat, p->lat);
         minLon = fmin (minLon, p->lon);
         maxLon = fmax (maxLon, p->lon);
      }

      int x0 = 0, x1 = nLon - 1, y0 = 0, y1 = nLat - 1;
      if (finite) {
         /* Round outwards, with a one-point margin for floating-point
          * boundaries; clamp before converting to an integer.
          * Longitudes are NOT wrapped: preserve isInPolygon semantics.
          */
         x0 = (int) fmax (0.0, fmin (nLon - 1, floor ((minLon + 180.0) * r) - 1));
         x1 = (int) fmax (0.0, fmin (nLon - 1, ceil  ((maxLon + 180.0) * r) + 1));
         y0 = (int) fmax (0.0, fmin (nLat - 1, floor ((90.0 - maxLat) * r) - 1));
         y1 = (int) fmax (0.0, fmin (nLat - 1, ceil  ((90.0 - minLat) * r) + 1));
      }

      for (int y = y0; y <= y1; y++) {
         const double lat = 90.0 - (double) y / r;
         const size_t row = (size_t) y * nLon;
         for (int x = x0; x <= x1; x++) {
            const size_t k = row + x;
            if (!getBit (tIsSea->bits, k)) continue;
            const double lon = (double) x / r - 180.0;
            if (isInPolygon (lat, lon, po)) clearBit (tIsSea->bits, k);
         }
      }
   }
}

/*! read forbid zone format
   [[lat, lon], [lat, lon] ...]
...*/
static void forbidZoneAdd (char *line, int n) {
   int idx = 0;
   char *latToken, *lonToken;
   // printf ("Forbid Zone    : %d\n", n);
   Point *temp = (Point *) realloc (forbidZones [n].points, MAX_SIZE_FORBID_ZONE * sizeof(Point));
   if (temp == NULL) {
      fprintf (stderr, "In forbidZoneAdd, Error realloc with n = %d\n", n);
      return;
   }
   forbidZones [n].points = temp;
   
   if (((latToken = strtok (line, ",")) == NULL) || ((lonToken = strtok (NULL, "]")) == NULL)) return;
   forbidZones [n].points[idx].lat = getCoord (latToken, MIN_LAT, MAX_LAT);  
   forbidZones [n].points[idx].lon = getCoord (lonToken, MIN_LON, MAX_LON);
   idx = 1;
   while ((idx < MAX_SIZE_FORBID_ZONE) && ((latToken = strtok (NULL, ",")) != NULL) && ((lonToken = strtok (NULL, "]")) != NULL)) {
      // printf ("latToken: %s, lonToken: %s\n", latToken, lonToken);
      forbidZones [n].points[idx].lat = getCoord (latToken, MIN_LAT, MAX_LAT);  
      forbidZones [n].points[idx].lon = getCoord (lonToken, MIN_LON, MAX_LON);
      idx += 1;
   }
   forbidZones [n].n = idx;
}

/*! Read a single-line secret from a text file.
    Remove trailing CR and LF characters.
    Return false on error or empty secret. */
static bool readSecret (const char *fileName, char *buf, size_t size) {
   if (!buf || size < 2 || size > INT_MAX) return false;
   buf [0] = '\0';
   if (!fileName || !*fileName) return false;
   FILE *f = fopen (fileName, "r");
   if (!f) return false;
   bool ok = fgets (buf, (int) size, f) != NULL;
   if (ok) {
      size_t len = strcspn (buf, "\r\n");
      if (buf [len] == '\0' && len == size - 1) {
         int c = fgetc (f);
         if (c != EOF && c != '\n' && c != '\r') ok = false;
      }
      buf [len] = '\0';
      ok = ok && len > 0 && !ferror (f);
   }
   fclose (f);
   if (!ok) buf [0] = '\0';
   return ok;
}

/*! read parameter file and build par struct */
bool readParam (const char *fileName) {
   bool inWp = false, inForbidZone = false, inNmea = false;
   int vr = 0;
   FILE *f = NULL;
   char *pt = NULL;
   char str [MAX_SIZE_LINE], strLat [MAX_SIZE_NAME] = "", strLon [MAX_SIZE_NAME] = "";
   char buffer [MAX_SIZE_TEXT];
   char *pLine = &buffer [0];
   memset (&par, 0, sizeof (Par));
   strlcpy (par.boatName, "noname", sizeof par.boatName);
   strlcpy (par.workingDir, ".", sizeof par.workingDir); // default Working dir
   strlcpy (par.web, "www", sizeof par.web);
   par.algo = 1;
   par.tStep = 1.0;
   par.cogStep = 5;
   par.cogRange = 90;
   par.dayEfficiency = 1;
   par.nightEfficiency = 1;
   par.nSectors = MAX_N_SECTORS;
   par.dispDms = BASIC;
   par.xWind = 1.0;
   par.maxWind = 50.0;
   par.staminaVR = 100.0;
   // AIS parameter for collision detection
   par.aisCpaWarning = 0.5;
   par.aisTcpaWarning = 1800;
   par.aisCpaAlarm = 0.3;
   par.aisTcpaAlarm = 900;
   par.aisMaxCpaAge = 60;

   wayPoints.n = 0;
   
   if ((f = fopen (fileName, "r")) == NULL) {
      fprintf (stderr, "In readParam, Error Cannot open: %s\n", fileName);
      return false;
   }

   while (fgets (pLine, sizeof (buffer), f) != NULL ) {
      str [0] = '\0';
      g_strstrip (pLine);
      // printf ("%s", pLine);
      if ((!*pLine) || *pLine == '#' || *pLine == '\n') continue;
      if ((pt = strchr (pLine, '#')) != NULL)                    // comment elimination
         *pt = '\0';
      g_strstrip (pLine);
      if (strncmp (pLine, "-", 1) != 0) inWp = inForbidZone = inNmea = false;

      if (strncmp (pLine, "---", 3) == 0) {}                     // ignore for  yaml compatibility
      else if (strcmp (pLine, "...") == 0) break;                 // end for yaml compatibility
      else if (strncmp (pLine, "DESC:", 5) == 0)
         strlcpy (par.description, g_strstrip (pLine + 5), sizeof par.description);
      else if (sscanf (pLine, "ALLWAYS_SEA:%d", &par.allwaysSea) > 0);
      else if (sscanf (pLine, "WD:%255s", par.workingDir) > 0);  // should be first !!!
      else if (sscanf (pLine, "TRACK_DIR:%511s", par.trackDir) == 1);
      else if (sscanf (pLine, "TRACK_INTERVAL:%d", &par.trackInterval) == 1);

      else if (sscanf(pLine, "POR: [%63[^,], %63[^]]", strLat, strLon) == 2) { // POR: [lat, lon]
         par.pOr.lat = getCoord (strLat, MIN_LAT, MAX_LAT);
         par.pOr.lon = getCoord (strLon, MIN_LON, MAX_LON);
         par.pOr.id = par.pOr.father = -1;
      }

      else if (sscanf(pLine, "PDEST: [%63[^,], %63[^]]", strLat, strLon) == 2) { // PDEST: [lat, lon]
         par.pDest.lat = getCoord (strLat, MIN_LAT, MAX_LAT);
         par.pDest.lon = getCoord (strLon, MIN_LON, MAX_LON);
         par.pDest.id = par.pDest.father = 0;
      }

      else if  (strstr (pLine, "WP:") != NULL) inWp = true;  // format is WP: then -
      else if (inWp && (sscanf (pLine, "- [%63[^,], %63[^]]", strLat, strLon) == 2)) { // - [lat, lon]
         if (wayPoints.n >= MAX_N_WAY_POINT)
            fprintf (stderr, "In readParam, Error: number of wayPoints exceeded; %d\n", MAX_N_WAY_POINT);
         else {
            wayPoints.t [wayPoints.n].lat = getCoord (strLat, MIN_LAT, MAX_LAT);
            wayPoints.t [wayPoints.n].lon = getCoord (strLon, MIN_LON, MAX_LON);
            wayPoints.n += 1;
         }
      }
      else if (sscanf (pLine, "BOAT_NAME: %63[^\n]", par.boatName) == 1) g_strstrip(par.boatName);
      else if (sscanf (pLine, "MARKS:%255s", str) > 0)
         buildRootName (str, par.marksFileName, sizeof (par.marksFileName));
      else if (sscanf (pLine, "CGRIB:%255s", str) > 0)
         buildRootName (str, par.gribFileName, sizeof (par.gribFileName));
      else if (sscanf (pLine, "CURRENT_GRIB:%255s", str) > 0)
         buildRootName (str, par.currentGribFileName, sizeof (par.currentGribFileName));
      else if (sscanf (pLine, "WAVE_POL:%255s", str) > 0)
         buildRootName (str, par.wavePolFileName, sizeof (par.wavePolFileName));
      else if (sscanf (pLine, "POLAR:%255s", str) > 0)
         buildRootName (str, par.polarFileName, sizeof (par.polarFileName));
      else if (sscanf (pLine, "ISSEA:%255s", str) > 0)
         buildRootName (str, par.isSeaFileName, sizeof (par.isSeaFileName));
      else if (sscanf (pLine, "TIDES:%255s", str) > 0)
         buildRootName (str, par.tidesFileName, sizeof (par.tidesFileName));
      else if (sscanf (pLine, "CLI_HELP:%255s", str) > 0)
         buildRootName (str, par.cliHelpFileName, sizeof (par.cliHelpFileName));
      else if (sscanf (pLine, "VR_STAMINA:%lf", &par.staminaVR) > 0);
      else if (sscanf (pLine, "VR:%d", &vr) == 1) par.VR = (vr != 0);
      else if (sscanf (pLine, "VR_ALPHA:%lf", &par.alphaVR) > 0);
      else if (sscanf (pLine, "AUTHENT:%d", &par.authent) > 0);
      else if (sscanf (pLine, "GRIB_SYNC:%d", &par.gribSync) == 1);
      else if (sscanf (pLine, "MOST_RECENT_GRIB:%d", &par.mostRecentGrib) > 0);
      else if (sscanf (pLine, "START_TIME:%lf", &par.startTimeInHours) > 0);
      else if (sscanf (pLine, "T_STEP:%lf", &par.tStep) > 0);
      else if (sscanf (pLine, "RANGE_COG:%d", &par.cogRange) > 0);
      else if (sscanf (pLine, "COG_STEP:%d", &par.cogStep) > 0);
      else if (sscanf (pLine, "SPECIAL:%d", &par.special) > 0);
      else if (sscanf (pLine, "MOTOR_S:%lf", &par.motorSpeed) > 0);
      else if (sscanf (pLine, "THRESHOLD:%lf", &par.threshold) > 0);
      else if (sscanf (pLine, "DAY_EFFICIENCY:%lf", &par.dayEfficiency) > 0);
      else if (sscanf (pLine, "NIGHT_EFFICIENCY:%lf", &par.nightEfficiency) > 0);
      else if (sscanf (pLine, "X_WIND:%lf", &par.xWind) > 0);
      else if (sscanf (pLine, "MAX_WIND:%lf", &par.maxWind) > 0);
      else if (sscanf (pLine, "CONST_WAVE:%lf", &par.constWave) > 0);
      else if (sscanf (pLine, "CONST_WIND_TWS:%lf", &par.constWindTws) > 0);
      else if (sscanf (pLine, "CONST_WIND_TWD:%lf", &par.constWindTwd) > 0);
      else if (sscanf (pLine, "CONST_CURRENT_S:%lf", &par.constCurrentS) > 0);
      else if (sscanf (pLine, "CONST_CURRENT_D:%lf", &par.constCurrentD) > 0);
      else if (sscanf (pLine, "FORBID_ZONE_FILE:%255s", str) > 0)
         buildRootName (str, par.forbidFileName, sizeof (par.forbidFileName)); 
      else if (sscanf (pLine, "LOG:%254s", str) > 0)
         buildRootName (str, par.logFileName, sizeof (par.logFileName));
      else if (sscanf (pLine, "FEEDBACK:%254s", str) > 0)
         buildRootName (str, par.feedbackFileName, sizeof (par.feedbackFileName));
      else if ((sscanf (pLine, "WEB:%254s", str) > 0) || (strstr (pLine, "WEB:") != NULL)) {
         buildRootName (str, par.web, sizeof (par.web));
      }
      else if (sscanf (pLine, "ALGO:%d", &par.algo) > 0);
      else if (sscanf (pLine, "PENALTY0:%d", &par.penalty0) > 0);
      else if (sscanf (pLine, "PENALTY1:%d", &par.penalty1) > 0);
      else if (sscanf (pLine, "PENALTY2:%d", &par.penalty2) > 0);
      else if (sscanf (pLine, "N_SECTORS:%d", &par.nSectors) > 0);
      else if (sscanf (pLine, "WITH_WAVES:%d", &par.withWaves) > 0);
      else if (sscanf (pLine, "WITH_CURRENT:%d", &par.withCurrent) > 0);
      else if (sscanf (pLine, "DMS_DISP:%d", &par.dispDms) > 0);
      else if (strstr (pLine, "FORBID_ZONES:") != NULL) inForbidZone = true;
      else if (inForbidZone && ((pt = strstr (pLine, "- [[")) != NULL)) {
         if (par.nForbidZone < MAX_N_FORBID_ZONE) {
            forbidZoneAdd (pLine + 2, par.nForbidZone);
            par.nForbidZone += 1;
         }
         else fprintf (stderr, "In readParam, MAX_N_FORBID_ZONE: %d\n", MAX_N_FORBID_ZONE);
      }
      else if (sscanf (pLine, "SMTP_SERVER:%63s", par.smtpServer) > 0);
      else if (sscanf (pLine, "SMTP_USER_NAME:%63s", par.smtpUserName) > 0);
      else if (sscanf (pLine, "SMTP_TO:%63s", par.smtpTo) > 0);
      else if (sscanf (pLine, "MAIL_PW_FILE:%255[^\n]", par.mailPwFile) > 0) g_strstrip (par.mailPwFile);
      else if (strcmp (pLine, "NMEA:") == 0) inNmea = true;
      else if (strcmp (pLine, "NMEA: []") == 0) {}
      else if (inNmea || strncmp (pLine, "NMEA:", 5) == 0) {
         int speed, end = 0;
         bool ok;
         if (inNmea) {
            ok = sscanf (pLine, "- [%255[^,], %d ] %n", str, &speed, &end) == 2 &&
                 end > 0 && pLine [end] == '\0';
            g_strstrip (str);
         }
         else ok = sscanf (pLine, "NMEA:%255s %d", str, &speed) == 2;
         if (ok && *str && par.nNmea < N_MAX_NMEA_PORTS) {
            strlcpy (par.nmea [par.nNmea].portName, str, sizeof (par.nmea [0].portName));
            par.nmea [par.nNmea].speed = speed;
            par.nNmea += 1;
         }
         else fprintf (stderr, "In readParam, Invalid NMEA entry: %s\n", pLine);
      }
      else if (sscanf (pLine, "AIS_CPA_WARNING:%lf", &par.aisCpaWarning) == 1);
      else if (sscanf (pLine, "AIS_TCPA_WARNING:%d", &par.aisTcpaWarning) == 1);
      else if (sscanf (pLine, "AIS_CPA_ALARM:%lf", &par.aisCpaAlarm) == 1);
      else if (sscanf (pLine, "AIS_TCPA_ALARM:%d", &par.aisTcpaAlarm) == 1);
      else if (sscanf (pLine, "AIS_MAX_CPA_AGE:%d", &par.aisMaxCpaAge) == 1);
      else fprintf (stderr, "In readParam, Error Cannot interpret: %s\n", pLine);
   } // end while
   if (par.mailPwFile [0] != '\0') {
      if (!readSecret (par.mailPwFile, par.mailPw, sizeof (par.mailPw))) {
         fprintf (stderr, "In readParam, Cannot read mail password file: %s\n", par.mailPwFile);
      }
   }
   par.staminaVR = CLAMP (par.staminaVR, 0.0, 100.0);
   fclose (f);
   par.nSectors = MIN (par.nSectors, MAX_N_SECTORS);
   return true;
}

static void fprintfNoNull (FILE *f, const char *fmt, const char *param) {
   if (!param || ! *param) return;
   fprintf (f, fmt, param);
}

/*! Print a non-zero integer parameter. */
static void fprintfNoZeroInt (FILE *f, const char *fmt, int param) {
   if (param == 0) return;
   fprintf (f, fmt, param);
}

/*! Write parameter file from struct par.
    Header or not, password file reference or not,
    YAML style or not. */
bool writeParam (const char *fileName, bool header, bool password, bool yaml) {
   FILE *f = NULL;
   if ((f = fopen (fileName, "w")) == NULL) {
      fprintf (stderr, "In writeParam, Error Cannot write: %s\n", fileName);
      return false;
   }
   if (header) fprintf (f, "%sName              Value\n", yaml ? "# " : "");
   if (yaml) fprintf (f, "---\n");
   fprintfNoNull (f, "DESC:             %s\n", par.description);
   fprintfNoNull (f, "WD:               %s\n", par.workingDir);
   fprintf (f, "ALLWAYS_SEA:      %d\n", par.allwaysSea);
   fprintf (f, "POR:              [%.6lf, %.6lf]\n", par.pOr.lat, par.pOr.lon);
   fprintf (f, "PDEST:            [%.6lf, %.6lf]\n", par.pDest.lat, par.pDest.lon);
   fprintfNoNull (f, "BOAT_NAME:        %s\n", par.boatName);

   if (wayPoints.n > 0) {
      fprintf (f, "WP:\n");
      for (int i = 0; i < wayPoints.n; i++) {
         fprintf (f, "  - [%.6lf, %.6lf]\n", wayPoints.t [i].lat, wayPoints.t [i].lon);
      }
   }
   fprintfNoNull (f, "WEB:              %s\n", par.web);
   fprintfNoNull (f, "MARKS:            %s\n", par.marksFileName);
   fprintfNoNull (f, "POLAR:            %s\n", par.polarFileName);
   fprintfNoNull (f, "WAVE_POL:         %s\n", par.wavePolFileName);
   fprintfNoNull (f, "ISSEA:            %s\n", par.isSeaFileName);
   fprintfNoNull (f, "TIDES:            %s\n", par.tidesFileName);
   fprintfNoNull (f, "CLI_HELP:         %s\n", par.cliHelpFileName);
   fprintfNoNull (f, "FORBID_ZONE_FILE: %s\n", par.forbidFileName);
   fprintfNoNull (f, "LOG:              %s\n", par.logFileName);
   fprintfNoNull (f, "FEEDBACK:         %s\n", par.feedbackFileName);
   fprintfNoNull (f, "CURRENT_GRIB:     %s\n", par.currentGribFileName);
   fprintfNoNull (f, "CGRIB:            %s\n", par.gribFileName);
   fprintf (f, "MOST_RECENT_GRIB: %d\n", par.mostRecentGrib);
   fprintf (f, "VR_STAMINA:       %.2lf\n", par.staminaVR);      
   fprintf (f, "VR:               %d\n", par.VR);
   fprintf (f, "VR_ALPHA:         %.2lf\n", par.alphaVR);
   fprintf (f, "START_TIME:       %.2lf\n", par.startTimeInHours);
   fprintf (f, "T_STEP:           %.2lf\n", par.tStep);
   fprintf (f, "RANGE_COG:        %d\n", par.cogRange);
   fprintf (f, "COG_STEP:         %d\n", par.cogStep);
   fprintf (f, "PENALTY0:         %d\n", par.penalty0);
   fprintf (f, "PENALTY1:         %d\n", par.penalty1);
   fprintf (f, "PENALTY2:         %d\n", par.penalty2);
   fprintf (f, "MOTOR_S:          %.2lf\n", par.motorSpeed);
   fprintf (f, "THRESHOLD:        %.2lf\n", par.threshold);
   fprintf (f, "DAY_EFFICIENCY:   %.2lf\n", par.dayEfficiency);
   fprintf (f, "NIGHT_EFFICIENCY: %.2lf\n", par.nightEfficiency);
   fprintf (f, "X_WIND:           %.2lf\n", par.xWind);
   fprintf (f, "MAX_WIND:         %.2lf\n", par.maxWind);
   fprintf (f, "WITH_WAVES:       %d\n", par.withWaves);
   fprintf (f, "WITH_CURRENT:     %d\n", par.withCurrent);
   fprintfNoZeroInt (f, "SPECIAL:          %d\n", par.special);

   if (par.constWave != 0)
      fprintf (f, "CONST_WAVE:       %.6lf\n", par.constWave);

   if (par.constWindTws != 0) {
      fprintf (f, "CONST_WIND_TWS:   %.6lf\n", par.constWindTws);
      fprintf (f, "CONST_WIND_TWD:   %.2lf\n", par.constWindTwd);
   }
   if (par.constCurrentS != 0) {
      fprintf (f, "CONST_CURRENT_S:  %.6f\n", par.constCurrentS);
      fprintf (f, "CONST_CURRENT_D:  %.2lf\n", par.constCurrentD);
   }

   fprintf (f, "ALGO:              %d\n", par.algo);
   fprintfNoZeroInt (f, "DMS_DISP:         %d\n", par.dispDms);
   fprintf (f, "N_SECTORS:        %d\n", par.nSectors);
   fprintfNoNull (f, "SMTP_SERVER:      %s\n", par.smtpServer);
   fprintfNoNull (f, "SMTP_USER_NAME:   %s\n", par.smtpUserName);
   fprintfNoNull (f, "SMTP_TO:          %s\n", par.smtpTo);
   fprintfNoNull (f, "TRACK_DIR:        %s\n", par.trackDir);
   fprintfNoZeroInt (f, "TRACK_INTERVAL:   %d\n", par.trackInterval);
   fprintf (f, "AUTHENT:          %d\n", par.authent);
   fprintf (f, "GRIB_SYNC:        %d\n", par.gribSync);
   if (par.nNmea > 0) {
      fprintf (f, "NMEA:\n");
      for (int i = 0; i < par.nNmea; i++)
         fprintf (f, "  - [%s, %d]\n", par.nmea [i].portName, par.nmea [i].speed);
   } 

   if (par.nForbidZone > 0) {
      fprintf (f, "FORBID_ZONES:\n");
      for (int i = 0; i < par.nForbidZone; i++) {
         fprintf (f, "  - [");
         for (int j = 0; j < forbidZones [i].n; j++) {
            fprintf (f, "[%.6lf, %.6lf]%s", forbidZones [i].points [j].lat, 
                forbidZones [i].points [j].lon, j < forbidZones [i].n - 1 ? ", " : "");
         }
         if (yaml) fprintf (f, "] # yamllint disable-line\n");
         else fprintf (f, "]\n");
      }
   }
   if (par.nNmea > 0) { // AIS Collisin Detection parameter only is NMEA is used
      fprintf (f, "AIS_CPA_WARNING:  %.2f\n", par.aisCpaWarning);
      fprintf (f, "AIS_TCPA_WARNING: %d\n", par.aisTcpaWarning);
      fprintf (f, "AIS_CPA_ALARM:    %.2f\n", par.aisCpaAlarm);
      fprintf (f, "AIS_TCPA_ALARM:   %d\n", par.aisTcpaAlarm);
      fprintf (f, "AIS_MAX_CPA_AGE:  %d\n", par.aisMaxCpaAge);
   }
   if (password && par.mailPwFile [0] != '\0')
      fprintf (f, "MAIL_PW_FILE:     %s\n", par.mailPwFile);
   if (yaml) fprintf (f, "...\n");

   fclose (f);
   return true;
}

/*! for virtual Regatta. return penalty in seconds for manoeuvre type. Depend on tws and energy. Give also sTamina coefficient */
double fPenalty (int shipIndex, int type, double tws, double energy, double *cStamina, bool fullPack) {
   if (type < 0 || type > 2) {
      fprintf (stderr, "In fPenalty, type unknown: %d\n", type);
      return -1;
   };
   const double kPenalty = 0.015;
   *cStamina = 2.0 - fmin (energy, 100.0) * kPenalty;
   const double tMin = shipParam [shipIndex].tMin [type];
   const double tMax = shipParam [shipIndex].tMax [type];
   tws = CLAMP(tws, 10.0, 30.0);
   const double windFactor = 50.0 - 50.0 * cos (M_PI * ((tws - 10.0)/(30.0 - 10.0)));
   double t = tMin + windFactor * (tMax - tMin) / 100.0;
   t *= *cStamina;
   if (fullPack) t *= 0.8;
   return fmax(tMin, t);
}

/*! for virtual Regatta. return point loss with manoeuvre types. Depends on tws and fullPack */
double fPointLoss (int shipIndex, int type, double tws) {
   const double loss = (type == 2) ? 0.2 : 0.1;
   const double cShip = shipParam [shipIndex].cShip;
   const double windFactor = (tws <= 10.0) ? 0.02 * tws + 1.0 : 
                 (tws <= 20.0) ? 0.03 * tws + 0.9 : 
                 (tws <= 30) ? 0.05 * tws + 0.5 :  
                 2.0;
   return loss * windFactor * cShip;
}

/*! for virtual Regatta. return type in second to get back one energy point */
double fTimeToRecupOnePoint (double tws) {
   const double timeToRecupLow = 5.0 * 60.0;   // 5 minutes in secondes
   const double timeToRecupHigh = 15.0 * 60.0; // 15 minutes in seconds
   const double windFactor = 1.0 - cos (M_PI * (fmin (tws, 30.0)/30.0));
   return timeToRecupLow + windFactor * (timeToRecupHigh - timeToRecupLow) / 2.0;
}

/*! return Virtual Regatta values */
void  staminaRequest (int shipIndex, double tws, double energy, bool fullPack, char *out, size_t maxLen) {
   char pointLossTable [MAX_SIZE_TEXT];
   char penaltyTable   [MAX_SIZE_TEXT];
   double cStamina;
   printf ("staminaRequest shipIndex :%d, tws: %.2lf, energy: %.2lf, fullPack: %s\n",
      shipIndex, tws, energy, fullPack ? "true" : "false");

   if (shipIndex < 0 || shipIndex >= MAX_N_SHIP_TYPE || tws < 0.0 || energy < 0.0) {
     strlcpy (out, "{ \"Error\": \"Incorrect parameters\" }\n", maxLen);
     return;
   }
   snprintf (pointLossTable, sizeof pointLossTable, "[%.4lf, %.4lf, %.4lf]",
      fPointLoss (shipIndex, 0, tws), fPointLoss (shipIndex, 1, tws), fPointLoss (shipIndex, 2, tws)); 

   snprintf (penaltyTable, sizeof penaltyTable, "[%.4lf, %.4f, %.4f]",
      fPenalty (shipIndex, 0, tws, energy, &cStamina, fullPack), 
      fPenalty (shipIndex, 1, tws, energy, &cStamina, fullPack), 
      fPenalty (shipIndex, 2, tws, energy, &cStamina, fullPack)
   );
   
   snprintf (out, maxLen,
      "{\n  \"type\": \"%s\",\n  \"timeToRecoverOnePoint\": %.2lf,\n  \"cStamina\": %.2lf,\n  \"EnergyPointLossed\": %s,\n  \"timeToDo\": %s\n}\n",
      shipParam [shipIndex].name, fTimeToRecupOnePoint (tws), cStamina, pointLossTable, penaltyTable);
}

/*! Return JSON formatted subset of parameters into 'out'.
    Returns out on success, NULL on error or truncation. */
char *paramToStrJson (Par *par, char *out, size_t maxLen) {
   if (!par || !out || maxLen == 0) return NULL;

   char *gribFileName     = g_path_get_basename (par->gribFileName);
   char *currentFileName = g_path_get_basename (par->currentGribFileName);
   char *polarFileName    = g_path_get_basename (par->polarFileName);
   char *wavePolarFileName= g_path_get_basename (par->wavePolFileName);
   char *isSeaFileName    = g_path_get_basename (par->isSeaFileName);

   int n = snprintf(out, maxLen,
      "{\n"
      "  \"wd\": \"%s\",\n"
      "  \"grib\": \"%s\",\n"
      "  \"bottomLat\": %.2f, \"leftLon\": %.2f, \"topLat\": %.2f, \"rightLon\": %.2f,\n"
      "  \"currentGrib\": \"%s\",\n"
      "  \"polar\": \"%s\",\n"
      "  \"wavePolar\": \"%s\",\n"
      "  \"issea\": \"%s\"\n"
      "}\n",
      par->workingDir,
      gribFileName,
      zone.latMin, zone.lonLeft, zone.latMax, zone.lonRight,
      currentFileName,
      polarFileName, wavePolarFileName,
      isSeaFileName
   );

   free(gribFileName);
   free(currentFileName);
   free(polarFileName);
   free(wavePolarFileName);
   free(isSeaFileName);

   if (n < 0) return NULL;                
   if ((size_t)n >= maxLen) return NULL;  // Trunc
   return out;
}

/*! return id and name of nearest port found in file fileName from lat, lon. return empty string if not found */
int nearestPort (double lat, double lon, const char *fileName, char *res, size_t maxLen) {
   const double minShomLat = 42.0;
   const double maxShomLat = 52.0;
   const double minShomLon = -6.0;
   const double maxShomLon = 4.0;
   double minDist = DBL_MAX;
   FILE *f;
   char str [MAX_SIZE_LINE];
   double latPort, lonPort;
   char portName [MAX_SIZE_NAME];
   int id = 0, bestId = 0;
   res [0] = '\0';
   if ((lat < minShomLat) || (lat > maxShomLat) || (lon < minShomLon) || (lon > maxShomLon))
      return 0;

   if ((f = fopen (fileName, "r")) == NULL) {
      fprintf (stderr, "In nearestPort, Error cannot open: %s\n", fileName);
      return 0;
   }
   while (fgets (str, MAX_SIZE_LINE, f) != NULL ) {
      if (sscanf (str, "%lf,%lf,%63[^,],%d", &latPort, &lonPort, portName, &id) > 2) {
         double d = orthoDist (lat, lon, latPort, lonPort);
         if (d < minDist) {
            minDist = d;
            g_strstrip (portName);
            strlcpy (res, portName, maxLen);
            bestId = id;
            //printf ("%s %.2lf %.2lf %.2lf %.2lf %.2lf \n", portName, d, lat, lon, latPort, lonPort);
         }
      }
   }
   fclose (f);
   return bestId;
}

/*! read all text file in buffer. Allocate memory */
char *readTextFile (const char *fileName, char *errMessage, size_t maxLen) {
   FILE *f = fopen(fileName, "rb");
   if (!f) {
      snprintf(errMessage, maxLen, "In readTextFile: Error Cannot open: %s", fileName);
      return NULL;
   }
   struct stat st;
   if (fstat(fileno(f), &st) != 0) {
      snprintf(errMessage, maxLen, "In readTextFile: cannot stat %s", fileName);
      fclose(f);
      return NULL;
   }
   if (st.st_size < 0) {
      snprintf(errMessage, maxLen, "In readTextFile: negative file size?");
      fclose(f);
      return NULL;
   }
   size_t fileSize = (size_t)st.st_size;
   char *buffer = malloc(fileSize + 1);  // +1 pour '\0'
   if (!buffer) {
      snprintf(errMessage, maxLen, "In readTextFile: Malloc failed: %zu", fileSize + 1);
      fclose(f);
      return NULL;
   }
   size_t nread = fread(buffer, 1, fileSize, f);
   if (nread != fileSize && ferror(f)) {
      snprintf(errMessage, maxLen, "In readTextFile: fread error");
      free(buffer);
      fclose(f);
      return NULL;
   }
   buffer[nread] = '\0';
   fclose(f);
   return buffer;
}

/*! read CSV file marks (Virtual Regatta) */
bool readMarkCSVToJson (const char *fileName, char *out, size_t maxLen) {
   FILE *f = NULL;
   char buffer [MAX_SIZE_TEXT_FILE];
   char str [MAX_SIZE_TEXT];
   char *what, *name, *id, *coord0, *coord1, *status, *end, *ptLon;
   double lat0 = 0.0, lon0 = 0.0, lat1 = 0.0, lon1 = 0.0;
   char empty [] = "";

   if ((f = fopen (fileName, "r")) == NULL) {
      snprintf (out, maxLen,  "Error in readMarkCSVToJson: cannot open: %s\n", fileName);
      return false;
   }
   strlcpy (out, "[\n", maxLen);
   
   while (fgets(buffer, sizeof buffer, f)) {
      //buffer[strcspn(buffer, "\r\n")] = '\0';
      char **t = g_strsplit(buffer, ";", -1);
      if (t == NULL) continue;

      what   = t[0] ? g_strstrip(t[0]) : empty;
      name   = t[1] ? g_strstrip(t[1]) : empty;
      id     = t[2] ? g_strstrip(t[2]) : empty;
      coord0 = t[3] ? g_strstrip(t[3]) : empty;
      coord1 = t[4] ? g_strstrip(t[4]) : empty;
      status = t[5] ? g_strstrip(t[5]) : empty;

      ptLon = coord0 ? strchr (coord0, '-') : NULL;
      if (ptLon) *ptLon = '\0'; // cut coord end eliminate '-'
      lat0 = getCoord (coord0, MIN_LAT, MAX_LAT);
      lon0 = ptLon ? getCoord (ptLon + 1, MIN_LON, MAX_LON) : 0.0;

      ptLon = coord1 ? strchr (coord1, '-') : NULL;
      if (ptLon) *ptLon = '\0'; // cut coord end eliminate '-'
      lat1 = getCoord (coord1, MIN_LAT, MAX_LAT);
      lon1 = ptLon ? getCoord (ptLon + 1, MIN_LON, MAX_LON) : 0.0;

      snprintf(str, sizeof str,
         "  {\"what\": \"%s\", \"name\": \"%s\", \"id\": \"%s\", "
         "\"lat0\": %.4lf, \"lon0\": %.4lf, \"lat1\": %.4lf, \"lon1\": %.4lf, \"status\": \"%s\"},\n",
         what, name, id, lat0, lon0, lat1, lon1, status);

      strlcat (out, str, maxLen);
      g_strfreev(t);
   }
   end = strrchr (out, ',');
   *end = '\0'; // trunk from last comma
   strlcat (out, "\n]\n", maxLen);
   fclose (f);
   return true;
}

/**
 * @brief Reads a GeoJSON file and extracts forbidden zones as polygons.
 *
 * The function parses a GeoJSON FeatureCollection and reads all geometries
 * of type "Polygon". Only the first ring of each polygon is used (no holes).
 * GeoJSON coordinates are [lon, lat] but are stored as Point {lat, lon}.
 *
 * Memory for each polygon is dynamically allocated using realloc().
 *
 * @param fileName     Path to the GeoJSON file.
 * @param forbidZones  Array of polygons to fill.
 * @param maxZones     Maximum number of polygons that can be stored.
 * @param n            Output: number of polygons successfully read.
 *
 * @return true on success, false on error (file, format, or memory).
 */
bool readGeoJson(const char *fileName, MyPolygon forbidZones[], int maxZones, int *n) {
   char errMessage [MAX_SIZE_TEXT] = "";   
   if (!fileName || !forbidZones || !n || maxZones <= 0) return false;
   *n = 0;

   char *txt = readTextFile(fileName, errMessage, sizeof(errMessage));
   if (! txt) return false;
   wipeSpace(txt); // txt  contain all JSON specification without spaces
   if (txt[0] == '\0') { free (txt); return false; }

   // init output
   for (int i = 0; i < maxZones; i++) {
      forbidZones[i].n = 0;
      forbidZones[i].points = NULL;
   }

   const char *p = txt;

   while (true) {
      const char *cpos = strstr(p, "\"coordinates\"");
      if (!cpos) break;

      // Rough check that we're inside a Polygon feature (optional but helps)
      bool isPolygon = false; 
      {
         const char *back = cpos;
         for (int k = 0; k < 5000 && back > txt; k++, back--) {
            if (back[0] == '{') break;
         }
         if (strstr(back, "\"type\"") && strstr(back, "Polygon")) isPolygon = true;
      }

      p = cpos + strlen("\"coordinates\"");

      const char *b = strchr(p, '[');
      if (!b) { free(txt); return false; }
      p = b;

      if (!isPolygon) { p++; continue; }

      if (*n >= maxZones) { free(txt); return false; }

      // Expect: coordinates: [[[lon,lat],[lon,lat], ... ], ...]
      p = strstr (p, "[[["); //list of rings, ring0, first point in ring0
      p += 3;
      MyPolygon *poly = &forbidZones[*n];
      poly->n = 0;
      poly->points = NULL;

      int cap = 0;

      while (true) {
         double lon = 0.0, lat = 0.0;
         int consumed;
         if (sscanf(p, "%lf,%lf] %n", &lon, &lat, &consumed) != 2) return false;
         p += consumed;
         // GeoJSON point order: [lon, lat]
         if (poly->n >= MAX_SIZE_FORBID_ZONE) { free(txt); return false; }

         if (poly->n >= cap) {
            int newCap = (cap == 0) ? 64 : cap * 2;
            if (newCap > MAX_SIZE_FORBID_ZONE) newCap = MAX_SIZE_FORBID_ZONE;

            Point *temp = (Point *)realloc(poly->points, (size_t)newCap * sizeof(Point));
            if (!temp) {
               fprintf(stderr, "readGeoJson: realloc failed for zone %d\n", *n);
               free(txt);
               return false;
            }
            poly->points = temp;
            cap = newCap;
         }

         poly->points[poly->n].lat = lat;
         poly->points[poly->n].lon = lon;
         poly->n++;

         if (*p == ',') { // next point
            p++;
            if (*p++ != '[') { free (txt); return false; } 
            continue;
         }

         if (*p == ']') { // end ring0
            p++;
            break;
         }

         free(txt);
         return false;
      }

      // Skip remaining rings (holes) until end of rings list ']'
      if (*p == ',') {
         int depth = 0;
         while (*p) {
            if (*p == '[') depth++;
            else if (*p == ']') {
               if (depth == 0) { p++; break; }
               depth--;
            }
            p++;
         }
      } else {
         if (*p == ']') p++;
      }
      (*n)++;
   }
   free(txt);
   return true;
}


