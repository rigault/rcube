/* launchVR.js
 * Virtual Regatta routing dialog
 * Requires SweetAlert2 and existing routing globals.
 */
async function getEstimatedAlphaVR() {
   const formData = `type=${REQ.DIR}&dir=grib`;

   try {
      const response = await fetch(apiUrl, {
         method: "POST",
         headers: {
            "Content-Type": "application/x-www-form-urlencoded"
         },
         body: formData
      });

      if (!response.ok) throw new Error(`HTTP ${response.status}`);

      const files = await response.json();

      if (!Array.isArray(files)) throw new Error("Invalid GRIB file list");

      // Select latest available GFS cycle
      const lastGFS = files
         .filter(f =>
            Array.isArray(f) &&
            /^GFS_\d{8}_(00|06|12|18)Z_\d+\.grb$/.test(f[0]) &&
            Number(f[1]) > 0
         )
         .sort((a, b) => b[0].localeCompare(a[0]))[0]?.[0];

      if (!lastGFS) throw new Error("No GFS file available");

      const alphaVR = estimateAlphaVR(lastGFS);

      console.log(`Last GFS: ${lastGFS}, estimated alphaVR: ${alphaVR.toFixed(2)}`);

      return alphaVR;

   } catch (error) {
      console.warn("Cannot estimate alphaVR:", error);
      return 0.5;
   }
}

/**
 * Estimate alphaVR using the latest downloaded GFS cycle.
 * Transition from H+3h30 to H+5h30.
 */
function estimateAlphaVR(gribFileName, now = new Date()) {
   const match = gribFileName.match(/^GFS_(\d{4})(\d{2})(\d{2})_(\d{2})Z_/);
   if (!match) return 1.0;
   const [, year, month, day, hour] = match;
   const cycleTime = Date.UTC(Number(year), Number(month) - 1, Number(day), Number(hour));
   const elapsedHours = (new Date(now).getTime() - cycleTime) / 3600000;
   return Math.max(0, Math.min(1, (elapsedHours - 3.5) / 2));
}

/**
 * Displays a SweetAlert2 modal for routing configuration.
 * Loads current values from routeParam and allows reset to defaults.
 * Specific for Virtual Regatta
 */
