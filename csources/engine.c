/*! \Engine
* tws = True Wind Speed
* twd = True Wind Direction
* twa = True Wind Angle - the angle of the boat to the wind
* sog = Speed over Ground of the boat
* cog = Course over Ground  of the boat
* */
/*! compilation: gcc -c engine.c */
#include <inttypes.h>
#include <float.h>   
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <math.h>
#include "r3types.h"
#include "glibwrapper.h"
#include "inline.h"
#include "r3util.h"
#include "polar.h"
#include "grib.h"

#define MAX_DURATION_HOURS  (16 * 24)           // 16 days in hours for routeAtAngle: twa and hdg)

/*! global variables */
Pp      *isocArray = NULL;                      // compact history; access rows through isochroneAt()
int     *isocSize = NULL;                       // Number of points in each isochrone.
int     maxNIsoc = 0;                           // Max number of isochrones based on based on Grib zone time stamp and isochrone time step
int     nIsoc = 0;                              // total number of isochrones 
Pp      lastClosest;                            // closest point to destination in last isochrone computed

/* Compact history: only committed points, followed by space for the next row.
   Row pointers may move on reserve; retain indices, not pointers, across calls. */
static size_t isocOffset[MAX_N_ISOC];
static size_t isocUsed = 0;
static size_t isocCapacity = 0;

static Pp *isocRow(int index) {
   return isocArray + isocOffset[index];
}

/*! Read-only access to a committed isochrone.
    Pointer valid until next routing operation or releaseIsochrones(). */
const Pp *isochroneAt(int index) {
   if (!isocArray || index < 0 || index >= nIsoc) return NULL;
   return isocRow(index);
}

/*! Bytes allocated for dynamic isochrone history (points and row sizes). */
size_t isochroneStorageBytes(void) {
   return isocCapacity * sizeof(Pp) + (isocSize ? (size_t)maxNIsoc * sizeof(int) : 0);
}

/*! Drop the search history but keep the final track for GPX. */
void releaseIsochrones(void) {
   free(isocArray);
   free(isocSize);
   isocArray = NULL;
   isocSize = NULL;
   isocUsed = isocCapacity = 0;
   nIsoc = maxNIsoc = 0;
}

/*! Reserve the uncommitted next row, with room for its worst case.
    Only committed points count toward the start of the next row. */
static bool reserveIsochrone(int rowLimit) {
   if (!isocSize || nIsoc < 0 || nIsoc >= maxNIsoc ||
       rowLimit < 1 || rowLimit > MAX_SIZE_ISOC_OPT) return false;

   const size_t limit = (size_t)maxNIsoc * MAX_SIZE_ISOC_OPT;
   if (isocUsed > limit || (size_t)rowLimit > limit - isocUsed) return false;
   const size_t needed = isocUsed + (size_t)rowLimit;
   if (needed > isocCapacity) {
      size_t capacity = isocCapacity + isocCapacity / 2;
      if (capacity < needed) capacity = needed;
      if (capacity > limit) capacity = limit;
      if (capacity > SIZE_MAX / sizeof(Pp)) return false;
      Pp *grown = realloc(isocArray, capacity * sizeof(Pp));
      if (!grown) {
         fprintf(stderr, "In reserveIsochrone: allocation failed (%zu points)\n", capacity);
         return false;
      }
      isocArray = grown;
      isocCapacity = capacity;
   }
   isocOffset[nIsoc] = isocUsed;
   return true;
}

static void commitIsochrone(void) {
   isocUsed += (size_t)isocSize[nIsoc];
   ++nIsoc;
}

/*! store sail route calculated in engine.c by routing */  
SailRoute route;
/*! static global variable. If linking issue, remove static */
static double pOrToPDestCog = 0.0;              // cog from pOr to pDest.
static int64_t pId = 1;                          // global ID for points. -1 and 0 are reserved for pOr and pDest
static double tDeltaCurrent = 0.0;              // delta time in hours between wind zone and current zone

/*! Build VMG headings plus direct heading to destination.
    Return the number of distinct headings, in generation order.
*/
static int buildVmgCaps(double twd, double tws, double directCap, double caps[MAX_VMG_CAPS]) {
    static const double capTolerance = 0.5;
    double angle, speed;
    int n = 0;

    // Best upwind VMG
    bestVmg(tws * par.xWind, &polMat, false, &angle, &speed);

    if (speed > 0.0) {
        caps[n++] = norm360(twd - angle);
        caps[n++] = norm360(twd + angle);
    }
    // Best downwind VMG
    bestVmg(tws * par.xWind, &polMat, true, &angle, &speed);

    if (speed > 0.0) {
        caps[n++] = norm360(twd - angle);
        caps[n++] = norm360(twd + angle);
    }
    // Add direct heading if not already present
    directCap = norm360(directCap);

    bool found = false;

    for (int i = 0; i < n; i++) {
        if (fabs(norm180(caps[i] - directCap)) < capTolerance) {
            found = true;
            break;
        }
    }
    if (!found) caps[n++] = directCap;

    // Remove near-duplicate headings in place, preserving generation order.
    int nCaps = 0;
    for (int i = 0; i < n; i++) {
        bool duplicate = false;
        for (int j = 0; j < nCaps; j++) {
            if (fabs(norm180(caps[i] - caps[j])) < capTolerance) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) caps[nCaps++] = caps[i];
    }
    return nCaps;
}

/*! return distance (nm) from point X do segment [AB]. Meaning to foot H, orthogonal projection of X on [AB] */
static inline double distSegmentWithFoot(double latX, double lonX, double latA, double lonA, double latB, double lonB, double *latH, double *lonH) {
   // Conversion degree -> NM
   const double cosLat = cos(latX * DEG_TO_RAD);

   const double xA = lonA * cosLat * 60.0, yA = latA * 60.0;
   const double xB = lonB * cosLat * 60.0, yB = latB * 60.0;
   const double xX = lonX * cosLat * 60.0, yX = latX * 60.0;

   // Vectors AB and AX
   const double ABx = xB - xA, ABy = yB - yA;
   const double AXx = xX - xA, AXy = yX - yA;

   // Scalar projection AX on AB
   const double AB_AB = ABx * ABx + ABy * ABy;
   if (AB_AB == 0.0) { // avoid zero div
       if (latH) *latH = latA;
       if (lonH) *lonH = lonA;
       return hypot(AXx, AXy);
   }

   double t = (AXx * ABx + AXy * ABy) / AB_AB;
   t = CLAMP(t, 0.0, 1.0); // CLAMP to [0 1] interval to stay in AB segment

   const double xH = xA + t * ABx;
   const double yH = yA + t * ABy;

   if (latH) *latH = yH / 60.0;
   if (lonH) *lonH = (cosLat > 0.0) ? (xH / (60.0 * cosLat)) : lonA;

   return hypot(xX - xH, yX - yH);
}

