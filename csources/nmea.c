/*! compilation: gcc -c nmea.c  */
#include <termios.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include "r3types.h"
#include "r3util.h"
#include "nmea.h"
#include "track.h"  
#include <pthread.h>
#include <time.h>                          // for time, tm, time_t, difftime, mktime

#define SIZE_DATE_TIME        32           // Date and time in NMEA GPS frame
#define MAX_SIZE_NMEA         1024         // for NMEA Frame buffer size
#define MAX_AIS_TARGETS       1024
#define AIS_MAX_AGE           600

typedef struct {
   double lat;
   double lon;
   double alt;
   char   uAlt;
   double cog;    // degrees
   double sog;    // Knots
   int    status;
   int    nSat;
   time_t time;   // epoch time
   bool   OK;
   time_t lastUpdate;
} MyGpsData;

/*! value in NMEA GPS frame*/
static _Thread_local struct {
   char time [SIZE_DATE_TIME];
   char date [SIZE_DATE_TIME];
   char status;
   double lat;
   char NS;
   double lon;
   char EW;
   double sog;
   double cog;
   int quality;
   int numSV;
   double hdop;
   double alt;
   char uAlt;
} gpsRecord;

typedef struct {
   unsigned int mmsi;
   int type;
   double lat, lon, sog, cog;
   int heading;
   time_t lastUpdate;
   time_t lastStaticUpdate;
   char name [21], callSign [8], destination [21];
   int shipType, bow, stern, port, starboard;
   double draught;
} AisTarget;

typedef struct {
   double distance;     // NM
   double cpa;          // NM
   double tcpa;         // seconds
   int risk;            // -1: undetermined, 0: No Alert, 1: Surveillance, 2: Alarm
   bool valid;
} AisCollision;

static pthread_mutex_t gpsMutex = PTHREAD_MUTEX_INITIALIZER;
static MyGpsData my_gps_data; 

static AisTarget aisTargets [MAX_AIS_TARGETS];
static pthread_mutex_t aisMutex = PTHREAD_MUTEX_INITIALIZER;

/*! One assembly per channel and sequence ID, local to each serial thread. */
typedef struct {
   char payload [129];
   int total, next;
   time_t stamp;
} AisAssembly;

static _Thread_local AisAssembly aisAssembly [3][11];

/*! produce in str Json GPS informations */
void gpsToJson (char * str, size_t len) {
   if (par.nNmea == 0) {
      snprintf (str, len,
      "{\n"
      "   \"enabled\": false\n"
      "}\n");
      return;
   }
   pthread_mutex_lock (&gpsMutex);
   MyGpsData locGpsData = my_gps_data;
   pthread_mutex_unlock (&gpsMutex);

   double age = difftime (time (NULL), locGpsData.lastUpdate);

   // locGpsData.OK = true, locGpsData.nSat = 5; locGpsData.status = 'Y'; age = 1;// for testing
   if ((! locGpsData.OK) || (age < 0) || (age > 5)) {
      snprintf (str, len,
      "{\n"
      "   \"enabled\": true,\n"
      "   \"valid\": false\n"
      "}\n");
      return;
   }
   double alt = ((locGpsData.uAlt == 'M') || (locGpsData.uAlt == 'm')) ? locGpsData.alt : 0; 
   snprintf (str, len,
     "{\n"
     "   \"enabled\": true,\n"
     "   \"valid\": true,\n"
     "   \"time\": %ld,\n"
     "   \"lat\": %.6lf,\n"
     "   \"lon\": %.6lf,\n"
     "   \"alt\": %.2f,\n"  // non fourni par trame RMC
     "   \"sog\": %.2lf,\n"
     "   \"cog\": %.2lf,\n"
     "   \"numSat\": %d,\n" // non fourni par trame RMC
     "   \"age\": %.0lf,\n"
     "   \"status\": \"%c\"\n"
     "}\n",
     locGpsData.time, locGpsData.lat, locGpsData.lon, alt, locGpsData.sog, locGpsData.cog,
     locGpsData.nSat, age, locGpsData.status
   );
   return;
}

