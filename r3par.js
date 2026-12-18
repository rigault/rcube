/* jshint esversion: 6 */

/**
 * Opens a SweetAlert2 modal with two tabs to modify route parameters.
 *
 * @param {Object} routeParam - The object containing route parameters.
 */
function changeParam(routeParam) {
   Swal.fire({
      title: 'Edit Route Parameters',
      html: `
         <div class="tab-container">
            <div class="tabs">
               <button class="tab-button active" onclick="switchTab(event, 'behavior')">Behavior</button>
               <button class="tab-button" onclick="switchTab(event, 'technical')">Technical</button>
               <button class="tab-button" onclick="switchTab(event, 'constFlows')">Const Flows</button>
            </div>
            
            <div id="behavior" class="tab-content active">
               <div class="form-group"><label>X Wind</label><input type="number" id="xWind" min="0.50" max="1.50" step="0.01" value="${routeParam.xWind || ''}"></div>
               <div class="form-group"><label>Max Wind</label><input type="number" id="maxWind" min="10" max="150" value="${routeParam.maxWind || ''}"></div>
               <div class="form-group"><label>Tack (sec)</label><input type="number" id="penalty0" value="${routeParam.penalty0 || ''}"></div>
               <div class="form-group"><label>Gybe (sec)</label><input type="number" id="penalty1" value="${routeParam.penalty1 || ''}"></div>
               <div class="form-group"><label>Sail Change (sec)</label><input type="number" id="penalty2" value="${routeParam.penalty2 || ''}"></div>
               <div class="form-group"><label>Motor Speed</label><input type="number" id="motorSpeed" step="0.1" value="${routeParam.motorSpeed || ''}"></div>
               <div class="form-group"><label>Threshold Motor</label><input type="number" id="threshold" step="0.1" value="${routeParam.threshold || ''}"></div>
               <div class="form-group"><label>Day Efficiency</label>
                  <input type="number" id="dayEfficiency" min="0.50" max="1.50" step="0.01" value="${routeParam.dayEfficiency || ''}">
               </div>
               <div class="form-group"><label>Night Efficiency</label>
                  <input type="number" id="nightEfficiency" min="0.50" max="1.50" step="0.01" value="${routeParam.nightEfficiency || ''}">
               </div>
            </div>

            <div id="technical" class="tab-content">
               <div class="form-group"><label>COG Step</label><input type="number" id="cogStep" min="1" max="10" value="${routeParam.cogStep || ''}"></div>
               <div class="form-group"><label>COG Range</label><input type="number" id="cogRange" min="1" max="180" value="${routeParam.cogRange || ''}"></div>
               <div class="form-group"><label>nSectors</label><input type="number" id="nSectors" min="90" max="7200" value="${routeParam.nSectors || ''}"></div>               
               <div class="form-group"><label>Algo</label><select id="algo">${[1, 2, 3, 4, 7, 8].map(a => `<option value="${a}" ${a === Number(routeParam.algo) ? "selected" : ""}>${a}</option>`).join("")}</select></div>
               <div style="text-align:center; margin:10px 0;">
                  <button type="button" id="recommendedParams" class="swal2-styled" style="background:#ffa500; margin:0; padding:6px 12px;">Recommended parameters</button>
                  <small id="recommendedInfo" aria-live="polite" style="display:block; margin-top:5px;"></small>
               </div>
               <div class="form-group">
                  <label for="lastPointInfo">Last Point Info</label>
                  <input type="checkbox" style="margin-left: 0" id="lastPointInfo" ${routeParam.lastPointInfo ? 'checked' : ''}>
               </div>
            </div>
            <div id="constFlows" class="tab-content">
               <div class="form-group"><label>Const Wind TWS</label><input type="number" id="constWindTws" min="0" max="100" value="${routeParam.constWindTws || ''}"></div>
               <div class="form-group"><label>Const Wind TWD</label><input type="number" id="constWindTwd" min="0" max="360" value="${routeParam.constWindTwd || ''}"></div>
               <div class="form-group"><label>Const Wave Height</label><input type="number" id="constWave" min="0" max="10" value="${routeParam.constWave || ''}"></div>
               <div class="form-group"><label>Const Current Speed</label><input type="number" id="constCurrentS" min="0" max="10" value="${routeParam.constCurrentS || ''}"></div>
               <div class="form-group"><label>Const Current Dir</label><input type="number" id="constCurrentD" min="0" max="360" value="${routeParam.constCurrentD || ''}"></div>
            </div>
         </div>
         </div>
      `,
      showCancelButton: true,
      confirmButtonText: 'Save',
      didOpen: () => {
         const popup = Swal.getPopup();
         const button = popup.querySelector('#recommendedParams');
         const info = popup.querySelector('#recommendedInfo');
         button.addEventListener('click', async () => {
            button.disabled = true;
            info.textContent = 'Reading polar...';
            let range = 140;
            let message;
            try {
               const name = polarName;
               const path = name.startsWith('pol/') ? name : `pol/${name}`;
               console.log(`Recommended parameters: type=${REQ.POLAR}&polar=${path}`);
               const response = await fetch(apiUrl, {
                  method: 'POST',
                  headers: {'Content-Type': 'application/x-www-form-urlencoded'},
                  body: `type=${REQ.POLAR}&polar=${path}`,
                  cache: 'no-store'
               });
               if (!response.ok) throw new Error(`HTTP ${response.status}`);
               const data = await response.json();
               if (data._Error) throw new Error(data._Error);
               if (!Number.isInteger(data.cogRangeReco) || data.cogRangeReco < 1 || data.cogRangeReco > 180)
                  throw new Error('No valid recommendation');
               range = data.cogRangeReco;
               message = `COG Range: ${range}° (${name})`;
            } catch (error) {
               console.error('Polar recommendation:', error);
               message = `${error.message || error}; fallback: 140°`;
            }
            popup.querySelector('#cogStep').value = 1;
            popup.querySelector('#cogRange').value = range;
            popup.querySelector('#nSectors').value = 3600;
            popup.querySelector('#algo').value = 8;
            info.textContent = message;
            button.disabled = false;
         });
      },
      preConfirm: () => {
         return {
            xWind: parseFloat(document.getElementById('xWind').value),
            maxWind: parseInt(document.getElementById('maxWind').value),
            penalty0: parseInt(document.getElementById('penalty0').value),
            penalty1: parseInt(document.getElementById('penalty1').value),
            penalty2: parseInt(document.getElementById('penalty2').value),
            motorSpeed: parseFloat(document.getElementById('motorSpeed').value),
            threshold: parseFloat(document.getElementById('threshold').value),
            dayEfficiency: parseFloat(document.getElementById('dayEfficiency').value),
            nightEfficiency: parseFloat(document.getElementById('nightEfficiency').value),
            cogStep: parseInt(document.getElementById('cogStep').value),
            cogRange: parseInt(document.getElementById('cogRange').value),
            nSectors: parseInt(document.getElementById('nSectors').value),            
            algo: parseInt(document.getElementById('algo').value),
            lastPointInfo: document.getElementById("lastPointInfo").checked,
            constWindTws: parseFloat(document.getElementById('constWindTws').value),
            constWindTwd: parseInt(document.getElementById('constWindTwd').value),
            constWave: parseFloat(document.getElementById('constWave').value),
            constCurrentS: parseFloat(document.getElementById('constCurrentS').value),
            constCurrentD: parseInt(document.getElementById('constCurrentD').value)
         };
      }
   }).then((result) => {
      if (result.isConfirmed) {
         Object.assign(routeParam, result.value);
         saveAppState();     // Update storage 
         console.log('Updated route parameters:', routeParam);
      }
   });
}

