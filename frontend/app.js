// app.js – AKSYN Dashboard frontend logic
// Polls the receiver's /stats endpoint every second and updates the UI.

const STATS_URL      = 'http://localhost:8080/stats';
const SENDER_START   = 'http://localhost:8081/start';
const SENDER_STOP    = 'http://localhost:8081/stop';
const SENDER_STATUS  = 'http://localhost:8081/status';
const DOWNLOAD_URL   = 'http://localhost:8080/download';
const POLL_MS        = 1000;
const HISTORY_MAX    = 30;

let pollTimer    = null;
let delayHistory = [];      // last N avg_delay_ms readings
let isStreaming  = false;

// ---- DOM helpers -------------------------------------------------------
function el(id)         { return document.getElementById(id); }
function setText(id, v) { const e = el(id); if (e) e.textContent = v; }

// ---- Start / Stop controls ---------------------------------------------
async function startStream() {
  try {
    el('msg').textContent = 'Starting sender...';
    el('msg').style.color = '#facc15';
    
    const res = await fetch(SENDER_START, { method: 'GET' });
    if (!res.ok) throw new Error('Sender not responding');
    
    isStreaming = true;
    el('btn-start').disabled = true;
    el('btn-stop').disabled  = false;
    el('status-badge').textContent = 'Streaming';
    el('status-badge').className   = 'badge badge-live';
    el('live-dot').className       = 'dot dot-on';
    el('msg').textContent = 'Streaming started! Audio is being transmitted.';
    el('msg').style.color = '#4ade80';
    startPolling();
  } catch (err) {
    el('msg').textContent = 'Error: Sender not running. Start sender.exe first.';
    el('msg').style.color = '#f87171';
  }
}

async function stopStream() {
  try {
    el('msg').textContent = 'Stopping sender...';
    el('msg').style.color = '#facc15';
    
    const res = await fetch(SENDER_STOP, { method: 'GET' });
    if (!res.ok) throw new Error('Sender not responding');
    
    isStreaming = false;
    el('btn-start').disabled = false;
    el('btn-stop').disabled  = true;
    el('status-badge').textContent = 'Stopped';
    el('status-badge').className   = 'badge badge-idle';
    el('live-dot').className       = 'dot dot-off';
    el('msg').textContent = 'Streaming stopped. Audio saved to file.';
    el('msg').style.color = '#f87171';
    
    // Show download button
    el('download-section').style.display = 'block';
  } catch (err) {
    el('msg').textContent = 'Error stopping sender.';
    el('msg').style.color = '#f87171';
  }
}

function downloadAudio() {
  window.location.href = DOWNLOAD_URL;
  el('msg').textContent = 'Downloading received_audio.wav...';
  el('msg').style.color = '#4ade80';
}

// ---- Polling -----------------------------------------------------------
function startPolling() {
  if (pollTimer) return;
  pollTimer = setInterval(fetchStats, POLL_MS);
  fetchStats(); // immediate first fetch
}

function stopPolling() {
  if (pollTimer) { clearInterval(pollTimer); pollTimer = null; }
}

async function fetchStats() {
  try {
    const res  = await fetch(STATS_URL, { cache: 'no-store' });
    if (!res.ok) throw new Error('HTTP ' + res.status);
    const data = await res.json();
    updateUI(data);
  } catch (err) {
    el('msg').textContent = 'Cannot reach receiver (' + err.message + ')';
    el('msg').style.color = '#f87171';
  }
}

// ---- Update UI with stats payload --------------------------------------
function updateUI(d) {
  setText('stat-recv',      d.packets_received  ?? '—');
  setText('stat-drop',      d.packets_dropped   ?? '—');
  setText('stat-avg-delay', (d.avg_delay_ms  != null) ? d.avg_delay_ms.toFixed(1)  + ' ms' : '—');
  setText('stat-max-delay', (d.max_delay_ms  != null) ? d.max_delay_ms.toFixed(1)  + ' ms' : '—');
  setText('stat-loss',      (d.packet_loss_pct != null) ? d.packet_loss_pct.toFixed(2) + ' %' : '—');
  setText('stat-jitter',    (d.jitter_ms     != null) ? d.jitter_ms.toFixed(2)      + ' ms' : '—');
  setText('stat-buf',       (d.buffer_depth  != null) ? d.buffer_depth + ' / ' + d.target_depth : '—');
  setText('stat-silence',   d.silence_frames ?? '—');

  // Delay budget bar (0–100 ms range)
  const avgDelay = d.avg_delay_ms ?? 0;
  const pct      = Math.min((avgDelay / 100) * 100, 100);
  const fill     = el('delay-fill');
  if (fill) {
    fill.style.width = pct + '%';
    fill.style.background =
      avgDelay < 60  ? '#4ade80' :
      avgDelay < 85  ? '#facc15' : '#f87171';
  }

  // Colour-code avg delay stat box
  const avgBox = el('stat-avg-delay');
  if (avgBox) {
    avgBox.style.color =
      avgDelay < 60  ? '#4ade80' :
      avgDelay < 85  ? '#facc15' : '#f87171';
  }

  // Update sparkline history
  if (d.avg_delay_ms != null) {
    delayHistory.push(d.avg_delay_ms);
    if (delayHistory.length > HISTORY_MAX) delayHistory.shift();
    drawSparkline();
  }

  // Auto-status if receiver reports stopped
  if (!d.running && isStreaming) {
    el('status-badge').textContent = 'Receiver Stopped';
    el('status-badge').className   = 'badge badge-idle';
  }
  
  // Show download button if we have received packets
  if (d.packets_received > 0) {
    el('download-section').style.display = 'block';
  }
}

