#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <time.h>
#include <math.h>
#include <sys/stat.h>
#include "eccodes.h"
#include "r3types.h"
#include "glibwrapper.h"
#include "r3util.h"
#include "inline.h"
#include <grib_api.h>         // for ProductKind

#define EPSILON  0.001        // for approximat value
#define GUST_GFS 180          // id of gust in GFS files

FlowP *tGribData [N_GRIB_DATA] = {NULL};   // wind, current, previous Wind for VR
                                           
char gribVRoldFileName[MAX_SIZE_DIR_NAME + MAX_SIZE_FILE_NAME] = "";

/*! return version of ECCODE API */
const char *gribReaderVersion (void) {
   return "ECCODES " ECCODES_VERSION_STR;
}

/*! Resolve standard current components even when ecCodes returns "unknown".
    Saildocs RTOFS: GRIB1 WMO table 2, 49/50; GRIB2 discipline 10,
    category 1, parameters 2/3 (and eastward/northward 5/6). */
static void rcubeShortName(codes_handle *h, char *name, size_t capacity) {
   size_t len = capacity;
   CODES_CHECK(codes_get_string(h, "shortName", name, &len), 0);
   long edition, discipline, category, number, table;
   if (codes_get_long(h, "edition", &edition) != CODES_SUCCESS) return;
   if (edition == 1 &&
       codes_get_long(h, "table2Version", &table) == CODES_SUCCESS && table == 2 &&
       codes_get_long(h, "indicatorOfParameter", &number) == CODES_SUCCESS) {
      if (number == 49) strlcpy(name, "ucurr", capacity);
      else if (number == 50) strlcpy(name, "vcurr", capacity);
   } else if (edition == 2 &&
       codes_get_long(h, "discipline", &discipline) == CODES_SUCCESS && discipline == 10 &&
       codes_get_long(h, "parameterCategory", &category) == CODES_SUCCESS && category == 1 &&
       codes_get_long(h, "parameterNumber", &number) == CODES_SUCCESS) {
      if (number == 2 || number == 5) strlcpy(name, "ucurr", capacity);
      else if (number == 3 || number == 6) strlcpy(name, "vcurr", capacity);
   }
}

/*! Index on a regular grid axis, checked before conversion to long.
    A singleton axis can have a zero increment. */
static inline long gridIndex (double coord, double origin, double step, long n) {
   if (n <= 0 || !isfinite (coord) || !isfinite (origin)) return -1;
   if (n == 1) return (fabs (coord - origin) < EPSILON) ? 0 : -1;
   if (!isfinite (step) || step <= 0) return -1;
   const double pos = round ((coord - origin) / step);
   if (pos < 0 || pos >= (double)n) return -1;
   return (long)pos;
}

static inline long indLat (double lat, const Zone *zone) {
   return gridIndex (lat, zone->latMin, zone->latStep, zone->nbLat);
}

static inline long indLon (double lon, const Zone *zone) {
   // Keep the existing longitude convention, but tolerate a small rounding
   // difference at the western edge rather than shifting it by 360 degrees.
   const double tolerance = (zone->nbLon > 1) ? 0.5 * zone->lonStep : EPSILON;
   if (lon < zone->lonLeft - tolerance) lon += 360.0;
   return gridIndex (lon, zone->lonLeft, zone->lonStep, zone->nbLon);
}

/*! Add value if not already present. Return new array size */
static long updateLong (long value, size_t n, size_t maxSize, long array []) {
   for (size_t i = 0; i < n; i++) {
      if (value == array [i]) return n;
   }
   if (n < maxSize) array [n++] = value;
   return n;
}

