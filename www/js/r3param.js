const isCloud = (window.location.hostname === "rcube.ddns.net");

let DMSType = DMS_DISPLAY.DMS;

const gpsActivated = !isCloud;
const aisActivated = !isCloud;
const trackActivated = !isCloud;
const gribSyncActivated = !isCloud;

const gpsTimer = 2;
const aisTimer = 5;

const rCubeKey = "C2A8tBkbZ9LmTk3JEfj7jSTmmxEYG53q";

let apiUrl = isCloud
   ? `${window.location.origin}/post-api/?_=${Date.now()}`
   : window.location.origin;

const clearAppState = false;
const marksFile = "geo/rhumMarks.csv";
