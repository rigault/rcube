extern Pp        *isocArray;                    // two dimensions array for isochrones
extern int       *isocSize;                     // number of points in each isochrone
extern int       nIsoc;                         // number of isochrones calculated  by routing
extern int       maxNIsoc;                      // max number of Isoc considering Grib meta information and timestep
extern Pp        lastClosest;                   // closest point to destination in last isochrone computed
extern SailRoute route;                         // current route

extern void    *routingLaunch ();
extern void    saveRoute (SailRoute *route);
extern bool    exportRouteToGpx (const SailRoute *route, const char *filename);
extern void    routeAtAngle (ClientRequest *clientReq, char *out, size_t maxLen);