/*! Return maneuver penalty in hours */
static inline double maneuverPenalty (const Pp *pA, int amure, int sail, double twa, bool useMotor) {
   if (useMotor) return 0.0;
   double penalty = 0.0;
   if (amure != pA->amure) penalty = (fabs(twa) < 90.0) ? par.penalty0 : par.penalty1;
   if (sail != pA->sail) penalty += par.penalty2;
   return penalty / 3600.0;
}

/*! Build the next isochrone from isoList.
    par.algo:
       1, 2: standard heading sweep, angular sectors
       3, 4: VMG headings + direct heading, angular sectors
       7, 8: standard heading sweep, parallel bands
    Odd algorithms maximize radial distance.
    Even algorithms maximize VMC.
    Returns the length of the new list, or -1 on error.
*/
static int buildNextIsochrone(const Pp *pOr, const Pp *pDest, const Pp *isoList, int isoLen, double t, double dt,
    Pp *newList, bool optimize) {

    static const double epsilon = 0.01;

    const int nSectors = par.nSectors;
    if (nSectors < 1 || nSectors > MAX_N_SECTORS) return -1;
    const double invThetaStep = nSectors / 360.0;
    const bool radial = (par.algo % 2 != 0);
    const bool parallelMode = (par.algo == 7 || par.algo == 8);
    const double distOrDest = orthoDist(pOr->lat, pOr->lon, pDest->lat, pDest->lon);
    const double bandWidth = MAX(0.01, 2.0 * distOrDest / nSectors);

    Pp newPt;
    int lenNewL = 0;
    // Same first-wins tie-breaking as the former two-pass selection.
    static bool used[2 * MAX_N_SECTORS];
    Pp closest;
    bool hasClosest = false;
    const int nSlots = 2 * nSectors;
    double u, v, gust, w, twa, sog;
    double uCurr = 0.0, vCurr = 0.0;
    double currTwd, currTws, vDirectCap;
    double dLat, dLon, efficiency;
    double waveCorrection, invDenominator, twd, tws;
    int bidon;


    if (!validRoutingAlgo(par.algo)) return -1;
    if (par.cogRange <= 0 || par.cogRange > MAX_COG_RANGE) return -1;
    if (par.cogStep < MIN_COG_STEP) return -1;
    if (isoLen < 0 || isoLen > MAX_SIZE_ISOC_OPT) return -1;
    if (optimize) memset(used, 0, (size_t)nSlots * sizeof used[0]);

    for (int k = 0; k < isoLen; k++) {
        const Pp *isoPt = &isoList[k];
        if (!isInZone(isoPt->lat, isoPt->lon, &zone) && (par.constWindTws == 0)) continue;
        findWindGrib(isoPt->lat, isoPt->lon, t, &u, &v, &gust, &w, &twd, &tws);
        if (tws > par.maxWind) continue;
        if (par.withCurrent) findCurrentGrib(isoPt->lat, isoPt->lon, t - tDeltaCurrent, &uCurr, &vCurr, &currTwd, &currTws);
        vDirectCap = orthoCap(isoPt->lat, isoPt->lon, pDest->lat, pDest->lon);

        const bool useMotor = (maxSpeedInPolarAt(tws * par.xWind, &polMat) <= par.threshold) && (par.motorSpeed > 0);

        invDenominator = 1.0 / MAX(epsilon, cos(DEG_TO_RAD * isoPt->lat));

        if (par.dayEfficiency == par.nightEfficiency) efficiency = par.dayEfficiency;
        else efficiency = isDay(t, zone.dataDate[0], zone.dataTime[0], isoPt->lat, isoPt->lon) ? par.dayEfficiency : par.nightEfficiency;

        // VMG headings for algorithms 3 and 4, otherwise a regular heading sweep.
        const bool vmgMode = (par.algo == 3 || par.algo == 4) && !useMotor;
        double vmgCaps[MAX_VMG_CAPS];
        const double minCog = vDirectCap - par.cogRange;
        const int nCaps = vmgMode
            ? buildVmgCaps(twd, tws, vDirectCap, vmgCaps)
            : (int)floor((2.0 * par.cogRange) / par.cogStep + 1e-9) + 1;

        for (int i = 0; i < nCaps; i++) {
            const double cog = vmgMode ? vmgCaps[i] : norm360(minCog + i * par.cogStep);

            twa = fTwa(cog, twd);

            newPt.amure = (twa > 0.0) ? TRIBORD : BABORD;
            newPt.toIndexWp = pDest->toIndexWp;

            if (useMotor) {
                sog = par.motorSpeed;
                newPt.sail = 0;
            } else {
                int sailChoice;
                sog = efficiency * findPolar(twa, tws * par.xWind, &polMat, &sailPolMat, &sailChoice);
                newPt.sail = sailChoice;
            }

            if (sog <= 0.0) continue;

            newPt.motor = useMotor;

            waveCorrection = 1.0;

            if (par.withWaves && (w > 0.0))
                waveCorrection = findPolar(twa, w, &wavePolMat, NULL, &bidon) / 100.0;

            sog *= waveCorrection;

            const double realDt = dt - maneuverPenalty (isoPt, newPt.amure, newPt.sail, twa, useMotor); 
            dLat = sog * realDt * cos(DEG_TO_RAD * cog);
            dLon = sog * realDt * sin(DEG_TO_RAD * cog) * invDenominator;
            if (par.withCurrent) {
                dLat += MS_TO_KN * vCurr * dt;
                dLon += MS_TO_KN * uCurr * dt * invDenominator;
            }
            newPt.lat = isoPt->lat + dLat / 60.0;
            newPt.lon = isoPt->lon + dLon / 60.0;

            newPt.id = pId++;
            newPt.father = isoPt->id;


            if (par.allwaysSea || isSea(tIsSea, newPt.lat, newPt.lon)) {
               newPt.dd = orthoDist(newPt.lat, newPt.lon, pDest->lat, pDest->lon);
               const double cap = orthoCap(pOr->lat, pOr->lon, newPt.lat, newPt.lon);
               const double alpha = cap - pOrToPDestCog;
               const double newPtToPorDist = orthoDist(newPt.lat, newPt.lon, pOr->lat, pOr->lon);
               newPt.score = radial ? newPtToPorDist * newPtToPorDist
                                    : newPtToPorDist * cos(DEG_TO_RAD * alpha);

               // Compute and store sector index
               if (parallelMode) {
                  // Parallel bands
                  const double lateral = newPtToPorDist * sin(DEG_TO_RAD * alpha);
                  const int iSector = (int) floor(lateral / bandWidth + 0.5) + nSectors / 2;
                  newPt.sector = CLAMP (iSector, 0, nSectors - 1);
               }
               else {
                  // Angular sectors
                  double theta = pOrToPDestCog - cap;
                  if (theta < 0.0) theta += 360.0;
                  else if (theta >= 360.0) theta -= 360.0;
                  newPt.sector = (int) floor((360.0 - theta) * invThetaStep + 0.5);
                  newPt.sector %= nSectors;
               }

               if (lenNewL >= MAX_SIZE_ISOC) {
                  fprintf(stderr, "MAX_SIZE_ISOC reached: opt=%d, nSectors=%d, isoLen=%d, limit=%d\n",
                          par.algo, par.nSectors, isoLen, MAX_SIZE_ISOC);
                  return -1;
               }
               if (!optimize) {
                  // The first row of each leg keeps every candidate, in cap order.
                  if (lenNewL >= MAX_COG_CAPS) return -1;
                  newList[lenNewL] = newPt;
               } else {
                  // Select immediately; no temporary list of all candidates.
                  if (!hasClosest || newPt.dd < closest.dd) {
                     closest = newPt;
                     hasClosest = true;
                  }
                  const int slot = 2 * newPt.sector + (newPt.amure == TRIBORD ? 0 : 1);
                  if (slot < 0 || slot >= nSlots) return -1;
                  if (!used[slot] || newPt.score > newList[slot].score) {
                     newList[slot] = newPt;
                     used[slot] = true;
                  }
               }
               ++lenNewL;
            }
        }
    }
    if (!optimize) return lenNewL;

    // Compact in the original order: sector, starboard, port, then closest.
    int k = 0;
    bool closestSelected = false;
    for (int slot = 0; slot < nSlots; ++slot) {
       if (!used[slot]) continue;
       if (hasClosest && newList[slot].id == closest.id) closestSelected = true;
       newList[k++] = newList[slot];
    }
    if (hasClosest && !closestSelected) newList[k++] = closest;
    return k;
}

