#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <time.h>
#include <math.h>
#include <sys/stat.h>
#include "glibwrapper.h"
#include "r3types.h"
#include "r3util.h"
#include "inline.h"
#include "readgriball.h"

#define  EPSILON 0.001                 // for approximat value
                                       //
typedef struct {
   double u, v, g, w;
} FlowValues;

/*! return difference in hours between two zones (current zone and Wind zone) */
double zoneTimeDiff (const Zone *zone1, const Zone *zone0) {
   if (zone1->wellDefined && zone0->wellDefined) {
      time_t time1 = gribDateTimeToEpoch (zone1->dataDate [0], zone1->dataTime [0]);
      time_t time0 = gribDateTimeToEpoch (zone0->dataDate [0], zone0->dataTime [0]);
      return (time1 - time0) / 3600.0;
   }
   else return 0;
} 

/*! return array of outNvalues floats
   n = nTimeStamp * nbLat * nbLon * nShortNames
   values = [u1, v0, g0, w0,  u1, v1, g1, w1,  ...]
   g, w are optionnal
*/
float *buildUVGWarray(const Zone *zone, const char *initialOfNames, const FlowP *gribData, size_t *outNValues) {
   size_t nPoints = zone->nTimeStamp * zone->nbLat * zone->nbLon;
   *outNValues = 0;
   if (! strchr(initialOfNames, 'u') || ! strchr(initialOfNames, 'v')) { // u, v should be present
   fprintf (stderr, "In buildUVGWarray: missing u or v in \"%s\"\n", initialOfNames);
      return NULL; 
   }
   bool hasG = (strchr(initialOfNames, 'g') != NULL);
   bool hasW = (strchr(initialOfNames, 'w') != NULL);
   size_t nComp = 2; // u, v
   if (hasG) nComp += 1;
   if (hasW) nComp += 1;

   size_t nValues = nPoints * nComp;

   float *arr = malloc(nValues * sizeof(float));
   if (!arr) {
      perror ("In buildUVGWarray: malloc");
      return NULL;
   }
   
   size_t idx = 0;
   long iGrib;

   for (size_t k = 0; k < zone->nTimeStamp; k++) {
      for (long i = 0; i < zone->nbLat; i++) {
         for (long j = 0; j < zone->nbLon; j++) {
            iGrib = (k * zone->nbLat * zone->nbLon) + (i * zone->nbLon) + j;
            arr[idx++] = gribData[iGrib].u;           // u allways sent
            arr[idx++] = gribData[iGrib].v;           // v allways sent
            if (hasG) arr[idx++] = gribData[iGrib].g; // g is an option
            if (hasW) arr[idx++] = gribData[iGrib].w; // w is an option
         }
      }
   }
   *outNValues = idx;
   return arr;
}

/*! print Grib u v ... for all lat lon time information */
void printGrib (const Zone *zone, const FlowP *gribData) {
   long iGrib;
   printf ("printGribAll\n");
   for (size_t  k = 0; k < zone->nTimeStamp; k++) {
      double t = zone->timeStamp [k];
      printf ("Time: %.0lf\n", t);
      printf ("lon   lat   u     v     g     w\n");
      for (int i = 0; i < zone->nbLat; i++) {
         for (int j = 0; j < zone->nbLon; j++) {
	         iGrib = (k * zone->nbLat * zone->nbLon) + (i * zone->nbLon) + j;
            printf (" %6.2f %6.2f %6.2f %6.2f %6.2f %6.2f\n", \
               zone->lonLeft + j * zone->lonStep, \
               zone->latMin + i * zone->latStep, \
               gribData [iGrib].u, \
               gribData [iGrib].v, \
               gribData [iGrib].g, \
               gribData [iGrib].w);
         }
      }
      printf ("\n");
   }
}

