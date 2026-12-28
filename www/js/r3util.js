// Current authentication credentials.
let userId = "";
let password = "";

/**
 * Automatically add authentication to Rcube API requests.
 */
const originalFetch = window.fetch.bind(window);

// Keep the existing restriction: Basic credentials are sent only to Rcube HTTPS.
function usesRcubeAuthentication(url = apiUrl) {
   const target = new URL(url, document.baseURI);
   return target.protocol === "https:" && target.hostname === "rcube.ddns.net";
}

function hasNamedCredentials(user, pass) {
   return Boolean(user && user !== "anonymous" && pass);
}

function rcubeAuthHeaders(headers, user, pass) {
   const result = new Headers(headers);
   result.delete("Authorization");
   if (hasNamedCredentials(user, pass)) {
      // Encode the actual UTF-8 bytes, like curl on a UTF-8 terminal.
      const bytes = new TextEncoder().encode(`${user}:${pass}`);
      const encoded = btoa(String.fromCharCode(...bytes));
      result.set("Authorization", `Basic ${encoded}`);
   }
   return result;
}

window.fetch = function (url, options = {}) {
   if (typeof url === "string" && url === apiUrl && usesRcubeAuthentication(url)) {
      options = {
         ...options,
         headers: rcubeAuthHeaders(options.headers, userId, password),
         credentials: "omit", // do not reuse cached browser-managed Basic credentials
         redirect: "error"
      };
   }
   return originalFetch(url, options);
};

/**
 * Read server capabilities before initializing navigation features.
 * Missing, invalid or unavailable capabilities must not enable a feature.
 */
async function loadServerCapabilities () {
   const controller = new AbortController();
   const timeout = setTimeout(() => controller.abort(), 10000);
   try {
      const response = await fetch (apiUrl, {
         method: "POST",
         headers: {"Content-Type": "application/x-www-form-urlencoded"},
         body: `type=${REQ.TEST}`,
         cache: "no-store",
         signal: controller.signal
      });
      if (!response.ok) throw new Error(`HTTP ${response.status}`);
      const data = await response.json();
      if (data._Error) throw new Error(data._Error);

      gpsActivated = data.gpsActivated === true;
      aisActivated = data.aisActivated === true;
      trackActivated = data.trackActivated === true;
      gribSyncActivated = data.gribSyncActivated === true;

      console.log("Server capabilities:", {
         gpsActivated, aisActivated, trackActivated, gribSyncActivated
      });
      if (![data.gpsActivated, data.aisActivated, data.trackActivated,
            data.gribSyncActivated].every(value => typeof value === "boolean")) {
         console.warn("Incomplete server capabilities; unconfirmed features remain disabled.");
      }
   } catch (error) {
      gpsActivated = aisActivated = trackActivated = gribSyncActivated = false;
      console.warn("Unable to retrieve server capabilities:", error.message);
   } finally {
      clearTimeout(timeout);
   }
}

/**
 * Sign-in status is based on the server's reported authorization level (REQ.TEST).
 * Level 0 is guest, including an invalid password silently mapped to anonymous by nginx.
 */
let authStatusGeneration = 0;

function updateAuthIndicator(state, name = "") {
   const button = document.getElementById("cadenas");
   if (!button) return;
   const status = {
      guest: ["Guest", "Guest — click to sign in", "fa-lock"],
      checking: ["Checking…", "Checking sign-in status", "fa-spinner"],
      signedIn: [name || "Signed in", `Signed in as ${name} — click to manage sign-in`, "fa-lock-open"],
      local: ["Local", "Local — no HTTP Basic authentication", "fa-lock-open"],
      unknown: ["Unknown", "Sign-in status could not be verified — click to retry", "fa-question-circle"]
   }[state];

   button.dataset.authState = state;
   button.title = status[1];
   button.setAttribute("aria-label", status[1]);
   const label = document.getElementById("authLabel");
   const icon = document.getElementById("authIcon");
   if (label) label.textContent = status[0];
   if (icon) icon.className = `fas ${status[2]}`;
}

async function probeAuthorizationLevel(user, pass) {
   if (!usesRcubeAuthentication())
      throw new Error("Authentication is not enabled for this API URL");

   // Verify candidate credentials without changing the credentials of other requests.
   const controller = new AbortController();
   const timeout = setTimeout(() => controller.abort(), 10000);
   try {
      const response = await originalFetch(apiUrl, {
         method: "POST",
         headers: rcubeAuthHeaders(
            {"Content-Type": "application/x-www-form-urlencoded"}, user, pass),
         body: `type=${REQ.TEST}`,
         cache: "no-store",
         credentials: "omit",
         redirect: "error",
         signal: controller.signal
      });
      if (response.status === 401) return 0;
      if (!response.ok) throw new Error(`HTTP ${response.status}`);
      const data = await response.json();
      const rawLevel = data["Authorization-Level"];
      const level = Number(rawLevel);
      if (!["number", "string"].includes(typeof rawLevel) ||
          String(rawLevel).trim() === "" || !Number.isInteger(level) || level < 0)
         throw new Error("Invalid authorization level");
      return level;
   } finally {
      clearTimeout(timeout);
   }
}

