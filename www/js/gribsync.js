/** GRIB synchronization menu and asynchronous API requests. */
let gribSyncBusy = false;
const gribSyncModels = ['GFS', 'ARPEGE', 'ECMWF', 'RTOFS'];

let gribGetBusy = false;
let gribGetPendingJobId = null;
const windGribModels = ['GFS', 'ECMWF', 'ARPEGE', 'AROME'];

/** REQ_GRIB_GET: keep commas and semicolons literal for the RCube C form parser. */
async function gribGetRequest (action, {model, n, bounds} = {}) {
   let params = `type=${REQ.GRIB_GET}&action=${action}`;
   if (model) params += `&model=${model}`;
   if (n !== undefined) params += `&n=${n}`;
   if (bounds) params += `&waypoints=${bounds.topLat},${bounds.leftLon};${bounds.bottomLat},${bounds.rightLon}`;
   const controller = new AbortController ();
   const timer = setTimeout (() => controller.abort (), 15000);
   try {
      const response = await fetch (apiUrl, {
         method: 'POST', headers: {'Content-Type': 'application/x-www-form-urlencoded'},
         body: params, cache: 'no-store', signal: controller.signal
      });
      if (!response.ok)
         throw new Error (`HTTP ${response.status} ${response.statusText || ''}`.trim ());
      const data = await response.json ();
      if (!data || typeof data !== 'object' || Array.isArray (data))
         throw new Error ('Invalid GRIB GET response');
      // A completed failed job may be inspected or replaced by a new start.
      if (data._Error && !(action === 'status' && data.state === 'error'))
         throw new Error (data._Error);
      return data;
   } catch (error) {
      if (error.name === 'AbortError')
         throw new Error ('The server did not respond. Open GRIB Get again to check the download status.');
      throw error;
   } finally { clearTimeout (timer); }
}

function validGribGetBounds (b) {
   return [b.topLat, b.leftLon, b.bottomLat, b.rightLon].every (Number.isFinite) &&
      b.topLat <= 90 && b.bottomLat >= -90 && b.topLat > b.bottomLat &&
      b.leftLon >= -180 && b.rightLon <= 180 && b.leftLon < b.rightLon;
}

/** Forecast step/block rounding, matching the server download plan. */
function gribGetTargetStep (model, n) {
   if (model === 'ARPEGE') return [24, 48, 72, 102].find (step => step >= n);
   if (model === 'ECMWF') return Math.ceil (n / (n <= 144 ? 3 : 6)) * (n <= 144 ? 3 : 6);
   if (model === 'GFS' && n > 120) return Math.ceil (n / 3) * 3;
   return n;
}

/**
 * Estimate the server's uncompressed GRIB RAM before download.
 * Keep the grid/forecast settings aligned with gribsync.c and the
 * actual FlowP size returned by REQ_GRIB_GET. The ecCodes allocation
 * includes one extra time slot. Older servers default to 24 bytes.
 * Bounds may be snapped/clipped by the provider: this is an estimate,
 * not the compressed file size or the network transfer size.
 */
function gribGetMemoryEstimate (model, target, bounds, flowPointBytes = 24) {
   const pointBytes = Number.isSafeInteger (flowPointBytes) && flowPointBytes > 0
      ? flowPointBytes : 24;
   if (!windGribModels.includes (model) || !Number.isInteger (target) ||
       target <= 0 || !validGribGetBounds (bounds)) return null;

   let {topLat, leftLon, bottomLat, rightLon} = bounds;
   let clipped = false;
   if (model === 'AROME') {
      // Nominal EURW1S100 0.01° domain, not the full global grid.
      topLat = Math.min (topLat, 55.4);
      bottomLat = Math.max (bottomLat, 37.5);
      leftLon = Math.max (leftLon, -12);
      rightLon = Math.min (rightLon, 16);
      if (topLat <= bottomLat || rightLon <= leftLon) return {outside: true};
      clipped = topLat !== bounds.topLat || bottomLat !== bounds.bottomLat ||
         leftLon !== bounds.leftLon || rightLon !== bounds.rightLon;
   }

   const resolution = model === 'AROME' ? 0.01 : 0.25;
   // Round the spans upwards: the actual grid origin/edge rounding can differ.
   const nLat = Math.ceil ((topLat - bottomLat) / resolution - 1e-8) + 1;
   const nLon = Math.min (Math.round (360 / resolution),
      Math.ceil ((rightLon - leftLon) / resolution - 1e-8) + 1);
   let nTime;
   switch (model) {
   case 'GFS':
      nTime = target <= 120 ? target + 1 : 121 + (target - 120) / 3;
      break;
   case 'ECMWF':
      nTime = target <= 144 ? 1 + target / 3 : 49 + (target - 144) / 6;
      break;
   case 'ARPEGE':
      nTime = 1 + target / 3;
      break;
   case 'AROME':
      nTime = target + 1;
      break;
   }
   if (!Number.isInteger (nTime)) return null;
   const bytes = pointBytes * (nTime + 1) * nLat * nLon;
   if (!Number.isSafeInteger (bytes)) return null;
   return {bytes, nLat, nLon, nTime, clipped};
}

