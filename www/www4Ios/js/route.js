/* globals Swal, apiUrl, REQ, setRoutePolyline, setBoatPosition, windLayer */

/* =========================================================
   Routing client + playback controller
   ========================================================= */

/**
 * @typedef {{lat:number, lon:number}} LatLon
 * @typedef {{lat:number, lon:number, t:number}} RoutePoint
 * @typedef {{t0Epoch:number, dtRoute:number, pts:RoutePoint[], gribName:string, currentGrib:string}} RouteData
 */

window.lastRouteData = null;        // raw JSON returned by REQ.ROUTING
window.lastCurrentGribFile = "";    // from last route response: "currentGrib"
window.lastGribFile = "";           // from last route response: "grib"

const routeParam = {
  initialAmure: 1,
  model: "GFS",
  timeStep: 7200,
  polar: "pol/class40VR.csv",
  wavePolar: "wavepol/polwave.csv",
  forbid: "false",
  isoc: "false",
  withWaves: "false",
  withCurrent: "true",
  xWind: 1,
  maxWind: 100,
  penalty0: 180,
  penalty1: 180,
  penalty2: 180,
  motorSpeed: 0,
  threshold: 0,
  dayEfficiency: 1,
  nightEfficiency: 1,
  staminaVR:100,
  cogStep: 5,
  cogRange: 90,
  nSectors: 720,
  constWindTws: 0,
  constWindTwd: 0,
  constWave: 0,
  constCurrentS: 0,
  constCurrentD: 0
};

/**
 * Encode waypoints array as "lat,lon;lat,lon;...".
 * @param {LatLon[]} wps
 * @returns {string}
 */
function encodeWaypoints(wps) {
  return wps.map(p => `${p.lat},${p.lon}`).join(";");
}

/**
 * Build server POST payload for REQ.ROUTING.
 * IMPORTANT: no URL encoding because server doesn't decode %xx.
 *
 * Uses settings from `state` for:
 *  - model, timeStep,  polar, wavePolar, currentGrib, forbid, withWaves, withCurrent
 *
 * Other parameters come from `routeParam`.
 *
 * @param {any} state - appState
 * @returns {string}
 */
function buildRoutePostBody(state) {
  const boatName = "noname";

  const boatStr = `boat=${boatName},${state.boat.lat},${state.boat.lon};`;
  const wpsStr = `waypoints=${encodeWaypoints(state.waypoints)}`;

  const parts = [];
  parts.push(`type=${REQ.ROUTING}`);
  parts.push(boatStr);
  parts.push(`epochStart=${state.startEpoch}`);
  parts.push(wpsStr);

  // ---- Settings from UI (⚙️ dialog) ----
  parts.push(`model=${state.model}`);                       // GFS | ECMWF | ARPEGE | AROME | SYN
  parts.push(`mostComplete=${state.mostComplete === true}`);
  parts.push(`algo=${state.algo ?? 1}`);
  parts.push(`timeStep=${state.timeStep}`);                 // 300 | 600 | 900 | 1800 | 3600 | 10800
  parts.push(`polar=${state.polar}`);                       // pol/<name>
  parts.push(`wavePolar=${state.wavePolar}`);               // wavepolar name
  // parts.push(`currentGrib=${state.currentGrib}`);           // current grib name
  parts.push(`forbid=${state.forbid ? "true" : "false"}`);  // true | false
  parts.push(`withWaves=${state.withWaves ? "true" : "false"}`);  // true | false
  parts.push(`withCurrent=${state.withCurrent ? "true" : "false"}`);  // true | false
  parts.push(`xWind=${state.xWind}`);                       // expert parameter
  parts.push(`maxWind=${state.maxWind}`);                       // expert parameter
  parts.push(`penalty0=${state.penalty0}`);                       // expert parameter
  parts.push(`penalty1=${state.penalty1}`);                       // expert parameter
  parts.push(`penalty2=${state.penalty2}`);                       // expert parameter
  parts.push(`motorSpeed=${state.motorSpeed}`);                       // expert parameter
  parts.push(`threshold=${state.threshold}`);                       // expert parameter
  parts.push(`dayEfficiency=${state.dayEfficiency}`);                       // expert parameter
  parts.push(`nightEfficiency=${state.nightEfficiency}`);                       // expert parameter
  parts.push(`staminaVR=${state.staminaVR}`);                       // expert parameter
  parts.push(`initialAmure=${state.initialAmure}`);                       // expert parameter

  for (const [k, v] of Object.entries(routeParam)) {
    // IMPORTANT: do NOT duplicate parameters already set above
    if ([
      "model",
      "timeStep",
      "polar",
      "forbid",
      "withWaves",
      "withCurrent",
      "currentGrib",
      "wavePolar",
      "xWind",
      "maxWind",
      "penalty0",
      "penalty1",
      "penalty2",
      "motorSpeed",
      "threshold",
      "dayEfficiency",
      "nightEfficiency",
      "staminaVR",
      "initialAmure" // 0=st
    ].includes(k)) continue;

    parts.push(`${k}=${v}`);
  }

  return parts.join("&");
}

