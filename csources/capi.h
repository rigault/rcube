#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Single global engine. Serialize ALL calls on one queue, including close.
 * RCUBE_NO_MAIN excludes the desktop CLI.
 * A true compute result means a complete reply, which can include _Error.
 * Reply format depends on request type (JSON, GPX, raw text).
 * Buffers belong to the caller; no pointer to engine memory is exposed.
 */
bool rcube_init(const char *paramRelOrAbs);
bool rcube_is_initialized(void);
bool rcube_reload(void);  // re-read the last parameter file, discarding the old context
void rcube_close(void);   // idempotent, usable after partial initialization
bool computeRoutingJsonFromForm(const char *formReq, char *outBuffer, size_t maxLen);

/* Wind grid for display. One slice contains floats [u0,v0,u1,v1,...] (m/s).
 * Latitude increases south -> north; longitude advances east from lonLeft,
 * modulo 360 degrees where necessary. Epoch values are UTC Unix seconds.
 * Each successful load issues a revision. ANY compute, load, reload or close
 * invalidates the previous revision (even if it did not change the GRIB).
 * The caller may retain copied values, but must reload before reading again.
 */
typedef struct {
   uint64_t revision;
   size_t nLat, nLon, nTimes;
   size_t floatsPerSlice;
   double latMin, latMax, lonLeft, lonRight, latStep, lonStep;
   bool anteMeridian;
} RCubeWindGrid;

/* formReq: "type=16&model=GFS&mostComplete=true" or "...&grib=grib/file.grb".
 * Returns true on success (not for an error reply); errorBuffer contains JSON
 * on failure if sufficiently large. On success errorBuffer is empty.
 * No UV allocation or disk file is created by these three functions.
 */
bool rcube_load_wind_grid(const char *formReq, RCubeWindGrid *grid,
                         char *errorBuffer, size_t errorCapacity);
bool rcube_wind_times(uint64_t revision, int64_t *epochs, size_t capacity);
bool rcube_wind_uv_slice(uint64_t revision, size_t timeIndex,
                         float *uv, size_t capacity);

#ifdef RCUBE_CAPI_NATIVE_REQUEST
#include "r3types.h"
bool computeRoutingJsonFromReq(const ClientRequest *reqIn, char *outBuffer, size_t maxLen);
#endif

#ifdef __cplusplus
}
#endif