/* true if all value seem OK */
static bool checkGrib (const Zone *zone, int iFlow, CheckGrib *check) {
   const int maxUV = 100;
   const int maxW = 20;
   memset (check, 0, sizeof (CheckGrib));
   for (size_t iGrib = 0; iGrib < zone->nTimeStamp * zone->nbLat * zone->nbLon; iGrib += 1) {
      if ((fabs(tGribData [iFlow] [iGrib].u - MISSING) < EPSILON)) check->uMissing += 1;
      else if (fabs (tGribData [iFlow] [iGrib].u) > maxUV) check->uStrange += 1;
   
      if (fabs(tGribData [iFlow] [iGrib].v - MISSING) < EPSILON) check->vMissing += 1;
      else if (fabs (tGribData [iFlow] [iGrib].v) > maxUV) check->vStrange += 1;

      if (fabs(tGribData [iFlow] [iGrib].w - MISSING) < EPSILON) check->wMissing += 1;
      else if ((tGribData [iFlow] [iGrib].w > maxW) ||  (tGribData [iFlow] [iGrib].w < 0)) check->wStrange += 1;

      if (fabs (tGribData [iFlow] [iGrib].g - MISSING) < EPSILON) check->gMissing += 1;
      else if ((tGribData [iFlow] [iGrib].g > maxUV) || (tGribData [iFlow] [iGrib].g < 0)) check->gStrange += 1;


   }
   return (check->uMissing == 0) && (check->vMissing == 0) && (check->gMissing == 0) /* && (check->wMissing == 0)*/ && 
          (check->uStrange == 0) && (check->vStrange == 0) && (check->gStrange == 0) && (check->wStrange == 0);
}

/*! true if (wind) zone and currentZone intersect in geography */
static bool geoIntersectGrib (const Zone *zone1, const Zone *zone2) {
	return 
	  ((zone2->latMin < zone1 -> latMax) &&
	   (zone2->latMax > zone1 -> latMin) &&
	   (zone2->lonLeft < zone1 -> lonRight) &&
	   (zone2->lonRight > zone1 -> lonLeft));
}

/*! true if (wind) zone and zone 2 intersect in time */
static bool timeIntersectGrib (const Zone *zone1, const Zone *zone2) {
   if (zone1->nTimeStamp == 0 || zone2->nTimeStamp == 0) return false;
	const time_t timeMin1 = gribDateTimeToEpoch (zone1->dataDate [0], zone1->dataTime [0]);
	const time_t timeMin2 = gribDateTimeToEpoch (zone2->dataDate [0], zone2->dataTime [0]);
	const time_t timeMax1 = timeMin1 + 3600 * (zone1-> timeStamp [zone1 -> nTimeStamp -1]);
	const time_t timeMax2 = timeMin2 + 3600 * (zone2-> timeStamp [zone2 -> nTimeStamp -1]);
	return (timeMin2 < timeMax1) && (timeMax2 > timeMin1);
}

/*! check if time steps are regular */
static bool timeStepRegularGrib (const Zone *zone) {
   if (zone->nTimeStamp  < 2) return true;
   for (size_t i = 1; i < zone->intervalLimit; i++) {
      if ((zone->timeStamp [i] - zone->timeStamp [i-1]) != zone->intervalBegin) {
         return false;
      }
   }
   for (size_t i = zone->intervalLimit; i < zone->nTimeStamp - 1; i++) {
      if ((zone->timeStamp [i] - zone->timeStamp [i-1]) != zone->intervalEnd) {
         return false;
      }
   }
   return true;
}

/*! true if u and v (or uCurr, vCurr) are in zone */
bool uvPresentGrib (const Zone *zone) {
   bool uPresent = false, vPresent = false;
   for (size_t i = 0; i < zone->nShortName; i++) {
      if ((strcmp (zone->shortName [i], "10u") == 0) || (strcmp (zone->shortName [i], "u") == 0) ||
		   (strcmp (zone->shortName [i], "ucurr") == 0)) 
		uPresent = true;
      if ((strcmp (zone->shortName [i], "10v") == 0)  || (strcmp (zone->shortName [i], "v") == 0) || 
		   (strcmp (zone->shortName [i], "vcurr") == 0)) 
		vPresent = true;
   }
   return uPresent && vPresent;
}

/*! true if shortname in zone */
bool isPresentGrib (const Zone *zone, const char *name) {
   for (size_t i = 0; i < zone->nShortName; i++) {
      if (strcmp (zone->shortName [i], name) == 0) return true;
   }
   return false;
}

/*! check Grib information and write (add) report in the buffer
    return false if something wrong  */
