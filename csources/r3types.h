/* this file includes in other file provides
. Constant definition with #define and enum
. Type definitions with typedef
*/
#pragma once
//#include <sys/_types/_time_t.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>

#define MAX_SIZE_RESOURCE_NAME 256              // Max size polar or grib name
#define MAX_SIZE_FEED_BACK    1024              // Max sieze of client feedback
#define MAX_SIZE_MESS         100000
#define STAMINA_SAIL          2                 // Virtual Regatta index for sail change
#define STAMINA_TACK          0                 // Virtual Regatta intex for tack or Gybe
#define STAMINA_FULL_PACK     1                 // Virtual regatta full pack 
#define N_MAX_NMEA_PORTS      3
#define CSV_SEP_POLAR         ";\t"             // for polar no comma because decimal separator may be comma 
#define WORKING_DIR           "" //ATT          // Default Working Dir if nothing specified in routing.par file
//#define WORKING_DIR           "/home/rr/routing/"
#define PARAMETERS_FILE       WORKING_DIR"par/routing.yaml" // default parameter file
#define TEMP_FILE_NAME        "routing.tmp"   // temporary file
#define TEMP_FILE_NAME1        "routing1.tmp"   // temporary file
#define MIN_LAT               (-80.0)           // Minimum latitude for getCoord
#define MAX_LAT               80.0              // Maximum latitude for getCoord
#define MIN_LON               (-180.0)          // Minimum longitude for getCoord
#define MAX_LON               360.0             // Maximum longitude for getCoord
#define MISSING               (0.001)           // for grib file missing values
//#define MISSING               (-999999)       // for grib file missing values
#define MS_TO_KN              (3600.0/1852.0)   // conversion meter/second to knots
#define KN_TO_MS              (1852.0/3600.0)   // conversion knots to meter/second
#define NM_TO_M               1852.0            // convert Nautical Mile to meter
#define EARTH_RADIUS          3440.065          // Earth's radius in nautical miles
#define RAD_TO_DEG            (180.0/M_PI)      // conversion radius to degree
#define DEG_TO_RAD            (M_PI/180.0)      // conversion degree to radius
/* Supported sea mask resolutions (points per degree). */
#define IS_SEA_RES_6MIN       10
#define IS_SEA_RES_1MIN       60
#define IS_SEA_RES_30SEC     120
#define IS_SEA_NLON(r)        (360 * (r) + 1)
#define IS_SEA_NLAT(r)        (180 * (r) + 1)
#define IS_SEA_NPOINTS(r)     ((size_t) IS_SEA_NLON(r) * IS_SEA_NLAT(r))
#define IS_SEA_NBYTES(n)      (((n) + 7) / 8)

/*! Sea mask: dimensions and bitmap in a single allocation. */
typedef struct {
   int resolution;                        // points per degree
   int nLon;
   int nLat;
   size_t nPoints;
   size_t nBytes;
   uint8_t bits[];                        // bit 1 = sea, bit 0 = land/forbidden
} SeaMask;
#define MAX_N_WAY_POINT       10                // Max number of Way Points
#define MAX_N_CMD             10
#define PROG_NAME             "RCube"         
#define PROG_VERSION          "0.1"  
#define PROG_AUTHOR           "René Rigault"
#define DESCRIPTION           "Routing calculates best route from pOr (Origin) to pDest (Destination) \
   taking into account grib files and boat polars"

#define MILLION               1000000           // Million !
#define NIL                   (-100000)         // for routing return when unreacheable

#define MAX_COG_RANGE      180                  // on each side
#define MIN_COG_STEP       1                    // one degre
#define MAX_VMG_CAPS       5                    // Two values for up VMG two for down VMG and one for direct cap

#define MAX_COG_CAPS       (2 * MAX_COG_RANGE / MIN_COG_STEP + 1)

#define MAX_SIZE_ISOC_OPT  (2 * MAX_N_SECTORS + 1)                  // Max size of stored isochrone   
#define MAX_SIZE_ISOC      (MAX_COG_CAPS * MAX_SIZE_ISOC_OPT)       // Max number of candidate points
#define MIN_ROUTING_STEP_S 300                                      // 5 minutes
#define MAX_N_ISOC         ((384 + 1) * 3600 / MIN_ROUTING_STEP_S)  // Max Hours in 16 days * 4 times per hours Max (tSep = 15 mn) required for STATIC way
#define MAX_N_POL_MAT_COLS    128               // Max number of column in polar
#define MAX_N_POL_MAT_LINES   128               // Max number of lines in polar
#define MAX_SIZE_JSON_HEADER  10000             // Max size json header when reading polar json

