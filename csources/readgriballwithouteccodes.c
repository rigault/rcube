#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>
#include <float.h>
#include <limits.h>
#include "r3types.h"
#include "r3util.h"
#include "readgriball.h"

/*
 * RCube standalone GRIB2 reader. Regular lat/lon (GDT 3.0),
 * simple packing (DRT 5.0), explicit/no bitmap, one field per message.
 * GRIB1 and other packing/grid templates are deliberately unsupported.
 * Zone / FlowP layout: time, latitude increasing, longitude increasing.
 * No external decoder, no whole-file allocation, no VR blending.
 */

FlowP *tGribData[N_GRIB_DATA] = {NULL};
char gribVRoldFileName[MAX_SIZE_DIR_NAME + MAX_SIZE_FILE_NAME] = "";

const char *gribReaderVersion(void) {
   return "In house";
}

enum { F_U, F_V, F_G, F_W, F_UCURR, F_VCURR, F_COUNT, F_IGNORE = -1 };
static const char *const fieldName[F_COUNT] = {
   "10u", "10v", "gust", "swh", "ucurr", "vcurr"
};

typedef struct {
   const uint8_t *p;
   size_t n;
} Section;

typedef struct {
   Section s[8];  // sections 1..7; pointers into the message buffer
   int discipline;
} Message;

typedef struct {
   long ni, nj;
   double lat0, lon0, di, dj, latMin, latMax, lonLeft, lonRight;
   unsigned scan;
   bool anteMeridian;
} Grid;

static uint16_t u16(const uint8_t *p) {
   return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}