static bool checkGribInfoToStr (int type, Zone *zone, char *buffer, size_t maxLen) {
   CheckGrib sCheck;
   bool OK = true;
   char str [MAX_SIZE_LINE] = "";
   const char *separator = "----------------------------------------------------------------------------------"; 
   snprintf (str, MAX_SIZE_LINE, "\n%s\nCheck Grib Info: %s\n%s\n", separator, (type == WIND) ? "Wind" : "Current", separator);
   strlcat (buffer, str, maxLen);

   if (zone->nbLat <= 0) {
      snprintf (str, MAX_SIZE_LINE, "No %s grib available\n", (type == WIND) ? "Wind" : "Current");
      strlcat (buffer, str, maxLen);
      return true;
   }
   if ((zone->nDataDate != 1) || (zone->nDataTime != 1)) {
	   OK = false;
      snprintf (str, MAX_SIZE_LINE, "Expected nDataDate = 1 and nDataTime = 1. nDataDate: %zu, nDataTime: %zu\n", zone->nDataDate, zone->nDataTime);
      strlcat (buffer, str, maxLen);
   }
   if (zone->stepUnits != 1) {
	   OK = false;
      snprintf (str, MAX_SIZE_LINE, "Expected stepUnits = 1, stepUnits = %ld\n", zone->stepUnits);
      strlcat (buffer, str, maxLen);
   }
   if (zone->numberOfValues != zone->nbLon * zone->nbLat) {
	   OK = false;
      snprintf (str, MAX_SIZE_LINE, "Expected numberofValues = nbLon x nbLat = %ld, but numberOfValues = %ld\n",\
         zone->nbLon * zone->nbLat, zone->numberOfValues);
      strlcat (buffer, str, maxLen);
   }
   if (! (fabs ((zone->lonRight - zone->lonLeft) - zone->lonStep * (zone->nbLon - 1)) < EPSILON)) {
	   OK = false;
      snprintf (str, MAX_SIZE_LINE, "Expected difference between lonLeft and lonRight is %.2lf, found: %.2lf\n",\
         (zone->lonStep * (zone->nbLon - 1)), zone->lonRight - zone->lonLeft);
      strlcat (buffer, str, maxLen);
   }
   if (! (fabs((zone->latMax - zone->latMin) - (zone->latStep * (zone->nbLat - 1)) ) < EPSILON )) {
	   OK = false;
      snprintf (str, MAX_SIZE_LINE, "Expected difference between latMax and latMin is %.2lf, found: %.2lf\n",\
         (zone->latStep * (zone->nbLat - 1)), zone->latMax - zone->latMin);
      strlcat (buffer, str, maxLen);
   }
   if (zone->nTimeStamp < 1 || zone->nbLon <= 0 ||
       !zone->wellDefined || tGribData[type] == NULL) {
      snprintf (str, MAX_SIZE_LINE, "GRIB data unavailable or undefined\n");
      strlcat (buffer, str, maxLen);
      return false;
   }

   const size_t nVal = zone->nTimeStamp * (size_t)zone->nbLat * (size_t)zone->nbLon;
   snprintf (str, MAX_SIZE_LINE, "n Val Values: %zu\n", nVal);
   strlcat (buffer, str, maxLen);
   snprintf (str, MAX_SIZE_LINE, "%s\n", zone->allTimeStepOK ? "Zone well defined" : "All Zone TimeSteps are not defined");

   strlcat (buffer, str, maxLen);
   
   if (!uvPresentGrib (zone)) { 
	   OK = false;
      snprintf (str, MAX_SIZE_LINE, "lack u or v\n");
      strlcat (buffer, str, maxLen);
   }
   
   if (! timeStepRegularGrib (zone)) {
      OK = false;
	   snprintf (str, MAX_SIZE_LINE, "timeStep is NOT REGULAR !!!\n");
      strlcat (buffer, str, maxLen);
   }
   
   // Check meteorological values; spatial indices are checked during loading.
   if (! checkGrib (zone, type, &sCheck)) {
      OK = false;
      snprintf (str, MAX_SIZE_LINE, "u missing Values: %d, ratio: %.2lf %% \n", sCheck.uMissing, 100 * (double)sCheck.uMissing/(double) (nVal));
      strlcat (buffer, str, maxLen);
      snprintf (str, MAX_SIZE_LINE, "u strange Values: %d, ratio: %.2lf %% \n", sCheck.uStrange, 100 * (double)sCheck.uStrange/(double) (nVal));
      strlcat (buffer, str, maxLen);

      snprintf (str, MAX_SIZE_LINE, "v missing Values: %d, ratio: %.2lf %% \n", sCheck.vMissing, 100 * (double)sCheck.vMissing/(double) (nVal));
      strlcat (buffer, str, maxLen);
      snprintf (str, MAX_SIZE_LINE, "v strange Values: %d, ratio: %.2lf %% \n", sCheck.vStrange, 100 * (double)sCheck.vStrange/(double) (nVal));
      strlcat (buffer, str, maxLen);

      if (type == WIND) {
         snprintf (str, MAX_SIZE_LINE, "w missing Values: %d, ratio: %.2lf %% \n", sCheck.wMissing, 100 * (double)sCheck.wMissing/(double) (nVal));
         strlcat (buffer, str, maxLen);
         
         snprintf (str, MAX_SIZE_LINE, "w strange Values: %d, ratio: %.2lf %% \n", sCheck.wStrange, 100 * (double)sCheck.wStrange/(double) (nVal));
         strlcat (buffer, str, maxLen);

         snprintf (str, MAX_SIZE_LINE, "g missing Values: %d, ratio: %.2lf %% \n", sCheck.gMissing, 100 * (double)sCheck.gMissing/(double) (nVal));
         strlcat (buffer, str, maxLen);
         snprintf (str, MAX_SIZE_LINE, "g strange Values: %d, ratio: %.2lf %% \n", sCheck.gStrange, 100 * (double)sCheck.gStrange/(double) (nVal));
         strlcat (buffer, str, maxLen);
      }
   } 
   return OK;
}