/*! find father of point in previous isochrone */
static int findFather (int64_t ptId, int i, int lIsoc) {
    const Pp *iso = isocRow(i);  // Access isoc i
    for (int k = 0; k < lIsoc; k++) {
        if (iso[k].id == ptId) return k;
    }
    fprintf (stderr, "In findFather, Error ptId not found: %" PRId64 ", Isoc No:%d, Isoc Len: %d\n", ptId, i, lIsoc);
    return -1;
}

/*! add additionnal information to the route */
static void statRoute (SailRoute *route) {
   bool manoeuvre;
   const double epsilon = 0.00001; // hours
   const double epsilonSog = 0.001; // hours
   Pp p = {0};
   if (route->n == 0) return;
   fprintf (stdout, "route.n = %d\n", route->n);
   route->dataDate = zone.dataDate [0]; // save Grib origin
   route->dataTime = zone.dataTime [0];
   route->nSailChange = 0;
   route->nAmureChange = 0;
   route->isocTimeStep = par.tStep;
   route->totDist = route->motorDist = route->tribordDist = route->babordDist = 0;
   route-> t[0].stamina = par.staminaVR;
   route -> t[0].time = 0;
   route->distToDest = 0.0;
   double deltaTime;
   double u, v;
   double sog = 0;

   for (int i = 1; i < route->n; i++) {
      manoeuvre = false;
      p.lat = route->t [i-1].lat;
      p.lon = route->t [i-1].lon;

      if ((route->t [i-1].toIndexWp >= 0) && (route->t [i-1].toIndexWp < route->nWayPoints) 
         && (route->t [i-1].toIndexWp != route->t [i].toIndexWp)) {
         fprintf (stdout, "i = %d, WayPoint no: %d\n", i, route-> t[i-1].toIndexWp);
         deltaTime = route->lastStepWpDuration [route-> t[i-1].toIndexWp];
      }
      else if ((i == route->n - 1) && route->destinationReached)
         deltaTime = route->lastStepDuration;
      else deltaTime = par.tStep;
      
      route->t [i].time = route->t [i-1].time + deltaTime;

      route->t [i-1].od = orthoDist (route->t[i-1].lat, route->t[i-1].lon, route->t[i].lat, route->t[i].lon);
      if (deltaTime > epsilon) {
         sog = route->t [i-1].od / deltaTime;
      }
      route->t [i-1].sog = sog;
      if (sog < epsilonSog && i > 1) {
         route->t [i-1].oCap = route->t [i-2].oCap;
         route->t [i-1].lCap = route->t [i-2].lCap;
      }
      else {
         route->t [i-1].lCap = directCap (route->t[i-1].lat, route->t[i-1].lon, route->t[i].lat, route->t[i].lon);
         route->t [i-1].oCap = orthoCap (route->t[i-1].lat, route->t[i-1].lon, route->t[i].lat, route->t[i].lon);
      }
      route->totDist += route->t [i-1].od;
      
      findWindGrib (p.lat, p.lon, par.startTimeInHours + route->t [i-1].time, 
                    &u, &v, &route->t [i-1].g, &route->t [i-1].w, 
                    &route->t [i-1].twd, &route->t [i-1].tws);

      /*double twa = fTwa (route->t[i-1].lCap, route->t[i-1].twd);
      route-> t [i-1].amure = (twa > 0.0) ? TRIBORD : BABORD; // rewrite because bug
      */
      // printf ("i = %d, od = %.2lf, tot = %.2lf\n", i, route->t [i-1].od, route->totDist);
      if ((i > 1) && (route-> t [i-1].sail != route-> t [i-2].sail)) {
         route->t [i-1].stamina = fmax (0.0, route->t [i-2].stamina - 100.0 * fPointLoss (par.shipIndexVR, STAMINA_SAIL, route ->t [i-2].tws));
         manoeuvre = true;
         route->nSailChange += 1;
      }
      if ((i > 1) && (route-> t [i-1].amure != route-> t [i-2].amure)) {
         route->t [i-1].stamina =  fmax (0.0, route->t [i-2].stamina - 100.0 * fPointLoss (par.shipIndexVR, STAMINA_TACK, route ->t [i-2].tws));
         manoeuvre = true;
         route->nAmureChange += 1;
      }
      
      if (route->t [i-1].motor) {
         route->motorDist += route->t [i-1].od;
      }
      else { 
         if (route->t [i-1].amure == TRIBORD)
            route->tribordDist += route->t [i-1].od;
         else if (route->t [i-1].amure == BABORD)
            route->babordDist += route->t [i-1].od;
      }
      // printf ("i-1: %d, amure: %d, stamina: %.2lf, twa: %.2lf\n", i - 1, route-> t [i-1].amure, route->t [i-1].stamina, twa); 
      // route->t [i-1].sail = closestInPolar (twa, route->t[i-1].tws * par.xWind, &sailPolMat); 

      if (! manoeuvre && i > 1) {
         const double recup = fTimeToRecupOnePoint (route->t [i-1].tws); // time in seconds  to get one point
         if (recup > 1.0)
            route-> t [i-1].stamina = fmin (100.0, route-> t [i-2].stamina + 3600.0 * route->isocTimeStep / recup);
      }
   } // end for

   p.lat = route->t [route->n - 1].lat;
   p.lon = route->t [route->n - 1].lon;
   findWindGrib (p.lat, p.lon, par.startTimeInHours + route->t [route->n-1].time, 
                 &u, &v, &route->t [route->n-1].g, 
                 &route->t [route->n-1].w, &route->t [route->n-1].twd, &route->t [route->n-1].tws);

   if (route->n > 1) { 
      route->t [route->n-1].od = 0;
      route->t [route->n-1].sog = route->t [route->n-2].sog;   // convention last destination  has no speed in reality
      route->t [route->n-1].lCap = route->t [route->n-2].lCap; // convention last destination  has no cap in reality
      route->t [route->n-1].oCap = route->t [route->n-2].oCap;
      route->t [route->n-1].sail = route->t [route->n-2].sail; // convention. No need for sail
      route->t [route->n-1].stamina = route->t [route->n-2].stamina;
      if (! route->destinationReached) {
         route->distToDest = orthoDist (route->t [route->n-1].lat, route->t[route->n-1].lon, par.pDest.lat, par.pDest.lon);
      }
   }

   route->duration = route->t [route->n-1].time;

}

