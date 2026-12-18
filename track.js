
/** Visible tracks, indexed by CSV file name. */
const trackLayers = new Map ();
let trackState = null;
let trackBusy = false;
let trackTimer = null;
let trackAutoFile = '';
const trackHidden = new Set ();

/** Send a form request to the RCube server. */
async function trackRequest (action, file = '', newFile = '', from = 0) {
   const params = new URLSearchParams ({type: REQ.TRACK, action, from});
   if (file) params.set ('file', file);
   if (newFile) params.set ('newFile', newFile);
   return trackPost (params);
}

/** Send a request with a timeout and check server errors. */
async function trackPost (params) {
   const controller = new AbortController ();
   const timer = setTimeout (() => controller.abort (), 5000);
   try {
      const response = await fetch (apiUrl, {
         method: 'POST', body: params, cache: 'no-store', signal: controller.signal
      });
      if (!response.ok) throw new Error (`HTTP ${response.status}`);
      const data = await response.json ();
      if (data._Error) throw new Error (data._Error);
      return data;
   } finally {
      clearTimeout (timer);
   }
}

/** List recorded CSV files using the directory API. */
async function trackList () {
   const data = await trackPost (new URLSearchParams ({type: REQ.DIR, dir: 'track'}));
   if (!Array.isArray (data)) throw new Error ('Invalid directory response');
   return data.map (row => row[0]).filter (name => typeof name === 'string' && /^[A-Za-z0-9_-][A-Za-z0-9_.-]*\.csv$/.test (name));
}

/** Load new points, preserving segment boundaries and pagination offsets. */
async function trackShow (file) {
   let entry = trackLayers.get (file);
   if (!entry) {
      entry = {layer: L.polyline ([], {color: 'orange', weight: 2, opacity: 0.8}).addTo (map), segments: [], segment: null, next: 0};
      trackLayers.set (file, entry);
   }

   // Bound each refresh so a growing file cannot keep the client busy forever.
   for (let page = 0; page < 20; page++) {
      const data = await trackRequest ('points', file, '', entry.next);

      if (data.file !== file || data.from !== entry.next || !Array.isArray (data.points) || data.next !== entry.next + data.points.length)
         throw new Error ('Invalid track page');

      for (const point of data.points) {
         const [, lat, lon, , , segment] = point;
         if (entry.segment !== segment || !entry.segments.length) {
            entry.segments.push ([]);
            entry.segment = segment;
         }
         entry.segments[entry.segments.length - 1].push ([lat, lon]);
      }

      entry.next = data.next;
      entry.layer.setLatLngs (entry.segments);
      if (!data.more) return;
      if (!data.points.length) throw new Error ('Empty track page');
   }
}

/** Remove a displayed track without modifying the server file. */
function trackHide (file) {
   const entry = trackLayers.get (file);
   if (entry) map.removeLayer (entry.layer);
   trackLayers.delete (file);
}

/** Update the permanent menu indicator. */
function trackIndicator (status) {
   const button = document.getElementById ('trackMenu');
   if (!button) return;
   button.textContent = status?.state === 'recording' ? '🔴 Track' : status?.state === 'paused' ? '⏸ Track' : 'Track';
   button.title = status ? `${status.state}${status.error ? ' – recording error' : ''}` : 'Track status unavailable';
}

/** Refresh status and visible active track without overlapping requests. */
async function trackRefresh () {
   if (trackBusy) return;
   trackBusy = true;

   try {
      trackState = await trackRequest ('status');
      trackIndicator (trackState);

      const file = trackState.file;

      if (trackAutoFile && trackAutoFile !== file && trackLayers.has (trackAutoFile))
         await trackShow (trackAutoFile);

      trackAutoFile = file;

      if (file && !trackHidden.has (file)) {
         if (trackLayers.get (file)?.next > trackState.nPoints) trackHide (file);
         await trackShow (file);
      }
   } catch (err) {
      trackIndicator (null);
      console.warn ('Track refresh:', err.message);
   } finally {
      trackBusy = false;
      trackDashboardUpdate ();
   }
}