/*! NMEA information for CLI */
char *nmeaInfo (char *strGps, size_t maxLen) {
   char str [MAX_SIZE_LINE];
   strGps [0] = '\0';
   for (int i = 0; i < par.nNmea; i++) {
      pthread_mutex_lock (&gpsMutex);
      bool isOpen = par.nmea[i].open;
      pthread_mutex_unlock (&gpsMutex);
      snprintf (str, MAX_SIZE_LINE, "NMEA input     : %s, Index Speed: %d %s", 
         par.nmea [i].portName, 
         par.nmea [i].speed,
         (isOpen) ? "Open\n" : "Closed\n");
      strlcat (strGps, str, maxLen);
   }
   return strGps;
}

/*! convert to Epoch time date and time found in NMEA frame */
static time_t strToEpoch (char date [], char time []) {
   struct tm tm0 = {0};
   //time_t t;
   tm0.tm_year = (date [4] - '0') * 10 + (date [5] - '0') + 2000 - 1900;
   tm0.tm_mon = ((date [2] - '0') * 10 + date [3] - '0') - 1;
   tm0.tm_mday = (date [0] - '0') * 10 + date [1] - '0';
   tm0.tm_hour = (time [0] - '0') * 10 + time [1] - '0';
   tm0.tm_min = (time [2] - '0') * 10 + time [3] - '0';
   tm0.tm_sec = (time [4] - '0') * 10 + time [5] - '0';
   return timegm (&tm0);
}

/*! copy gps data in structure */
static void copyGpsData (void) {
   pthread_mutex_lock (&gpsMutex);
   // printResult (true, true);
   if (isfinite(gpsRecord.lat) && isfinite(gpsRecord.lon) && (gpsRecord.status == 'A') && ((gpsRecord.lat != 0 || gpsRecord.lon != 0))) {
      my_gps_data.lat = (int)(gpsRecord.lat / 100.0) + fmod (gpsRecord.lat, 100.0) / 60.0;
      my_gps_data.lon = (int)(gpsRecord.lon / 100.0) + fmod (gpsRecord.lon, 100.0) / 60.0;
		  if (gpsRecord.NS == 'S') my_gps_data.lat = - my_gps_data.lat;
		  if (gpsRecord.EW == 'W') my_gps_data.lon = - my_gps_data.lon;
      my_gps_data.alt = gpsRecord.alt;
      my_gps_data.uAlt = gpsRecord.uAlt;
      my_gps_data.cog = gpsRecord.cog;
      my_gps_data.sog = gpsRecord.sog;
      my_gps_data.status = gpsRecord.status;
      my_gps_data.nSat = gpsRecord.numSV;
      my_gps_data.time = strToEpoch (gpsRecord.date, gpsRecord.time);
      my_gps_data.OK = true;
      my_gps_data.lastUpdate = time (NULL);
   }
   else 
      my_gps_data.OK = false;
   MyGpsData snapshot = my_gps_data;
   pthread_mutex_unlock (&gpsMutex);
   if (snapshot.OK) trackUpdate (snapshot.time, snapshot.lat, snapshot.lon, snapshot.cog, snapshot.sog);
}

/*! Copy s to d and replace ",," occurrences by ",-1,".
 *  Return false if destination buffer is too small. */
static bool strcpymod (char *d, const char *s, size_t maxLen) {
   char previous = '\0';
   size_t i = 0;

   if (maxLen == 0) return false;

   while (*s) {
      if ((*s == ',') && (previous == ',')) {
         if (maxLen - i <= 3) {
            d[i] = '\0';
            return false;
         }
         d[i++] = '-';
         d[i++] = '1';
      }

      if (i >= maxLen - 1) {
         d[i] = '\0';
         return false;
      }

      previous = *s;
      d[i++] = *s++;
   }

   d[i] = '\0';
   return true;
}

/*! Extract unsigned bits from AIS six-bit symbols (MSB first). */
static uint32_t aisGetBits (const unsigned char *bits, int start, int count) {
   uint32_t value = 0;
   for (int i = start; i < start + count; i++)
      value = (value << 1) | ((bits[i / 6] >> (5 - i % 6)) & 1u);
   return value;
}

/*! Decode signed two's complement fields. */
static int32_t aisGetSignedBits (const unsigned char *bits, int start, int count) {
   uint32_t value = aisGetBits (bits, start, count);
   return (int32_t)((int64_t)value - ((value & (1u << (count - 1))) ? (1LL << count) : 0));
}