async function refreshAuthIndicator() {
   const generation = ++authStatusGeneration;
   if (!usesRcubeAuthentication()) {
      updateAuthIndicator("local");
      return;
   }
   const user = userId;
   const pass = password;
   if (!hasNamedCredentials(user, pass)) {
      updateAuthIndicator("guest");
      return;
   }

   updateAuthIndicator("checking");
   try {
      const level = await probeAuthorizationLevel(user, pass);
      if (generation === authStatusGeneration)
         updateAuthIndicator(level > 0 ? "signedIn" : "guest", user);
   } catch (error) {
      if (generation === authStatusGeneration)
         updateAuthIndicator("unknown");
      console.warn("Unable to verify sign-in status:", error.message);
   }
}

/**
 * Set DMS Degree Minute Second Display style
 * update global DMSType variable
 */
function updateDMS() {
  Swal.fire({
    title: "DMS display choice",
    confirmButtonText: "Confirm",
    showCancelButton: true,
    focusConfirm: false,
    input: 'select',
    inputOptions:  ['BASIC', 'DD', 'DM', 'DMS'],
    inputPlaceholder: 'DMS Type'
  }).then((result) => {
    if (result.isConfirmed) {
      console.log("DMS display set to:", result.value);
      DMSType = Number (result.value);
    }
  });
}