#define MAX_SIZE_LINE         1024		          // Max size of pLine in text files
#define MAX_SIZE_STD          1024		          // Max size of lines standard
#define MAX_SIZE_LINE_BASE64  1024              // Max size of line in base64 mail file
#define MAX_SIZE_TEXT         2048		          // Max size of text
#define MAX_SIZE_TEXT_FILE    50000		          // Max size of text file
#define MAX_SIZE_MESSAGE      2048		          // Max size of a mail message
#define MAX_SIZE_URL          1024		          // Max size of a URL
#define MAX_SIZE_DATE         32                // Max size of a string with date inside
#define MAX_SIZE_BUFFER       1000000           // big buffer for malloc
#define MAX_N_TIME_STAMPS     512               // Max number of time stamps in Grib file
#define MAX_N_DATA_DATE       4                 // Max number of date in grib file. 1 in practise
#define MAX_N_DATA_TIME       4                 // Max number of time date in egrib file. 1 in practise
#define MAX_N_SHORT_NAME      64                // Max number of short name in grib file
#define MAX_N_GRIB_LAT        1024              // Max umber of latitudes in grib file
#define MAX_N_GRIB_LON        2048              // Max number of longitudes in grib file
#define MAX_SIZE_SHORT_NAME   16                // Max size of string representing very short name
#define MAX_SIZE_NAME         64                // Max size of string representing a name
#define MAX_SIZE_NUMBER       64                // Max size of string representing a number
#define MAX_SIZE_FILE_NAME    512               // Max size of pLine in text files
#define MAX_SIZE_DIR_NAME     1024              // Max size of directory name
#define SMALL_SIZE            5                 // for short string
#define MAX_SIZE_FORBID_ZONE  100               // Max size per forbidden zone
#define MAX_N_FORBID_ZONE     32                // Max number of forbidden zones
#define N_METEO_ADMIN         4                 // administration: Weather Service US, DWD, etc
#define N_GRIB_DATA           3                 // WIND, CURRENT, Old Wind for VR

#define MAX_N_SAIL            32                // Max number of sails in PolMat object
#define MAX_N_SECTORS         7200              // Max number of sectors for optimization of sectors
#define LIMIT_SOG             100               // for SOG error detection
#define MAX_SIZE_INFO         512               // for checkArrival

enum {WIND, CURRENT, WIND_VR_OLD};              // for grib information. When VR used, WIND_FR_OLD is necessary
enum {WIND_POLAR, WAVE_POLAR, SAIL_POLAR};      // for polar information, either WIND or WAVE or SAIL
enum {BASIC, DD, DM, DMS};                      // degre, degre decimal, degre minutes, degre minutes seconds
enum {TRIBORD, BABORD};                         // amure TRIBORD = STARBOARD, BABORD = PORT
enum {ROUTING_STOPPED = -2, ROUTING_ERROR = -1, ROUTING_RUNNING = 0};   // for routingLaunch

#define MAX_TYPE              24
enum {REQ_KILL = -1793, REQ_TEST = 0, REQ_ROUTING = 1, REQ_COORD = 2, REQ_FORBID = 3, REQ_POLAR = 4, 
      REQ_GRIB = 5, REQ_DIR = 6, REQ_PAR_RAW = 7, REQ_PAR_JSON = 8, 
      REQ_INIT = 9, REQ_FEEDBACK = 10, REQ_DUMP_FILE = 11, REQ_NEAREST_PORT = 12, 
      REQ_MARKS = 13, REQ_CHECK_GRIB = 14, REQ_GPX_ROUTE = 15, REQ_GRIB_DUMP = 16, REQ_ANGLE = 17, 
      REQ_NMEA_GPS = 18, REQ_NMEA_AIS = 19, REQ_TRACK = 20, REQ_SYNC_GRIB = 21, REQ_GRIB_GET = 22, REQ_STAMINA = 23}; // type of request

