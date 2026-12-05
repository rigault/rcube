/** GRIB synchronization menu and asynchronous API requests. */
let gribSyncBusy = false;
const gribSyncModels = ['GFS', 'ARPEGE', 'ECMWF', 'RTOFS'];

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