/**
 * Parse server routing response and extract minimal route data needed by client:
 * - epochStart
 * - isocTimeStep
 * - track => {lat,lon,t}
 * - grib name
 *
 * @param {any} json
 * @returns {RouteData}
 * @throws {Error} on server error or invalid response
 */
function parseRouteResponse(json) {
  if (!json || typeof json !== "object") {
    throw new Error("Invalid route response: not a JSON object");
  }

  if (json._Error) {
    throw new Error(`Server error: ${json._Error}`);
  }
  const t0Epoch = json.epochStart;
  const dtRoute = json.isocTimeStep;

  if (!Number.isFinite(t0Epoch) || !Number.isFinite(dtRoute)) {
    throw new Error("Invalid route response: missing epochStart/isocTimeStep");
  }

  if (!Array.isArray(json.track) || !json.track.length ||
      !json.track.every(row => Array.isArray(row) && [row[1], row[2], row[3]].every(Number.isFinite))) {
    throw new Error("Invalid or empty route track");
  }
  const pts = json.track.map(row => ({ lat: row[1], lon: row[2], t: t0Epoch + row[3] }));
  const currentGrib = json.currentGrib || "";
  const gribName = json.grib || "";

  return { t0Epoch, dtRoute, pts, gribName, currentGrib };
}

/* =========================================================
   Player (global)
   ========================================================= */
/**
 * Simple route playback controller ("tape deck").
 */
window.player = (function makePlayer() {
  let timer = null;
  let playing = false;

  /** @type {RouteData|null} */
  let route = null;

  let k = 0;
  const stepMs = 300;

  function setIndex(newK) {
    if (!route) return;
    const kk = Math.max(0, Math.min(route.pts.length - 1, Number(newK)));
    k = kk;
    update();
  }

  /**
   * Attach a route to the player and reset position to beginning.
   * @param {RouteData} r
   * @returns {void}
   */
  function setRoute(r) {
    stop();
    route = r;
    k = 0;
    lastCap = 0;
    syncSlider();
    update();
  }

  /**
   * Returns the first boat object stored in `lastRouteData` without assuming its name.
   *
   * @param {object} lastRouteData - 
   * @returns {object|null}
   */
  function getFirstBoatData(lastRouteData) {
    if (!lastRouteData || typeof lastRouteData !== "object") return null;

    const keys = Object.keys(lastRouteData);
    if (keys.length === 0) return null;

    const boat = lastRouteData; //[keys[0]];
    return (boat && typeof boat === "object") ? boat : null;
}

  /**
   * Extracts TWA (True Wind Angle) from `lastRouteData` for step index k.
   * According to your data layout, TWA is the 10th element in track[k] => index 9.
   *
   * @param {object} lastRouteData - The raw JSON object returned by the server.
   * @param {number} k - Step index in the track array.
   * @returns {number|null} TWA in degrees, or null if unavailable/out of range.
   */
  function getTwaFromLastRouteData(lastRouteData, k) {
    const boat = getFirstBoatData(lastRouteData);
    const track = boat?.track;

    if (!Array.isArray(track)) return null;
    if (!Number.isInteger(k) || k < 0 || k >= track.length) return null;

    const row = track[k];
    if (!Array.isArray(row) || row.length < 10) return null;

    const twa = row[9]; // 10th element
    return (typeof twa === "number" && Number.isFinite(twa)) ? twa : null;
  }

  /**
   * Updates the playback step:
   * - moves the boat marker to route.pts[k]
   * - updates the boat heading using the next point when available
   * - synchronizes and redraws the wind layer for the same step
   * - updates the status text and slider UI
   *
   * @returns {void}
   */
  let lastCap = 0;
  function update() {
    if (!route) return;

    const p = route.pts[k];
    const pNext = (k < route.pts.length - 1) ? route.pts[k+1] : null;
    const cap = pNext ? orthoCap(p.lat, p.lon, pNext.lat, pNext.lon) : lastCap;
    setBoatPosition(p.lat, p.lon);
    const twa = getTwaFromLastRouteData (window.lastRouteData, k);
    // console.log (JSON.stringify (window.lastRouteData));
    const tack = twa > 0 ? 0 : 1; // tribord=0, babord=1
    setBoatVisualState(cap, tack);
    lastCap = cap;

    windLayer.setRouteState({ epoch: p.t });
    windLayer.redraw();

    const s = document.getElementById("status");
    if (s) {
      const d = new Date(p.t * 1000);
      const boat = getFirstBoatData(lastRouteData);
      const model = route.model;
      const polarShort = formatPolarName(boat.polar || "", 15);
      const waves = (boat.wavePolar && boat.wavePolar !== ".") ? "W" : "";
      const curr = (boat.currentGrib && boat.currentGrib !== ".") ? "C" : "";
    
      s.innerHTML = `
        <div class="left">
          <span class="modelName"><b>${esc(model)} ${waves} ${curr}</b></span>
          <span class="polarName">${esc(polarShort)}</span>
        </div>
        <div class="right">
          ${esc(`${boat.destinationReached === false ? "! " : ""}${k + 1}/${route.pts.length}  ${dateToStr(d)}`)}
        </div>
      `;
    }
    syncSlider(); 
  }

  function syncSlider() {
    const sl = document.getElementById("routeSlider");
    if (!sl) return;

    if (!route) {
      sl.min = "0";
      sl.max = "0";
      sl.value = "0";
      sl.disabled = true;
      return;
    }
    sl.disabled = false;
    sl.min = "0";
    sl.max = String(route.pts.length - 1);
    sl.value = String(k);
  }

  /** @returns {void} */
  function gotoBeg() {
    if (!route) return;
    k = 0;
    stop();
    update();
  }

  /** @returns {void} */
  function gotoEnd() {
    if (!route) return;
    k = route.pts.length - 1;
    stop();
    update();
  }

  /**
   * Step by +/-1.
   * @param {number} dir
   * @returns {void}
   */
  function step(dir) {
    if (!route) return;
    k = Math.max(0, Math.min(route.pts.length - 1, k + dir));
    update();
  }

  /** @returns {void} */
  function tick() {
    if (!route) return stop();
    if (k >= route.pts.length - 1) return stop();
    k++;
    update();
  }

  /** @returns {void} */
  function play() {
    if (!route || playing) return;
    playing = true;
    document.getElementById("btnPlay").textContent = "Pause";
    timer = setInterval(tick, stepMs);
  }

  /** @returns {void} */
  function stop() {
    playing = false;
    document.getElementById("btnPlay").textContent = "Play";
    if (timer) clearInterval(timer);
    timer = null;
  }

  /** @returns {void} */
  function togglePlay() {
    playing ? stop() : play();
  }

  function reset() {
    stop();
    route = null;
    k = 0;
    const s = document.getElementById("status");
    if (s) s.textContent = "";
  }

  return { setRoute, gotoBeg, gotoEnd, step, togglePlay, reset, setIndex, syncSlider };
})();