/*! Client Request description */
typedef struct {
   int level;                                // level of authorization
   int type;                                 // type of request
   int cogStep;                              // step of cog in degrees
   int cogRange;                             // range of cog from x - RANGE_GOG, x + RAGE_COG+1
   int nSectors;                             // number of sector for optimization by sector   
   int algo;                                 // alogoritm used to calculate Isochrones
   int penalty0;                             // penalty in seconds for tack
   int penalty1;                             // penalty in seconds fot Gybe
   int penalty2;                             // penalty in seconds for sail change
   int initialAmure;                         // initial Amure of the routing calculation 0 = starboard = tribord, or 1 = port = babord
   int timeStep;                             // isoc time step in seconds
   time_t epochStart;                        // epoch time to start routing
   bool onlyUV;                              // for grib dump requesting only U and V
   bool mostComplete;                        // prefer latest forecast end when selecting a model GRIB
   bool isoc;                                // true if isochrones requested
   bool sortByName;                          // true if directory should be sorted by name, false if sorted by modif date
   bool onlyFirst;                           // true if only first file in directory listed
   bool forbid;                              // true if forbid zone (polygons or Earth) are considered
   bool withWaves;                           // true if waves specified in wavePolName file are considered
   bool withCurrent;                         // true if current specified in currentGribName is considered
   double staminaVR;                         // Init stamina for Virtual Regatta
   bool VR;                                  // Virtual Regatta Behavior Enabled
   double alphaVR;                           // For Virtual Regatta: blending GFS coefficient 
   double motorSpeed;                        // motor speed if used
   double threshold;                         // threshold for motor use
   double nightEfficiency;                   // efficiency of team at night
   double dayEfficiency;                     // efficiency of team at day
   double xWind;                             // multiply factor for wind
   double maxWind;                           // max Wind supported
   double constWindTws;                      // if not equal 0, constant wind used in place of grib file
   double constWindTwd;                      // the direction of constant wind if used
   double constWave;                         // constant wave height if used
   double constCurrentS;                     // if not equal 0, contant current speed Knots
   double constCurrentD;                     // the direction of constant current if used
   bool hasBoat;                             // true if one boat was provided
   struct {
      char name [MAX_SIZE_NAME];             // name of the boat
      double lat;                            // latitude
      double lon;                            // longitude
   } boat;                                   // one boat per request
   int nWp;                                  // number of waypoints
   struct {
      double lat;                            // latitude
      double lon;                            // longitude
   } wp [MAX_N_WAY_POINT];                   // way points
   int n;                                    // shipIndex for VR ; number of value in Meteo Array for REQ_POS
   int nCmd;                                 // Number of commands for TWA or GDG route
   struct {                                  // for Twa and Hdg based routing
      double angle;                          // angle (twa or hdg depeding on from Twa)
      time_t duration;                       // max duration in seconds
      int fromTwa;                           // true if twa routing
   } cmd [MAX_N_CMD];
   char action[32];
   char newFileName[MAX_SIZE_RESOURCE_NAME];
   size_t trackFrom;
   char model      [MAX_SIZE_RESOURCE_NAME]; // grib model
   char dirName    [MAX_SIZE_RESOURCE_NAME]; // remote directory name
   char wavePolName[MAX_SIZE_RESOURCE_NAME]; // polar file name
   char polarName  [MAX_SIZE_RESOURCE_NAME]; // polar file name
   char gribName   [MAX_SIZE_RESOURCE_NAME]; // grib file name
   char fileName   [MAX_SIZE_RESOURCE_NAME]; // resource file name
   char currentGribName [MAX_SIZE_RESOURCE_NAME];  // grib file name
   char feedback   [MAX_SIZE_FEED_BACK];      // for feed back info
} ClientRequest; 

struct MeteoElmt {
   int id; 
   char name [MAX_SIZE_NAME];
};

/*! Structure for SHP and forbid zones */
typedef struct {
   double lat;
   double lon;
} Point;

/*! Structure for polygon */
typedef struct {
    int n;
    Point *points;
} MyPolygon;

/*! Check grib structure */
typedef struct {
   int uMissing;
   int vMissing;
   int gMissing;
   int wMissing;
   int uStrange;
   int vStrange;
   int gStrange;
   int wStrange;
} CheckGrib;

/*! Wind point */ 
typedef struct {
   float u;                   // east west component of wind or current in meter/s
   float v;                   // north south component of wind or current in meter/s
   float w;                   // waves height WW3 model
   float g;                   // wind speed gust un meter/s
} FlowP;                      // either wind or current