async function launchVR() {
   const [estimatedAlpha, polarLists] = await Promise.all([
      getEstimatedAlphaVR(),
      getRoutingPolarLists(false)
   ]);
   if (!polarLists) return;
   const boatNames = competitors.map(c => c.name);

   // Accept Date objects, strings and timestamps
   const localDateTime = (date = new Date()) => {
      const d = new Date(date);

      if (Number.isNaN(d.getTime()))
         return "";

      return new Date(
         d.getTime() - d.getTimezoneOffset() * 60000
      ).toISOString().slice(0, 16);
   };

   const defaults = {
      isoStep: DEFAULT_TIME_STEP,
      iBoat: 1,
      forbid: true,
      isoc: true,
      alphaVR: estimatedAlpha,
      staminaVR: 100,
      initialAmure: 0
   };

   const current = {
      startTimeStr: localDateTime(routeParam.startTime || new Date()),
      isoStep: launchTimeStep(routeParam.isoStep),
      iBoat: routeParam.iBoat ?? defaults.iBoat,
      forbid: routeParam.forbid ?? defaults.forbid,
      isoc: routeParam.isoc ?? defaults.isoc,
      alphaVR: defaults.alphaVR,
      staminaVR: routeParam.staminaVR ?? defaults.staminaVR,
      initialAmure: Number(routeParam.initialAmure ?? 0)
   };

   const escapeHtml = s => String(s).replace(/[&<>"']/g, c => ({
      "&": "&amp;",
      "<": "&lt;",
      ">": "&gt;",
      '"': "&quot;",
      "'": "&#39;"
   })[c]);

   const boatOptions =
      `<option value="0" ${current.iBoat === 0 ? "selected" : ""}>
         All boats
       </option>` +
      boatNames.map((name, i) =>
         `<option value="${i + 1}"
            ${current.iBoat === i + 1 ? "selected" : ""}>
            ${escapeHtml(name)}
          </option>`
      ).join("");

   const htmlContent = `
      <div class="swal-grid">

         <label for="vr-startTime">Date & Time:</label>
         <input type="datetime-local" id="vr-startTime"
                value="${current.startTimeStr}">

         <label for="vr-isoStep">Time Step:</label>
         <select id="vr-isoStep">
            <option value="300"
               ${current.isoStep === 300 ? "selected" : ""}>
               5 minutes
            </option>            
            <option value="600"
               ${current.isoStep === 600 ? "selected" : ""}>
               10 minutes
            </option>            
            <option value="900"
               ${current.isoStep === 900 ? "selected" : ""}>
               15 minutes
            </option>
            <option value="1800"
               ${current.isoStep === 1800 ? "selected" : ""}>
               30 minutes
            </option>
            <option value="3600"
               ${current.isoStep === 3600 ? "selected" : ""}>
               1 hour
            </option>
            <option value="10800"
               ${current.isoStep === 10800 ? "selected" : ""}>
               3 hours
            </option>
         </select>

         <label for="vr-boatSelect">Boat:</label>
         <select id="vr-boatSelect">
            ${boatOptions}
         </select>

         ${routingPolarFields("vr", polarLists)}

         <label for="vr-forbidZones">Forbid Zones:</label>
         <div>
            <input type="checkbox" id="vr-forbidZones"
                   ${current.forbid ? "checked" : ""}>
         </div>

         <label for="vr-isoc">Isochrones:</label>
         <div>
            <input type="checkbox" id="vr-isoc"
                   ${current.isoc ? "checked" : ""}>
         </div>

         <label for="vr-clipBoard">Request in Clipboard:</label>
         <div>
            <input type="checkbox" id="vr-clipBoard"
                   ${typeof clipBoard !== "undefined" && clipBoard
                     ? "checked" : ""}>
         </div>

         <label for="vr-alpha">GFS blend (alphaVR):</label>
         <div style="display:flex;align-items:center;gap:10px;">
            <input type="range" id="vr-alpha"
                   min="0" max="1" step="0.01"
                   value="${current.alphaVR}"
                   style="flex:1;min-width:0;">
            <output id="vr-alphaValue"
                    style="min-width:3em;text-align:right;">
               ${Number(current.alphaVR).toFixed(2)}
            </output>
         </div>

         <label for="vr-stamina">Stamina (%) :</label>
         <input type="number" id="vr-stamina"
                min="0" max="100" step="1"
                value="${current.staminaVR}">

         <label>Initial :</label>
         <div style="display:flex;gap:15px;align-items:center;">

            <label class="radio-pill">
               <input type="radio"
                      id="amureTribord"
                      name="initialAmure"
                      value="0"
                      ${current.initialAmure === 0 ? "checked" : ""}>
               Tribord
            </label>

            <label class="radio-pill">
               <input type="radio"
                      id="amureBabord"
                      name="initialAmure"
                      value="1"
                      ${current.initialAmure === 1 ? "checked" : ""}>
               Bâbord
            </label>
         </div>
      </div>

      <div class="swal-footer">
         <button type="button" id="vr-resetBtn"
                 class="swal2-deny swal2-styled">
            Reset
         </button>

         <button type="button" id="vr-launchBtn"
                 class="swal2-confirm swal2-styled">
            Launch Route
         </button>

         <button type="button" id="vr-cancelBtn"
                 class="swal2-cancel swal2-styled">
            Cancel
         </button>
      </div>
   `;

   Swal.fire({
      title: "Virtual Regatta Parameters",
      html: htmlContent,
      customClass: { popup: "swal-wide" },
      showConfirmButton: false,

      didOpen: () => {

         const el = id => document.getElementById(id);
         const alpha = el("vr-alpha");

         const updateAlpha = () => {
            el("vr-alphaValue").textContent =
               Number(alpha.value).toFixed(2);
         };

         alpha.addEventListener("input", updateAlpha);

         // Reset all controls
         el("vr-resetBtn").addEventListener("click", () => {
            el("vr-startTime").value = localDateTime();
            el("vr-isoStep").value = String(defaults.isoStep);
            resetRoutingPolarFields("vr", false);
            el("vr-boatSelect").value = String(defaults.iBoat);
            el("vr-forbidZones").checked = defaults.forbid;
            el("vr-isoc").checked = defaults.isoc;
            el("vr-clipBoard").checked = false;

            alpha.value = String(defaults.alphaVR);
            updateAlpha();

            el("vr-stamina").value = String(defaults.staminaVR);
            el("amureTribord").checked = true;
         });

         // Cancel
         el("vr-cancelBtn").addEventListener("click", () => {
            Swal.close();
         });

         // Launch VR routing
         el("vr-launchBtn").addEventListener("click", () => {

            const startTimeStr = el("vr-startTime").value;
            const startTime = new Date(startTimeStr);

            const alphaVR = Number(alpha.value);

            const staminaText = el("vr-stamina").value.trim();
            const staminaVR = Number(staminaText);

            if (!startTimeStr ||
                !Number.isFinite(startTime.getTime())) {
               Swal.showValidationMessage(
                  "Please enter a valid date and time."
               );
               return;
            }

            if (!Number.isFinite(alphaVR) ||
                alphaVR < 0 || alphaVR > 1) {
               Swal.showValidationMessage(
                  "alphaVR must be between 0 and 1."
               );
               return;
            }

            if (staminaText === "" ||
                !Number.isInteger(staminaVR) ||
                staminaVR < 0 || staminaVR > 100) {
               Swal.showValidationMessage(
                  "Stamina must be an integer between 0 and 100."
               );
               return;
            }

            const selectedAmure = Swal.getPopup()
               .querySelector('input[name="initialAmure"]:checked');

            if (!selectedAmure) {
               Swal.showValidationMessage(
                  "Please select an initial tack."
               );
               return;
            }

            const selectedPolars = readRoutingPolarFields("vr", false);
            if (!selectedPolars) return;
            setRoutingPolars(selectedPolars.polar);

            // Common routing parameters
            routeParam.startTime = startTime;
            routeParam.epochStart =
               Math.floor(startTime.getTime() / 1000);

            routeParam.isoStep =
               Number(el("vr-isoStep").value);

            routeParam.iBoat =
               Number(el("vr-boatSelect").value);

            routeParam.forbid =
               el("vr-forbidZones").checked;

            routeParam.isoc =
               el("vr-isoc").checked;

            clipBoard = el("vr-clipBoard").checked;

            routeParam.initialAmure =
               Number(selectedAmure.value);

            // Virtual Regatta parameters
            routeParam.VR = true;
            routeParam.alphaVR = alphaVR;
            routeParam.staminaVR = staminaVR;

            routeParam.model = "GFS";
            routeParam.withWaves = false;
            routeParam.withCurrent = false;

            routeParam.timeInterval = 0;
            routeParam.nTry = 0;

            console.log("VR routing parameters:", routeParam);

            Swal.close();
            updateStatusBar();
            request();
         });
      }
   });
}

