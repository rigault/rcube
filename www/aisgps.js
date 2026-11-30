/** Global AIS datas */
let aisData = null;

/** Global layer group to manage AIS markers */
let aisLayer = null;

/** AIS markers indexed by MMSI */
const aisMarkers = new Map (); // mas de rapport avc map leaflet !

/** Prevent simultaneous AIS requests */
let aisRequestPending = false;

/** The current GPS marker */
let gpsMarker = null;

/**
 * Create our own boat icon oriented according to GPS COG.
 * @param {number} cog - Course over ground in degrees.
 * @returns {L.DivIcon} GPS boat icon.
 */
function createGpsIcon (cog) {
   const validCog = Number.isFinite (cog) &&
      cog >= 0 && cog < 360;

   const symbol = validCog
      ? `<g transform="rotate(${cog} 50 50)">
           <path d="M50 12 L69 78 L50 66 L31 78 Z"
              fill="#0077dd" stroke="white"
              stroke-width="5" stroke-linejoin="round"/>
           <path d="M50 12 L69 78 L50 66 L31 78 Z"
              fill="none" stroke="#003b70"
              stroke-width="1.5" stroke-linejoin="round"/>
         </g>`
      : `<circle cx="50" cy="50" r="12"
            fill="#0077dd" stroke="white" stroke-width="4"/>`;

   return L.divIcon ({
      html: `
         <svg width="44" height="44" viewBox="0 0 100 100">
            <circle cx="50" cy="50" r="35"
               fill="#e5f3ff" fill-opacity="0.7"
               stroke="#0077dd" stroke-width="2"
               stroke-dasharray="4 4"/>
            ${symbol}
         </svg>`,
      iconSize: [44, 44],
      iconAnchor: [22, 22],
      popupAnchor: [0, -22],
      className: 'gps-boat-icon'
   });
}

/**
 * Display the current GPS marker and popup.
 * @param {Object} gpsData GPS response from the server.
 */
function showBoatPosition (gpsData) {
   // Check GPS validity before using coordinates
   if (! gpsData || ! gpsData.enabled || ! gpsData.valid) {
      if (gpsMarker) {
         map.removeLayer (gpsMarker);
         gpsMarker = null;
      }
      return;
   }

   const lat = gpsData.lat;
   const lon = gpsData.lon;

   // Check coordinates
   if (! Number.isFinite (lat) || ! Number.isFinite (lon) ||
       Math.abs (lat) > 90 || Math.abs (lon) > 180)
      return;

   const dms = latLonToStr (lat, lon, DMSType);
   const utc = new Date (gpsData.time * 1000).toISOString ();

   const popupContent = `
      <b>GPS</b><br>
      Coordinates: ${dms}<br>
      SOG: ${gpsData.sog} kn<br>
      COG: ${gpsData.cog}°<br>
      Time: ${utc}
   `;

   // Update existing marker or create a new one
   const gpsIcon = createGpsIcon (gpsData.cog);

   if (gpsMarker) {
      gpsMarker.setLatLng ([lat, lon]);
      gpsMarker.setIcon (gpsIcon);
      gpsMarker.setPopupContent (popupContent);
   } else {
      gpsMarker = L.marker ([lat, lon], {
         icon: gpsIcon,
         zIndexOffset: 1000
      })
         .addTo (map)
         .bindPopup (popupContent);
   }

   // Optional: center the map on the position
   // map.setView ([lat, lon]);
}

/**
 * Fetches the current GPS position from the local server.
 * Uses a timeout to prevent hanging if the server is unresponsive.
 */
async function fetchGpsPosition () {
   const controller = new AbortController ();
   const timeout = setTimeout (() => controller.abort (), 5000);

   try {
      const response = await fetch (apiUrl, {
         method: "POST",
         headers: {
            "Content-Type": "application/x-www-form-urlencoded"
         },
         body: `type=${REQ.NMEA_GPS}`,
         cache: "no-store",
         signal: controller.signal
      });

      if (! response.ok)
         throw new Error (`HTTP error ${response.status}`);

      const data = await response.json ();
      showBoatPosition (data);

   } catch (err) {
      console.error ("GPS fetch error:", err.message);
      if (gpsMarker) {
         map.removeLayer (gpsMarker);
         gpsMarker = null;
      }
   } finally {
      clearTimeout (timeout);
   }
}

/** Collision status supplied by the server; never infer safety from missing data. */
function aisRisk (target) {
   return target.collisionValid === true && [0, 1, 2].includes (target.risk) ?
      target.risk : -1;
}

function aisRiskLabel (target) {
   return ({ "-1": "Unknown", 0: "No alert", 1: "Watch", 2: "Alarm" })[aisRisk (target)];
}

function aisDistance (value) {
   return Number.isFinite (value) ? value.toFixed (2) : "—";
}

function aisTcpa (value) {
   return Number.isFinite (value) ?
      (value < 0 ? "Passed" : (value / 60).toFixed (1)) : "—";
}