function gribGetMemoryText (bytes) {
   if (bytes >= 1e9) return `${(bytes / 1e9).toFixed (2)} GB`;
   if (bytes >= 1e6) return `${(bytes / 1e6).toFixed (2)} MB`;
   return `${(bytes / 1e3).toFixed (1)} kB`;
}

/** Model, forecast hours and bounding box (north-west, south-east). */
async function gribGetDialog (check) {
   const models = (Array.isArray (check.models) ? check.models : [])
      .filter (m => m && windGribModels.includes (m.model) &&
         typeof m.run === 'string' && Number.isInteger (m.maxStep) && m.maxStep > 0);
   if (!models.length) throw new Error ('No wind GRIB forecasts available');
   let bounds = {topLat: 60, leftLon: -40, bottomLat: 0, rightLon: 5};
   if (typeof gribLimits !== 'undefined' && gribLimits.name && validGribGetBounds (gribLimits))
      bounds = {...gribLimits};
   const form = document.createElement ('div');
   form.style.cssText = 'display:grid;grid-template-columns: minmax(100px, 1fr) minmax(115px, 1fr);gap:10px 12px;align-items:center;text-align:left;font-size:14px';
   function addField (labelText, field) {
      const label = document.createElement ('label');
      label.textContent = labelText; label.htmlFor = field.id;
      field.style.cssText = 'width:100%;min-width:0;box-sizing:border-box;padding:5px';
      form.append (label, field);
      return field;
   }
   const select = document.createElement ('select'); select.id = 'gribGetModel';
   for (const m of models) {
      const option = document.createElement ('option');
      option.value = m.model; option.textContent = m.model; select.append (option);
   }
   if (typeof routeParam !== 'undefined' && models.some (m => m.model === routeParam.model))
      select.value = routeParam.model;
   addField ('Model:', select);
   // AROME needs a much smaller default download area than the global models.
   // Preserve the user's separate areas when switching between AROME and another model.
   const defaultBounds = {
      general: bounds,
      arome: {topLat: 49.5, leftLon: -6.5, bottomLat: 46, rightLon: -1}
   };
   const boundsGroupFor = model => model === 'AROME' ? 'arome' : 'general';
   let boundsGroup = boundsGroupFor (select.value);
   bounds = defaultBounds[boundsGroup];
   const runInfo = document.createElement ('div');
   runInfo.style.cssText = 'grid-column:1/-1;color:#666;font-size:13px';
   form.append (runInfo);
   function numberField (id, label, value, min, max, step) {
      const field = document.createElement ('input');
      field.type = 'number'; field.id = id; field.value = value;
      field.min = min; field.max = max; field.step = step; field.required = true;
      return addField (label, field);
   }
   const hours = numberField ('gribGetHours', 'Forecast hours:', 4, 1, models[0].maxStep, 1);
   const stepInfo = document.createElement ('div');
   stepInfo.style.cssText = 'grid-column:1/-1;color:#666;font-size:12px';
   form.append (stepInfo);
   const north = numberField ('gribGetNorth', 'North (°):', bounds.topLat, -90, 90, 'any');
   const west  = numberField ('gribGetWest',  'West (°):', bounds.leftLon, -180, 180, 'any');
   const south = numberField ('gribGetSouth', 'South (°):', bounds.bottomLat, -90, 90, 'any');
   const east  = numberField ('gribGetEast',  'East (°):', bounds.rightLon, -180, 180, 'any');
   const hint = document.createElement ('div');
   hint.style.cssText = 'grid-column:1/-1;color:#666;font-size:12px';
   hint.textContent = 'Decimal degrees: North/East positive, South/West negative. No date-line crossing.';
   form.append (hint);
   const memoryInfo = document.createElement ('div');
   memoryInfo.id = 'gribGetMemory';
   memoryInfo.style.cssText = 'grid-column:1/-1;font-size:13px;font-weight:600';
   const memoryWarning = document.createElement ('div');
   memoryWarning.id = 'gribGetMemoryWarning';
   memoryWarning.hidden = true;
   memoryWarning.style.cssText = 'grid-column:1/-1;font-size:12px;color:#a65b00';
   form.append (memoryInfo, memoryWarning);

   const chosenModel = () => models.find (m => m.model === select.value);
   const chosenBounds = () => ({topLat: north.valueAsNumber, leftLon: west.valueAsNumber,
      bottomLat: south.valueAsNumber, rightLon: east.valueAsNumber});
   function updateStep () {
      const m = chosenModel ();
      if (!m) return;
      const n = hours.valueAsNumber;
      const validHours = Number.isInteger (n) && n > 0 && n <= m.maxStep;
      const target = validHours ? gribGetTargetStep (m.model, n) : n;
      stepInfo.textContent = target > n ? `Downloaded forecast will cover up to ${target} h (model step/block).` : '';

      // Clear any previous estimate/warning when inputs are invalid.
      const estimate = validHours ? gribGetMemoryEstimate (m.model, target, chosenBounds (), check.flowPointBytes) : null;
      memoryInfo.textContent = 'Estimated server RAM: —';
      memoryWarning.textContent = '';
      memoryWarning.hidden = true;
      if (!estimate) return;
      if (estimate.outside) {
         memoryWarning.textContent = 'Requested area is outside the nominal AROME domain.';
         memoryWarning.hidden = false;
         return;
      }
      memoryInfo.textContent = `Estimated server RAM: ${gribGetMemoryText (estimate.bytes)}`;
      const warnings = [];
      if (estimate.clipped) warnings.push ('Estimate limited to the nominal AROME domain.');
      if (estimate.bytes >= 1e9)
         warnings.push ('Large GRIB: consider reducing the area or forecast hours.');
      memoryWarning.textContent = warnings.join (' ');
      memoryWarning.hidden = warnings.length === 0;
   }
   function updateModel () {
      const m = chosenModel ();
      if (!m) return;
      const nextGroup = boundsGroupFor (m.model);
      if (nextGroup !== boundsGroup) {
         const entered = chosenBounds ();
         if (validGribGetBounds (entered)) defaultBounds[boundsGroup] = entered;
         boundsGroup = nextGroup;
         const b = defaultBounds[boundsGroup];
         north.value = b.topLat; west.value = b.leftLon;
         south.value = b.bottomLat; east.value = b.rightLon;
      }
      hours.max = m.maxStep;
      if (hours.valueAsNumber > m.maxStep) hours.value = m.maxStep;
      const availability = check.availability === 'estimated' ? 'Estimated cycle and model limit' : 'Available cycle and horizon';
      runInfo.textContent = `${availability}: ${m.run} — ${m.maxStep} h`;
      updateStep ();
   }
   select.addEventListener ('change', updateModel);
   hours.addEventListener ('input', updateStep);
   for (const field of [north, west, south, east]) field.addEventListener ('input', updateStep);
   updateModel ();
   return Swal.fire ({
      title: 'GRIB Get', html: form, width: 440, confirmButtonText: 'Download',
      showCancelButton: true, cancelButtonText: 'Cancel', focusConfirm: false,
      preConfirm: () => {
         const m = chosenModel ();
         const n = hours.valueAsNumber;
         if (!m || !Number.isInteger (n) || n < 1 || n > m.maxStep) {
            Swal.showValidationMessage (`Enter a whole number of hours (1–${m?.maxStep || 0}).`);
            return false;
         }
         const bounds = chosenBounds ();
         if (!validGribGetBounds (bounds)) {
            Swal.showValidationMessage ('Invalid bounds: North must exceed South and East must exceed West.');
            return false;
         }
         return {model: m.model, n, bounds};
      }
   });
}