/*! Decode AIS six-bit text, removing trailing padding. */
static void aisText (const unsigned char *bits, int start, int count, char *out) {
   for (int i = 0; i < count; i++) {
      unsigned int c = aisGetBits (bits, start + 6 * i, 6);
      out[i] = c < 32 ? c + 64 : c;
   }
   while (count && (out[count - 1] == '@' || out[count - 1] == ' ')) count--;
   out[count] = 0;
}

static void aisDimensions (AisTarget *t, const unsigned char *bits, int start) {
   t->bow = aisGetBits (bits, start, 9);
   t->stern = aisGetBits (bits, start + 9, 9);
   t->port = aisGetBits (bits, start + 18, 6);
   t->starboard = aisGetBits (bits, start + 24, 6);
}

/*! Merge dynamic and static reports independently. */
static void aisUpdateTarget (const AisTarget *target, bool position, bool name, bool dimensions, bool voyage, bool callSign) {
   pthread_mutex_lock (&aisMutex);
   int slot = -1, oldest = 0;
   for (int i = 0; i < MAX_AIS_TARGETS; i++) {
      if (aisTargets[i].mmsi == target->mmsi) { slot = i; break; }    // mmsi already registred
      if (slot < 0 && aisTargets[i].mmsi == 0) slot = i;              // free slot found
      time_t ti = aisTargets[i].lastUpdate > aisTargets[i].lastStaticUpdate ? aisTargets[i].lastUpdate : aisTargets[i].lastStaticUpdate;
      time_t to = aisTargets[oldest].lastUpdate > aisTargets[oldest].lastStaticUpdate ? aisTargets[oldest].lastUpdate : aisTargets[oldest].lastStaticUpdate;
      if (ti < to) oldest = i;
   }
   AisTarget *t = &aisTargets[slot >= 0 ? slot : oldest];
   if (t->mmsi != target->mmsi) { memset (t, 0, sizeof *t); t->mmsi = target->mmsi; }
   if (position) {
      t->type = target->type; t->lat = target->lat; t->lon = target->lon;
      t->sog = target->sog; t->cog = target->cog; t->heading = target->heading;
      t->lastUpdate = target->lastUpdate;
   }
   if (name) memcpy (t->name, target->name, sizeof t->name);
   if (callSign) memcpy (t->callSign, target->callSign, sizeof t->callSign);
   if (dimensions) {
      t->shipType = target->shipType; t->bow = target->bow; t->stern = target->stern;
      t->port = target->port; t->starboard = target->starboard;
   }
   if (voyage) {
      memcpy (t->destination, target->destination, sizeof t->destination);
      t->draught = target->draught;
   }
   if (name || dimensions || voyage || callSign) t->lastStaticUpdate = time (NULL);
   pthread_mutex_unlock (&aisMutex);
}