/**
 * Handles tab switching inside the Swal modal.
 * 
 * @param {Event} event - The click event.
 * @param {string} tabId - The ID of the tab to activate.
 */
function switchTab (event, tabId) {
   document.querySelectorAll('.tab-button').forEach(button => button.classList.remove('active'));
   document.querySelectorAll('.tab-content').forEach(content => content.classList.remove('active'));
   event.currentTarget.classList.add('active');
   document.getElementById(tabId).classList.add('active');
}

/*! provide raw json params */
function displayJsonParams () {
   const pretty = JSON.stringify(routeParam, null, 2); // ← indenté

   Swal.fire({
     title: `JSON routeParam`,
     width: '60%',
     confirmButtonText: 'Back',
     html: `
       <pre style="
         text-align:left; 
         white-space:pre; 
         margin:0; 
         max-height:60vh; 
         overflow:auto; 
         font-family: ui-monospace, SFMono-Regular, Menlo, monospace;
         font-size: 12px;
         line-height: 1.35;
       ">${pretty}</pre>
     `
   }).then((result) => {
      if (result.isConfirmed) {
         parDump ();
      }
   })
}

/**
 * display parameter file, after launching fetch request to server 
 *
 */
function parDump() {
   const formData = `type=${REQ.PAR_RAW}&model=yaml`;
   console.log("Request sent:", formData);
   const headers = { "Content-Type": "application/x-www-form-urlencoded" };
   fetch (apiUrl, {
      method: "POST",
      headers,
      body: formData,
      cache: "no-store"
   })
   .then(response => {
      console.log ("Raw response:", response);
      if (!response.ok) {
         throw new Error(`Error ${response.status}: ${response.statusText}`);
      }
      return response.text();
   })
   .then(data => {
      console.log("Server Response:", data);

      let content = `<div style="max-height: 60vh; overflow: auto;">
      <pre style="
      text-align: left;
      font-family: 'Courier New', Courier, monospace;
      font-size: 14px;
      background: #f4f4f4;
      padding: 10px;
      border-radius: 5px;
      margin: 0;
      white-space: pre-wrap;   /* autorise les retours à la ligne */
      word-wrap: break-word;   /* casse les très longs "mots" */
      ">${data}
      </pre>
      </div>`;

      Swal.fire({
         title: "Parameter Info",
         html: content,
         denyButtonText: "More",
         showDenyButton: true,
         width: "60%",
         showCloseButton: true,
      }).then ((r) => {if (r.isDenied) displayJsonParams ();})
   })
   .catch(error => {
      console.error("Catched error:", error);
      Swal.fire({
         title: "Error",
         text: error.message,
         icon: "error",
         confirmButtonText: "OK",
         confirmButtonColor: "#FFA500"
      });
   });
}

/**
 * get a subset of parameters on server, after launching fetch request to server
   initialize associated values 
 *
 */
function getParam () {
   const formData = `type=${REQ.PAR_JSON}`;
   console.log ("Request sent:", formData);

   fetch (apiUrl, {
      method: "POST",
      headers: {
         "Content-Type": "application/x-www-form-urlencoded"
      },
      body: formData
   })
   .then (response => response.json())
   .then (data => {
      console.log ("JSON data received:", data);
      gribLimits.name = data.grib;
      gribLimits.currentName = data.currentGrib;
      polarName = data.polar;
      polWaveName = data.wavePolar;
   })
   .catch (error => {
      console.error("Error requesting grib:", error);
      Swal.fire("Erreur", "Impossible de get file list", "error");
   });
}