async function compareWind(dir){
    const selectedFile = await chooseFile(dir, "", false, "Grib Select");
    if (!selectedFile) return;

    const grib = `${dir}/${selectedFile}`;

    console.log("GRIB:", grib);

    const positions = [
        { name: "Gascogne", lat: 46, lon: -8 },
        { name: "Atlantique central", lat: 45, lon: -25 },
        { name: "Ouest Açores", lat: 38, lon: -35 },
        { name: "Atlantique NO", lat: 48, lon: -45 }
    ];

    if (!windy || !store || !windy.picker) {
        Swal.fire("Error", "Windy not initialized", "error");
        return;
    }

    if (store.get("product") !== "gfs") {
        Swal.fire("Erreur", "Select GFS in Windy", "warning");
        return;
    }

    const originalTimestamp = store.get("timestamp");

    const step = 3 * 3600 * 1000;
    const t0 = Math.ceil(Date.now() / step) * step;
    const results = [];

    Swal.fire({
        title: "Compare  Windy / RCube",
        html: "Calculate 12 points...",
        allowOutsideClick: false,
        didOpen: () => Swal.showLoading()
    });

    function wait(ms) {
        return new Promise(resolve => setTimeout(resolve, ms));
    }

    async function getWindyUV(lat, lon, timestamp) {
        store.set("timestamp", timestamp);

        console.log(
          "Windy demandé :",
          new Date(timestamp).toISOString(),
          "Windy store :",
          new Date(store.get("timestamp")).toISOString()
        );
        // Laisser Windy actualiser les données.
        await wait(3000);

        windy.picker.open({ lat, lon });

        for (let i = 0; i < 40; i++) {
            await wait(200);

            const p = windy.picker.getParams();

            if (p?.values?.length >= 2 &&
                Math.abs(p.lat - lat) < 0.001 &&
                Math.abs(p.lon - lon) < 0.001 &&
                Number.isFinite(p.values[0]) &&
                Number.isFinite(p.values[1])) {

                console.log(
                  "Picker :",
                   new Date(store.get("timestamp")).toISOString(),
                   lat, lon,
                   p.values[0].toFixed(3),
                   p.values[1].toFixed(3)
                );

                return {
                    u: p.values[0],
                    v: p.values[1]
                };
            }
        }

        throw new Error("Windy values are unavailable");
    }

    async function getRCubeUV(lat, lon, timestamp) {
        const body =
            `type=${REQ.COORD}` +
            `&boat=bidon,${lat},${lon}` +
            `&grib=${grib}` +
            // `&model=GFS` +
            `&VR=false` +
            `&n=1` +
            `&epochStart=${Math.floor(timestamp / 1000)}`;

        const response = await fetch(apiUrl, {
            method: "POST",
            headers: {
                "Content-Type": "application/x-www-form-urlencoded"
            },
            body
        });

        if (!response.ok)
            throw new Error(`HTTP ${response.status}`);

        const data = await response.json();

        if (data._Error)
            throw new Error(data._Error);

        return {
            u: data.meteoArray[0][0],
            v: data.meteoArray[0][1],
            grib: data.grib
        };
    }

    try {
        for (const h of [0, 3, 6]) {
            const timestamp = t0 + h * 3600000;

            for (const pos of positions) {
                try {
                    const w = await getWindyUV(
                        pos.lat, pos.lon, timestamp
                    );

                    const r = await getRCubeUV(
                        pos.lat, pos.lon, timestamp
                    );

                    results.push({
                        zone: pos.name,
                        heure: `T+${h}`,
                        windyU: w.u,
                        windyV: w.v,
                        rcubeU: r.u,
                        rcubeV: r.v,
                        deltaU: r.u - w.u,
                        deltaV: r.v - w.v,
                        // Écart de vitesse du vent en %
                        deltaTWSPct: Math.hypot(w.u, w.v) > 0.1
                          ? 100 * (Math.hypot(r.u, r.v) - Math.hypot(w.u, w.v)) / Math.hypot(w.u, w.v)
                          : null,

                        grib: r.grib
                    });
                } catch (e) {
                    results.push({
                        zone: pos.name,
                        heure: `T+${h}`,
                        error: e.message
                    });
                }
            }
        }
    } finally {
        store.set("timestamp", originalTimestamp);
    }

    console.table(results);
    const validResults = results.filter(r => Number.isFinite(r.deltaTWSPct));

    const meanDeltaTWS = validResults.length
       ? validResults.reduce(
           (sum, r) => sum + Math.abs(r.deltaTWSPct), 0
         ) / validResults.length
       : null;

    const t0UTC = new Date(t0).toISOString().slice(0, 16).replace("T", " ") + " UTC";

    const fmt = n =>
        Number.isFinite(n) ? n.toFixed(2) : "—";

    const rows = results.map(r => {
        if (r.error) {
            return `<tr>
                <td>${r.heure}</td>
                <td>${r.zone}</td>
                <td colspan="7">${r.error}</td>
            </tr>`;
        }

        return `<tr>
            <td>${r.heure}</td>
            <td>${r.zone}</td>
            <td>${fmt(r.windyU)}</td>
            <td>${fmt(r.rcubeU)}</td>
            <td>${fmt(r.deltaU)}</td>
            <td>${fmt(r.windyV)}</td>
            <td>${fmt(r.rcubeV)}</td>
            <td>${fmt(r.deltaV)}</td>
            <td>${r.deltaTWSPct === null ? "—" : fmt(r.deltaTWSPct) + "%"}</td>
        </tr>`;
    }).join("");

    const html = `
        <div style="overflow-x:auto">
        <table style="
            width:100%;
            border-collapse:collapse;
            font-size:13px;
            text-align:right;
        ">
            <thead>
                <tr>
                    <th>Hour</th>
                    <th>Zone</th>
                    <th>WU</th>
                    <th>RU</th>
                    <th>ΔU</th>
                    <th>WV</th>
                    <th>RV</th>
                    <th>ΔV</th>
                    <th>ΔTWS %</th>
                </tr>
            </thead>
            <tbody>${rows}</tbody>
        </table>
        <p style="text-align:center; margin-top:14px">
        <b>Absolute Mean difference TWS :</b>
        ${meanDeltaTWS === null ? "—" : meanDeltaTWS.toFixed(2) + " %"}
        (${validResults.length}/${results.length} compare)
        </p>

        </div>
        <p style="font-size:12px">
            W = Windy, R = RCube.
            U/V and differences in m/s.
        </p>`;

    Swal.fire({
       title: "Windy / RCube — Compare",
       html: `
           <div style="font-size:14px; margin-bottom:12px">
               <b>GRIB RCube :</b> ${grib}<br>
               <b>T0 :</b> ${t0UTC}
           </div>
       ${html}`,
       width: 1050,
       confirmButtonText: "Close"
    });
    return results;
}


/**
 * Re-init one server
 */
function initServer () {
   const formData = `type=${REQ.INIT}`;
   console.log ("Request sent:", formData);
   Swal.fire({
      title: 'Reinit server',
      html: 'It may take time...',
      allowOutsideClick: false,
      didOpen: () => {
         Swal.showLoading();
      }
   });

   fetch (apiUrl, {
      method: "POST",
      headers: {
         "Content-Type": "application/x-www-form-urlencoded"
      },
      body: formData
   })
   .then(response => response.json())
   .then (data => Swal.fire ("Reinit done", `Server: ${data.serverPort}`, "info"));
}

/**
 * display information about point (lat, lon)
 */