/** Install the AIS alarm animation once, without changing the external CSS. */
function aisAlarmStyle () {
   if (document.getElementById ("ais-alarm-style")) return;
   const style = document.createElement ("style");
   style.id = "ais-alarm-style";
   style.textContent = `
      @keyframes aisAlarmPulse { 50% { opacity: 0.25; } }
      .ais-alarm-ring { animation: aisAlarmPulse 1s ease-in-out infinite; }
      @media (prefers-reduced-motion: reduce) {
         .ais-alarm-ring { animation: none; }
      }
   `;
   document.head.appendChild (style);
}

/**
 * Creates an oriented AIS target icon.
 */
function createAisIcon (target) {
   const classA = target.type >= 1 && target.type <= 3;

   const color = target.age > 60 ? "#888888" :
      classA ? "#008844" : "#2266CC";

   const angle = target.heading >= 0 ? target.heading :
      target.cog >= 0 && target.sog > 0 ? target.cog : null;

   const symbol = angle === null ?
      `<circle cx="12" cy="12" r="6"
         fill="${color}" stroke="white" stroke-width="1.2"/>` :
      `<g transform="rotate(${angle},12,12)">
         <path d="M12 2 L20 22 L12 17 L4 22 Z"
            fill="${color}" stroke="white" stroke-width="1.2"/>
       </g>`;

   const risk = aisRisk (target);
   if (risk === 2) aisAlarmStyle ();
   const ring = risk > 0 ?
      `<circle cx="12" cy="12" r="15" fill="none"
         stroke="${risk === 2 ? "#CC0000" : "#E08000"}"
         stroke-width="2.5" class="${risk === 2 ? "ais-alarm-ring" : ""}"/>` : "";

   return L.divIcon ({
      html: `<svg width="36" height="36"
                  viewBox="-6 -6 36 36">${ring}${symbol}</svg>`,
      iconSize: [36, 36],
      iconAnchor: [18, 18],
      popupAnchor: [0, -18],
      className: "ais-icon"
   });
}

/**
 * Builds the popup content for an AIS target.
 */
function aisPopupContent (target) {
   const classA = target.type >= 1 && target.type <= 3;
   const dms = latLonToStr (target.lat, target.lon, DMSType);

   // Protect AIS text against HTML injection
   const escape = str => String (str ?? "")
      .replaceAll ("&", "&amp;")
      .replaceAll ("<", "&lt;")
      .replaceAll (">", "&gt;")
      .replaceAll ('"', "&quot;")
      .replaceAll ("'", "&#39;");

   const name = escape (target.name || "Unknown vessel");

   const sog = target.sog >= 0 ?
      `${target.sog.toFixed (1)} kn` : "N/A";

   const cog = target.cog >= 0 ?
      `${target.cog.toFixed (1)}°` : "N/A";

   const heading = target.heading >= 0 ?
      `${target.heading}°` : "N/A";

   let str = `
      <b>${name}</b><br>
      MMSI: ${target.mmsi}<br>
      Class: ${classA ? "A" : "B"}<br>
   `;

   if (target.callSign)
      str += `Call sign: ${escape (target.callSign)}<br>`;

   if (target.length > 0)
      str += `Length: ${target.length} m<br>`;

   if (target.width > 0)
      str += `Width: ${target.width} m<br>`;

   if (target.draught > 0)
      str += `Draught: ${target.draught.toFixed (1)} m<br>`;

   if (target.destination)
      str += `Destination: ${escape (target.destination)}<br>`;

   str += `
      Coordinates: ${dms}<br>
      SOG: ${sog}<br>
      COG: ${cog}<br>
      Heading: ${heading}<br>
      Age: ${target.age} s<br>
      Distance: ${aisDistance (target.distance)} NM<br>
      CPA: ${aisDistance (target.cpa)} NM<br>
      TCPA: ${aisTcpa (target.tcpa)} min<br>
      <b>Risk: ${aisRiskLabel (target)}</b>
   `;

   return str;
}

/**
 * Displays and updates all AIS targets on the map.
 */
function showAisTargets (data) {
   aisData = data;

   if (! aisLayer)
      aisLayer = L.layerGroup ().addTo (map);

   // AIS disabled or invalid response
   if (! data || ! data.enabled ||
       ! Array.isArray (data.targets)) {
      aisLayer.clearLayers ();
      aisMarkers.clear ();
      return;
   }

   const activeMmsi = new Set ();

   for (const target of data.targets) {
      // Check coordinates
      if (! Number.isFinite (target.lat) ||
          ! Number.isFinite (target.lon) ||
          Math.abs (target.lat) > 90 ||
          Math.abs (target.lon) > 180)
         continue;

      const mmsi = target.mmsi;
      const latlng = [target.lat, target.lon];

      activeMmsi.add (mmsi);

      const icon = createAisIcon (target);
      const popup = aisPopupContent (target);

      let marker = aisMarkers.get (mmsi);

      if (marker) {
         // Update existing target
         marker.setLatLng (latlng);
         marker.setIcon (icon);
         marker.setPopupContent (popup);
      } else {
         // Create new target
         marker = L.marker (latlng, { icon })
            .bindPopup (popup)
            .addTo (aisLayer);

         aisMarkers.set (mmsi, marker);
      }
   }
   // Remove targets no longer reported by server
   // Omitted targets cannot be considered current, even if truncated.
   for (const [mmsi, marker] of aisMarkers) {
      if (! activeMmsi.has (mmsi)) {
         aisLayer.removeLayer (marker);
         aisMarkers.delete (mmsi);
      }
   }
}