/*! Decode position and static AIS reports. */
static bool decodeAisPayload (const char *payload, int pad) {
   unsigned char bits [128];
   size_t n = strlen (payload);
   if (n == 0 || n > sizeof bits || pad < 0 || pad > 5) return false;
   for (size_t i = 0; i < n; i++) {
      unsigned char c = payload[i];
      if (c >= '0' && c <= 'W') bits[i] = c - '0';
      else if (c >= '`' && c <= 'w') bits[i] = c - '`' + 40;
      else return false;
   }
   int nBits = (int)n * 6 - pad;
   if (nBits < 38) return false;
   AisTarget t = {0};
   t.type = aisGetBits (bits, 0, 6);
   t.mmsi = aisGetBits (bits, 8, 30);
   if (t.mmsi == 0 || t.mmsi > 999999999u) return false;
   if (t.type == 5) {
      if (nBits != 424) return false;
      aisText (bits, 70, 7, t.callSign);
      aisText (bits, 112, 20, t.name);
      t.shipType = aisGetBits (bits, 232, 8);
      aisDimensions (&t, bits, 240);
      t.draught = aisGetBits (bits, 294, 8) / 10.0;
      aisText (bits, 302, 20, t.destination);
      aisUpdateTarget (&t, false, true, true, true, true);
      return true;
   }
   if (t.type == 24) {
      if (nBits < 40) return false;
      unsigned int part = aisGetBits (bits, 38, 2);
      if (part == 0 && (nBits == 160 || nBits == 168)) {
         aisText (bits, 40, 20, t.name);
         aisUpdateTarget (&t, false, true, false, false, false);
         return true;
      }
      if (part == 1 && nBits == 168) {
         t.shipType = aisGetBits (bits, 40, 8);
         aisText (bits, 90, 7, t.callSign);
         // Auxiliary craft encode mother ship MMSI instead of dimensions.
         if (t.mmsi / 10000000 != 98) aisDimensions (&t, bits, 132);
         aisUpdateTarget (&t, false, false, true, false, true);
         return true;
      }
      return false;
   }
   bool classA = t.type >= 1 && t.type <= 3;
   if (!classA && t.type != 18 && t.type != 19) return false;
   if (nBits != (t.type == 19 ? 312 : 168)) return false;
   t.lon = aisGetSignedBits (bits, classA ? 61 : 57, 28) / 600000.0;
   t.lat = aisGetSignedBits (bits, classA ? 89 : 85, 27) / 600000.0;
   bool position = fabs (t.lon) <= 180 && fabs (t.lat) <= 90;
   unsigned int sog = aisGetBits (bits, classA ? 50 : 46, 10);
   unsigned int cog = aisGetBits (bits, classA ? 116 : 112, 12);
   unsigned int heading = aisGetBits (bits, classA ? 128 : 124, 9);
   t.sog = sog == 1023 ? -1 : sog / 10.0;
   t.cog = cog >= 3600 ? -1 : cog / 10.0;
   t.heading = heading >= 360 ? -1 : (int)heading;
   t.lastUpdate = time (NULL);
   if (t.type == 19) {
      aisText (bits, 143, 20, t.name);
      t.shipType = aisGetBits (bits, 263, 8);
      aisDimensions (&t, bits, 271);
      aisUpdateTarget (&t, position, true, true, false, false);
   } else if (position) aisUpdateTarget (&t, true, false, false, false, false);
   else return false;
   return true;
}

static bool decodeAisFrame (const char *line) {
   char copy [MAX_SIZE_NMEA];
   size_t n = strcspn (line, "*\r\n");
   if (n >= sizeof copy) return false;
   memcpy (copy, line, n); copy[n] = 0;
   char *fields [6], *cursor = copy + 7;
   for (int i = 0; i < 6; i++) {
      fields[i] = cursor;
      char *comma = strchr (cursor, ',');
      if (i == 5) { if (comma) return false; }
      else { if (!comma) return false; *comma = 0; cursor = comma + 1; }
   }
   if (strlen (fields[0]) != 1 || strlen (fields[1]) != 1 || strlen (fields[5]) != 1) return false;
   int total = fields[0][0] - '0', part = fields[1][0] - '0', pad = fields[5][0] - '0';
   if (total < 1 || total > 9 || part < 1 || part > total || pad < 0 || pad > 5) return false;
   size_t size = strlen (fields[4]);
   if (!size || size > 128) return false;
   if (total == 1) return decodeAisPayload (fields[4], pad);
   int seq = 10, channel = 2;
   if (*fields[2]) {
      if (strlen (fields[2]) != 1 || *fields[2] < '0' || *fields[2] > '9') return false;
      seq = *fields[2] - '0';
   }
   if (*fields[3]) {
      if (strlen (fields[3]) != 1) return false;
      if (*fields[3] == 'A' || *fields[3] == '1') channel = 0;
      else if (*fields[3] == 'B' || *fields[3] == '2') channel = 1;
      else return false;
   }
   AisAssembly *a = &aisAssembly[channel][seq];
   time_t now = time (NULL);
   if (part == 1) { memset (a, 0, sizeof *a); a->total = total; a->next = 1; a->stamp = now; }
   if (a->total != total || a->next != part || difftime (now, a->stamp) > 10 || now < a->stamp ||
       strlen (a->payload) + size > 128 || (part < total && pad != 0)) {
      memset (a, 0, sizeof *a); return false;
   }
   strcat (a->payload, fields[4]); a->next++;
   if (part < total) return true;
   bool ok = decodeAisPayload (a->payload, pad);
   memset (a, 0, sizeof *a);
   return ok;
}

/*!GPPS decoding  
 * GPRMC : Recommended Minimum data 
 * GPGGA : Global Positioning System Fix Data
 * GPGLL : Latitude Longitude 
 * return true if frame is decoded 
 * AIS frames 
 * AIVDM :   
 * AIVDO :  
 * $AIVDM,1,1,,B,15Muq30003wtPj8MrbQ@bDwt2<0b,0*34 
  * return true if frame decoded */
