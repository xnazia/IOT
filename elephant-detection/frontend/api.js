/** Simple HTTP adapter for Node-RED / Raspberry Pi.
 * GET /api/dashboard must return the schema described in README.md.
 * Never silently invent a live connection if the endpoint is unavailable.
 */
export async function getDashboard(baseUrl = '', signal) {
  const url = `${String(baseUrl).trim().replace(/\/+$/, '')}/api/dashboard`;
  const response = await fetch(url, {
    method: 'GET',
    cache: 'no-store',
    headers: { Accept: 'application/json' },
    signal
  });
  if (!response.ok) throw new Error(`Gateway returned HTTP ${response.status}`);
  const data = await response.json();
  if (!data || !Array.isArray(data.nodes) || !Array.isArray(data.events) || !data.gateway) {
    throw new Error('Invalid API response: expected gateway, nodes[], events[]');
  }
  return data;
}

/** Connect to the same gateway's live snapshot stream.
 * Native WebSocket handles the upgrade; /api/dashboard remains the fallback.
 * No tokens, passwords or other credentials are placed in the URL.
 */
export function connectDashboardStream(baseUrl = '') {
  const raw = String(baseUrl).trim().replace(/\/+$/, '');
  const url = new URL(`${raw}/api/ws`, globalThis.location?.href || 'http://localhost/');
  url.protocol = url.protocol === 'https:' ? 'wss:' : 'ws:';
  return new WebSocket(url.toString());
}

/** Operator acknowledgement is separate from the ESP32 SQLite/MQTT ACK. */
export async function acknowledgeEvent(baseUrl = '', eventId) {
  const url = `${String(baseUrl).trim().replace(/\/+$/, '')}/api/events/${encodeURIComponent(eventId)}/ack`;
  const response = await fetch(url, { method: 'POST', headers: { Accept: 'application/json' } });
  if (!response.ok) throw new Error(`Could not acknowledge: HTTP ${response.status}`);
}