/*! store route 
   response false if error */
static bool storeRoute (SailRoute *route, const Pp *pOr, const Pp *pDest) {
   // route->destinationReached = (pDest.id == 0);
   int iFather;
   route->nIsoc = nIsoc;
   route->n =  (pDest->id == 0) ? nIsoc + 2 : nIsoc + 1;

   Pp pt = *pDest;
   Pp ptLast = *pDest;
   route->t [route->n - 1].lat = pDest->lat;
   route->t [route->n - 1].lon = norm180 (pDest->lon);
   route->t [route->n - 1].id = pDest->id;
   route->t [route->n - 1].father = pDest->father;
   route->t [route->n - 1].motor = pDest->motor;
   route->t [route->n - 1].amure = pDest->amure;
   route->t [route->n - 1].toIndexWp = pDest->toIndexWp;
   route->t [route->n - 1].sail = pDest->sail;

   fprintf (stdout, "pDest with id: %" PRId64 ", father: %" PRId64 ", toIndexWp: %d, route.n: %d\n", 
      pDest->id, pDest->father, pDest->toIndexWp, route->n); 

   for (int i = route->n - 3; i >= 0; i--) {
      iFather = findFather (pt.father, i, isocSize[i]);
      //printf ("ISOC: %d, ID: %" PRId64 ", FATHER: %" PRId64 ", TO_INDEX_WP: %d\n", i, pt.id, pt.father, pt.toIndexWp); 
      if (iFather == -1) {
         fprintf (stdout, "In storeRoute: ERROR findFather at isoc: %d\n", i);
         return false;
      }
      pt = isocRow(i)[iFather];
      if ((pt.toIndexWp < -1) || pt.toIndexWp > route->nWayPoints) {
         fprintf (stdout, "In storeRoute: ERROR isoc: %d pt.toIndexWp: %d\n", i, pt.toIndexWp);
      }
      route->t [i+1].lat = pt.lat;
      route->t [i+1].lon = norm180 (pt.lon);
      route->t [i+1].id = pt.id;
      route->t [i+1].father = pt.father;
      route->t [i+1].motor = ptLast.motor;
      route->t [i+1].amure = ptLast.amure;
      route->t [i+1].toIndexWp = ptLast.toIndexWp;
      route->t [i+1].sail = ptLast.sail;
      ptLast = pt;
   }
   route->t [0].lat = pOr->lat;
   route->t [0].lon = norm180 (pOr->lon);
   route->t [0].id = pOr->id;
   route->t [0].father = pOr->father;
   route->t [0].motor = ptLast.motor;
   route->t [0].amure = ptLast.amure;
   route->t [0].toIndexWp = ptLast.toIndexWp;
   route->t [0].sail = ptLast.sail;

   return true;
}

/*! return true if pDest can be reached from pA - in less time than dt
   timeTo give the time to get to pDest 
   motor true if goal reached with motor 
   current not considered for this last step
   maneuver penalties included in timeTo
*/
static inline bool simpleGoalP (const Pp *pA, const Pp *pDest, double t, double dt, double *timeTo,
                   bool *motor, int *amure, int *sail) {
   static const double epsilon = 0.1; // kn
   double u, v, gust, w, twd, tws, sog, efficiency;
   int bidon;
   const double d = orthoDist (pDest->lat, pDest->lon, pA->lat, pA->lon);

   // Cap (COG) from pA to pDest
   const double coeffLat = cos(DEG_TO_RAD * ((pA->lat + pDest->lat) * 0.5));
   const double dLat = pDest->lat - pA->lat;
   const double dLon = (pDest->lon - pA->lon) * coeffLat;
   const double cog = RAD_TO_DEG * atan2(dLon, dLat);

   // Wind & waves  at A point 
   findWindGrib(pA->lat, pA->lon, t, &u, &v, &gust, &w, &twd, &tws);

   // TWA & amure
   const double twa = fTwa(cog, twd);
   *amure = (twa > 0) ? TRIBORD : BABORD;

   // Motor if speed with polar under threshold 
   const bool useMotor = ((maxSpeedInPolarAt(tws * par.xWind, &polMat) <= par.threshold) && (par.motorSpeed > 0.0));
   *motor = useMotor;

   // Day/Night efficiency 
   if (par.dayEfficiency == par.nightEfficiency) efficiency = par.dayEfficiency;
   else efficiency = isDay(t, zone.dataDate[0], zone.dataTime[0], pA->lat, pA->lon) ? par.dayEfficiency : par.nightEfficiency;
   
   // Speed (kn)
   int sailChoice = 0;
   if (useMotor) {
      sog = par.motorSpeed;
      *sail = 0;
   } else {
      sog = efficiency * findPolar(twa, tws * par.xWind, &polMat, &sailPolMat, &sailChoice);
      *sail = sailChoice;
   }

   // Wave Correction
   if (par.withWaves && w > 0.0 ) {
      const double waveCorrection = findPolar(twa, w, &wavePolMat, NULL, &bidon);
      if (waveCorrection > 0.0) sog *= waveCorrection * 0.01;
   }

   if (sog <= epsilon) {
      *timeTo = DBL_MAX; // hours
      return false;
   }
   
   // Time to go to best point in hours
   *timeTo = d / sog + maneuverPenalty (pA, *amure, *sail, twa, useMotor);
   return *timeTo <= dt;
}

/*! Find the best point from which destination is reachable within dt.
 *  Return true only if a valid final leg has been found.
 */
static inline bool simpleGoal (Pp *pDest, const Pp *isoList, int len, double t, double dt, double *lastStepDuration) {
   double bestTime = DBL_MAX;
   bool destinationReached = false;

   for (int k = 0; k < len; k++) {
      const Pp *curr = &isoList[k];
      double time;
      bool locMotor;
      int locAmure, sail;
      if (simpleGoalP (curr, pDest, t, dt, &time, &locMotor, &locAmure, &sail) && time < bestTime) {
         bestTime = time;
         destinationReached = true;
         pDest->father = curr->id;
         pDest->motor = locMotor;
         pDest->amure = locAmure;
         pDest->sail = sail;
      }
   }
   *lastStepDuration = destinationReached ? bestTime : 0.0;
   return destinationReached;
}