/*! Read lists zone.timeStamp, shortName, zone.dataDate, dataTime before full grib reading */
bool readGribLists (const char *fileName, Zone *zone) {
   FILE* f = NULL;
   int err = 0;
   long timeStep, dataDate, dataTime;
   char shortName [MAX_SIZE_SHORT_NAME];
   bool found;
   // Message handle. Required in all the ecCodes calls acting on a message.
   codes_handle* h = NULL;

   if ((f = fopen (fileName, "rb")) == NULL) {
       fprintf (stderr, "In readGribLists, Error: Unable to open file %s\n", fileName);
       return false;
   }
   memset (zone, 0,  sizeof (Zone));

   // Loop on all the messages in a file
   while ((h = codes_handle_new_from_file(0, f, PRODUCT_GRIB, &err)) != NULL) {
      if (err != CODES_SUCCESS) CODES_CHECK (err, 0);

      rcubeShortName(h, shortName, sizeof shortName);
      CODES_CHECK(codes_get_long(h, "step", &timeStep), 0);
      CODES_CHECK(codes_get_long(h, "dataDate", &dataDate), 0);
      CODES_CHECK(codes_get_long(h, "dataTime", &dataTime), 0);
      codes_handle_delete (h);

      found = false;
      for (size_t i = 0; i < zone->nShortName; i++) {
         if (strcmp (shortName, zone->shortName [i]) == 0) {
            found = true;
            break;
         }
      } 
      if ((! found) && (zone->nShortName < MAX_N_SHORT_NAME)) { // new shortName
         strlcpy (zone->shortName [zone->nShortName], shortName, MAX_SIZE_SHORT_NAME); 
         zone->nShortName += 1;
      }
      zone->nTimeStamp = updateLong (timeStep, zone->nTimeStamp, MAX_N_TIME_STAMPS, zone->timeStamp); 
      zone->nDataDate = updateLong (dataDate, zone->nDataDate, MAX_N_DATA_DATE, zone->dataDate); 
      zone->nDataTime = updateLong (dataTime, zone->nDataTime, MAX_N_DATA_TIME, zone->dataTime); 
   }
 
   fclose (f);
   // Replace unknown by gust ? (GFS case where gust identified by specific indicatorOfParameter)
   for (size_t i = 0; i < zone->nShortName; i++) {
      if (strcmp (zone->shortName[i], "unknown") == 0)
         strlcpy (zone->shortName[i], "gust?", 6);
   }
   zone->intervalLimit = 0;
   if (zone->nTimeStamp > 1) {
      zone->intervalBegin = zone->timeStamp [1] - zone->timeStamp [0];
      zone->intervalEnd = zone->timeStamp [zone->nTimeStamp - 1] - zone->timeStamp [zone->nTimeStamp - 2];
      for (size_t i = 1; i < zone->nTimeStamp; i++) {
         if ((zone->timeStamp [i] - zone->timeStamp [i-1]) == zone->intervalEnd) {
            zone->intervalLimit = i;
            break;
         }
      }
   }
   else {
      zone->intervalBegin = zone->intervalEnd = 3;
      fprintf (stderr, "In readGribLists, Error nTimeStamp = %zu\n", zone->nTimeStamp);
      //return false;
   }

   //printf ("intervalBegin: %ld, intervalEnd: %ld, intervalLimit: %zu\n", 
      //zone->intervalBegin, zone->intervalEnd, zone->intervalLimit -1); 
   return true;
}

/*! Read grib parameters in zone before full grib reading */
bool readGribParameters (const char *fileName, Zone *zone) {
   int err = 0;
   FILE* f = NULL;
   double lat1, lat2;
   codes_handle *h = NULL;
 
   if ((f = fopen (fileName, "rb")) == NULL) {
       fprintf (stderr, "In readGribParameters, Error unable to open file %s\n",fileName);
       return false;
   }
 
   // create new handle from the first message in the file
   if ((h = codes_handle_new_from_file(0, f, PRODUCT_GRIB, &err)) == NULL) {
       fprintf (stderr, "In readGribParameters, Error code handle from file : %s Code error: %s\n",\
         fileName, codes_get_error_message(err)); 
       fclose (f);
       return false;
   }
   fclose (f);
 
   CODES_CHECK(codes_get_long (h, "centre", &zone->centreId),0);
   CODES_CHECK(codes_get_long (h, "editionNumber", &zone->editionNumber),0);
   CODES_CHECK(codes_get_long (h, "stepUnits", &zone->stepUnits),0);
   CODES_CHECK(codes_get_long (h, "numberOfPoints", &zone->numberOfValues),0);
   CODES_CHECK(codes_get_long (h, "Ni", &zone->nbLon),0);
   CODES_CHECK(codes_get_long (h, "Nj", &zone->nbLat),0);

   CODES_CHECK(codes_get_double (h,"latitudeOfFirstGridPointInDegrees",&lat1),0);
   CODES_CHECK(codes_get_double (h,"longitudeOfFirstGridPointInDegrees",&zone->lonLeft),0);
   CODES_CHECK(codes_get_double (h,"latitudeOfLastGridPointInDegrees",&lat2),0);
   CODES_CHECK(codes_get_double (h,"longitudeOfLastGridPointInDegrees",&zone->lonRight),0);
   CODES_CHECK(codes_get_double (h,"iDirectionIncrementInDegrees",&zone->lonStep),0);
   CODES_CHECK(codes_get_double (h,"jDirectionIncrementInDegrees",&zone->latStep),0);

   if ((norm180 (zone->lonLeft) > 0.0) && (norm180 (zone->lonRight) < 0.0)) {
      zone -> anteMeridian = true;
   }
   else {
      zone -> anteMeridian = false;
      zone->lonLeft = norm180 (zone->lonLeft);
      zone->lonRight = norm180 (zone->lonRight);
   }
   zone->latMin = fmin (lat1, lat2);
   zone->latMax = fmax (lat1, lat2);

   codes_handle_delete (h);
   return true;
}

