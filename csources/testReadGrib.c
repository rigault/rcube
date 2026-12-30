/*
 * Standalone test of either reader. Link ONLY this file and one reader.
 * Test definitions of par/initZone replace the production r3util globals.
 * Usage: ./testReadGrib wind|current file.grb file.bin
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "r3types.h"
#include "r3util.h"
#include "readgriball.h"

Par par = {0};

void initZone(Zone *zone) {
   memset(zone, 0, sizeof *zone);
}

int main(int argc, char **argv) {
   if (argc != 4 || (strcmp(argv[1], "wind") && strcmp(argv[1], "current"))) {
      fprintf(stderr, "Usage: %s wind|current file.grb file.bin\n", argv[0]);
      return EXIT_FAILURE;
   }
   int flow = strcmp(argv[1], "current") == 0 ? CURRENT : WIND;
   Zone z = {0};
   if (!readGribAll(argv[2], &z, flow) || !z.wellDefined || !tGribData[flow]) {
      fprintf(stderr, "Read failed: %s\n", argv[2]);
      free(tGribData[flow]);
      return EXIT_FAILURE;
   }
   printf("reader=%s\n", gribReaderVersion());
   printf("grid=%ld %ld %.9f %.9f %.9f %.9f %.9f %.9f\n",
          z.nbLon, z.nbLat, z.lonLeft, z.lonRight, z.latMin, z.latMax,
          z.lonStep, z.latStep);
   printf("cycle=%ld %ld\n", z.dataDate[0], z.dataTime[0]);
   printf("steps=");
   for (size_t i = 0; i < z.nTimeStamp; ++i) printf("%s%ld", i ? " " : "", z.timeStamp[i]);
   printf("\nfields=");
   for (size_t i = 0; i < z.nShortName; ++i) printf("%s%s", i ? " " : "", z.shortName[i]);
   printf("\n");
   const size_t count = (size_t)z.nbLon*z.nbLat*z.nTimeStamp;
   _Static_assert(sizeof(FlowP) == 4*sizeof(float), "Unexpected FlowP layout");
   FILE *fp = fopen(argv[3], "wb");
   int ok = 0;
   if (fp) {
      ok = fwrite(tGribData[flow], sizeof(FlowP), count, fp) == count;
      if (fclose(fp)) ok = 0;
   }
   free(tGribData[flow]);
   return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