// ---- Canvas sparkline --------------------------------------------------
function drawSparkline() {
  const canvas = el('sparkline');
  if (!canvas) return;
  const ctx = canvas.getContext('2d');
  const W   = canvas.width;
  const H   = canvas.height;

  ctx.clearRect(0, 0, W, H);

  // Background grid
  ctx.strokeStyle = '#2d3748';
  ctx.lineWidth   = 1;
  [0, 25, 50, 75, 100].forEach(ms => {
    const y = H - (ms / 110) * H;
    ctx.beginPath();
    ctx.moveTo(0, y); ctx.lineTo(W, y);
    ctx.stroke();
    ctx.fillStyle = '#4a5568';
    ctx.font = '10px monospace';
    ctx.fillText(ms + ' ms', 4, y - 2);
  });

  // 100 ms danger line
  const dangerY = H - (100 / 110) * H;
  ctx.strokeStyle = '#f8717166';
  ctx.lineWidth   = 1.5;
  ctx.setLineDash([6, 3]);
  ctx.beginPath();
  ctx.moveTo(0, dangerY); ctx.lineTo(W, dangerY);
  ctx.stroke();
  ctx.setLineDash([]);

  if (delayHistory.length < 2) return;

  const step = W / (HISTORY_MAX - 1);

  // Gradient fill
  const grad = ctx.createLinearGradient(0, 0, 0, H);
  grad.addColorStop(0,   'rgba(74,222,128,0.3)');
  grad.addColorStop(1,   'rgba(74,222,128,0.0)');

  ctx.beginPath();
  delayHistory.forEach((v, i) => {
    const x = i * step;
    const y = H - Math.min((v / 110) * H, H);
    if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
  });
  ctx.lineTo((delayHistory.length - 1) * step, H);
  ctx.lineTo(0, H);
  ctx.closePath();
  ctx.fillStyle = grad;
  ctx.fill();

  // Line
  ctx.beginPath();
  ctx.strokeStyle = '#4ade80';
  ctx.lineWidth   = 2;
  delayHistory.forEach((v, i) => {
    const x = i * step;
    const y = H - Math.min((v / 110) * H, H);
    if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
  });
  ctx.stroke();

  // Latest dot
  const last = delayHistory[delayHistory.length - 1];
  const lx   = (delayHistory.length - 1) * step;
  const ly   = H - Math.min((last / 110) * H, H);
  ctx.beginPath();
  ctx.arc(lx, ly, 4, 0, Math.PI * 2);
  ctx.fillStyle   = last < 100 ? '#4ade80' : '#f87171';
  ctx.fill();
}

// ---- Auto-check sender status on load -----------------
window.addEventListener('DOMContentLoaded', async () => {
  // Check if receiver is running
  try {
    const statsRes = await fetch(STATS_URL, { cache: 'no-store' });
    if (!statsRes.ok) throw new Error('Receiver not running');
    
    // Check if sender is running and streaming
    try {
      const senderRes = await fetch(SENDER_STATUS, { cache: 'no-store' });
      if (senderRes.ok) {
        const data = await senderRes.json();
        if (data.streaming) {
          // Auto-resume UI state if sender is already streaming
          isStreaming = true;
          el('btn-start').disabled = true;
          el('btn-stop').disabled  = false;
          el('status-badge').textContent = 'Streaming';
          el('status-badge').className   = 'badge badge-live';
          el('live-dot').className       = 'dot dot-on';
          el('msg').textContent = 'Streaming in progress...';
          el('msg').style.color = '#4ade80';
          startPolling();
        } else {
          el('msg').textContent = 'Ready. Click Start Streaming to begin.';
          el('msg').style.color = '#a0aec0';
          startPolling(); // Poll stats even when not streaming
        }
      } else {
        el('msg').textContent = 'Sender not detected. Start sender.exe first.';
        el('msg').style.color = '#f87171';
      }
    } catch {
      el('msg').textContent = 'Sender not detected. Start sender.exe first.';
      el('msg').style.color = '#f87171';
    }
  } catch {
    el('msg').textContent = 'Receiver not detected. Start receiver.exe first.';
    el('msg').style.color = '#f87171';
  }
});