/*! return closest index point to pDest in Isoc, and this point */ 
static int fClosest (const Pp *isoc, int n, const Pp *pDest, Pp *closest) {
   *closest = isoc [0];
   double lastClosestDist = DBL_MAX;  // closest distance to destination in last isochrone computed
   double d;
   int i;
   int index = -1;
   for (i = 0; i < n; i++) {
      const Pp *curr = &isoc[i];
      d = orthoDist (pDest->lat, pDest->lon, curr->lat, curr->lon);
      if (d < lastClosestDist) {
         lastClosestDist = d;
         *closest = *curr;
         index = i;
      }
   }
   return index;
}

/*! when no wind, build next isochrone as a replica of previous isochrone 
    Manage carefully id and father fields */
static void replicate(int n) {
    if (n <= 0) return;
    const int len = isocSize[n - 1];
    Pp *src = isocRow(n - 1);
    Pp *dst = isocRow(n);
    memcpy(dst, src, len * sizeof(Pp));  // copy isochrone n - 1 to isochrone n
    for (int i = 0; i < len; i++) {
        dst[i].id = pId++;
        dst[i].father = src[i].id;
    }
    isocSize[n] = isocSize[n - 1];
}

/*! find optimal routing from p0 to pDest using grib file and polar
    return number of steps to reach pDest, NIL if unreached, -1 if problem, -2 if stopped by user, 
    0 reserved for not terminated
    return also lastStepDuration if destination reached (0 if unreached) 
    side effects: nIsoc, maxNIsoc, pOrToPDestCog, isocSize, isocArray, route
    pOr and pDest modified
*/
static int routing (Pp *pOr, Pp *pDest, int toIndexWp, double t, double dt, double *lastStepDuration) {
   const double minStep = MIN_ROUTING_STEP_S / 3600.0; // in hours
   bool motor = false;
   int amure, sail = 0;
   double timeToReach = 0;
   double timeLastStep;
   // bool bidon;

   if (!validRoutingAlgo(par.algo)) return ROUTING_ERROR;
   if (dt < minStep) {
      fprintf (stderr, "In routing: time step for routing <= %.2lf\n", minStep);
      return -1;
   }
   const double maxPenalty = ((double) MAX (par.penalty0, par.penalty1) + par.penalty2) / 3600.0;
   if (dt <= maxPenalty) {
      fprintf (stderr, "In routing: time step must exceed maximum penalty\n");
      return -1;
   }
   // Allocate small metadata once for the complete route, including waypoints.
   if (isocSize == NULL) {
      if (zone.nTimeStamp == 0 || !isfinite(dt)) {
         fprintf (stderr, "In routing: invalid forecast or time step\n");
         return ROUTING_ERROR;
      }
      const double nMax = (1.0 + zone.timeStamp[zone.nTimeStamp - 1]) / dt;
      if (!(nMax >= 1.0 && nMax < MAX_N_ISOC + 1.0)) {
         fprintf (stderr, "In routing: invalid maximum number of isochrones\n");
         return ROUTING_ERROR;
      }
      maxNIsoc = (int) nMax;

      isocSize = malloc ((size_t) maxNIsoc * sizeof(int));
      route.t = malloc ((size_t) (maxNIsoc + 2) * sizeof(SailPoint));
      if (isocSize == NULL || route.t == NULL) {
         fprintf (stderr, "In routing: allocation failed\n");
         releaseIsochrones();
         free (route.t);
         route.t = NULL;
         return ROUTING_ERROR;
      }
   }

   pOr->dd = orthoDist (pOr->lat, pOr->lon, pDest->lat, pDest->lon);
   pOr->score = 0;
   //pOrToPDestCog = orthoCap (pOr->lat, pOr->lon, pDest->lat, pDest->lon);
   pOrToPDestCog = directCap (pOr->lat, pOr->lon, pDest->lat, pDest->lon); // better
   pDest->toIndexWp = toIndexWp;
   // Subsequent legs start in the history, which reserveIsochrone can move.
   // Preserve the original point updates above, then work with a stable copy.
   Pp origin = *pOr;
   pOr = &origin;
   if (simpleGoalP (pOr, pDest, t, dt, &timeToReach, &motor, &amure, &sail)) {
      pDest->father = pOr->id;
      pDest->motor = motor;
      pDest->amure = amure;
      pDest->sail = sail;
      *lastStepDuration = timeToReach;
      fprintf (stdout, "destination reached directly. No isochrone\n");
      return nIsoc + 1;
   }
   if (!reserveIsochrone(MAX_COG_CAPS)) {
      fprintf (stderr, "In routing: no room for next isochrone\n");
      return ROUTING_ERROR;
   }
   isocSize[nIsoc] = buildNextIsochrone (pOr, pDest, pOr, 1, t, dt, isocRow(nIsoc), false);

   if (isocSize[nIsoc] == -1) {
      fprintf (stderr, "In routing: isoc Size error, nIsoc: %d\n", nIsoc);
      return -1;
   }
   // printf ("%-20s%d, %d\n", "Isochrone no, len: ", 0, isocSize[0]);
   // keep track of closest point in isochrone
   if (isocSize[nIsoc] == 0) { // no wind at the beginning
      isocSize[nIsoc] = 1;
      Pp *pt = isocRow(nIsoc);
      *pt = *pOr;
      pt->id = pId++;
      pt->father = pOr->id;
      pt->toIndexWp = pDest->toIndexWp;
   }
   fClosest (isocRow(nIsoc), isocSize[nIsoc], pDest, &lastClosest);
   
   commitIsochrone();
   //printf ("Routing t = %.2lf, zone: %.2ld\n", t, zone.timeStamp [zone.nTimeStamp-1]);
   while (t < (zone.timeStamp [zone.nTimeStamp - 1]/* + par.tStep*/) && (nIsoc < maxNIsoc)) { // ATT
      if (g_atomic_int_get (&route.ret) == ROUTING_STOPPED) { // -2
         return ROUTING_STOPPED; // stopped by user in another thread !!!
      }
      t += dt;
      // printf ("nIsoc = %d\n", nIsoc);
      if (simpleGoal (pDest, isocRow(nIsoc - 1), isocSize[nIsoc - 1], t, dt, &timeLastStep)) {
         *lastStepDuration = timeLastStep;
         fprintf (stdout, "In routing, Destination reached to WP %d for %s\n", toIndexWp, par.boatName);
         fprintf (stdout, "pDest.id: %" PRId64 ", pDest.father: %" PRId64 ", pDest.toIndexWp: %d\n", pDest->id, pDest->father, pDest->toIndexWp);
         return nIsoc + 1;
      }
      // Even if there is no wind, replicate() must fit the previous raw row.
      if (par.nSectors < 1 || par.nSectors > MAX_N_SECTORS ||
          !reserveIsochrone(MAX(2 * par.nSectors + 1, isocSize[nIsoc - 1]))) {
         fprintf(stderr, "In routing: no room for next isochrone\n");
         return ROUTING_ERROR;
      }
      isocSize[nIsoc] = buildNextIsochrone(pOr, pDest, isocRow(nIsoc - 1),
                                       isocSize[nIsoc - 1], t, dt, isocRow(nIsoc), true);
      if (isocSize[nIsoc] < 0) {
         fprintf(stderr, "In routing: buildNextIsochrone failed\n");
         return ROUTING_ERROR;
      }
      if (isocSize[nIsoc] == 0) { // no Wind ... we copy
         fprintf (stderr, "In routing, no wind at isoc: %d\n", nIsoc);
         replicate (nIsoc);
      }
      fClosest (isocRow(nIsoc), isocSize[nIsoc], pDest, &lastClosest); 
      commitIsochrone();
   }
   *lastStepDuration = 0.0;
   return NIL;
}