static bool decodeNMEA (const char *line) {
   char lig [MAX_SIZE_NMEA];
   if (strncmp (line, "!AIVDM,", 7) == 0) return decodeAisFrame (line);
   if (! strcpymod (lig, line, sizeof lig)) return false;
   /*if (sscanf (lig, "$GPGGA, %31[0-9.], %lf, %c, %lf, %c, %d, %d, %lf, %lf, %c", gpsRecord.time , &gpsRecord.lat, &gpsRecord.NS, \
         &gpsRecord.lon, &gpsRecord.EW, &gpsRecord.quality, &gpsRecord.numSV, &gpsRecord.hdop, &gpsRecord.alt, &gpsRecord.uAlt) >= 1) {
      copyGpsData ();
      return true; 
   }
   if (sscanf (lig, "$GPGLL, %lf, %c, %lf, %c, %31[0-9.], %c", &gpsRecord.lat, &gpsRecord.NS, &gpsRecord.lon, &gpsRecord.EW, \
         gpsRecord.time, &gpsRecord.status ) >= 1) {
      copyGpsData ();
      return true; 
   }*/
   if ((strncmp (lig, "$GPRMC,", 7) != 0) && (strncmp (lig, "$GNRMC,", 7) != 0)) return false;
   if (sscanf (lig + 7, "%31[0-9.],%c,%lf,%c,%lf,%c,%lf,%lf,%6[0-9]", gpsRecord.time, &gpsRecord.status, \
         &gpsRecord.lat, &gpsRecord.NS, &gpsRecord.lon, &gpsRecord.EW, &gpsRecord.sog, &gpsRecord.cog, gpsRecord.date) == 9) {
      copyGpsData ();
      return true;
   }
   return false;
}

/*! return frame checksum (XOR of all between '$' or '!' and '*') */
static unsigned int checksum (char *str) {
   unsigned char check = 0;
   char *s = str;
   if ((*s == '$') || (*s == '!')) s++; // elimine $
   while (*s && *s != '*')
      check ^= *s++;
   return check;
}

/*! check read checksum at end of frame equals calculated checksumm  */
static bool checksumOK (char *s) {
   char *ptCheck ;
   if ((ptCheck = strrchr (s, '*')) == NULL)
      return false;
   else {
      return (strtoul (ptCheck +1, NULL, 16) == checksum (s));
   }
}

/*! Serial port configuration, Unix */
static int configureSerialPort (int fd, int baudRate) {
   struct termios options;
   // get options of serial port
   if (tcgetattr(fd, &options) != 0) {
      perror("tcgetattr");
      return -1;
   }

   speed_t iSpeed = cfgetispeed(&options);
   printf ("old speed if   : %d\n", iSpeed);
   if ((cfsetispeed (&options, baudRate) != 0) ||
      (cfsetospeed (&options, baudRate) != 0)) {
      perror ("cfsetspeed");
      return -1;
   }
   iSpeed = cfgetispeed(&options);
   printf ("new speed if   : %d\n", iSpeed);

   options.c_cflag |= (CLOCAL | CREAD);    
   options.c_cflag &= ~PARENB;             // No parity
   options.c_cflag &= ~CSTOPB;             // 1 stop bit
   options.c_cflag &= ~CSIZE;              // 
   options.c_cflag |= CS8;                 // 8 data bits


   // Canonical mode: read one line at a time
   options.c_lflag |= ICANON;
   options.c_lflag &= ~(ECHO | ECHOE | ECHONL | ISIG | IEXTEN);

   // No input transformation
   options.c_iflag &= ~(IXON | IXOFF | IXANY);
   options.c_iflag &= ~(INLCR | ICRNL | IGNCR | ISTRIP);

   // No hardware flow control
   options.c_cflag &= ~CRTSCTS;

   // No output transformation
   options.c_oflag &= ~OPOST;

   if (tcsetattr(fd, TCSANOW, &options) != 0) {
      perror ("tcsetattr");
      return -1;
   }
   return 0;
}

/*! Escape AIS text for JSON (AIS text contains printable ASCII only). */
static void aisJsonText (const char *src, char *dst) {
   while (*src) {
      if (*src == '"' || *src == '\\') *dst++ = '\\';
      *dst++ = *src++;
   }
   *dst = 0;
}

