let userId = "admin"; // should be "" to enable authent
let password = "admin"; // idem
let DMSType = DMS_DISPLAY.DMS;
//let userId = "";
//let password = "";
const gpsActivated = true;
const aisActivated = true;
const trackActivated = true;
const gribSyncActivated = true;
const gpsTimer = 2;                                 // number of second between GPS server requests. 0 desactivates
const aisTimer = 5;                                 // number of second between AIS server requests. 0 desactivates
let rCubeKey = "C2A8tBkbZ9LmTk3JEfj7jSTmmxEYG53q";
let apiUrl = "http://localhost:8080";
const clearAppState = false;                       // true to clear all state 
const marksFile = "geo/rhumMarks.csv";