/*! global variable initialization for routing */
static void initRouting (void) {
   // Release the previous route before resetting its state.
   releaseIsochrones();
   free (route.t);
   pOrToPDestCog = 0;
   lastClosest = par.pOr;
   tDeltaCurrent = zoneTimeDiff (&currentZone, &zone); // global variable
   par.pOr.id = -1;
   par.pOr.father = -1;
   par.pDest.id = 0;
   par.pDest.father = 0;
   pId = 1;
   memset (&route, 0, sizeof (SailRoute));
   g_atomic_int_set (&route.ret, ROUTING_RUNNING);
   route.destinationReached = false;
}

/*! check arrival between pDest and segments [pPrev-pCurr] and [pCurr-pNext] 
   pFoot0 is the projection of pDest on [pPrev-pCurr]
   pFoot1 is the projection of pDest on [pCurr-pNext]
   produces in Json distance informations:
      dSeg0: pPrev-pCurr 
      dSeg1: pCurr-pNext
      dPrev: pDest-pPrev
      dNext: pDest-pNext
      dCurr: pDest-pCurr
      dFoot0: pDest-pFoot0
      dFoot1: pDest-pFoot1
   When destination is reached, pDest = par.pDest
   When destination is unreached, pDest is the arrival point on last isochrone and pDest = pCurr = pFoot0 = pFoot1
*/
static void checkArrival (SailRoute *route, Pp *pDest) {
   double foot0Lat, foot0Lon, foot1Lat, foot1Lon;
   strlcpy (route->lastPointInfo, "\"\"", sizeof route->lastPointInfo);
   
   const int lastI = route->nIsoc - 1; // last isochrone
   if (lastI < 1) return;
   const int size = isocSize[lastI];
   if (size < 1 || size > MAX_SIZE_ISOC_OPT) return; 

   int index;
   if (route->destinationReached) index = findFather (pDest->father, lastI, size);
   else index = findFather (pDest->id, lastI, size);
   if (index < 0 || index >= size) return;

   int prev = index - 1;
   if (prev < 0) prev = size - 1; 
   int next = index + 1;
   if (next >= size) next = 0;

   Pp pCurr = isocRow(lastI)[index];
   Pp pPrev = isocRow(lastI)[prev];
   Pp pNext = isocRow(lastI)[next];

   const double dSeg0 = orthoDist (pPrev.lat, pPrev.lon, pCurr.lat, pCurr.lon);
   const double dSeg1 = orthoDist (pNext.lat, pNext.lon, pCurr.lat, pCurr.lon);
   const double dCurr = orthoDist (pDest->lat, pDest->lon, pCurr.lat, pCurr.lon);
   const double dPrev = orthoDist (pDest->lat, pDest->lon, pPrev.lat, pPrev.lon);
   const double dNext = orthoDist (pDest->lat, pDest->lon, pNext.lat, pNext.lon);

   const double dFoot0 = distSegmentWithFoot(pDest->lat, pDest->lon, pPrev.lat, pPrev.lon, 
                              pCurr.lat, pCurr.lon, &foot0Lat, &foot0Lon); // NM

   const double dFoot1 = distSegmentWithFoot(pDest->lat, pDest->lon, pNext.lat, pNext.lon, 
                              pCurr.lat, pCurr.lon, &foot1Lat, &foot1Lon); // NM

   snprintf (route->lastPointInfo, sizeof route->lastPointInfo, 
      "{\n"
      "    \"latDest\": %.6lf, \"lonDest\": %.6lf, \"latCurr\": %.6lf, \"lonCurr\": %.6lf,\n"
      "    \"latPrev\": %.6lf, \"lonPrev\": %.6lf, \"latNext\": %.6lf, \"lonNext\": %.6lf,\n"
      "    \"latFoot0\": %.6lf, \"lonFoot0\": %.6lf, \"latFoot1\": %.6lf, \"lonFoot1\": %.6lf,\n" 
      "    \"dSeg0\": %.2lf, \"dSeg1\": %.2lf, \"dCurr\": %.2lf,\n"
      "    \"dPrev\": %.2lf, \"dNext\": %.2lf, \"dFoot0\": %.2lf, \"dFoot1\": %.2lf\n"
      "  }", 
      pDest->lat, pDest->lon, pCurr.lat, pCurr.lon, pPrev.lat, pPrev.lon, pNext.lat, pNext.lon, 
      foot0Lat, foot0Lon, foot1Lat, foot1Lon, 
      dSeg0, dSeg1, dCurr,
      dPrev, dNext, dFoot0, dFoot1
   );
}