function coordStatus (lat, lon) {
   const name = "bidon";
   const formData = `type=${REQ.COORD}&boat=${name},${lat},${lon}&grib=grib/${gribLimits.name}`;
   console.log ("Request sent:", formData);
   Swal.fire({
      title: 'Info about coordinates…',
      html: 'It may take time...',
      allowOutsideClick: false,
      didOpen: () => {
         Swal.showLoading();
      }
   });

   fetch (apiUrl, {
      method: "POST",
      headers: {
         "Content-Type": "application/x-www-form-urlencoded"
      },
      body: formData
   })
   .then(response => response.json())
   .then(data => {
      console.log ("JSON received:", data);
      meteoGram (lat, lon, data);
   })
   .catch (error => {
      console.error("Error statusCoord:", error);
      Swal.fire("Erreur", "Impossible to access server", "error");
   });
}

// true wind direction (deg), same logic as C version
function fTwd(u, v) {
   const val = 180 + RAD_TO_DEG * Math.atan2(u, v);
   return (val > 180) ? (val - 360) : val;
}

// true wind speed (kt), Pythagoras, same as C version
function fTws(u, v) {
   return MS_TO_KN * Math.hypot(u, v);
}

// Map TWD (deg) to a small arrow character for display at top of chart
function directionToArrow(dirDeg) {
   if (!Number.isFinite(dirDeg)) return '•';

   let d = dirDeg;
   if (d < 0) d += 360;
   d = d % 360;

   // 45° sectors
   if (d >= 337.5 || d < 22.5) return '↓';
   if (d < 67.5) return '↙';
   if (d < 112.5) return '←';
   if (d < 157.5) return '↖';
   if (d < 202.5) return '↑';
   if (d < 247.5) return '↗';
   if (d < 292.5) return '→';
   return '↘';
}

// Simple formatter for booleans in footer
function boolToYesNo(b) {
   return b ? 'yes' : 'no';
}

// Read Windy wind at the same point and time as the RCube meteogram.
async function meteogramWindyStatus(lat, lon, timestamp) {
   const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
   if (typeof windy === 'undefined' || !windy?.picker || !store) return 'Windy: N/A';
   const picker = windy.picker;
   const originalTimestamp = store.get('timestamp');
   const originalOverlay = store.get('overlay');
   const model = String(store.get('product') || '').toUpperCase();
   const label = `Windy (${model.replace(/[^A-Z0-9_-]/g, '')}): `;
   try {
      picker.close();
      store.set('overlay', 'wind');
      store.set('timestamp', timestamp);
      await wait(3000);
      picker.open({lat, lon});
      for (let i = 0; i < 40; i++) {
         await wait(200);
         const p = picker.getParams();
         if (store.get('overlay') === 'wind' &&
             Math.abs(store.get('timestamp') - timestamp) < 60000 &&
             p?.values?.length >= 2 &&
             Math.abs(p.lat - lat) < 0.001 && Math.abs(p.lon - lon) < 0.001 &&
             Number.isFinite(p.values[0]) && Number.isFinite(p.values[1])) {
            const [u, v] = p.values;
            const twd = (Math.round(fTwd(u, v)) + 360) % 360;
            return `${label}${twd}° ${Math.round(fTws(u, v))}kn`;
         }
      }
   } catch (error) {
      console.warn('Meteogram Windy:', error);
   } finally {
      try { picker.close(); } catch (error) { console.warn(error); }
      try { store.set('timestamp', originalTimestamp); } catch (error) { console.warn(error); }
      try { store.set('overlay', originalOverlay); } catch (error) { console.warn(error); }
   }
   return label + 'N/A';
}

/**
 * Display a meteogram with wind, gust and waves using SweetAlert2 and Plotly.
 *
 * @param {number} lat - Latitude in degrees of the queried point.
 * @param {number} lon - Longitude in degrees of the queried point.
 * @param {Object} data - Meteo data object returned by the server.
 * @param {boolean} data.isSea - True if point is sea.
 * @param {boolean} data.isSeaTolerant - True if point is sea tolerant.
 * @param {boolean} data.inWind - True if point is inside wind domain.
 * @param {boolean} data.inCurrent - True if point is inside current domain.
 * @param {number} data.epochGribStart - Epoch time (seconds) of first row.
 * @param {Array<Array<number>>} data.meteoArray - Rows of [u, v, g, w].
 */