/**
 * Fetches AIS targets from the local server.
 */
async function fetchAisPosition () {
   if (aisRequestPending)
      return;

   aisRequestPending = true;

   const controller = new AbortController ();
   const timeout = setTimeout (() => controller.abort (), 5000);

   try {
      const response = await fetch (apiUrl, {
         method: "POST",
         headers: {
            "Content-Type": "application/x-www-form-urlencoded"
         },
         body: `type=${REQ.NMEA_AIS}`,
         cache: "no-store",
         signal: controller.signal
      });

      if (! response.ok)
         throw new Error (`HTTP error ${response.status}`);

      const data = await response.json ();
      showAisTargets (data);

   } catch (err) {
      console.error ("AIS fetch error:", err.message);
      showAisTargets (null);

   } finally {
      clearTimeout (timeout);
      aisRequestPending = false;
   }
}

/**
 * Displays all AIS targets in a SweetAlert2 dialog.
 */
function aisDump () {
   if (! aisData || ! aisData.enabled ||
       ! aisData.targets || aisData.targets.length === 0) {
      Swal.fire ({
         title: "AIS",
         text: "No AIS target available",
         icon: "info"
      });
      return;
   }

   const escape = str => String (str ?? "")
      .replaceAll ("&", "&amp;")
      .replaceAll ("<", "&lt;")
      .replaceAll (">", "&gt;")
      .replaceAll ('"', "&quot;")
      .replaceAll ("'", "&#39;");

   // Alarms first, then warnings, unknown status, and normal targets.
   const priority = t => ({ 2: 3, 1: 2, "-1": 1, 0: 0 })[aisRisk (t)];
   const time = t => Number.isFinite (t.tcpa) && t.tcpa >= 0 ? t.tcpa : Infinity;
   const targets = [...aisData.targets].sort ((a, b) =>
      priority (b) - priority (a) || time (a) - time (b) ||
      (a.name || "").localeCompare (b.name || ""));

   let str = `
      <div style="overflow-x:auto">
      <table class="ais-table">
         <thead>
            <tr>
               <th>Name</th>
               <th>MMSI</th>
               <th>Class</th>
               <th>Size (m)</th>
               <th>Draught (m)</th>
               <th>Position</th>
               <th>SOG (kn)</th>
               <th>COG</th>
               <th>Heading</th>
               <th>Destination</th>
               <th>Age (s)</th>
               <th>Dist. (NM)</th>
               <th>CPA (NM)</th>
               <th>TCPA (min)</th>
               <th>Risk</th>
            </tr>
         </thead>
         <tbody>
   `;

   for (const t of targets) {
      const classA = t.type >= 1 && t.type <= 3;
      const risk = aisRisk (t);
      const color = risk === 2 ? "#CC0000" : risk === 1 ? "#B06000" :
         t.age > 60 ? "#888888" :
         classA ? "#008844" : "#2266CC";

      const size = t.length > 0 && t.width > 0 ?
         `${t.length} × ${t.width}` : "-";

      str += `
         <tr style="color:${color}">
            <td><b>${escape (t.name || "Unknown")}</b></td>
            <td>${t.mmsi}</td>
            <td>${classA ? "A" : "B"}</td>
            <td>${size}</td>
            <td>${t.draught > 0 ?
               t.draught.toFixed (1) : "-"}</td>
            <td>${escape (latLonToStr (
               t.lat, t.lon, DMSType))}</td>
            <td>${t.sog >= 0 ?
               t.sog.toFixed (1) : "-"}</td>
            <td>${t.cog >= 0 ?
               t.cog.toFixed (0) + "°" : "-"}</td>
            <td>${t.heading >= 0 ?
               t.heading + "°" : "-"}</td>
            <td>${escape (t.destination || "-")}</td>
            <td>${t.age}</td>
            <td>${aisDistance (t.distance)}</td>
            <td>${aisDistance (t.cpa)}</td>
            <td>${aisTcpa (t.tcpa)}</td>
            <td><b>${aisRiskLabel (t)}</b></td>
         </tr>
      `;
   }

   str += "</tbody></table></div><p>Snapshot at dialog opening — not live.</p>";

   if (aisData.truncated) str += "<p>Warning: AIS target list truncated.</p>";

   Swal.fire ({
      title: `AIS — ${targets.length} vessels`,
      html: str,
      width: "95%",
      confirmButtonText: "OK"
   });
}