function gribGetProgressText (data) {
   const step = data.lastStep < 0 ? 'Starting download…' : `Downloaded through ${data.lastStep} h`;
   return `${data.model}: ${step} (target: ${data.targetStep} h).`;
}

/** Poll the specific job. Closing the dialogue does not cancel the server download. */
async function gribGetWait (data) {
   if (data.state !== 'running') return data;
   if (!Number.isInteger (data.jobId) || data.jobId <= 0) throw new Error ('Missing GRIB download job ID');
   const jobId = data.jobId;
   let closed = false;
   void Swal.fire ({
      title: 'GRIB download', text: gribGetProgressText (data),
      showConfirmButton: false, showCancelButton: true,
      cancelButtonText: 'Continue in background', allowOutsideClick: false, allowEscapeKey: false
   }).then (answer => { if (answer.dismiss) closed = true; });
   while (!closed && data.state === 'running') {
      await new Promise (resolve => setTimeout (resolve, 1500));
      if (closed) return null;
      data = await gribGetRequest ('status', {n: jobId});
      if (closed) return null;
      if (data.jobId !== jobId) throw new Error ('GRIB download job changed');
      if (data.state === 'running') Swal.update ({text: gribGetProgressText (data)});
   }
   return closed ? null : data;
}

async function gribGetSummary (data) {
   if (!data) return;
   if (data._Error) throw new Error (data._Error);
   if (data.state !== 'done' || !['OK', 'PARTIAL'].includes (data.status))
      throw new Error ('No GRIB download result available');
   const info = document.createElement ('div');
   info.style.textAlign = 'left';
   for (const [label, value] of [
      ['Model', data.model], ['Run', data.run], ['Requested horizon', `${data.requestedHours} h`],
      ['Downloaded horizon', `${data.lastStep} h`], ['File', data.fileName],
      ['Size', `${(Number (data.fileSize) / 1e6).toFixed (2)} MB`]
   ]) {
      const p = document.createElement ('p');
      p.textContent = `${label}: ${value}`; info.append (p);
   }
   if (data.status === 'PARTIAL') {
      const p = document.createElement ('p');
      p.textContent = 'The requested forecast was not fully available. A shorter GRIB has been saved.';
      info.append (p);
   }
   await Swal.fire ({title: data.status === 'PARTIAL' ? 'Partial GRIB download' : 'GRIB downloaded',
      html: info, icon: data.status === 'PARTIAL' ? 'warning' : 'success'});
}