/*! Find index in gribData. Reject invalid coordinates and unknown times
    before any assignment, even when an extra time plane is allocated. */
static inline long indexOf (long timeStep, double lat, double lon, const Zone *zone) {
   const long iLat = indLat (lat, zone);
   const long iLon = indLon (lon, zone);
   if (iLat < 0 || iLat >= zone->nbLat || iLon < 0 || iLon >= zone->nbLon) {
      fprintf (stderr, "In indexOf: coordinates outside grid: lat %.6f lon %.6f\n", lat, lon);
      return -1;
   }
   size_t iT = 0;
   for (; iT < zone->nTimeStamp; iT++) {
      if (timeStep == zone->timeStamp[iT]) break;
   }
   if (iT == zone->nTimeStamp) {
      fprintf (stderr, "In indexOf: unknown timeStep %ld\n", timeStep);
      return -1;
   }
   return (long)((iT * (size_t)zone->nbLat + (size_t)iLat) * (size_t)zone->nbLon + (size_t)iLon);
}

/*! read grib file using eccodes C API 
   return true if OK */
static bool readGribAllInto (const char *fileName, Zone *zone, int iFlow, int iDest) {
   if (iFlow != WIND && iFlow != CURRENT) return false;
   if (iDest < 0 || iDest >= N_GRIB_DATA) return false;
   if ((iFlow == WIND && par.constWindTws > 0) || (iFlow == CURRENT && par.constCurrentS > 0)) { // constant wind or current. Dont read file
      initZone (zone);
      return true;
   }
   FILE* f = NULL;
   int err = 0;
   long iGrib;
   long bitmapPresent  = 0, timeStep, oldTimeStep;
   double lat, lon, val, indicatorOfParameter;
   char shortName [MAX_SIZE_SHORT_NAME];
   //char str [MAX_SIZE_LINE];
   zone->wellDefined = false;
   if (! readGribLists (fileName, zone)) {
      return false;
   }
   if (! readGribParameters (fileName, zone)) {
      return false;
   }
   if (zone -> nDataDate > 1) {
      fprintf (stderr, "In readGribAll, Error Grib file with more than 1 dataDate not supported nDataDate: %zu\n", 
         zone -> nDataDate);
      return false;
   }

   // Validate dimensions and allocation size before computing linear indices.
   if (zone->nbLat <= 0 || zone->nbLon <= 0 || zone->nTimeStamp == 0 ||
       zone->nTimeStamp > MAX_N_TIME_STAMPS ||
       !isfinite (zone->latMin) || !isfinite (zone->lonLeft) ||
       (zone->nbLat > 1 && (!isfinite (zone->latStep) || zone->latStep <= 0)) ||
       (zone->nbLon > 1 && (!isfinite (zone->lonStep) || zone->lonStep <= 0))) {
      fprintf (stderr, "In readGribAll: invalid grid dimensions or increments\n");
      return false;
   }
   const size_t nLat = (size_t)zone->nbLat, nLon = (size_t)zone->nbLon;
   const size_t nTime = zone->nTimeStamp + 1; // keep the existing allocation policy
   if (nLat > SIZE_MAX / nLon || nLat * nLon > SIZE_MAX / sizeof (FlowP) / nTime ||
       nLat * nLon > (size_t)LONG_MAX / nTime) {
      fprintf (stderr, "In readGribAll: GRIB allocation too large\n");
      return false;
   }
   const size_t nPoints = nLat * nLon * nTime;

   if (tGribData [iDest] != NULL) {
      free (tGribData [iDest]); 
      tGribData [iDest] = NULL;
   }
   if ((tGribData [iDest] = calloc (nPoints, sizeof (FlowP))) == NULL) {
      fprintf (stderr, "In readGribAll, Error calloc tGribData [iDest]\n");
      return false;
   }
   
   // Message handle. Required in all the ecCodes calls acting on a message.
   codes_handle* h = NULL;
   // Iterator on lat/lon/values.
   codes_iterator* iter = NULL;
   if ((f = fopen (fileName, "rb")) == NULL) {
      free (tGribData [iDest]); 
      tGribData [iDest] = NULL;
      fprintf (stderr, "In readGribAll, Error Unable to open file %s\n", fileName);
      return false;
   }
   zone->nMessage = 0;
   zone->allTimeStepOK = true;
   timeStep = zone->timeStamp [0];
   oldTimeStep = timeStep;

   // Loop on all the messages in a file
   while ((h = codes_handle_new_from_file (0, f, PRODUCT_GRIB, &err)) != NULL) {
      if (err != CODES_SUCCESS) CODES_CHECK (err, 0);

      // Check if a bitmap applies
      CODES_CHECK (codes_get_long (h, "bitmapPresent", &bitmapPresent), 0);
      if (bitmapPresent) {
          CODES_CHECK(codes_set_double (h, "missingValue", MISSING), 0);
      }

      rcubeShortName(h, shortName, sizeof shortName);
      CODES_CHECK(codes_get_long (h, "step", &timeStep), 0);

      long progressTime = timeStep - oldTimeStep;

      // check timeStep move well. This test is not very useful.
      if ((timeStep != 0) && (progressTime > 0) &&  // progressTime may regress. ARPEGE case
          (progressTime != zone->intervalBegin) && 
          (progressTime != zone->intervalEnd)
         ) { // check timeStep progress well 

         zone->allTimeStepOK = false;
         fprintf (stderr, "In readGribAll: All time Step Are Not defined message: %d, timeStep: %ld, oldTimeStep: %ld, shortName: %s\n", 
            zone->nMessage, timeStep, oldTimeStep, shortName);
      }
      oldTimeStep = timeStep;

      err = codes_get_double(h, "indicatorOfParameter", &indicatorOfParameter);
      if (err != CODES_SUCCESS) 
         indicatorOfParameter = -1;
 
      // A new iterator on lat/lon/values is created from the message handle h.
      iter = codes_grib_iterator_new(h, 0, &err);
      if (err != CODES_SUCCESS) CODES_CHECK(err, 0);
 
      // Loop on all the lat/lon/values.
      while (codes_grib_iterator_next(iter, &lat, &lon, &val)) {
         if (! (zone -> anteMeridian))
            lon = norm180 (lon);
         // printf ("lon : %.2lf\n", lon);
         iGrib = indexOf (timeStep, lat, lon, zone);
   
         if (iGrib <= -1) {
            fprintf (stderr, "In readGribAll: Error iGrib : %ld\n", iGrib); 
            free (tGribData [iDest]); 
            tGribData [iDest] = NULL;
            codes_grib_iterator_delete (iter);
            codes_handle_delete (h);
            iter = NULL;
            h = NULL;
            fclose (f);
            return false;
         }
         // printf("%.2f %.2f %.2lf %ld %ld %s\n", lat, lon, val, timeStep, iGrib, shortName);
         if ((strcmp (shortName, "10u") == 0) || (strcmp (shortName, "ucurr") == 0))
            tGribData [iDest] [iGrib].u = val;
         else if ((strcmp (shortName, "10v") == 0) || (strcmp (shortName, "vcurr") == 0))
            tGribData [iDest] [iGrib].v = val;
         else if (strcmp (shortName, "gust") == 0)
            tGribData [iDest] [iGrib].g = val;
         else if (strcmp (shortName, "swh") == 0)     // waves
            tGribData [iDest] [iGrib].w = val;
         else if (indicatorOfParameter == GUST_GFS)   // find gust in GFS file specific parameter = 180
            tGribData [iDest] [iGrib].g = val;
      }
      codes_grib_iterator_delete (iter);
      codes_handle_delete (h);
      iter = NULL;
      h = NULL;
      // printf ("nMessage: %d\n", zone->nMessage);
      zone->nMessage += 1;
   }
   // printf ("readGribAll:%s done.\n", fileName);
 
   fclose (f);
   zone->wellDefined = true;
   return true;
}


/* Compatibility wrapper: unchanged behavior for existing callers. */
bool readGribAll (const char *fileName, Zone *zone, int iFlow) {
   return readGribAllInto (fileName, zone, iFlow, iFlow);
}
/* Load previous GFS wind into the dedicated VR slot. */
bool readGribVRold(const char *fileName, Zone *zone) {
    return readGribAllInto(fileName, zone, WIND, WIND_VR_OLD);
}