/*! launch routing with parameters */
void *routingLaunch (void) {
   double lastStepDuration = 0.0;
   initRouting ();
   fprintf (stdout, "In routingLaunch: boat: %s\n", par.boatName);
   int ret = -1;
   const double start = monotonic (); 
   double wayPointStartTime = par.startTimeInHours;

   fprintf (stdout, "Before Routing, pDest ID: %" PRId64 ", Father: %" PRId64 "\n", par.pDest.id, par.pDest.father);
   //Launch routing
   if (wayPoints.n == 0) {
      ret = routing (&par.pOr, &par.pDest, -1, wayPointStartTime, par.tStep, &lastStepDuration);
   }
   else {
      for (int i = 0; i < wayPoints.n; i ++) {
         const int nIsocBefore = nIsoc;
         Pp pNext = {
            .lat = wayPoints.t[i].lat,
            .lon = wayPoints.t[i].lon,
            .id = -2 - i
         };
         if (i == 0) {
            ret = routing (&par.pOr, &pNext, i, wayPointStartTime, par.tStep, &lastStepDuration);
         }
         else {
            ret = routing (isocRow(nIsoc - 1), &pNext, i, wayPointStartTime, par.tStep, &lastStepDuration);
         }
         fprintf (stdout, "After Waypoint; %d, ret: %d, pNext ID: %" PRId64 ", Father: %" PRId64 "\n", i, ret, pNext.id, pNext.father);
         route.lastStepWpDuration [i] = lastStepDuration;
         if (ret > 0) {
            if (!reserveIsochrone(1)) {
               fprintf (stderr, "In routingLaunch: no room for waypoint\n");
               ret = ROUTING_ERROR;
               break;
            }
            // Accumulate full steps of this leg and the actual final partial step.
            wayPointStartTime += (nIsoc - nIsocBefore) * par.tStep + lastStepDuration;
            Pp *wp = isocRow(nIsoc);
            *wp = (Pp) {
              .lat = pNext.lat,
              .lon = pNext.lon,
              .father = pNext.father,
              .amure = pNext.amure,
              .motor = pNext.motor,
              .sail = pNext.sail,
              .id = pId++,
              .toIndexWp = pNext.toIndexWp
            };

            isocSize[nIsoc] = 1;
            commitIsochrone();
         }
         else break;
      }
      if (ret > 0) {
         ret = routing (isocRow(nIsoc - 1), &par.pDest, -1, wayPointStartTime, par.tStep, &lastStepDuration);
      } 
   }
   fprintf (stdout, "After Routing, ret: %d, pDest ID: %" PRId64 ", Father: %" PRId64 "\n", ret, par.pDest.id, par.pDest.father);
   if (ret == -1) {
      g_atomic_int_set (&route.ret, ROUTING_ERROR); // -1
      return NULL;
   }
   route.lastStepDuration = lastStepDuration;
   route.nWayPoints = wayPoints.n;
   fprintf (stdout, "Number of wayPoints: %d\n", wayPoints.n);

   route.calculationTime = monotonic () - start; 
   route.destinationReached = (ret > 0 && par.pDest.father != 0);
   if (storeRoute (&route, &par.pOr, (route.destinationReached) ? &par.pDest : &lastClosest))
      // if (storeRoute (&route, &par.pOr, &lastClosest))
      g_atomic_int_set (&route.ret, ret); // route.ret is positionned just before ending. route.ret is shared between threads !
   else 
      g_atomic_int_set (&route.ret, ROUTING_ERROR);
   statRoute (&route);
   checkArrival (&route, (route.destinationReached) ? &par.pDest : &lastClosest);
   return NULL;
}