/* =========================================================
   Compute route + load GRIB + draw wind
   ========================================================= */

/**
 * Compute route using REQ.ROUTING, render polyline + boat, then ensure GRIB is loaded and redraw wind.
 *
 * @param {any} state - appState (boat, waypoints, startEpoch, settings)
 * @returns {Promise<void>}
 * @throws {Error} on server errors or invalid responses
 */
window.computeRouteAndWind = async function computeRouteAndWind(state) {
  const body = buildRoutePostBody(state);
  const headers = { "Content-Type": "application/x-www-form-urlencoded;charset=UTF-8" };

  const res = await fetch(apiUrl, { method: "POST", headers, body, cache: "no-store" });
  if (!res.ok) throw new Error(`Routing HTTP error ${res.status}`);


  const json = await res.json();
  const route = parseRouteResponse(json);

  route.model = state.model || routeParam.model;
  const warnings = [];
  if (json.destinationReached === false) {
    const remaining = Number.isFinite(json.distToDest) ? ` — remaining distance: ${json.distToDest.toFixed(2)} NM` : "";
    warnings.push("Destination not reached" + remaining);
  }
  for (const [key, value] of Object.entries(json)) {
    if (/^_Warning(?:_|$)/.test(key) && value) warnings.push(String(value));
  }

  // Load the exact GRIB before exposing the new route to the player.
  // Never leave a new route displayed with an old wind field.
  if (!route.gribName || route.gribName === ".") {
    throw new Error("No wind GRIB returned by routing");
  }
  Swal.update({ title: "Loading route GRIB…" });
  Swal.showLoading();
  const { meta, field } = await window.ensureGribLoaded(
    route.model, route.gribName, !!state.onlyUV, state.mostComplete
  );

  window.lastRouteData = json;
  window.lastCurrentGribFile = route.currentGrib || "";
  window.lastGribFile = route.gribName;
  windLayer.set(meta, field);
  setRoutePolyline(route.pts.map(p => [p.lat, p.lon]));
  window.player.setRoute(route);
  return warnings;
};
