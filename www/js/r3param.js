const isCloud = (window.location.hostname === "rcube.ddns.net");

let DMSType = DMS_DISPLAY.DMS;

// Server capabilities (REQ.TEST), disabled until confirmed.
let gpsActivated = false;
let aisActivated = false;
let trackActivated = false;
let gribSyncActivated = false;

const gpsTimer = 2;
const aisTimer = 5;

const rCubeKey = "C2A8tBkbZ9LmTk3JEfj7jSTmmxEYG53q";

let apiUrl = isCloud
   ? `${window.location.origin}/post-api/?_=${Date.now()}`
   : window.location.origin;

const clearAppState = false;
const marksFile = "geo/rhumMarks.csv";