/** Start periodic polling once the map is ready. */
function trackInit () {
   if (!trackActivated) {
      const button = document.getElementById ('trackMenu');
      if (button) button.style.display = 'none';
      return;
   }
   if (trackTimer !== null) return;
   trackRefresh ();
   trackTimer = setInterval (trackRefresh, 5000);
}

/** Prompt for a safe CSV file name; blank allows automatic naming on start. */
async function trackFilePrompt (title, optional = false) {
   const result = await Swal.fire ({
      title,
      input: 'text',
      showCancelButton: true,
      inputValidator: value => {
         if (!value && optional) return;
         if (!/^[A-Za-z0-9_-][A-Za-z0-9_.-]*$/.test (value) || value.length > 240)
            return 'Use letters, digits, dots, underscores or hyphens';
      }
   });

   if (!result.isConfirmed) return null;
   return !result.value || result.value.endsWith ('.csv') ? result.value : `${result.value}.csv`;
}

/** Refresh the dashboard statistics without replacing its controls. */
function trackDashboardUpdate () {
   const root = document.getElementById ('trackDashboard');
   if (!root || !trackState) return;

   const s = trackState;
   const active = s.state !== 'idle';
   const duration = Math.max (0, s.lastTime - s.startTime);

   const elapsed = [
      Math.floor (duration / 3600),
      Math.floor (duration / 60) % 60,
      duration % 60
   ].map (n => String (n).padStart (2, '0')).join (':');

   const values = {
      state: `${s.state.toUpperCase ()}${s.error ? ' – Recording error' : ''}`,
      file: s.file || 'No active track',
      distance: `${Number (s.distance).toFixed (2)} NM`,
      duration: elapsed,
      points: s.nPoints,
      avg: `${Number (s.avgSog).toFixed (1)} kn`,
      max: `${Number (s.maxSog).toFixed (1)} kn`,
      interval: `${s.interval} s`
   };

   for (const [key, value] of Object.entries (values))
      root.querySelector (`[data-stat="${key}"]`).textContent =
         active || ['state','file','interval'].includes (key) ? value : '—';

   root.querySelector ('[data-stat="state"]').style.color =
      s.state === 'recording' ? '#d33' : s.state === 'paused' ? '#b77900' : '';

   for (const button of root.querySelectorAll ('button[data-action]')) {
      const action = button.dataset.action;
      const current = button.dataset.file === s.file;

      button.disabled =
         action === 'start' || action === 'reopen' ? active :
         action === 'pause' ? s.state !== 'recording' :
         action === 'resume' ? s.state !== 'paused' || s.error :
         action === 'stop' ? !active : current;
   }

   for (const check of root.querySelectorAll ('input[data-file]'))
      check.checked = trackLayers.has (check.dataset.file);
}

