#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <ctype.h>
#include "glibwrapper.h"
#include "r3types.h"
enum {NORMAL, IN_TABLE, AFTER_BRACKET, IN_STRING};

bool transTable (const char *in, char *out, size_t len) {
  //strlcpy (out, in, len);
  //return true;
  if (! in || !*in) return false;
  int level = 0;
  int status = NORMAL;
  //char str [MAX_SIZE_LINE];  
  char c = in[0];
  size_t k = 0;
  for (size_t i = 0; c != '\0' && i < len && k < len; i += 1) {
    c = in[i];
    /*if (isspace (c)) continue;
    if (c == '[') {
       level += 1;
       status = AFTER_BRACKET;
    }
    else if (c == ']') {
       level -= 1;
       if (status == IN_STRING) out [k++] = '"';             
       status = NORMAL;
    }
    else if (c == ',') {
       if (status == IN_STRING) out [k++] = '"';                    
       status = NORMAL;
    }
    else if ((c < '0' || c > '9') && status == AFTER_BRACKET)  {
        out [k++] = '"';      
        status = IN_STRING;
    }*/
    out [k++] = c;
  }
  out [k++] = ',';
  out [k] = '\0';
  return true;
}

bool yamlToJson (const char *fileName, char *out, size_t maxLen) {
  int status = NORMAL;;
  if (! fileName) return false;
  FILE *f = fopen (fileName, "r");
  char *pt;
  char name [MAX_SIZE_NAME];
  char str [2* MAX_SIZE_LINE], strFinal [3* MAX_SIZE_LINE];
  if (!f) return false;
  char buffer [MAX_SIZE_TEXT];
  strlcpy (out, "{\n", maxLen);
  while (fgets (buffer, sizeof (buffer), f) != NULL ) {
      str [0] = '\0';      
      if ((buffer [0] == '#') || (buffer [0] == '-') || (buffer [0] == '.')) continue;
      g_strstrip (buffer);
      pt = strchr (buffer, '#'); 
      if (pt) *pt = '\0'; // cut line
      if (status == IN_TABLE) {
         if (buffer[0] == '-') {
            if (transTable (buffer + 1, str, sizeof (str))) { 
              printf ("Table: %s\n", str);
              strlcat (out, str, maxLen);
            }
         }
         else {
            pt = strrchr (out, ',');
            if (pt) *pt = '\0';
            strlcat (out, "],\n", maxLen);
            status = NORMAL;
         }
      }
      if (status == NORMAL) {
         pt = strchr(buffer, ':');
         if (! pt) continue;
         strlcpy (name, buffer, pt - buffer + 1);
         snprintf (str, sizeof str, "  \"%s\": ",  name);
         strlcat (out, str, maxLen); 
         if (strcmp (name, "NMEA") == 0 || strcmp (name, "FORBID_ZONES") == 0) {
           strlcat (out, "[", maxLen);        
           status = IN_TABLE;
         }
         else {
            pt += 1;
            while (isspace (*pt)) pt +=1;
            if (isdigit(*pt)) snprintf (strFinal, sizeof strFinal, "%s,\n", pt);
            else snprintf (strFinal, sizeof strFinal, "\"%s\",\n", pt);
            strlcat (out, strFinal, maxLen);
         }
      }
  }
  fclose(f);
  pt = strrchr (out, ',');
  if (!pt) return false;
  *pt = '\0';
  strlcat (out, "\n}\n", maxLen);  
  return true;
}

int main (int argc, char *argv[]) {
  char out[10000];
  if (argc != 2) return EXIT_FAILURE;
  yamlToJson (argv [1], out, sizeof out);
  printf ("%s\n", out);
}
