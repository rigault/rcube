/*! grib data description */
extern FlowP *tGribData [];            // wind, current, previous Wind for VR
extern char gribVRoldFileName[];       // previous GFS file name for Virtual Regatta mode

extern const char *gribReaderVersion (void);
extern bool readGribLists (const char *fileName, Zone *zone);
extern bool readGribParameters (const char *fileName, Zone *zone);
extern bool readGribAll (const char *fileName, Zone *zone, int iFlow);
extern bool readGribVRold (const char *fileName, Zone *zone);