/*! check Grib information and write report in the buffer
    return false if something wrong  */
bool checkGribToStr (bool hasCurrentGrib, char *buffer, size_t maxLen) {
   char str [MAX_SIZE_LINE] = "";
   buffer [0] = '\0';

   bool OK = (checkGribInfoToStr (WIND, &zone, buffer, maxLen));
   if (OK) buffer [0] = '\0';
   if (!hasCurrentGrib) return OK;
   if (! checkGribInfoToStr (CURRENT, &currentZone, buffer, maxLen)) OK = false;
   if (OK) buffer [0] = '\0';

   if (currentZone.nbLat > 0) { // current exist
      // check geo intersection between current and wind
      if (! geoIntersectGrib (&zone, &currentZone)) {
         OK = false;
         snprintf (str, MAX_SIZE_LINE, "\nCurrent and wind grib have no common geo\n");
         strlcat (buffer, str, maxLen);
      }
      // check time intersection between current and wind
      if (! timeIntersectGrib (&zone, &currentZone)) {
         OK = false;
	      snprintf (str, MAX_SIZE_LINE, "\nCurrent and wind grib have no common time\n");
         strlcat (buffer, str, maxLen);
      }
   }
   return OK;
}

/*! find iTinf and iTsup in order t : zone.timeStamp [iTInf] <= t <= zone.timeStamp [iTSup] */
static inline void findTimeAround (double t, int *iTInf, int *iTSup, const Zone *zone) { 
   size_t k;
   if (t <= zone->timeStamp [0]) {
      *iTInf = 0;
      *iTSup = 0;
      return;
   }
   for (k = 0; k < zone->nTimeStamp; k++) {
      if (t == zone->timeStamp [k]) {
        *iTInf = k;
	      *iTSup = k;
	      return;
      }
      if (t < zone->timeStamp [k]) {
         *iTInf = k - 1;
         *iTSup = k;
         return;
      }
   }
   *iTInf = zone->nTimeStamp -1;
   *iTSup = zone->nTimeStamp -1;
}

/*! Locate a coordinate on one regular grid axis, relative to its origin.
    The two indices always stay inside [0, n-1], including at grid edges.
    A singleton axis needs no interpolation (its increment may be zero). */
static inline void flowAxis (double coord, double origin, double last,
   double step, size_t n, size_t *i0, size_t *i1, double *f) {

   *f = 0.0;
   if (n == 1 || coord <= origin) {
      *i0 = *i1 = 0;
      return;
   }
   if (coord >= last) {
      *i0 = *i1 = n - 1;
      return;
   }

   const double pos = (coord - origin) / step;
   if (pos >= (double) (n - 1)) {
      *i0 = *i1 = n - 1;
      return;
   }

   *i0 = (size_t) pos; // pos is nonnegative, so truncation is floor()
   *f = pos - (double) *i0;

   // Remove rounding noise at exact grid nodes (especially decimal increments).
   const double nodeEpsilon = 1e-9; // in grid-index units, not degrees
   if (*f >= 1.0 - nodeEpsilon) {
      *i0 += 1;
      *f = 0.0;
   }
   else if (*f <= nodeEpsilon) {
      *f = 0.0;
   }
   *i1 = (*f == 0.0) ? *i0 : *i0 + 1;
}

/*! Linear interpolation with an already computed fraction. */
static inline double flowLerp (double a, double b, double f) {
   return (f == 0.0) ? a : a + f * (b - a);
}

/*! Bilinear interpolation on one grid cell (00: SW, 10: SE, 01: NW, 11: NE). */
static inline double flowBilinear (double p00, double p10, double p01,
   double p11, double fx, double fy) {
   return flowLerp (flowLerp (p00, p10, fx), flowLerp (p01, p11, fx), fy);
}

/*! Spatial interpolation on a single forecast time plane.
    Only the meteorological components of FlowP are used. */