async function meteoGram(lat, lon, data) {
   if (!data || !Array.isArray(data.meteoArray) || data.meteoArray.length === 0) {
      Swal.fire('No meteo data', 'meteoArray is empty or missing.', 'error');
      return;
   }
   if (data.inWind == false) {
      let text = `Sea: ${boolToYesNo(data.isSea)}<br>Sea tolerant: ${boolToYesNo(data.isSeaTolerant)}<br>`;
      text += `Current: ${boolToYesNo(data.inCurrent)}`;
      Swal.fire ('No wind', text, 'warning');
      return;
   }

   const meteo = data.meteoArray;
   const epochStart = data.epochGribStart;

   const xDates = [];       // Date objects for x-axis
   const twsArray = [];     // wind speed kt
   const gustArray = [];    // gust kt
   const waveArray = [];    // wave height m
   const arrowText = [];    // wind direction arrows
   const twdDirArray = [];  // wind direction 0-360, integer degrees

   let maxValue = 0;

   for (let i = 0; i < meteo.length; i++) {
      const [u, v, g, w] = meteo [i];

      // Time: epochStart + i * 3600 seconds
      const date = new Date((epochStart + i * 3600) * 1000);
      xDates.push(date);

      // Wind direction and speed
      const twd = fTwd(u, v);        // deg, may be negative
      let twd360 = twd;
      if (twd360 < 0) twd360 += 360;
      twd360 = Math.round(twd360);   // integer degrees 0-360

      const tws = fTws(u, v);        // kt
      const gust = Number.isFinite(g) && g > 0 ? Math.max(tws, MS_TO_KN * g) : null; // gust in kt

      twsArray.push(tws);
      gustArray.push(gust);
      waveArray.push(w);
      twdDirArray.push(twd360);

      maxValue = Math.max(maxValue, tws, gust ?? 0, Number.isFinite(w) ? w : 0);

      arrowText.push(directionToArrow(twd));
   }

   // y-position for direction arrows: a bit above max value
   const arrowY = new Array(meteo.length).fill((maxValue || 1) * 1.1);

   // Use the same route date as updateStatusBar; fall back to real time without a route.
   const boatName = route ? Object.keys(route)[0] : undefined;
   const hasTimeline = Boolean(boatName && route[boatName]?.track?.[index]);
   const routeDate = hasTimeline ? getDateFromIndex(index, boatName) : null;
   const useTimeline = routeDate instanceof Date && Number.isFinite(routeDate.getTime());
   const now = new Date();
   const selectedDate = useTimeline ? routeDate : now;
   const timeLabel = useTimeline ? 'TimeLine' : 'Now';
   // Real time and selected timeline date, only within the GRIB range.
   const shapes = [];
   const annotations = [];
   function addTimeMarker(date, label, color, dash, yshift = 0) {
      if (date < xDates[0] || date > xDates[xDates.length - 1]) return;
      shapes.push({
         type: 'line', xref: 'x', yref: 'y',
         x0: date, x1: date, y0: 0, y1: (maxValue || 1) * 1.2,
         line: { color, width: 2, dash }
      });
      annotations.push({
         x: date, y: (maxValue || 1) * 1.2,
         xref: 'x', yref: 'y', text: label, showarrow: false,
         font: { size: 10, color }, yanchor: 'bottom', yshift
      });
   }
   if (xDates.length > 0) {
      addTimeMarker(now, 'now', 'black', 'dot');
      if (useTimeline)
         addTimeMarker(selectedDate, 'TimeLine', '#d97706', 'dash', 12);
   }

   // Plotly traces with custom hover templates and wind direction info
   const gustTrace = {
      name: 'Gust kt',
      x: xDates,
      y: gustArray,
      customdata: twdDirArray,
      mode: 'lines+markers',
      line: { width: 2, color: 'red' },
      marker: { size: 4 },
      hovertemplate:
         'Gust: %{y:.2f} kt<br>' +
         '<extra></extra>'
   };

   const windTrace = {
      name: 'Wind speed kt',
      x: xDates,
      y: twsArray,
      customdata: twdDirArray,
      mode: 'lines+markers',
      line: { width: 2, color: 'blue' },
      marker: { size: 4 },
      hovertemplate:
         'Wind: %{customdata}° %{y:.2f} kt' +
         '<extra></extra>'
   };

   const waveTrace = {
      name: 'Wave height m',
      x: xDates,
      y: waveArray,
      customdata: twdDirArray,
      mode: 'lines+markers',
      line: { width: 2, color: 'green' },
      marker: { size: 4 },
      yaxis: 'y',
      hovertemplate:
         'Wave: %{y:.2f} m' +
         '<extra></extra>'
   };

   // Direction arrows at top of graph
   const arrowTrace = {
      name: 'Wind direction',
      x: xDates,
      y: arrowY,
      mode: 'text',
      text: arrowText,
      textfont: { size: 14, color: 'gray' },
      hoverinfo: 'skip',
      showlegend: false
   };

   const layout = {
      margin: { l: 60, r: 20, t: 40, b: 80 },
      xaxis: {
         title: 'Local date and time',
         tickformat: '%Y-%m-%d %H:%M',
         nticks: 20,      // limit number of ticks to avoid crowding
         tickangle: -45
      },
      yaxis: {
         title: 'Wind kt - Waves m',
         rangemode: 'tozero'
      },
      legend: {
         orientation: 'h',
         x: 0,
         y: 1.1
      },
      hovermode: 'x unified',
      shapes: shapes,
      annotations: annotations
   };

   const footerHtml = 
      `${latLonToStr (lat, lon, DMSType)},&nbsp;&nbsp;` +
      `${epochToStrDate (epochStart)} locale,&nbsp;&nbsp;` +
      `Sea: ${boolToYesNo(data.isSea)},&nbsp;&nbsp;` +
      `Sea tolerant: ${boolToYesNo(data.isSeaTolerant)},&nbsp;&nbsp;` +
      `Wind: ${boolToYesNo(data.inWind)},&nbsp;&nbsp;` +
      `Current: ${boolToYesNo(data.inCurrent)},&nbsp;&nbsp;` +
      `grib: ${data.grib}`;

   // Selected RCube wind, interpolated in time from U/V components.
   const pad2 = n => String(n).padStart(2, '0');
   const localDate = `${selectedDate.getFullYear()}-${pad2(selectedDate.getMonth() + 1)}-${pad2(selectedDate.getDate())} ` +
      `${pad2(selectedDate.getHours())}:${pad2(selectedDate.getMinutes())} Local`;

   let timeStatus = `${timeLabel}: ${localDate} : RCube: N/A`;
   const h = (selectedDate.getTime() / 1000 - epochStart) / 3600;

   if (h >= 0 && h <= meteo.length - 1) {
      const i = Math.floor(h);
      const j = Math.min(i + 1, meteo.length - 1);
      const a = h - i;
      const [u0, v0, g0] = meteo[i];
      const [u1, v1, g1] = meteo[j];
      const lerp = (x, y) => x + a * (y - x);

      if ([u0, v0, u1, v1].every(Number.isFinite)) {
         const u = lerp(u0, u1);
         const v = lerp(v0, v1);
         const twd = (Math.round(fTwd(u, v)) + 360) % 360;
         const tws = fTws(u, v);
         timeStatus = `${timeLabel}: ${localDate} : RCube: ${twd}° ${Math.round(tws)}kn`;

         if ([g0, g1].every(g => Number.isFinite(g) && g > 0)) {
            const gust = Math.max(tws, MS_TO_KN * lerp(g0, g1));
            timeStatus += ` (gust: ${Math.round(gust)}kn)`;
         }
      }
   }

   if (isWindyMode()) {
      try {
         timeStatus += ` — ${await meteogramWindyStatus(lat, lon, selectedDate.getTime())}`;
      } catch (error) {
         console.warn("Meteogram Windy:", error);
         timeStatus += " — Windy: N/A";
      }
   }

   // SweetAlert2 dialog
   Swal.fire({
      title: "Meteogram",
      width: '90%',
      html: `<div style="font-weight:600; margin-bottom:8px;">${timeStatus}</div>` +
         '<div id="meteogram-plot" style="width: 100%; height: 60vh;"></div>',
      footer: footerHtml,
      didOpen: () => {
         const div = document.getElementById('meteogram-plot');
         Plotly.newPlot(div, [gustTrace, windTrace, waveTrace, arrowTrace], layout, {
            responsive: true
         });
      }
   });
}