/*! Compute closest point of approach using relative motion.
 *  Distances in NM, speeds in knots, TCPA in seconds.
 */
static AisCollision aisCollisionCheck (const MyGpsData *gps, const AisTarget *t, time_t now) {
   AisCollision r = {
      .distance = NAN,
      .cpa = NAN,
      .tcpa = NAN,
      .risk = -1,
      .valid = false
   };

   double gpsAge = difftime (now, gps->lastUpdate);
   double aisAge = difftime (now, t->lastUpdate);

   if (!gps->OK || gpsAge < 0 || gpsAge > 5 ||
       aisAge < 0 || aisAge > par.aisMaxCpaAge)
      return r;

   if (!isfinite (gps->lat) || !isfinite (gps->lon) ||
       !isfinite (t->lat) || !isfinite (t->lon) ||
       fabs (gps->lat) > 90 || fabs (gps->lon) > 180 ||
       fabs (t->lat) > 90 || fabs (t->lon) > 180)
      return r;

   // Relative position: X east, Y north.
   double lat = (gps->lat + t->lat) / 2.0 * DEG_TO_RAD;

   double dx = EARTH_RADIUS * remainder (t->lon - gps->lon, 360.0) * DEG_TO_RAD * cos (lat);

   double dy = EARTH_RADIUS * (t->lat - gps->lat) * DEG_TO_RAD;

   r.distance = hypot (dx, dy);

   if (!isfinite (gps->sog) || !isfinite (gps->cog) ||
       !isfinite (t->sog) || !isfinite (t->cog) ||
       gps->sog < 0 || t->sog < 0 || t->sog >= 102.2 ||
       gps->cog < 0 || gps->cog >= 360 ||
       t->cog < 0 || t->cog >= 360)
      return r;

   double gx = gps->sog * sin (gps->cog * DEG_TO_RAD);
   double gy = gps->sog * cos (gps->cog * DEG_TO_RAD);

   double ax = t->sog * sin (t->cog * DEG_TO_RAD);
   double ay = t->sog * cos (t->cog * DEG_TO_RAD);

   // Extrapolate both positions to the current time.
   dx += (ax * aisAge - gx * gpsAge) / 3600.0;
   dy += (ay * aisAge - gy * gpsAge) / 3600.0;

   r.distance = hypot (dx, dy);

   // Relative velocity.
   double vx = ax - gx;
   double vy = ay - gy;

   double v2 = vx * vx + vy * vy;

   r.valid = true;
   r.risk = 0;

   if (v2 < 1e-6) {
      // Almost identical velocities.
      r.cpa = r.distance;
   }
   else {
      double hours = -(dx * vx + dy * vy) / v2;

      r.tcpa = hours * 3600.0;

      r.cpa = hypot (
         dx + hours * vx,
         dy + hours * vy
      );
   }

   // Immediate proximity or predicted close approach.
   if (r.distance <= par.aisCpaAlarm ||
       (r.tcpa >= 0 &&
        r.tcpa <= par.aisTcpaAlarm &&
        r.cpa <= par.aisCpaAlarm))
      r.risk = 2;

   else if (r.distance <= par.aisCpaWarning ||
       (r.tcpa >= 0 &&
        r.tcpa <= par.aisTcpaWarning &&
        r.cpa <= par.aisCpaWarning))
      r.risk = 1;

   return r;
}

/*! Format a floating point value for JSON. */
static void aisJsonDouble (char *str, size_t len, double value) {
   if (isfinite (value)) snprintf (str, len, "%.3f", value);
   else snprintf (str, len, "null");
}

