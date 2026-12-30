// Shared part of the factory app pages: tabs, live connection, version, firmware update, partitions and NVS.
// Taken from the interface board factory app. A page calls startFactoryPage() once, when it is loaded.
'use strict';

const LIVE_RECONNECT_MS = 2000;
const VERSION_RETRY_MS = 1500;
const VERSION_MAX_RETRIES = 5;

/** What the page gave to startFactoryPage(). */
let factoryPage = null;

/** @returns {HTMLElement} the element with this id */
function byId(elementId) {
    return document.getElementById(elementId);
}

/** Makes any value safe to insert in HTML. */
function escapeHtml(value) {
    return String(value)
        .replace(/&/g, '&amp;')
        .replace(/</g, '&lt;')
        .replace(/>/g, '&gt;')
        .replace(/"/g, '&quot;')
        .replace(/'/g, '&#039;');
}

/** Reads JSON from the board. Rejects with the text of the board after an HTTP error. */
async function fetchJson(path, requestOptions) {
    const response = await fetch(path, requestOptions);
    if (!response.ok) throw new Error((await response.text()) || 'HTTP ' + response.status);
    return response.json();
}

/** Sends JSON to the board and reads its JSON reply. */
function postJson(path, body) {
    return fetchJson(path, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(body)
    });
}

// ---- Tabs ----

/** Shows one tab. Its section is #tab-<tabName>, its button #btn-tab-<tabName>. */
function switchTab(tabName) {
    document.querySelectorAll('main > section').forEach(section => {
        section.style.display = section.id === 'tab-' + tabName ? 'block' : 'none';
    });
    document.querySelectorAll('.tab-nav .tab-btn').forEach(button => {
        button.classList.toggle('active', button.id === 'btn-tab-' + tabName);
    });
}

// ---- Live connection ----

function showLiveState(isConnected, stateText) {
    byId('ws-badge').className = 'ws-badge ' + (isConnected ? 'connected' : 'reconnecting');
    byId('ws-status-text').innerText = stateText;
}

/** Connects to /ws, and again after each loss. */
function connectLiveSocket() {
    const socketProtocol = window.location.protocol === 'https:' ? 'wss:' : 'ws:';
    const liveSocket = new WebSocket(socketProtocol + '//' + window.location.host + '/ws');
    liveSocket.onopen = () => showLiveState(true, 'Live');
    liveSocket.onmessage = event => {
        try {
            const message = JSON.parse(event.data);
            if (message.type === 'telemetry') factoryPage.onTelemetry(message);
            else if (message.type === 'ota_progress') showUploadProgress(message);
        } catch (error) {
            console.error('Live message not usable:', error, event.data);
        }
    };
    liveSocket.onclose = () => {
        showLiveState(false, 'Disconnected');
        setTimeout(connectLiveSocket, LIVE_RECONNECT_MS);
    };
    liveSocket.onerror = () => liveSocket.close();
}

// ---- Version ----

function formatVersion(versionText) {
    const trimmedVersion = typeof versionText === 'string' ? versionText.trim() : '';
    return trimmedVersion === '' || trimmedVersion === '-' ? 'v-.-.-' : trimmedVersion;
}

function loadAppVersion(retryCount = 0) {
    fetchJson('/version').then(version => {
        byId('info').innerText = version.project_name + ' ' + formatVersion(version.version) +
            (version.hw_rev ? ' HW ' + version.hw_rev : '') + (version.date ? ' (' + version.date + ')' : '');
    }).catch(error => {
        console.warn('Could not load /version (attempt ' + (retryCount + 1) + '):', error);
        if (retryCount < VERSION_MAX_RETRIES)
            setTimeout(() => loadAppVersion(retryCount + 1), VERSION_RETRY_MS * (retryCount + 1));
    });
}

// ---- Firmware update and partitions ----

const UPDATE_TAB_HTML = `
<div class="card" style="margin-bottom: 1.2rem;">
    <h3>Boot Partition Identification</h3>
    <div style="display:flex; flex-direction:column; gap:0.5rem;">
        <div>• <strong>Current Running Partition:</strong> <span id="cur-running-badge" class="part-badge part-running">-</span></div>
        <div>• <strong>Previous Boot Partition:</strong> <span id="prev-boot-badge" class="part-badge part-prev">-</span></div>
        <div>• <strong>Recommended Update Target:</strong> <span id="rec-target-badge" class="part-badge part-target">-</span></div>
    </div>
    <hr>
    <div style="font-size: 0.9rem;">
        <div>Factory slot: <mark id="factory_project">-</mark> (<span id="factory_version">-</span>)</div>
        <div>OTA 0 slot: <mark id="ota_0_project">-</mark> (<span id="ota_0_version">-</span>)</div>
        <div>OTA 1 slot: <mark id="ota_1_project">-</mark> (<span id="ota_1_version">-</span>)</div>
    </div>
    <hr>
    <div class="form-row" style="margin-top:0.75rem;">
        <label for="bootsel" style="white-space:nowrap; font-weight:600;">Set Boot Partition:</label>
        <select id="bootsel" style="flex:1; min-width:120px;">
            <option value="factory">Factory App</option>
            <option value="ota_0">OTA slot 0</option>
            <option value="ota_1">OTA slot 1</option>
        </select>
        <button type="button" onclick="setBootAndReboot()">Set &amp; Reboot</button>
    </div>
    <div style="margin-top: 0.75rem; display:flex; gap:0.5rem; flex-wrap:wrap;">
        <button type="button" onclick="refreshPartitions()">Refresh Status</button>
        <button type="button" onclick="rebootBoard()">Reboot MCU</button>
    </div>
</div>
<div class="card-grid">
    <div class="card">
        <h3>Local ESP32 Firmware Update</h3>
        <p style="font-size:0.85rem; color:var(--text-light); margin-top:0;">Flash new firmware directly into an OTA partition of this board:</p>
        <div class="form-row">
            <label for="target" style="width: 100%;">Target Partition:</label>
            <select id="target" style="width:100%;">
                <option value="ota_0">ota_0</option>
                <option value="ota_1">ota_1</option>
            </select>
        </div>
        <div class="form-row"><input id="file" type="file" accept=".bin" style="width:100%;"></div>
        <button id="btn-ota-upload" type="button" onclick="uploadFirmware()" style="width:100%;">Start Local Flash</button>
        <div id="ota-progress-box" style="margin-top: 1rem; display:none;">
            <div class="meter-header">
                <span id="ota-status-label">Starting...</span>
                <strong id="ota-pct-label">0%</strong>
            </div>
            <progress id="ota-progress-bar" value="0" max="100"></progress>
            <small id="ota-byte-counter">0 / 0 bytes</small>
        </div>
        <pre id="result" style="margin-top:0.8rem; font-size:0.85rem; max-height:120px; overflow-y:auto;"></pre>
    </div>
</div>`;

/** Fills the partition card. After an update the boot list shows the new boot partition, otherwise the previous one. */
function refreshPartitions(shouldSelectBootPartition = false) {
    fetchJson('/partitions').then(partitions => {
        Object.entries(partitions).forEach(([partitionLabel, partition]) => {
            byId(partitionLabel + '_project').innerText = partition.project_name || '-';
            byId(partitionLabel + '_version').innerText = formatVersion(partition.version) +
                (partition.date ? ' built ' + partition.date : '') + (partition.state ? ' STATE : ' + partition.state : '');
        });
    }).catch(error => console.warn('Could not load /partitions:', error));
    fetchJson('/prevboot').then(boot => {
        byId('cur-running-badge').innerText = boot.bootPart;
        byId('prev-boot-badge').innerText = boot.prevRunningPart;
        byId('rec-target-badge').innerText = boot.recOTAPart;
        byId('target').value = boot.recOTAPart;
        byId('bootsel').value = shouldSelectBootPartition ? boot.bootPart : boot.prevRunningPart;
    }).catch(error => console.warn('Could not load /prevboot:', error));
}

function rebootBoard() {
    if (!confirm('Reboot MCU now?')) return;
    fetch('/reboot', { method: 'POST' })
        .then(() => alert('Reboot command sent. Reconnecting...'))
        .catch(error => alert('Error: ' + error.message));
}

function setBootAndReboot() {
    const targetLabel = byId('bootsel').value;
    if (!confirm('Set next boot partition to "' + targetLabel + '" and reboot now?')) return;
    fetch('/set_boot?target=' + encodeURIComponent(targetLabel), { method: 'POST' })
        .then(response => response.text())
        .then(replyText => alert(replyText))
        .catch(error => alert('Error: ' + error.message));
}

/** Shows an ota_progress message: written and total bytes, and a text. */
function showUploadProgress(progress) {
    byId('ota-progress-box').style.display = 'block';
    const percent = progress.total > 0 ? Math.floor((progress.written / progress.total) * 100) : 0;
    byId('ota-progress-bar').value = percent;
    byId('ota-pct-label').innerText = percent + '%';
    byId('ota-byte-counter').innerText =
        Number(progress.written).toLocaleString() + ' / ' + Number(progress.total).toLocaleString() + ' bytes';
    byId('ota-status-label').innerText = progress.message;
}

async function uploadFirmware() {
    const firmwareFile = byId('file').files[0];
    if (!firmwareFile) {
        alert('Choose file');
        return;
    }
    const uploadButton = byId('btn-ota-upload');
    const uploadLog = byId('result');
    const uploadPath = '/upload?target=' + byId('target').value + '&size=' + firmwareFile.size;
    showUploadProgress({ written: 0, total: firmwareFile.size, message: 'Uploading binary stream...' });
    uploadLog.textContent = 'Target URL: ' + uploadPath + '\nFile Size: ' + firmwareFile.size + ' bytes.';
    uploadButton.disabled = true;
    try {
        const result = await fetchJson(uploadPath, {
            method: 'POST',
            headers: { 'Content-Type': 'application/octet-stream' },
            body: firmwareFile
        });
        uploadLog.textContent += '\n\n✅ Upload Success!\nProject: ' + result.project_name + '\nVersion: ' + result.version +
            '\nBuilt: ' + result.date_time;
        showUploadProgress({ written: firmwareFile.size, total: firmwareFile.size, message: 'Upload complete & verified!' });
        refreshPartitions(true);
    } catch (error) {
        uploadLog.textContent += '\n\n❌ Upload Failed! ' + error.message;
        byId('ota-status-label').innerText = 'Upload failed!';
        refreshPartitions();
    } finally {
        uploadButton.disabled = false;
    }
}

// ---- NVS ----

const NVS_TAB_HTML = `
<div class="card">
    <h3>Non-Volatile Storage (NVS) Explorer</h3>
    <div style="display:flex; justify-content:space-between; align-items:center; margin-bottom:1rem; flex-wrap:wrap; gap:0.5rem;">
        <button type="button" onclick="refreshNvsContent()">Scan / Refresh NVS</button>
        <span id="nvs_count" class="notice" style="padding:0.4rem 0.8rem; margin:0;"></span>
        <button type="button" onclick="wipeNvsStorage()" style="background:#c62828; border-color:#c62828; color:#fff;">⚠️ Erase All NVS</button>
    </div>
    <div id="nvs_wipe_result" style="font-weight:bold; margin-bottom:0.5rem;"></div>
    <div style="overflow-x:auto;">
        <table>
            <thead><tr><th>Partition</th><th>Namespace</th><th>Key</th><th>Type</th><th>Value</th></tr></thead>
            <tbody id="nvs_tbody"><tr><td colspan="5"><em>Click Scan / Refresh to inspect NVS entries.</em></td></tr></tbody>
        </table>
    </div>
</div>`;

function refreshNvsContent() {
    const tableBody = byId('nvs_tbody');
    const countLabel = byId('nvs_count');
    countLabel.textContent = ' Scanning NVS...';
    fetchJson('/nvs/list').then(entries => {
        countLabel.textContent = ' (' + entries.length + ' entries found)';
        tableBody.innerHTML = entries.length === 0
            ? '<tr><td colspan="5"><em>No entries found in NVS storage.</em></td></tr>'
            : entries.map(entry => `<tr><td><code>${escapeHtml(entry.partition)}</code></td>` +
                `<td><code>${escapeHtml(entry.namespace)}</code></td><td><strong>${escapeHtml(entry.key)}</strong></td>` +
                `<td><small>${escapeHtml(entry.type)}</small></td><td><code>${escapeHtml(entry.value)}</code></td></tr>`).join('');
    }).catch(error => {
        countLabel.textContent = ' (Error loading)';
        tableBody.innerHTML = `<tr><td colspan="5" style="color: red;">Error scanning NVS: ${escapeHtml(error.message)}</td></tr>`;
    });
}

function wipeNvsStorage() {
    if (!confirm('⚠️ Are you sure you want to completely erase ALL NVS storage partitions?\n\n' + factoryPage.nvsEraseWarning)) return;
    const eraseLog = byId('nvs_wipe_result');
    eraseLog.textContent = 'Wiping all NVS storage partitions...';
    fetchJson('/nvs/wipe', { method: 'POST' }).then(result => {
        eraseLog.textContent = '✅ ' + result.message;
        refreshNvsContent();
        factoryPage.onNvsErased();
    }).catch(error => {
        eraseLog.textContent = '❌ Error wiping NVS: ' + error.message;
    });
}

// ---- Start ----

/**
 * Fills the shared tabs (#tab-ota and #tab-nvs) and connects to the board.
 * @param {object} page
 * @param {string} page.nvsEraseWarning what the board loses with its NVS
 * @param {function(object)} page.onTelemetry called with each live message
 * @param {function()} page.onNvsErased called after the NVS was erased
 */
function startFactoryPage(page) {
    factoryPage = page;
    byId('tab-ota').innerHTML = UPDATE_TAB_HTML;
    byId('tab-nvs').innerHTML = NVS_TAB_HTML;
    refreshPartitions();
    loadAppVersion();
    connectLiveSocket();
}