/*! zone description */
typedef struct {
   bool   anteMeridian;       // set at true if zone crosses meridian 180
   bool   allTimeStepOK;
   bool   wellDefined;
   long   centreId;
   int    nMessage;
   long   editionNumber;
   long   numberOfValues;
   long   stepUnits;
   double latMin;
   double latMax;
   double lonLeft;
   double lonRight;
   double latStep;
   double lonStep;
   long   nbLat;
   long   nbLon;
   size_t nTimeStamp;
   size_t nDataDate;
   size_t nDataTime;
   //double time0Grib;          // time of the first forecast in grib in hours
   size_t nShortName;
   char   shortName [MAX_N_SHORT_NAME][MAX_SIZE_SHORT_NAME];
   long   timeStamp [MAX_N_TIME_STAMPS];
   long   dataDate [MAX_N_DATA_DATE];
   long   dataTime [MAX_N_DATA_TIME];
   long   intervalBegin;
   long   intervalEnd;
   size_t intervalLimit;
} Zone;

/*! Point in isochrone */
typedef struct {
   double lat, lon;    // position in decimal degrees
   double dd;          // distance to destination
   double score;       // radial squared distance or longitudinal projection
   int64_t id, father; // point identifiers
   int16_t sector;     // angular sector or parallel band
   int16_t sail;       // sail identifier
   int8_t toIndexWp;   // targeted waypoint (-1 for destination)
   uint8_t amure;      // TRIBORD or BABORD
   bool motor;
} Pp;
_Static_assert(sizeof(Pp) == 56, "Unexpected Pp size");

/*! polar Matrix description */
typedef struct {
   char   jsonHeader [MAX_SIZE_JSON_HEADER];           // json header if polr info read from json file
   double t [MAX_N_POL_MAT_LINES][MAX_N_POL_MAT_COLS]; // the table
   double maxAll;                   // max speed in all polar
   int    nLine;                    // number of raws includine line 0 (tws)
   int    nCol;                     // number of colmumn includoing col 0 (twa)
   bool   fromJson;                 // true id polar information collected from json file
   size_t nSail;                    // number of sail in polar. 0 is no information
   struct {
      int    id;                    // sail ID
      char   name [MAX_SIZE_NAME];  // sail Name
      double max;                   // max speed with this sail
   } tSail [MAX_N_SAIL];            // table of sails
} PolMat;

/*! Point for Sail Route  */
typedef struct {
   double stamina; // for virtual Regatta stamina management
   double lat;
   double lon;
   int64_t id;
   int64_t father;
   int    amure;
   int    toIndexWp;
   int    sail;
   bool   motor;
   double time;   // time in hours after start
   double oCap;   // orthodromic cap
   double od;     // orthodromic distance
   double lCap;   // loxodromic cap
   double sog;    // speed over ground
   double w;      // waves height WW3 model
   double g;      // wind speed gust
   double twd;    // wind direction
   double tws;    // wind speed in Knots
} SailPoint;

/* Way point route description */
typedef struct {
   int n;
   Point t [MAX_N_WAY_POINT];
} WayPointList;

/*! Route description  */
typedef struct {
   long   dataDate;                             // save Grib date
   long   dataTime;                             // save Grib time
   int    nIsoc;                                // number of Isochrones
   double isocTimeStep;                         // isoc time step for this route in hours
   int    n;                                    // number of steps
   double calculationTime;                      // compute time to calculate the route
   double lastStepDuration;                     // in hours, last step (to destination)
   double lastStepWpDuration [MAX_N_WAY_POINT]; // in hours, to waypoints 
   int    nWayPoints;                           // number of WayPoints (0 if only destination)
   double duration;                             // total time in hours of the route
   double totDist;                              // total distance in NM
   double motorDist;                            // distance using motor in NM
   double tribordDist;                          // distance sail tribord in NM
   double babordDist;                           // distance sail babord in NM   
   double distToDest;                           // distance to destination
   int    ret;                                  // return value of routing
   bool   destinationReached;                   // true if destination reaches
   int    nSailChange;                          // stat: number of sail chage
   int    nAmureChange;                         // stat: number of amure change
   char   lastPointInfo [MAX_SIZE_INFO];        // for checkArrival
   SailPoint *t;                                // array of points (maxNIsoc + 0), dynamic allocation
} SailRoute;