/**
 * SweetAlert2 prompt for credentials
 */
async function promptForCreds() {
   if (!usesRcubeAuthentication()) {
      await Swal.fire("Sign in", "The local API does not use HTTP Basic authentication.", "info");
      return "cancelled";
   }

   const res = await Swal.fire({
      title: "Sign in",
      html: `
         <form>
            <input id="swal-user" class="swal2-input" placeholder="User ID" autocomplete="username">
            <input id="swal-pass" class="swal2-input" type="password"
                   placeholder="Password" autocomplete="current-password">
         </form>`,
      focusConfirm: false,
      showDenyButton: true,
      showCancelButton: true,
      showLoaderOnConfirm: true,
      allowOutsideClick: () => !Swal.isLoading(),
      allowEscapeKey: () => !Swal.isLoading(),
      confirmButtonText: "Sign in",
      denyButtonText: "Continue as guest",
      cancelButtonText: "Cancel",
      didOpen: () => {
         const popup = Swal.getPopup();
         const user = popup.querySelector("#swal-user");
         user.value = userId;
         (user.value ? popup.querySelector("#swal-pass") : user).focus();
      },
      preConfirm: async () => {
         const popup = Swal.getPopup();
         const user = popup.querySelector("#swal-user").value.trim();
         const pass = popup.querySelector("#swal-pass").value;
         if (!hasNamedCredentials(user, pass)) {
            Swal.showValidationMessage("User ID and password are required to sign in.");
            return false;
         }
         try {
            if (await probeAuthorizationLevel(user, pass) === 0) {
               Swal.showValidationMessage("Sign-in rejected by the server.");
               return false;
            }
         } catch (error) {
            Swal.showValidationMessage("Unable to verify sign-in. Please try again.");
            return false;
         }
         return {user, pass};
      }
   });

   if (res.isConfirmed && res.value) {
      ++authStatusGeneration;
      userId = res.value.user;
      password = res.value.pass;
      updateAuthIndicator("signedIn", userId);
      return "signed-in";
   }
   if (res.isDenied) {
      ++authStatusGeneration;
      userId = "";
      password = "";
      updateAuthIndicator("guest");
      return "guest";
   }
   return "cancelled";
}