static inline FlowValues flowAtTime (const FlowP *data, size_t i00, size_t i10,
   size_t i01, size_t i11, double fx, double fy) {

   const FlowP *p00 = &data[i00];
   const FlowP *p10 = &data[i10];
   const FlowP *p01 = &data[i01];
   const FlowP *p11 = &data[i11];

   return (FlowValues) {
      .u = flowBilinear (p00->u, p10->u, p01->u, p11->u, fx, fy),
      .v = flowBilinear (p00->v, p10->v, p01->v, p11->v, fx, fy),
      .g = flowBilinear (p00->g, p10->g, p01->g, p11->g, fx, fy),
      .w = flowBilinear (p00->w, p10->w, p01->w, p11->w, fx, fy)
   };
}

/*! Interpolate u, v, g (gust), w (waves) at lat, lon and time t.
    Spatial indices and fractions depend only on Zone geometry.
    Keep the existing zone and forecast-time boundary policies. */
static bool findFlow (double lat, double lon, double t, double *rU, double *rV,
   double *rG, double *rW, Zone *zone, const FlowP *gribData) {

   if (!zone->wellDefined || gribData == NULL ||
       zone->nbLat <= 0 || zone->nbLon <= 0 ||
       zone->nTimeStamp == 0 || zone->nTimeStamp > MAX_N_TIME_STAMPS ||
       !isfinite (lat) || !isfinite (lon) || !isfinite (t) || t < 0 ||
       !isfinite (zone->latMin) || !isfinite (zone->latMax) ||
       !isfinite (zone->lonLeft) || !isfinite (zone->lonRight) ||
       zone->latMax < zone->latMin || zone->lonRight < zone->lonLeft ||
       (zone->nbLat > 1 && (!isfinite (zone->latStep) || zone->latStep <= 0)) ||
       (zone->nbLon > 1 && (!isfinite (zone->lonStep) || zone->lonStep <= 0)) ||
       (!isInZone (lat, lon, zone) && par.constWindTws == 0)) {
      *rU = 0; *rV = 0; *rG = 0; *rW = 0;
      return false;
   }

   // Longitude convention is that of Zone/isInZone (unchanged).
   // In particular, do not introduce a new cyclic/antimeridian policy here.
   const size_t nLat = (size_t) zone->nbLat, nLon = (size_t) zone->nbLon;
   const size_t planeSize = nLat * nLon;
   size_t iLat0, iLat1, iLon0, iLon1;
   double fx, fy;
   flowAxis (lat, zone->latMin, zone->latMax, zone->latStep, nLat, &iLat0, &iLat1, &fy);
   flowAxis (lon, zone->lonLeft, zone->lonRight, zone->lonStep, nLon, &iLon0, &iLon1, &fx);

   const size_t i00 = iLat0 * nLon + iLon0;
   const size_t i10 = iLat0 * nLon + iLon1;
   const size_t i01 = iLat1 * nLon + iLon0;
   const size_t i11 = iLat1 * nLon + iLon1;

   int iT0, iT1;
   findTimeAround (t, &iT0, &iT1, zone);
   const FlowValues p0 = flowAtTime (gribData + (size_t) iT0 * planeSize,
      i00, i10, i01, i11, fx, fy);

   // Exact timestamp (also first/last timestamp clamping): no second read.
   if (iT0 == iT1 || zone->timeStamp[iT0] == zone->timeStamp[iT1]) {
      *rU = p0.u; *rV = p0.v; *rG = p0.g; *rW = p0.w;
      return true;
   }

   // Reuse both spatial fractions and the four indices at the next time.
   const FlowValues p1 = flowAtTime (gribData + (size_t) iT1 * planeSize,
      i00, i10, i01, i11, fx, fy);
   const double t0 = zone->timeStamp[iT0], t1 = zone->timeStamp[iT1];
   const double ft = (t - t0) / (t1 - t0);
   *rU = flowLerp (p0.u, p1.u, ft);
   *rV = flowLerp (p0.v, p1.v, ft);
   *rG = flowLerp (p0.g, p1.g, ft);
   *rW = flowLerp (p0.w, p1.w, ft);
   return true;
}

/*! use findflow to get wind and waves 
void oldFindWindGrib (double lat, double lon, double t, double *u, double *v, \
   double *gust, double *w, double *twd, double *tws ) {
   if (par.constWindTws != 0) {
      *twd = par.constWindTwd;
      *tws = par.constWindTws;
	    *u = - KN_TO_MS * par.constWindTws * sin (DEG_TO_RAD * par.constWindTwd);
	    *v = - KN_TO_MS * par.constWindTws * cos (DEG_TO_RAD * par.constWindTwd);
      *w = 0;
      *gust = hypot (*u, *v); // m/s
      return;
   }
   findFlow (lat, lon, t, u, v, gust, w, &zone, tGribData [WIND]);
   *twd = fTwd (*u, *v);
   *tws = fTws (*u, *v);
   if (par.constWave < 0) *w = 0;
   else if (par.constWave != 0) *w = par.constWave;
} */