/*! Parameters */
typedef struct {
   char description [MAX_SIZE_LINE];         // comment about parameter file
   int gribSync;                             // 1 if GRIB synchronization is enabled
   int authent;                              // 1 if Authentication is enabled   
   int allwaysSea;                           // if 1 (true) then isSea is allways true. No earth avoidance !
   int algo;                                 // number of algorithm
   double tStep;                             // hours, for isochrones
   int cogStep;                              // step of cog in degrees
   int cogRange;                             // range of cog from x - RANGE_GOG, x + RAGE_COG+1
   int special;                              // special purpose
   double constWindTws;                      // if not equal 0, constant wind used in place of grib file
   double constWindTwd;                      // the direction of constant wind if used
   double constWave;                         // constant wave height if used
   double constCurrentS;                     // if not equal 0, contant current speed Knots
   double constCurrentD;                     // the direction of constant current if used
   int nSectors;                             // number of sector for optimization by sector
   char workingDir [MAX_SIZE_FILE_NAME];     // working directory
   char gribFileName [MAX_SIZE_FILE_NAME];   // name of grib file
   int  mostRecentGrib;                      // true if most recent grib in grib directory to be selected
   char web [MAX_SIZE_DIR_NAME];             // name of web directory
   char currentGribFileName [MAX_SIZE_FILE_NAME];   // name of current grib file
   char polarFileName [MAX_SIZE_FILE_NAME];  // name of polar file
   char wavePolFileName [MAX_SIZE_FILE_NAME];// name of Wave polar file
   char isSeaFileName [MAX_SIZE_FILE_NAME];  // name of file defining sea on earth
   char cliHelpFileName [MAX_SIZE_FILE_NAME];// text help for cli mode
   char tidesFileName [MAX_SIZE_FILE_NAME];  // list of ports witht lat, lon fo tides
   char feedbackFileName [MAX_SIZE_FILE_NAME];//for user feedback
   char logFileName [MAX_SIZE_FILE_NAME];    // log the runs
   char marksFileName [MAX_SIZE_FILE_NAME];  // Virtual Regatta marks   
   char forbidFileName [MAX_SIZE_FILE_NAME]; // Virtual Regatta restricted areas
   bool VR;                                  // Virtual Regatta mode
   double alphaVR;                           // Weight of the most recent GFS cycle, 0.0 to 1.0, for VR
   double staminaVR;                         // Init stamina fot VR
   int shipIndexVR;                          // fot VR
   double startTimeInHours;                  // time of beginning of routing after time0Grib
   char boatName [MAX_SIZE_NAME];             // name of the boat for current route
   Pp pOr;                                   // point of origine
   Pp pDest;                                 // point of destination
   int dispDms;                              // coordinate format for text reports and parameter files
   int penalty0;                             // penalty in seconds for tack
   int penalty1;                             // penalty in seconds fot Gybe
   int penalty2;                             // penalty in seconds for sail change
   double motorSpeed;                        // motor speed if used
   double threshold;                         // threshold for motor use
   double nightEfficiency;                   // efficiency of team at night
   double dayEfficiency;                     // efficiency of team at day
   double xWind;                             // multiply factor for wind
   double maxWind;                           // max Wind supported
   char smtpServer [MAX_SIZE_NAME];          // SMTP server name
   char smtpUserName [MAX_SIZE_NAME];        // SMTP user name
   char smtpTo [MAX_SIZE_NAME];              // SMTP destination for r3server
   char mailPw [MAX_SIZE_NAME];              // SMTP and IMAP password in memory
   char mailPwFile [MAX_SIZE_FILE_NAME];     // password file path
   int  nForbidZone;                         // number of forbidden zones
   //char forbidZone [MAX_N_FORBID_ZONE][MAX_SIZE_LINE]; // array of forbid zones
   struct {                                  // list of NEMEA ports with for each item, portName and speed 
      char portName [MAX_SIZE_NAME];
      int speed;
      bool open;
   } nmea [N_MAX_NMEA_PORTS];                // NMEA port Name, speed ...
   char trackDir[MAX_SIZE_FILE_NAME];        // Name of directory for track files
   int trackInterval;
   int nNmea;                                // number of ports activated
   int withWaves;                            // true if waves are considered
   int withCurrent;                          // true if current is  considered
   double aisCpaWarning;                     // NM
   int aisTcpaWarning;                       // seconds
   double aisCpaAlarm;                       // NM
   int aisTcpaAlarm;                         // seconds
   int aisMaxCpaAge;                         // seconds
} Par;