/**
 * Get Grib name from server, fit map in grib bounds and display init Info
 */
function getServerInit () {
   const formData = `type=${REQ.PAR_JSON}`;
   console.log ("Request sent:", formData);
   fetch (apiUrl, {
      method: "POST",
      headers: {
         "Content-Type": "application/x-www-form-urlencoded"
      },
      body: formData
   })
   .then(response => response.json())
   .then(data => {
      console.log ("JSON received:", data);
      // Dialog box display
      gribLimits.bottomLat = data.bottomLat;
      gribLimits.leftLon = data.leftLon;
      gribLimits.topLat = data.topLat;
      gribLimits.rightLon = data.rightLon;
      gribLimits.name = data.grib;
      updateStatusBar ();
      const bounds = [[gribLimits.bottomLat, gribLimits.leftLon],[gribLimits.topLat, gribLimits.rightLon]];
      map.fitBounds(bounds);
      // alert (`bottomLat: ${gribLimits.bottomLat}, leftLon: ${gribLimits.leftLon}, topLat: ${gribLimits.topLat}, rigthtLon: ${gribLimits.rightLon}`);
   })
   .catch (error => {
      console.error("Error Init:", error);
      Swal.fire("Erreur", "Impossible to access server", "error");
   });
}

function helpInfoHtml(data, full) {
  const head = `
    <style>
      .swal-links { color:#444; text-decoration:none; font-weight:bold; }
      .swal-links:hover { text-decoration:underline; color:#222; }
    </style>
    <strong>Rcube:</strong><br>
    <strong>Version:</strong> 1.0.0<br><br>
    <strong>© 2025 rene.rigault@wanadoo.fr</strong><br><br>
  `;

  if (!full) return head;

  const bodyFull = `
    <strong>Références :</strong><br>
    <a href="https://www.windy.com/" class="swal-links" target="_blank">Windy</a><br>
    <a href="https://leafletjs.com/" class="swal-links" target="_blank">Leaflet</a><br>
    <strong>from server:</strong><br>
    ${data["Prog-version"]}<br>
    Conf File: ${data["Conf File"]}<br>
    GRIB Reader: ${data["Grib Reader"]}<br>
    GRIB Wind Memory: ${data["Memory for Grib Wind"].toLocaleString("fr-FR")}<br>
    GRIB old VR Wind Memory: ${data["Memory for GribVrOld"].toLocaleString("fr-FR")}<br>    
    GRIB Current Memory: ${data["Memory for Grib Current"].toLocaleString("fr-FR")}<br>
    API server port: ${data["API server port"]}<br>
    Memory usage: ${data["Memory usage in bytes"].toLocaleString("fr-FR")}<br>
    Authorization-Level: ${data["Authorization-Level"]}<br>
    Sea mask resolution (arcmin): ${data["Sea mask resolution (arcmin)"] ?? "N/A"}<br>
    Client IP address: ${data["Client IP Address"]}<br>
    User Agent: ${data["User Agent"]}<br>
    Compilation-date: ${data["Compilation-date"]}<br>
    Client side Windy model: ${typeof store !== "undefined" && store && typeof store.get === "function" ? (store.get("product") ?? "NA") : "NA"}
  `;

  return head + bodyFull;
}

/**
 * Display help Info
 * Retrieve some info from server
 */
async function helpInfo (full = false) {
   const formData = `type=${REQ.TEST}`;
   const headers = { "Content-Type": "application/x-www-form-urlencoded" };
   console.log ("Request sent:", formData);
   fetch (apiUrl, {
      method: "POST",
      headers,
      body: formData,
      cache: "no-store"
   })
   .then(response => response.json())
   .then(data => {
      console.log (JSON.stringify(data));
      // Dialog box display
      Swal.fire({
         title: "Help Info",
         html:  helpInfoHtml(data, full),
         icon: "info",
         showCancelButton: true,
         confirmButtonText: full ? "Less" : "More",
         customClass: { popup: "swal-wide" },
      }).then((result) => {
         if (result.isConfirmed) helpInfo(!full);
      });
   })
   .catch (error => {
      console.error("Error requesting help:", error);
      Swal.fire("Erreur", "Impossible to access server", "error");
   });
}

function getTIndex (index, boatName) {
   const theTime = getDateFromIndex (index, boatName);
   const diffHours = (theTime.getTime() - gribLimits.epochGribStart * 1000) / 3600000;
   const {iTInf, iTSup} = findTimeAround (diffHours);
   const iTime = (gribLimits.timeStamps[iTSup] - diffHours) < (diffHours - gribLimits.timeStamps[iTInf]) ? iTSup : iTInf;
   return iTime;
}