/*! Get wind and waves, with optional VR blending */
void findWindGrib(double lat, double lon, double t, double *u, double *v,
    double *gust, double *w, double *twd, double *tws) {
    if (par.constWindTws != 0) {
        *twd = par.constWindTwd;
        *tws = par.constWindTws;
        *u = -KN_TO_MS * par.constWindTws * sin(DEG_TO_RAD * par.constWindTwd);
        *v = -KN_TO_MS * par.constWindTws * cos(DEG_TO_RAD * par.constWindTwd);
        *w = 0;
        *gust = hypot(*u, *v); // m/s
        return;
    }

    // Normal mode: existing behavior
    if (!par.VR) { 
       findFlow(lat, lon, t, u, v, gust, w, &zone, tGribData[WIND]);
        *twd = fTwd(*u, *v);
        *tws = fTws(*u, *v);
        if (par.constWave < 0) *w = 0;
        else if (par.constWave != 0) *w = par.constWave;
        return;
    }

    // VR mode: blend two GFS wind fields
    double uRecent = 0, vRecent = 0;
    double uOld = 0, vOld = 0;
    double gustRecent = 0, gustOld = 0, dummyW = 0;

    *u = *v = *gust = *w = 0;
    *twd = *tws = 0;

    if (tGribData[WIND] == NULL || tGribData[WIND_VR_OLD] == NULL || zone.nTimeStamp == 0 || zoneVRold.nTimeStamp == 0) return;

    time_t originRecent = gribDateTimeToEpoch(zone.dataDate[0], zone.dataTime[0]);

    time_t originOld = gribDateTimeToEpoch(zoneVRold.dataDate[0], zoneVRold.dataTime[0]);

    double tOld = t + difftime(originRecent, originOld) / 3600.0;

    // findTimeAround() clamps outside the forecast window. Check both time windows explicitly.
    bool recentOK = t >= zone.timeStamp[0] && t <= zone.timeStamp[zone.nTimeStamp - 1];

    bool oldOK = tOld >= zoneVRold.timeStamp[0] && tOld <= zoneVRold.timeStamp[zoneVRold.nTimeStamp - 1];

    if (recentOK) recentOK = findFlow(lat, lon, t, &uRecent, &vRecent, &gustRecent, &dummyW, &zone, tGribData[WIND]);

    if (oldOK) oldOK = findFlow(lat, lon, tOld, &uOld, &vOld, &gustOld, &dummyW, &zoneVRold, tGribData[WIND_VR_OLD]);

    if (recentOK && oldOK) {
        double alpha = par.alphaVR;
        *u = alpha * uRecent + (1.0 - alpha) * uOld;
        *v = alpha * vRecent + (1.0 - alpha) * vOld;
    }
    else if (recentOK) {
        *u = uRecent;
        *v = vRecent;
    }
    else if (oldOK) {
        *u = uOld;
        *v = vOld;
    }
    else {
        return;
    }

    *twd = fTwd(*u, *v);
    *tws = fTws(*u, *v);

    // No waves or gusts in VR mode
    *w = 0;
    *gust = recentOK ? gustRecent : gustOld;
}

/*! use findflow to get current */
void findCurrentGrib (double lat, double lon, double t, double *uCurr,\
   double *vCurr, double *tcd, double *tcs) {

   double gust, bidon;
   *uCurr = 0;
   *vCurr = 0;
   *tcd = 0;
   *tcs = 0;
   if (par.constCurrentS != 0) {
      *uCurr = -KN_TO_MS * par.constCurrentS * sin (DEG_TO_RAD * par.constCurrentD);
      *vCurr = -KN_TO_MS * par.constCurrentS * cos (DEG_TO_RAD * par.constCurrentD);
      *tcd = par.constCurrentD; // direction
      *tcs = par.constCurrentS; // speed
      return;
   }
   if (!currentZone.wellDefined || currentZone.nTimeStamp == 0) return;
   if (t < currentZone.timeStamp[0] || t > currentZone.timeStamp[currentZone.nTimeStamp - 1]) return;

   findFlow (lat, lon, t, uCurr, vCurr, &gust, &bidon, &currentZone, tGribData [CURRENT]);
   *tcd = fTwd (*uCurr, *vCurr);
   *tcs = fTws (*uCurr, *vCurr);
}