/** Check model horizons first; start a background download and poll its result. */
async function getGrib () {
   if (gribGetBusy) return;
   gribGetBusy = true;
   try {
      const current = await gribGetRequest ('status');
      if (current.state === 'running' ||
          (gribGetPendingJobId !== null && current.jobId === gribGetPendingJobId)) {
         gribGetPendingJobId = current.jobId;
         const completed = await gribGetWait (current);
         if (completed) {
            gribGetPendingJobId = null;
            await gribGetSummary (completed);
         }
         return;
      }
      gribGetPendingJobId = null;
      const check = await gribGetRequest ('check');
      const answer = await gribGetDialog (check);
      if (!answer.isConfirmed || !answer.value) return;
      const data = await gribGetRequest ('start', answer.value);
      gribGetPendingJobId = data.jobId;
      const completed = await gribGetWait (data);
      if (completed) {
         gribGetPendingJobId = null;
         await gribGetSummary (completed);
      }
   } catch (error) {
      await Swal.fire ({title: 'GRIB download error', text: error.message, icon: 'error'});
   } finally { gribGetBusy = false; }
}

document.addEventListener ('DOMContentLoaded', () => {
   if (typeof gribSyncActivated !== 'undefined' && gribSyncActivated === true)
      document.getElementById ('gribSyncMenu').style.display = '';
});

/** Send a request to the local RCube server. */
async function gribSyncRequest (action, model = '') {
   const params = new URLSearchParams ({type: REQ.SYNC_GRIB, action});
   if (model) params.set ('model', model);
   const controller = new AbortController ();
   const timer = setTimeout (() => controller.abort (), 10000);
   try {
      const response = await fetch (apiUrl, {method: 'POST', body: params,
         cache: 'no-store', signal: controller.signal});
      if (!response.ok) throw new Error (`HTTP ${response.status}`);
      const data = await response.json ();
      if (data._Error) throw new Error (data._Error);
      return data;
   } finally { clearTimeout (timer); }
}