/** Open a live dashboard with direct recording and file controls. */
async function trackManage () {
   if (!trackActivated) return;
   while (trackBusy)
      await new Promise (resolve => setTimeout (resolve, 100));

   trackBusy = true;
   let files;

   try {
      trackState = await trackRequest ('status');
      trackIndicator (trackState);
      files = await trackList ();
   } catch (err) {
      await Swal.fire ('Track error', err.message, 'error');
      return;
   } finally {
      trackBusy = false;
   }

   let selected = null;


   await Swal.fire ({
      title: 'Track management',
      width: 750,
      confirmButtonText: 'Close',
      customClass: {
        popup: 'track-popup'
      },
      html: `
         <div id="trackDashboard">
      
            <div class="track-status">
               <b data-stat="state"></b>
               <span data-stat="file"
                     style="overflow-wrap:anywhere"></span>
            </div>
      
            <div class="track-stats">
               ${[
                  ['Distance', 'distance'],
                  ['Duration', 'duration'],
                  ['Points', 'points'],
                  ['Average SOG', 'avg'],
                  ['Maximum SOG', 'max'],
                  ['Interval', 'interval']
               ].map (([label, key]) =>
                  `<div>
                     <small>${label}</small><br>
                     <b data-stat="${key}"></b>
                  </div>`
               ).join ('')}
            </div>
      
            <div id="trackCommands"></div>
      
            <hr>
            <b>Recorded tracks</b>
      
            <div id="trackFiles"></div>
         </div>`,

      didOpen: () => {
         const root = document.getElementById ('trackDashboard');

         /** Create a button that closes the dashboard before executing an action. */
         function addButton (parent, action, label, file = '') {
            const button = document.createElement ('button');

            button.type = 'button';
            button.className = 'track-button';
            button.dataset.action = action;
            button.dataset.file = file;
            button.textContent = label;
            button.title = action;

            button.onclick = () => {
               selected = {action, file};
               Swal.close ();
            };

            parent.appendChild (button);
         }

         const commands = root.querySelector ('#trackCommands');

         for (const [action,label] of [
            ['start','▶ Start'],
            ['pause','Ⅱ Pause'],
            ['resume','▶ Resume'],
            ['stop','■ Stop']
         ])
         addButton (commands, action, label);

         const list = root.querySelector ('#trackFiles');

         if (!files.length)
            list.textContent = 'No recorded tracks';

         for (const file of files) {
            const row = document.createElement ('div');
            row.className = 'track-row';

            const label = document.createElement ('label');

            const check = document.createElement ('input');
            check.type = 'checkbox';
            check.dataset.file = file;
            check.title = 'Show / hide track';

            check.onchange = () => {
               selected = {
                  action: check.checked ? 'show' : 'hide',
                  file
               };
               Swal.close ();
            };

            label.append (check, document.createTextNode (` ${file}`));
            row.appendChild (label);

            addButton (row, 'reopen', '▶', file);
            addButton (row, 'rename', '✎', file);
            addButton (row, 'delete', '✕', file);

            list.appendChild (row);
         }

         trackDashboardUpdate ();
      }
   });

   if (!selected) return;

   while (trackBusy)
      await new Promise (resolve => setTimeout (resolve, 100));

   trackBusy = true;

   try {
      const {action, file} = selected;
      const status = await trackRequest ('status');

      if (action === 'start') {
         const name = await trackFilePrompt ('New track (blank = automatic)', true);

         if (name !== null) {
            const next = await trackRequest ('start', name);
            trackHide (next.file);
            trackHidden.delete (next.file);
         }
      }
      else if (['pause','resume','stop'].includes (action)) {
         await trackRequest (action);

         if (action === 'stop' && trackLayers.has (status.file))
            await trackShow (status.file);
      }
      else if (action === 'show') {
         trackHidden.delete (file);
         await trackShow (file);
      }
      else if (action === 'hide') {
         trackHidden.add (file);
         trackHide (file);
      }
      else if (action === 'reopen') {
         await trackRequest ('resume', file);
         trackHidden.delete (file);
      }
      else if (action === 'rename') {
         const name = await trackFilePrompt ('New file name');

         if (name !== null) {
            await trackRequest ('rename', file, name);

            const visible = trackLayers.has (file);
            trackHide (file);
            trackHidden.delete (file);

            if (visible)
               await trackShow (name);
         }
      }
      else if (action === 'delete') {
         const confirm = await Swal.fire ({
            title: 'Delete track?',
            text: file,
            icon: 'warning',
            showCancelButton: true,
            confirmButtonText: 'Delete'
         });

         if (confirm.isConfirmed) {
            await trackRequest ('delete', file);
            trackHide (file);
            trackHidden.delete (file);
         }
      }
   } catch (err) {
      await Swal.fire ('Track error', err.message, 'error');
   } finally {
      trackBusy = false;
   }

   await trackRefresh ();
   return trackManage ();
}