/*! write Grib information in string */
char *gribToStr (const Zone *zone, char *str, size_t maxLen) {
   char line [MAX_SIZE_LINE] = "";
   char strTmp [MAX_SIZE_LINE] = "";
   char strLat0 [MAX_SIZE_NAME] = "", strLon0 [MAX_SIZE_NAME] = "";
   char strLat1 [MAX_SIZE_NAME] = "", strLon1 [MAX_SIZE_NAME] = "";
   char centreName [MAX_SIZE_NAME] = "";
   
   for (size_t i = 0; i < sizeof(meteoTab) / sizeof(meteoTab[0]); i++) // search name of center
     if (meteoTab [i].id == zone->centreId) 
        strlcpy (centreName, meteoTab [i].name, sizeof (centreName));
         
   newDate (zone->dataDate [0], zone->dataTime [0]/100.0, strTmp, sizeof (strTmp));
   snprintf (str, maxLen, "Centre ID: %ld %s   %s   Ed number: %ld\nnMessages: %d\nstepUnits: %ld\n# values : %ld\n",\
      zone->centreId, centreName, strTmp, zone->editionNumber, zone->nMessage, zone->stepUnits, zone->numberOfValues);
   snprintf (line, MAX_SIZE_LINE, "Zone From: %s, %s To: %s, %s\n",\
      latToStr (zone->latMin, par.dispDms, strLat0, sizeof (strLat0)),\
      lonToStr (zone->lonLeft, par.dispDms, strLon0, sizeof (strLon0)),\
      latToStr (zone->latMax, par.dispDms, strLat1, sizeof (strLat1)),\
      lonToStr (zone->lonRight, par.dispDms, strLon1, sizeof (strLon1)));
   strlcat (str, line, maxLen);   
   snprintf (line, MAX_SIZE_LINE, "LatStep  : %04.4f° LonStep: %04.4f°\n", zone->latStep, zone->lonStep);
   strlcat (str, line, maxLen);   
   snprintf (line, MAX_SIZE_LINE, "Nb Lat   : %ld      Nb Lon : %ld\n", zone->nbLat, zone->nbLon);
   strlcat (str, line, maxLen);   
   if (zone->nTimeStamp < 8) {
      snprintf (line, MAX_SIZE_LINE, "TimeStamp List of %zu : [ ", zone->nTimeStamp);
      strlcat (str, line, maxLen);   
      for (size_t k = 0; k < zone->nTimeStamp; k++) {
         snprintf (line, MAX_SIZE_LINE, "%ld ", zone->timeStamp [k]);
         strlcat (str, line, maxLen);   
      }
      strlcat (str, "]\n", maxLen);
   }
   else {
      snprintf (line, MAX_SIZE_LINE, "TimeStamp List of %zu : [%ld, %ld, ..%ld]\n", zone->nTimeStamp,\
         zone->timeStamp [0], zone->timeStamp [1], zone->timeStamp [zone->nTimeStamp - 1]);
      strlcat (str, line, maxLen);   
   }

   snprintf (line, MAX_SIZE_LINE, "Shortname List: [ ");
   strlcat (str, line, maxLen);   
   for (size_t k = 0; k < zone->nShortName; k++) {
      snprintf (line, MAX_SIZE_LINE, "%s ", zone->shortName [k]);
      strlcat (str, line, maxLen);   
   }
   strlcat (str, "]\n", maxLen);
   if ((zone->nDataDate > 1) || (zone->nDataTime > 1)) {
      snprintf (line, MAX_SIZE_LINE, "Warning number of Date: %zu, number of Time: %zu\n", zone->nDataDate, zone->nDataTime);
      strlcat (str, line, maxLen);   
   }
   snprintf (line, MAX_SIZE_LINE, "Zone is       :  %s\n", (zone->wellDefined) ? "Well defined" : "Undefined");
   strlcat (str, line, maxLen);   
   return str;
}