/**
 * Render wind barbs on the custom Leaflet canvas layer.
 *
 * This function draws a wind field using GRIB data on a canvas placed inside a
 * dedicated Leaflet pane. The canvas is automatically resized and aligned with
 * the current map viewport using geographic bounds (map.getBounds()).
 *
 * For each GRIB grid point, the function:
 *   1. Converts the (lat, lon) coordinate to a Leaflet layer point.
 *   2. Transforms it into the local canvas coordinate system.
 *   3. Applies optional thinning to avoid overdraw at low zoom levels.
 *   4. Draws a wind barb symbol representing U/V wind components.
 *
 * The canvas always stays visually below popups and markers, but above the base map.
 * Wind symbols update automatically when the map moves or zooms.
 *
 * Requirements:
 *   - `windCanvas` must be appended to a Leaflet pane via `map.createPane()`.
 *   - `dataGrib` must provide `getUVGW(timeIndex, latIndex, lonIndex)`.
 *   - `gribLimits` describes grid geometry (lat/lon steps, bounds, sizes).
 *   - `drawWindBarb(ctx, x, y, u, v)` must be defined elsewhere.
 *
 * Behavior:
 *   - Skips drawing points outside the visible map bounds.
 *   - Performs screen-space culling (one barb per 25px grid by default).
 *   - Reduces the number of barbs depending on map zoom (via `getWindStride()`).
 *
 * Called automatically from:
 *   `map.on('moveend zoomend resize', drawWind)`
 *
 * @function drawWind
 * @returns {void}
 */
function drawWind() {
  if (!isBarbMode() || !barbDisp || !windCanvas?.getContext) return;
  if (!route || !dataGrib || !dataGrib.getUVGW) return;
  const boatName = Object.keys(route)[0]; // Extract first key from response
  if (!route[boatName].track || route[boatName].track.length == 0
      || !dataGrib || !gribLimits || !gribLimits.timeStamps) return;

  const ctx = windCanvas.getContext('2d');
  const {
    nTimeStamp, nLat, nLon,
    bottomLat, leftLon,
    latStep, lonStep, nShortName
  } = gribLimits;
  console.log ("nTimeStamp: ", nTimeStamp, "nShortName: ", nShortName);

  const len0 = nTimeStamp * nLat * nLon * nShortName; // u v g w
  const len1 = dataGrib.values.length;
  if (len0 != len1) {
      console.warn ("In drawWind: unconsistent dataGrib length");
      Swal.fire ("Unexpected grib size", `Value Length: ${len1}, Expected: ${len0},`, "error");
      return;
  }

  // 🔴 use visible geographic bounds
  const mapBounds = map.getBounds(); // LatLngBounds
  const topLeft     = map.latLngToLayerPoint(mapBounds.getNorthWest());
  const bottomRight = map.latLngToLayerPoint(mapBounds.getSouthEast());
  const size        = bottomRight.subtract(topLeft);

  // Positionner et dimensionner le canvas
  L.DomUtil.setPosition(windCanvas, topLeft);
  windCanvas.width  = size.x;
  windCanvas.height = size.y;

  ctx.clearRect(0, 0, windCanvas.width, windCanvas.height);

  const zoom = map.getZoom();
  const stride = getWindStride(zoom);

  const cellSize = 25; // px
  const usedCells = new Set();
  const iTimeStamp = getTIndex(index, boatName);

  for (let iLat = 0; iLat < nLat; iLat += stride) {
    const lat = bottomLat + iLat * latStep;

    for (let iLon = 0; iLon < nLon; iLon += stride) {
      const lon = leftLon + iLon * lonStep;

      // Optionnel : petit culling géographique pour ne pas traiter tout le globe
      if (lat < mapBounds.getSouth() - 1 || lat > mapBounds.getNorth() + 1 ||
          lon < mapBounds.getWest() - 1  || lon > mapBounds.getEast() + 1) {
        continue;
      }

      const { u, v } = dataGrib.getUVGW(iTimeStamp, iLat, iLon);
      const latLng   = L.latLng(lat, lon);

      // Coordonnées en layer
      const pt = map.latLngToLayerPoint(latLng);

      // Ramener dans le repère du canvas (origine = topLeft)
      const x = pt.x - topLeft.x;
      const y = pt.y - topLeft.y;

      // Culling écran
      if (x < 0 || y < 0 || x > windCanvas.width || y > windCanvas.height) continue;

      const cx = Math.floor(x / cellSize);
      const cy = Math.floor(y / cellSize);
      const key = cx + "," + cy;
      if (usedCells.has(key)) continue;
      usedCells.add(key);

      drawWindBarb(ctx, x, y, u, v);
    }
  }
}