/** Poll only while an operation is running. */
async function gribSyncWait (data) {
   while (data.state === 'running') {
      await new Promise (resolve => setTimeout (resolve, 1000));
      data = await gribSyncRequest ('status');
   }
   if (!data.result || !Array.isArray (data.result.results))
      throw new Error ('No synchronization result available');
   return data.result;
}

/** Show a non-dismissible progress dialog while the server works. */
function gribSyncProgress (message) {
   Swal.fire ({title: 'GRIB Synchronization', text: message,
      allowOutsideClick: false, allowEscapeKey: false, showConfirmButton: false,
      didOpen: () => Swal.showLoading ()});
}

/** Build the table using textContent for all server-supplied values. */
function gribSyncTable (results, selectable) {
   const root = document.createElement ('div');
   const table = document.createElement ('table');
   table.className = 'grib-sync-table';
   const header = table.createTHead ().insertRow ();
   for (const name of [ ...(selectable ? [''] : []), 'Model', 'File', 'MB', 'Status']) {
      const th = document.createElement ('th'); th.textContent = name; header.append (th);
   }
   const body = table.createTBody ();
   const choices = [];
   for (const r of results) {
      const row = body.insertRow ();
      if (selectable) {
         const input = document.createElement ('input'); input.type = 'checkbox';
         input.disabled = r.status !== 'available' || !gribSyncModels.includes (r.model);
         input.checked = !input.disabled;
         input.setAttribute ('aria-label', `Synchronize ${r.model}`);
         row.insertCell ().append (input); choices.push ({input, r});
      }
      for (const value of [r.model, r.file || '', (Number (r.size || 0) / 1e6).toFixed (2)])
         row.insertCell ().textContent = value;
      const status = row.insertCell ();
      status.textContent = ({available:'Update available', present:'Already present', local_newer:'Local newer', downloaded:'Downloaded', error:'Error'})[r.status] || r.status;
      if (r.error) status.textContent += `: ${r.error}`;
      if (['available','present','local_newer','downloaded','error'].includes (r.status)) status.className = r.status;
   }
   root.append (table);
   const total = document.createElement ('div'); total.id = 'gribSyncTotal'; root.append (total);
   const selected = () => choices.filter (c => c.input.checked && !c.input.disabled).map (c => c.r);
   function update () {
      total.textContent = `Selected download: ${(selected ().reduce ((n,r) => n + Number (r.size || 0), 0) / 1e6).toFixed (2)} MB`;
      const button = Swal.getConfirmButton (); if (button) button.disabled = !selected ().length;
   }
   if (selectable) choices.forEach (c => c.input.addEventListener ('change', update));
   else total.remove ();
   return {root, selected, update};
}

/** Check remote files and synchronize the selected models sequentially. */
async function gribSyncManage () {
   if (typeof gribSyncActivated === 'undefined' || !gribSyncActivated || gribSyncBusy) return;
   gribSyncBusy = true;
   try {
      gribSyncProgress ('Checking available GRIB files...');
      const initial = await gribSyncRequest ('status');
      if (initial.state === 'running') await gribSyncWait (initial);
      const check = await gribSyncWait (await gribSyncRequest ('check'));
      const table = gribSyncTable (check.results, true);
      const answer = await Swal.fire ({title: 'GRIB Synchronization', html: table.root,
         width: 850, showCancelButton: true, cancelButtonText: 'Close', confirmButtonText: 'Synchronize',
         didOpen: table.update, preConfirm: () => table.selected ().map (r => r.model)});
      if (!answer.isConfirmed || !answer.value.length) return;
      const results = []; let bytes = 0;
      for (const model of answer.value) {
         gribSyncProgress (`Synchronizing ${model}...`);
         try {
            const result = await gribSyncWait (await gribSyncRequest ('start', model));
            results.push (...result.results); bytes += Number (result.downloadedBytes || 0);
         } catch (error) {
            results.push ({model, status:'error', error:error.message});
            break; // Server state may be unknown after a network failure.
         }
      }
      const summary = gribSyncTable (results, false);
      const text = document.createElement ('p'); text.textContent = `Downloaded: ${(bytes / 1e6).toFixed (2)} MB`;
      summary.root.append (text);
      await Swal.fire ({title: 'Synchronization result', html: summary.root, width: 850,
         icon: results.some (r => r.status === 'error') ? 'warning' : 'success'});
   } catch (error) {
      await Swal.fire ({title:'GRIB synchronization error', text:error.message, icon:'error'});
   } finally { gribSyncBusy = false; }
}