/*! write grib meta information in string */
char *gribToStrJson (const char *fileName, char *out, size_t maxLen) {
   char gribName [MAX_SIZE_FILE_NAME];
   char str [MAX_SIZE_TEXT] = "";
   char strTime [MAX_SIZE_DATE];
   char infoStr [MAX_SIZE_LINE] = "";
   struct stat st;
   char str0 [MAX_SIZE_NAME] = "";
   char str1 [MAX_SIZE_NAME] = "";
   char centreName [MAX_SIZE_NAME] = "";
   Zone gZone;

   buildRootName (fileName, gribName, sizeof (gribName));

   if (stat (gribName, &st) != 0) {
      fprintf (stderr, "In gribToStrJson Error stat: %s\n", gribName);
      snprintf (out, maxLen, "{}\n");
      return out;
   }
   if (! readGribLists (gribName, &gZone)) {
      fprintf (stderr, "In gribToStrJson Error reading: %s\n", gribName);
      snprintf (out, maxLen, "{}\n");
      return out;
   }
   if (! readGribParameters (gribName, &gZone)) {
      fprintf (stderr, "In gribToStrJson Error reading: %s\n", gribName);
      snprintf (out, maxLen, "{}\n");
      return out;
   }
   if (gZone.nbLat <= 0 || gZone.nbLon <= 0 || gZone.nTimeStamp == 0) {
      fprintf (stderr, "In gribToStrJson Error no value available in: %s\n", gribName);
      snprintf (out, maxLen, "{}\n");
      return out;
   }
   for (size_t i = 0; i < N_METEO_ADMIN; i++) {// search name of center
      if (meteoTab [i].id == gZone.centreId) {
         strlcpy (centreName, meteoTab [i].name, sizeof (centreName));
         break;
      }
   }
   newDate (gZone.dataDate [0], gZone.dataTime [0]/100.0, str0, sizeof (str0));
   newDate (gZone.dataDate [0], gZone.dataTime [0]/100.0 + gZone.timeStamp [gZone.nTimeStamp -1], str1, sizeof (str1));
   const long epochGribStart = gribDateTimeToEpoch(gZone.dataDate[0], gZone.dataTime[0]);
   const long epochGribEnd = epochGribStart + gZone.timeStamp [gZone.nTimeStamp -1] * 3600; 
   snprintf (out, maxLen, 
      "{\n  \"centreID\": %ld, \"centreName\": \"%s\", \"edNumber\": %ld, \n"
      "  \"runStart\": \"%s\", \"runEnd\": \"%s\", \n"
      "  \"epochGribStart\": %ld,\n"
      "  \"epochGribEnd\": %ld,\n"
      "  \"topLat\": %.6f, \"leftLon\": %.6f, \"bottomLat\": %.6f, \"rightLon\": %.6f, \n"
      "  \"latStep\": %.4f, \"lonStep\": %.4f, \n"
      "  \"nLat\": %ld, \"nLon\": %ld, \"nValues\": %ld, \"nTimeStamp\": %zu,\n"
      "  \"flowPointBytes\": %zu,\n"
      "  \"timeStamps\": [",
      gZone.centreId, centreName, gZone.editionNumber,
      str0, str1,
      epochGribStart,
      epochGribEnd,
      gZone.latMax, gZone.lonLeft, gZone.latMin, gZone.lonRight,
      gZone.latStep, gZone.lonStep,
      gZone.nbLat, gZone.nbLon, gZone.numberOfValues, gZone.nTimeStamp, sizeof (FlowP)
   );

  for (size_t i = 0; i < gZone.nTimeStamp; i += 1) {
      snprintf (str, sizeof (str), "%ld%s", gZone.timeStamp [i], (i < gZone.nTimeStamp -1) ? ", " : ""); // no comma for last
      strlcat (out, str, maxLen);
   }
   strlcat (out, "],\n", maxLen);

   snprintf (str, sizeof (str), "  \"nShortName\": %zu, \"shortNames\": [", gZone.nShortName);
   strlcat (out, str, maxLen);

   for (size_t i = 0; i < gZone.nShortName; i += 1) {
      snprintf (str, sizeof (str), "\"%s\"%s", gZone.shortName [i], (i < gZone.nShortName -1) ? ", " : ""); // no comma for last
      strlcat (out, str, maxLen);
   }
   strlcat (out, "],\n", maxLen);

   epochToStr (st.st_mtime, true, strTime, sizeof strTime);
   char *gribBaseName = g_path_get_basename (fileName);
   snprintf (str, sizeof (str),  "  \"name\": \"%s\", \"fileSize\": %ld, \"fileTime\": \"%s\",\n", 
            gribBaseName, st.st_size, strTime);
   strlcat (out, str, maxLen);
   free (gribBaseName);

   if ((gZone.nDataDate != 1) || (gZone.nDataTime != 1)) {
      snprintf (infoStr, sizeof (infoStr), "Warning number of Date: %zu, number of Time: %zu", gZone.nDataDate, gZone.nDataTime);
   }
   snprintf (str, sizeof (str), "  \"info\": \"%s\"\n}\n", infoStr);
   strlcat (out, str, maxLen);
   return out;
}