/*! Build AIS JSON response including collision risk information. */
void aisToJson (char *str, size_t len) {
   if (len == 0) return;

   if (par.nNmea == 0) {
      snprintf (str, len, "{\"enabled\":false}\n");
      return;
   }

   const char *prefix = "{\n   \"enabled\":true,\n   \"targets\":[";

   if (len < strlen (prefix) + 80) {
      snprintf (str, len, "%s", len >= 3 ? "{}" : "");
      return;
   }

   size_t used = strlen (prefix);
   memcpy (str, prefix, used);

   int count = 0;
   bool truncated = false;

   // Get a snapshot of our own GPS data.
   pthread_mutex_lock (&gpsMutex);
   MyGpsData gps = my_gps_data;
   pthread_mutex_unlock (&gpsMutex);

   pthread_mutex_lock (&aisMutex);

   time_t now = time (NULL);

   for (int i = 0; i < MAX_AIS_TARGETS; i++) {
      const AisTarget *t = &aisTargets[i];

      double age = difftime (now, t->lastUpdate);

      if (!t->mmsi || !t->lastUpdate ||
          age < 0 || age > AIS_MAX_AGE)
         continue;

      // Compute collision risk.
      AisCollision collision = aisCollisionCheck (&gps, t, now);

      // Format collision data, including unavailable values.
      char distance [32], cpa [32], tcpa [32];

      aisJsonDouble (distance, sizeof distance, collision.distance);
      aisJsonDouble (cpa, sizeof cpa, collision.cpa);
      aisJsonDouble (tcpa, sizeof tcpa, collision.tcpa);

      char item [1024], name [41], callSign [15], destination [41];

      aisJsonText (t->name, name);
      aisJsonText (t->callSign, callSign);
      aisJsonText (t->destination, destination);

      int n = snprintf (item, sizeof item,
         "%s      {\"mmsi\":%u,\"type\":%d,\"lat\":%.6f,\"lon\":%.6f,"
         "\"sog\":%.1f,\"cog\":%.1f,\"heading\":%d,\"age\":%.0f,"
         "\"name\":\"%s\",\"callSign\":\"%s\",\"destination\":\"%s\","
         "\"shipType\":%d,\"length\":%d,\"width\":%d,\"draught\":%.1f,"
         "\"bow\":%d,\"stern\":%d,\"port\":%d,\"starboard\":%d,"
         "\"distance\":%s,\"cpa\":%s,\"tcpa\":%s,"
         "\"risk\":%d,\"collisionValid\":%s}",
         count ? ",\n" : "\n",
         t->mmsi, t->type, t->lat, t->lon,
         t->sog, t->cog, t->heading, age,
         name, callSign, destination,
         t->shipType, t->bow + t->stern,
         t->port + t->starboard, t->draught,
         t->bow, t->stern, t->port, t->starboard,
         distance, cpa, tcpa,
         collision.risk,
         collision.valid ? "true" : "false");

      if (n < 0 || (size_t)n >= sizeof item ||
          (size_t)n + 80 > len - used) {
         truncated = true;
         break;
      }

      memcpy (str + used, item, (size_t)n);
      used += (size_t)n;
      count++;
   }

   pthread_mutex_unlock (&aisMutex);

   snprintf (str + used, len - used,
      "\n   ],\n   \"nTargets\":%d,\n   \"truncated\":%s\n}\n",
      count, truncated ? "true" : "false");
}

/*! Read serial USB port to get NMEA GPS AIS info */
void *getNmea (void *x) {
   int index = (int)(intptr_t)x;
   char buffer [MAX_SIZE_NMEA];
   ssize_t bytes_read;

   while (true) {
      int fd = open (par.nmea[index].portName, O_RDWR | O_NOCTTY | O_NONBLOCK);
      if (fd == -1) {
         sleep (5);
         continue;
      }
      if (configureSerialPort (fd, par.nmea[index].speed) == -1) {
         close (fd);
         sleep (5);
         continue;
      }
      // Restore blocking mode
      if (fcntl (fd, F_SETFL, 0) == -1) {
         close (fd);
         sleep (5);
         continue;
      }
      printf ("In getNmea     : %s open with speed index: %d\n", par.nmea [index].portName, par.nmea [index].speed);
      pthread_mutex_lock (&gpsMutex);
      par.nmea[index].open = true;
      pthread_mutex_unlock (&gpsMutex);

      memset (aisAssembly, 0, sizeof aisAssembly);
      // Read serial port
      while (true) {
         bytes_read = read (fd, buffer, sizeof buffer - 1);
         if ((bytes_read < 0) && (errno == EINTR)) continue;
         if (bytes_read <= 0) break;
         buffer[bytes_read] = '\0';
         if (((buffer[0] == '!') || (buffer[0] == '$')) && checksumOK (buffer)) {
            decodeNMEA (buffer);
         }
      }
      close (fd);

      pthread_mutex_lock (&gpsMutex);
      par.nmea[index].open = false;
      pthread_mutex_unlock (&gpsMutex);

      printf ("In getNmea     : %s disconnected\n", par.nmea[index].portName);
      sleep (5);
   }
   return NULL;
}

