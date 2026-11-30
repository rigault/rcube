/*! For GPS AIS management */
#ifndef NMEA_H
#define NMEA_H

#include <stddef.h>

extern void gpsToJson (char *str, size_t len);
extern void aisToJson (char *str, size_t len);
extern char *nmeaInfo (char *strGps, size_t len);
extern void *getNmea (void *x);

#endif