/*! export route with GPX format */
bool exportRouteToGpx (const SailRoute *route, const char *fileName) {
   FILE *f;
   char strTime [MAX_SIZE_DATE]; 
   if (! route || ! fileName || fileName [0] == '\0') return false;

   if ((f = fopen (fileName, "w")) == NULL) {
      fprintf (stderr, "In exportRouteToGpx: Impossible to write open %s:", fileName);
      return false;
   }
   // GPX header
   fprintf (f, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
   fprintf (f, "<gpx version=\"1.1\" creator=\"%s\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n", PROG_NAME);
   fprintf (f, "  <rte>\n");
   fprintf (f, "    <name>Maritime Route</name>\n");

   // Parcours des points et écriture des <trkpt>
   for (int i = 0; i < route->n; i++) {
      SailPoint *p = &route->t[i];
      
      newDate (route->dataDate, route->dataTime/100.0 + par.startTimeInHours + p->time, strTime, sizeof (strTime));

      fprintf (f, "    <rtept lat=\"%.6f\" lon=\"%.6f\">\n", p->lat, p->lon);
      fprintf (f, "      <name>%d</name>\n", i);
      fprintf (f, "      <time>%s</time>\n", strTime);
      fprintf (f, "      <course>%.2f</course>\n", fmod (p->oCap + 360.0, 360.0));   //  degrees
      fprintf (f, "      <speed>%.2f</speed>\n", p->sog);      // speed (knots)
      fprintf (f, "    </rtept>\n");
   }
   fprintf (f, "    <rtept lat=\"%.6f\" lon=\"%.6f\">\n", par.pDest.lat, par.pDest.lon);
   fprintf (f, "      <name>Destination</name>\n");
   fprintf (f, "    </rtept>\n");
   // Close GPX
   fprintf (f, "  </rte>\n");
   fprintf (f, "</gpx>\n");

   fclose (f);
   printf ("GPX file:%s generated\n", fileName);
   return true;
}

/*! update twa and hdg depending en fromTwa and angle */
static void updateAngles(bool fromTwa, double twd, double angle, double *twa, double *hdg) {
  if (fromTwa) {
    *twa = norm180(angle);          // au cas où angle arrive hors borne
    *hdg = norm360(twd - *twa);
  } else {
    *hdg = norm360(angle);
    *twa = norm180(twd - *hdg);
  }
}

/*! calculate next pos (lat, lon) at TWA and provides wind current and route parameters */
static bool nextPos(bool fromTwa, double *lat, double *lon, double angle, double t, double dt,
   double *hdg, double *twa, double *twd, double *tws, double *gust, double *w, double *uCurr, double *vCurr, int *sailChoice) {

   static const double epsilon = 0.01;
   int bidon;   
   double efficiency, sog, dLat, dLon, u, v, currTwd, currTws;
   double invDenominator = 1.0 / MAX (epsilon, cos (DEG_TO_RAD * *lat));

   *sailChoice = 0;
   if (!isInZone (*lat, *lon, &zone)) return false;
   findWindGrib (*lat, *lon, t, &u, &v, gust, w, twd, tws);
   if (par.withCurrent) findCurrentGrib (*lat, *lon, t - tDeltaCurrent, uCurr, vCurr, &currTwd, &currTws);
   updateAngles (fromTwa, *twd, angle, twa, hdg);

   if (par.dayEfficiency == par.nightEfficiency) efficiency = par.dayEfficiency;
   else efficiency = isDay(t, zone.dataDate[0], zone.dataTime[0], *lat, *lon) ? par.dayEfficiency : par.nightEfficiency;
  
   sog = efficiency * findPolar(*twa, *tws * par.xWind, &polMat, &sailPolMat, sailChoice);
   if (par.withWaves && *w > 0.0 ) {
      const double waveCorrection = findPolar(*twa, *w, &wavePolMat, NULL, &bidon);
      if (waveCorrection > 0.0) sog *= waveCorrection * 0.01;
   }
   dLat = sog * dt * cos (DEG_TO_RAD * *hdg);                   // nautical miles in N S direction
   dLon = sog * dt * sin (DEG_TO_RAD * *hdg) * invDenominator;  // nautical miles in E W direction

   if (par.withCurrent) {                                      // correction for current
      dLat += MS_TO_KN * *vCurr * dt;
      dLon += MS_TO_KN * *uCurr * dt * invDenominator;
   }
   *lat += dLat / 60.0;
   *lon += dLon / 60.0;
   return true;
}

/*! Calculate TWA route and produce Json output */ 
void routeAtAngle (ClientRequest *clientReq, char *out, size_t maxLen) {
  const double lat0 = clientReq->boat.lat;
  const double lon0 = clientReq->boat.lon;
  const double dt = clientReq->timeStep / 3600.0;   // hours
  const double epsilon = 1e-12;

  double angle = 0.0;
  double durationHours;
  bool fromTwa = false;

  if (!isInZone(lat0, lon0, &zone)) {
    snprintf(out, maxLen, "{ \"_Error\": \"Start position not in Grib Zone\" }\n");
    return;
  }
  if (clientReq->nCmd <=0) {
    snprintf(out, maxLen, "{ \"_Error\": \"No command\" }\n");
    return;
  }
  if (clientReq->epochStart <= 0) clientReq->epochStart = time(NULL); // default value if empty is now
  const time_t theTime0 = gribDateTimeToEpoch(zone.dataDate[0], zone.dataTime[0]);
  const double departureTime = (clientReq->epochStart - theTime0) / 3600.0; // hours from grib ref
  const bool waves = isPresentGrib(&zone, "swh") && clientReq->withWaves;

  int nSteps = 0;
  int nSailChange = 0;

  double t = departureTime;  // current simulation time (hours since ref)
  double hdg = 0.0, twa = 0.0;
  double u = 0.0, v = 0.0, g = 0.0, w = 0.0;
  double uCurr = 0.0, vCurr = 0.0;
  double twd = 0.0, tws = 0.0, currTwd = 0.0, currTws = 0.0;
  double dist, totDist = 0.0;
  double lat = lat0, lon = lon0;
  double formerLat = lat0, formerLon = lon0;

  int sail = 0, formerSail = 0;

  char str[MAX_SIZE_TEXT];
  char temp[MAX_SIZE_LINE];
  char list[MAX_SIZE_LINE] = "[";

  char *gribBaseName = g_path_get_basename(par.gribFileName);
  char *gribCurrentBaseName = g_path_get_basename(par.currentGribFileName);
  char *polarBaseName = g_path_get_basename(par.polarFileName);
  char *wavePolarBaseName = g_path_get_basename(par.wavePolFileName);

  double tDeltaCurrentLocal = zoneTimeDiff(&currentZone, &zone);

  // Initialize wind/current at start (t = departureTime)
  findWindGrib(lat0, lon0, t, &u, &v, &g, &w, &twd, &tws);
  if (clientReq->withCurrent) findCurrentGrib(lat0, lon0, t - tDeltaCurrentLocal, &uCurr, &vCurr, &currTwd, &currTws);

  // Initialize hdg/twa from first command for the initial row 
  angle = clientReq->cmd[0].angle;
  fromTwa = clientReq->cmd[0].fromTwa ? true : false;
  updateAngles(fromTwa, twd, angle, &twa, &hdg);

  // JSON header + first point
  snprintf(out, maxLen,
    "{\n"
    "  \"nCmd\": %d,\n"
    "  \"timeStep\": %.0lf,\n"
    "  \"epochStart\": %ld,\n"
    "  \"bottomLat\": %.2lf, \"leftLon\": %.2lf, \"topLat\": %.2lf, \"rightLon\": %.2lf,\n"
    "  \"polar\": \"%s\",\n"
    "  \"wavePolar\": \"%s\",\n"
    "  \"grib\": \"%s\",\n"
    "  \"currentGrib\": \"%s\",\n"
    "  \"comment\": \"[step, lat, lon, t, dist, hdg, twa, twd, tws, g, w, uCurr, vCurr, sail]\",\n"
    "  \"array\": [\n"
    "    [0, %.4lf, %.4lf,    0, 0.0000, %.0lf, %.0lf, %.4lf, %.4lf, %.4lf, %.4lf, %.4lf, %.4lf, \"--\"],\n",
    clientReq->nCmd, par.tStep * 3600.0, clientReq->epochStart,
    zone.latMin, zone.lonLeft, zone.latMax, zone.lonRight,
    polarBaseName,
    (waves) ? wavePolarBaseName : "",
    gribBaseName,
    (par.withCurrent) ? gribCurrentBaseName : "",
    lat0, lon0, hdg, twa, twd, tws, g, w, uCurr, vCurr);

  free(polarBaseName);
  free(wavePolarBaseName);
  free(gribBaseName);
  free(gribCurrentBaseName);

  double totDurationSec = 0.0; 

  // Run each command segment
  for (int i = 0; i < clientReq->nCmd; i++) {
    angle = clientReq->cmd[i].angle;
    fromTwa = clientReq->cmd[i].fromTwa ? true : false;
    const double durationSec = clientReq->cmd[i].duration; // duration is in seconds
    durationHours = durationSec / 3600.0;
    printf("i: %d, angle: %.2lf, duration: %.2lf h, fromTwa: %d\n", i, angle, durationHours, fromTwa);

    if (durationHours > MAX_DURATION_HOURS) {
      snprintf(out, maxLen,
        "{ \"_Error\": \"Step: %d, Max duration exceeded: %d hours\"}\n", i, MAX_DURATION_HOURS);
      return;
    }

    totDurationSec += durationSec;

    // Update angles for this segment using current TWD
    updateAngles(fromTwa, twd, angle, &twa, &hdg);

    // commandList entry: duration in seconds
    snprintf(temp, sizeof temp, "{\"%s\": %.0lf, \"duration\": %.0lf},", (fromTwa) ? "twa" : "hdg", angle, durationSec);
    strlcat(list, temp, sizeof list);

    // Advance along this segment with partial last step if needed 
    double done = 0.0; // hours already done in this segment
                       
    while (done + epsilon < durationHours) {
      const double step = (done + dt <= durationHours + epsilon) ? dt : (durationHours - done);
      t += step;
      if (!nextPos(fromTwa, &lat, &lon, angle, t, step, &hdg, &twa, &twd, &tws, &g, &w, &uCurr, &vCurr, &sail)) {
        break;
      }

      if ((sail != formerSail) && (t > departureTime)) nSailChange++;

      dist = orthoDist(formerLat, formerLon, lat, lon);
      totDist += dist;

      // elapsed time since departure, in seconds 
      const double tElapsedSec = (t - departureTime) * 3600.0;

      snprintf(str, sizeof str,
        "    [%d, %.4lf, %.4lf, %.0lf, %.4lf, %.0lf, %.0lf, %.4lf, %.4lf, %.4lf, %.4lf, %.4lf, %.4lf, \"%s\"],\n",
        i, lat, lon, tElapsedSec, dist, hdg, twa, twd, tws, g, w, uCurr, vCurr, fSailName(sail));

      strlcat(out, str, maxLen);

      formerLat = lat;
      formerLon = lon;
      formerSail = sail;

      done += step;
      nSteps++;
    }
  }

  /* Remove last comma in "array" */
  char *pt = strrchr(out, ',');
  if (pt) *pt = ' ';

  /* Remove last comma in command list */
  pt = strrchr(list, ',');
  if (pt) *pt = ' ';

  snprintf(str, sizeof str,
    "  ],\n"
    "  \"totDist\": %.2lf,\n"
    "  \"nSailChange\": %d,\n"
    "  \"duration\": %.0lf,\n"
    "  \"nSteps\": %d,\n"
    "  \"commandList\": %s]\n"
    "}\n",
    totDist, nSailChange, totDurationSec, nSteps, list);

  strlcat(out, str, maxLen);
}