static uint32_t u32(const uint8_t *p) {
   return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
          ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static uint64_t u64(const uint8_t *p) {
   return ((uint64_t)u32(p) << 32) | u32(p + 4);
}
static int32_t s32(const uint8_t *p) {
   uint32_t n = u32(p);
   int32_t v = (int32_t)(n & UINT32_C(0x7fffffff));
   return (n & UINT32_C(0x80000000)) ? -v : v;
}
static int s16(const uint8_t *p) {
   unsigned n = u16(p);
   int v = (int)(n & 0x7fff);
   return (n & 0x8000) ? -v : v;
}
static float ieee32(const uint8_t *p) {
   uint32_t n = u32(p);
   float out;
   _Static_assert(sizeof(float) == sizeof(uint32_t), "32-bit float required");
   memcpy(&out, &n, sizeof(out));
   return out;
}

static double lon180(double x) {
   x = fmod(x, 360.0);
   if (x < -180.0) x += 360.0;
   if (x >= 180.0) x -= 360.0;
   return x;
}

static bool fail(const char *reason) {
   fprintf(stderr, "GRIB In house: %s\n", reason);
   return false;
}

/* Return 1: message, 0: clean EOF, -1: error. The caller owns *buf. */
static int nextMessage(FILE *f, uint8_t **buf, size_t *cap, size_t *size) {
   uint8_t hdr[16];
   size_t n = fread(hdr, 1, sizeof hdr, f);
   if (!n && feof(f) && !ferror(f)) return 0;
   if (n != sizeof hdr || memcmp(hdr, "GRIB", 4) != 0 || hdr[7] != 2) {
      fail("invalid header or unsupported edition (GRIB2 required)");
      return -1;
   }
   uint64_t length = u64(hdr + 8);
   if (length < 20 || length > SIZE_MAX || length > LONG_MAX) {
      fail("invalid message length");
      return -1;
   }
   /* Check available bytes before reserving memory from an untrusted header.
      RCube reads regular, seekable local GRIB files. */
   long position = ftell(f);
   if (position < 0 || fseek(f, 0, SEEK_END) != 0) {
      fail("cannot seek GRIB file");
      return -1;
   }
   long end = ftell(f);
   if (end < position || length - 16 > (uint64_t)(end - position) ||
       fseek(f, position, SEEK_SET) != 0) {
      fail("truncated GRIB message");
      return -1;
   }
   *size = (size_t)length;
   if (*size > *cap) {
      uint8_t *p = realloc(*buf, *size);
      if (!p) { fail("cannot allocate message"); return -1; }
      *buf = p;
      *cap = *size;
   }
   memcpy(*buf, hdr, sizeof hdr);
   if (fread(*buf + 16, 1, *size - 16, f) != *size - 16 ||
       memcmp(*buf + *size - 4, "7777", 4) != 0) {
      fail("truncated message or missing 7777");
      return -1;
   }
   return 1;
}

/* Validate all section boundaries/order, reject repeated fields explicitly. */
static bool parseMessage(const uint8_t *buf, size_t size, Message *m) {
   memset(m, 0, sizeof *m);
   m->discipline = buf[6];
   size_t off = 16, end = size - 4;
   unsigned previous = 0;
   while (off < end) {
      if (end - off < 5) return fail("truncated section header");
      size_t n = u32(buf + off);
      unsigned k = buf[off + 4];
      if (n < 5 || n > end - off || k < 1 || k > 7 || k <= previous ||
          (k != previous + 1 && !(previous == 1 && k == 3)))
         return fail("invalid section order/length or multiple fields per message");
      m->s[k] = (Section){buf + off + 5, n - 5};
      previous = k;
      off += n;
   }
   if (previous != 7 || !m->s[1].p || !m->s[3].p || !m->s[4].p ||
       !m->s[5].p || !m->s[6].p || !m->s[7].p)
      return fail("required GRIB section missing");
   return true;
}

/* Only parameters actually used by RCube. No guessing from local parameter IDs. */
static int field(const Message *m) {
   const uint8_t *p = m->s[4].p;
   if (m->s[4].n < 6) return F_IGNORE;
   unsigned cat = p[4], num = p[5];
   if (m->discipline == 0 && cat == 2) {
      if (num == 2 || num == 3) {
         if (m->s[4].n < 29 || p[17] != 103 || p[18] == 255 ||
             u32(p + 19) == UINT32_MAX) return F_IGNORE;
         int scale = (p[18] & 0x80) ? -(p[18] & 0x7f) : p[18];
         double height = s32(p + 19)*pow(10.0, -scale);
         if (fabs(height - 10.0) > 1e-6) return F_IGNORE;
         return num == 2 ? F_U : F_V;
      }
      if (num == 22) return F_G;
   }
   if (m->discipline == 10 && cat == 0 && num == 3) return F_W;
   if (m->discipline == 10 && cat == 1) {
      if (num == 2 || num == 5) return F_UCURR;
      if (num == 3 || num == 6) return F_VCURR;
   }
   return F_IGNORE;
}

static bool leap(int y) {
   return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
}

/* Civil UTC time, independent of the process timezone. */
static bool civilSeconds(const uint8_t *p, int64_t *sec, long *date, long *time) {
   static const int monthDays[] = {31,28,31,30,31,30,31,31,30,31,30,31};
   int y = u16(p), m = p[2], d = p[3], h = p[4], min = p[5], s = p[6];
   if (y < 1 || y > 9999 || m < 1 || m > 12 || d < 1 ||
       d > monthDays[m - 1] + (m == 2 && leap(y)) ||
       h > 23 || min > 59 || s > 59) return false;
   int64_t z = y - 1;
   int64_t days = 365*z + z/4 - z/100 + z/400;
   for (int i = 1; i < m; ++i) days += monthDays[i - 1] + (i == 2 && leap(y));
   *sec = (days + d - 1) * 86400 + h*3600 + min*60 + s;
   if (date) *date = y*10000L + m*100L + d;
   if (time) *time = h*100L + min;
   return true;
}

static bool referenceTime(const Message *m, int64_t *sec, long *date, long *time) {
   return m->s[1].n >= 16 && civilSeconds(m->s[1].p + 7, sec, date, time) &&
          m->s[1].p[13] == 0;  // Zone stores HHMM, not seconds
}

static bool forecastHour(const Message *m, int64_t reference, long *hour) {
   const uint8_t *p = m->s[4].p;
   size_t n = m->s[4].n;
   if (n < 29 || u16(p) != 0) return fail("unsupported product coordinates/template");
   int pdt = u16(p + 2);
   const uint8_t *t = p + 4;
   int64_t seconds;
   if (pdt == 8) {
      int64_t end;
      if (n < 53 || !civilSeconds(t + 25, &end, NULL, NULL))
         return fail("invalid statistical forecast end time (PDT 4.8)");
      seconds = end - reference;
   } else if (pdt == 0 || pdt == 1 || pdt == 2) {
      if ((pdt == 1 && n < 32) || (pdt == 2 && n < 31))
         return fail("truncated product template");
      int32_t v = s32(t + 9);
      switch (t[8]) {
      case 0: seconds = (int64_t)v * 60; break;
      case 1: seconds = (int64_t)v * 3600; break;
      case 2: seconds = (int64_t)v * 86400; break;
      case 10: seconds = (int64_t)v * 10800; break;
      case 11: seconds = (int64_t)v * 21600; break;
      case 12: seconds = (int64_t)v * 43200; break;
      case 13: seconds = v; break;
      default: return fail("unsupported forecast time unit");
      }
   } else return fail("unsupported product template");
   if (seconds < 0 || seconds % 3600 || seconds / 3600 > LONG_MAX)
      return fail("forecast step is not a nonnegative whole hour");
   *hour = (long)(seconds / 3600);
   return true;
}

/* Convert scan-order indices to canonical indices, using direction bits ONCE. */
static void pointIndex(const Grid *g, size_t k, size_t *i, size_t *j) {
   size_t ni = (size_t)g->ni, nj = (size_t)g->nj;
   size_t x, y;
   if (!(g->scan & 0x20)) {
      y = k / ni; x = k % ni;
      if ((g->scan & 0x10) && (y & 1)) x = ni - 1 - x;
   } else {
      x = k / nj; y = k % nj;
      if ((g->scan & 0x10) && (x & 1)) y = nj - 1 - y;
   }
   *i = (g->scan & 0x80) ? ni - 1 - x : x;
   *j = (g->scan & 0x40) ? y : nj - 1 - y;
}

static bool parseGrid(const Message *m, Grid *g) {
   const uint8_t *p = m->s[3].p;
   if (m->s[3].n != 67 || p[0] != 0 || p[5] != 0 || u16(p + 7) != 0)
      return fail("unsupported grid (regular_ll / template 3.0 required)");
   const uint8_t *t = p + 9;
   uint32_t ni = u32(t + 16), nj = u32(t + 20);
   if (!ni || !nj || ni > MAX_N_GRIB_LON || nj > MAX_N_GRIB_LAT ||
       (uint64_t)ni * nj != u32(p + 1) || (uint64_t)ni * nj > SIZE_MAX)
      return fail("invalid grid dimensions or point count");
   uint32_t basic = u32(t + 24), sub = u32(t + 28);
   double unit = 1e-6;
   if (basic) {
      if (basic == UINT32_MAX || !sub || sub == UINT32_MAX)
         return fail("invalid grid angular unit");
      unit = (double)basic / sub;
   }
   uint32_t di = u32(t + 49), dj = u32(t + 53);
   if ((ni > 1 && (!di || di == UINT32_MAX)) ||
       (nj > 1 && (!dj || dj == UINT32_MAX)))
      return fail("missing/nonpositive grid increment");
   if (t[57] & 0x0f) return fail("staggered scanning mode unsupported");
   if (u32(t + 32) == UINT32_MAX || u32(t + 36) == UINT32_MAX ||
       u32(t + 41) == UINT32_MAX || u32(t + 45) == UINT32_MAX)
      return fail("missing grid coordinates");
   *g = (Grid){ .ni = (long)ni, .nj = (long)nj,
      .lat0 = s32(t + 32) * unit, .lon0 = s32(t + 36) * unit,
      .di = ni > 1 ? di * unit : 0.0, .dj = nj > 1 ? dj * unit : 0.0,
      .scan = t[57] };
   if (fabs(g->lat0) > 90 || fabs(g->lon0) > 360)
      return fail("invalid first grid point");
   g->latMin = g->lat0 - ((g->scan & 0x40) ? 0 : (nj - 1)*g->dj);
   g->latMax = g->latMin + (nj - 1)*g->dj;
   g->lonLeft = lon180(g->lon0 - ((g->scan & 0x80) ? (ni - 1)*g->di : 0));
   g->lonRight = g->lonLeft + (ni - 1)*g->di;
   g->anteMeridian = g->lonRight > 180.0 + 1e-7;
   double latTol = fmax(1e-6, unit*(nj + 1.0));
   double lonTol = fmax(1e-6, unit*(ni + 1.0));
   if (g->latMin < -90.0-latTol || g->latMax > 90.0+latTol ||
       g->lonRight - g->lonLeft >= 360.0 + lonTol ||
       g->lonRight > 360.0 + lonTol)
      return fail("grid bounds outside supported range");
   /* The end coordinates describe the last point in scanning order. Some
      encoders set them to the opposite corner even for alternating scans;
      accept that convention only for alternating scans, never infer direction. */
   size_t i, j;
   pointIndex(g, (size_t)ni*nj - 1, &i, &j);
   double lastLat = s32(t + 41)*unit, lastLon = s32(t + 45)*unit;
   bool endOK = fabs(g->latMin + j*g->dj - lastLat) <= latTol &&
                fabs(lon180(g->lonLeft + i*g->di - lastLon)) <= lonTol;
   if (!endOK && (g->scan & 0x10)) {
      double oppositeLat = (g->scan & 0x40) ? g->latMax : g->latMin;
      double oppositeLon = (g->scan & 0x80) ? g->lonLeft : g->lonRight;
      endOK = fabs(oppositeLat - lastLat) <= latTol &&
              fabs(lon180(oppositeLon - lastLon)) <= lonTol;
   }
   if (!endOK) return fail("grid endpoints inconsistent with increments/scanning mode");
   return true;
}

static bool sameGrid(const Zone *z, const Grid *g) {
   return z->nbLon == g->ni && z->nbLat == g->nj &&
      fabs(z->latMin - g->latMin) < 1e-7 &&
      fabs(lon180(z->lonLeft - g->lonLeft)) < 1e-7 &&
      fabs(z->latStep - g->dj) < 1e-9 && fabs(z->lonStep - g->di) < 1e-9;
}

static void setGrid(Zone *z, const Grid *g) {
   z->nbLon = g->ni; z->nbLat = g->nj;
   z->latMin = g->latMin; z->latMax = g->latMax;
   z->lonLeft = g->lonLeft; z->lonRight = g->lonRight;
   z->latStep = g->dj; z->lonStep = g->di;
   z->numberOfValues = g->ni*g->nj;
   z->anteMeridian = g->anteMeridian;
}

/* Test the exact payload size and the bitmap count before decoding. */
static bool packing(const Message *m, size_t points, size_t *bits,
                    double *ref, double *scale, double *decimal) {
   Section s = m->s[5], b = m->s[6], d = m->s[7];
   if (s.n != 16 || u16(s.p + 4) != 0)
      return fail("unsupported packing (GRIB2 template 5.0 required)");
   *bits = s.p[14];
   if (*bits > 32) return fail("more than 32 bits per packed value");
   *ref = ieee32(s.p + 6);
   *scale = ldexp(1.0, s16(s.p + 10));
   *decimal = pow(10.0, -(double)s16(s.p + 12));
   if (!isfinite(*ref) || !isfinite(*scale) || *scale == 0 ||
       !isfinite(*decimal) || *decimal == 0)
      return fail("invalid packing reference/scale");
   if (!b.n) return fail("missing bitmap indicator");
   size_t present = points;
   if (b.p[0] == 0) {
      size_t bytes = points / 8 + (points % 8 != 0);
      if (b.n - 1 != bytes) return fail("invalid bitmap size");
      present = 0;
      for (size_t k = 0; k < points; ++k)
         present += (b.p[1 + k/8] >> (7 - k%8)) & 1u;
   } else if (b.p[0] != 255 || b.n != 1) {
      return fail("unsupported bitmap (explicit / none required)");
   }
   if (present != u32(s.p) || (*bits && present > SIZE_MAX / *bits))
      return fail("packed value count inconsistent with grid/bitmap");
   size_t nbits = present * *bits;
   if (d.n != nbits/8 + (nbits%8 != 0))
      return fail("packed payload size inconsistent with value count");
   return true;
}

static bool addLong(long a[], size_t *n, size_t max, long x) {
   for (size_t k = 0; k < *n; ++k) if (a[k] == x) return true;
   if (*n == max) return fail("too many distinct metadata values");
   a[(*n)++] = x;
   return true;
}
static int compareLong(const void *a, const void *b) {
   long x = *(const long *)a, y = *(const long *)b;
   return (x > y) - (x < y);
}
static void intervals(Zone *z) {
   qsort(z->timeStamp, z->nTimeStamp, sizeof z->timeStamp[0], compareLong);
   z->intervalBegin = z->intervalEnd = 3;
   z->intervalLimit = 0;
   if (z->nTimeStamp > 1) {
      z->intervalBegin = z->timeStamp[1] - z->timeStamp[0];
      size_t n = z->nTimeStamp;
      z->intervalEnd = z->timeStamp[n-1] - z->timeStamp[n-2];
      for (size_t i = 1; i < n; ++i) {
         if (z->timeStamp[i] - z->timeStamp[i-1] == z->intervalEnd) {
            z->intervalLimit = i;
            break;
         }
      }
   }
}

static int timeIndex(const Zone *z, long hour) {
   for (size_t k = 0; k < z->nTimeStamp; ++k)
      if (z->timeStamp[k] == hour) return (int)k;
   return -1;
}

static bool storeField(const Message *m, const Grid *g, int f, size_t bitWidth,
                       double ref, double scale, double decimal, FlowP *out) {
   size_t pos = 0, points = (size_t)g->ni*g->nj;
   const uint8_t *b = m->s[6].p, *p = m->s[7].p;
   for (size_t k = 0; k < points; ++k) {
      float value = (float)MISSING;
      if (b[0] == 255 || ((b[1 + k/8] >> (7 - k%8)) & 1u)) {
         uint32_t raw = 0;
         for (size_t bit = 0; bit < bitWidth; ++bit, ++pos)
            raw = (raw << 1) | ((p[pos/8] >> (7 - pos%8)) & 1u);
         double v = (ref + raw*scale)*decimal;
         if (!isfinite(v) || fabs(v) > FLT_MAX) return fail("nonfinite decoded value");
         value = (float)v;
      }
      size_t i, j;
      pointIndex(g, k, &i, &j);
      FlowP *q = out + j*(size_t)g->ni + i;
      switch (f) {
      case F_U: case F_UCURR: q->u = value; break;
      case F_V: case F_VCURR: q->v = value; break;
      case F_G: q->g = value; break;
      case F_W: q->w = value; break;
      }
   }
   return true;
}

/* Two passes over messages: first metadata, then direct decoding into FlowP.
   No intermediate array of floats and no whole-file buffer. */
static bool scanFile(const char *file, Zone *z, FlowP *data, int flow, bool parametersOnly) {
   FILE *fp = fopen(file, "rb");
   if (!fp) return fail("cannot open GRIB file");
   uint8_t *buf = NULL;
   size_t cap = 0, size = 0;
   int ret, count = 0;
   bool ok = false;
   unsigned fields = 0;
   uint8_t seen[MAX_N_TIME_STAMPS] = {0};
   int64_t firstRef = -1;
   while ((ret = nextMessage(fp, &buf, &cap, &size)) > 0) {
      Message m;
      Grid g;
      long date, time, hour;
      int64_t reference;
      size_t bits;
      double ref, scale, decimal;
      if (count == INT_MAX) { fail("too many messages"); goto done; }
      ++count;
      if (!parseMessage(buf, size, &m)) goto done;
      if (m.s[4].n < 6) { fail("short section 4"); goto done; }
      int f = field(&m);
      if (f == F_IGNORE) continue;
      if (!referenceTime(&m, &reference, &date, &time)) {
         fail("invalid reference time"); goto done;
      }
      if (firstRef < 0) firstRef = reference;
      if (reference != firstRef) { fail("mixed forecast cycles"); goto done; }
      if (!forecastHour(&m, reference, &hour) || !parseGrid(&m, &g) ||
          (uint64_t)g.ni*g.nj > LONG_MAX ||
          !packing(&m, (size_t)g.ni*g.nj, &bits, &ref, &scale, &decimal))
         goto done;
      if (!data) {
         if (!fields) {
            setGrid(z, &g);
            z->centreId = u16(m.s[1].p);
            if (parametersOnly) {
               z->editionNumber = 2;
               z->stepUnits = 1;
               ok = true;
               goto done;
            }
         } else if (!sameGrid(z, &g)) { fail("mixed grid geometry"); goto done; }
         if (!addLong(z->timeStamp, &z->nTimeStamp, MAX_N_TIME_STAMPS, hour) ||
             !addLong(z->dataDate, &z->nDataDate, MAX_N_DATA_DATE, date) ||
             !addLong(z->dataTime, &z->nDataTime, MAX_N_DATA_TIME, time)) goto done;
         if (!(fields & (1u << f))) {
            if (z->nShortName == MAX_N_SHORT_NAME) goto done;
            snprintf(z->shortName[z->nShortName++], MAX_SIZE_SHORT_NAME, "%s", fieldName[f]);
         }
      } else {
         if ((flow == CURRENT) != (f == F_UCURR || f == F_VCURR)) {
            fail("wind/current field incompatible with requested flow"); goto done;
         }
         if (!sameGrid(z, &g) || date != z->dataDate[0] || time != z->dataTime[0]) {
            fail("GRIB metadata changed between passes"); goto done;
         }
         int k = timeIndex(z, hour);
         if (k < 0 || (seen[k] & (1u << f))) {
            fail("unknown forecast step or duplicate parameter/step"); goto done;
         }
         seen[k] |= (uint8_t)(1u << f);
         if (!storeField(&m, &g, f, bits, ref, scale, decimal,
                         data + (size_t)k*z->nbLat*z->nbLon)) goto done;
      }
      fields |= 1u << f;
   }
   if (ret < 0) goto done;
   if (!fields) { fail("no supported fields"); goto done; }
   if (!data) {
      z->editionNumber = 2;
      z->stepUnits = 1;
      z->nMessage = count;
      intervals(z);
   } else {
      unsigned required = flow == CURRENT ? (1u << F_UCURR) | (1u << F_VCURR)
                                         : (1u << F_U) | (1u << F_V);
      for (size_t k = 0; k < z->nTimeStamp; ++k) {
         if ((seen[k] & required) != required) {
            fail("U or V missing at one or more forecast steps"); goto done;
         }
         if ((seen[k] & fields) != fields) z->allTimeStepOK = false;
      }
      if (!z->allTimeStepOK)
         fprintf(stderr, "GRIB In house: optional fields missing at some steps (left at zero)\n");
      if (z->nMessage != count) { fail("message count changed between passes"); goto done; }
   }
   ok = true;
done:
   free(buf);
   fclose(fp);
   return ok;
}

bool readGribLists(const char *fileName, Zone *zone) {
   if (!fileName || !zone) return false;
   memset(zone, 0, sizeof *zone);
   if (!scanFile(fileName, zone, NULL, WIND, false)) {
      memset(zone, 0, sizeof *zone);
      return false;
   }
   return true;
}

bool readGribParameters(const char *fileName, Zone *zone) {
   /* Keep the original API: only update parameter fields, not time lists
      or the wellDefined state. Read just the first relevant message. */
   if (!fileName || !zone) return false;
   Zone meta = {0};
   if (!scanFile(fileName, &meta, NULL, WIND, true)) return false;
   zone->editionNumber = meta.editionNumber;
   zone->stepUnits = meta.stepUnits;
   zone->centreId = meta.centreId;
   zone->nbLon = meta.nbLon; zone->nbLat = meta.nbLat;
   zone->latMin = meta.latMin; zone->latMax = meta.latMax;
   zone->lonLeft = meta.lonLeft; zone->lonRight = meta.lonRight;
   zone->latStep = meta.latStep; zone->lonStep = meta.lonStep;
   zone->numberOfValues = meta.numberOfValues;
   zone->anteMeridian = meta.anteMeridian;
   return true;
}

bool readGribAll(const char *fileName, Zone *zone, int iFlow) {
   if (!fileName || !zone || (iFlow != WIND && iFlow != CURRENT)) return false;
   if ((iFlow == WIND && par.constWindTws > 0) ||
       (iFlow == CURRENT && par.constCurrentS > 0)) {
      initZone(zone);
      return true;
   }
   Zone next;
   /* On failure invalidate the destination; never leave an incomplete grid
      usable or associate old data with new metadata. */
   free(tGribData[iFlow]); tGribData[iFlow] = NULL;
   memset(zone, 0, sizeof *zone);
   if (!readGribLists(fileName, &next)) return false;
   size_t ni = (size_t)next.nbLon, nj = (size_t)next.nbLat, nt = next.nTimeStamp;
   if (!ni || !nj || !nt || ni > SIZE_MAX/nj ||
       ni*nj > SIZE_MAX/sizeof(FlowP)/nt || ni*nj > (size_t)LONG_MAX/nt)
      return fail("GRIB allocation too large");
   FlowP *data = calloc(ni*nj*nt, sizeof *data);
   if (!data) return fail("cannot allocate FlowP grid");
   next.allTimeStepOK = true;
   if (!scanFile(fileName, &next, data, iFlow, false)) {
      free(data);
      return false;
   }
   next.wellDefined = true;
   *zone = next;
   tGribData[iFlow] = data;
   return true;
}

bool readGribVRold(const char *fileName, Zone *zone) {
   (void)fileName; (void)zone;
   return fail("VR requires ecCodes");
}
