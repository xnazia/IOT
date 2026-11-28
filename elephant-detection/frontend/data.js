/**
 * Sample-only farm coordinates (percent of the illustrative SVG).
 * These are NOT GPS coordinates or surveyed farm positions.
 */
const secondsAgo = (seconds) => new Date(Date.now() - seconds * 1000).toISOString();

export const sampleDashboard = {
  site: { name: 'Pilot Farm', country: 'Kenya', timezone: 'Africa/Nairobi' },
  gateway: {
    id: 'GW-01', name: 'Raspberry Pi Gateway', status: 'online',
    lastSeen: secondsAgo(8), connection: 'Local Wi-Fi', mqtt: 'connected',
    storage: 'SQLite ready', sms: 'Configured (not tested)', queueDepth: 0
  },
  nodes: [
    {
      id: 'ESP-01', name: 'North Ridge', sector: 'Sector A · North fence',
      status: 'online', lastSeen: secondsAgo(12), x: 29, y: 24,
      pir: false, distanceCm: null, batteryPct: 92, rssiDbm: -62
    },
    {
      id: 'ESP-02', name: 'East Boundary', sector: 'Sector B · East fence',
      status: 'alert', lastSeen: secondsAgo(6), x: 76, y: 36,
      pir: true, distanceCm: 186, batteryPct: 78, rssiDbm: -68
    },
    {
      id: 'ESP-03', name: 'River Edge', sector: 'Sector C · River side',
      status: 'online', lastSeen: secondsAgo(18), x: 60, y: 74,
      pir: false, distanceCm: null, batteryPct: 85, rssiDbm: -71
    },
    {
      id: 'ESP-04', name: 'West Fence', sector: 'Sector D · West fence',
      status: 'offline', lastSeen: secondsAgo(18 * 60), x: 21, y: 70,
      pir: null, distanceCm: null, batteryPct: 41, rssiDbm: null
    }
  ],
  events: [
    {
      id: 'EV-1042', type: 'alert', severity: 'high',
      title: 'Possible approach detected',
      description: 'PIR motion and ultrasonic proximity triggered together. Animal identity is unverified.',
      nodeId: 'ESP-02', location: 'East Boundary', timestamp: secondsAgo(3 * 60), acknowledged: false
    },
    {
      id: 'EV-1041', type: 'motion', severity: 'info',
      title: 'Motion sensor triggered',
      description: 'Short PIR activation recorded; no proximity confirmation.',
      nodeId: 'ESP-01', location: 'North Ridge', timestamp: secondsAgo(26 * 60), acknowledged: true
    },
    {
      id: 'EV-1040', type: 'system', severity: 'info',
      title: 'Gateway synchronized',
      description: 'All buffered device records delivered to local storage.',
      nodeId: 'GW-01', location: 'Local gateway', timestamp: secondsAgo(73 * 60), acknowledged: true
    },
    {
      id: 'EV-1039', type: 'system', severity: 'medium',
      title: 'Node heartbeat missing',
      description: 'No recent heartbeat from West Fence. Check power and wireless range.',
      nodeId: 'ESP-04', location: 'West Fence', timestamp: secondsAgo(18 * 60), acknowledged: true
    },
    {
      id: 'EV-1038', type: 'motion', severity: 'info',
      title: 'Movement recorded',
      description: 'Motion reported near the river boundary; distance threshold was not met.',
      nodeId: 'ESP-03', location: 'River Edge', timestamp: secondsAgo(2 * 3600 + 14 * 60), acknowledged: true
    }
  ],
  metrics: { motionEventsToday: 18 },
  activity: {
    '6h': { labels: ['06:00', '07:00', '08:00', '09:00', '10:00', '11:00'], values: [2, 4, 1, 3, 2, 5] },
    '24h': { labels: ['00', '03', '06', '09', '12', '15', '18', '21'], values: [0, 2, 1, 4, 2, 5, 3, 1] },
    '7d': { labels: ['Sat', 'Sun', 'Mon', 'Tue', 'Wed', 'Thu', 'Fri'], values: [13, 9, 17, 12, 22, 14, 18] }
  }
};

export function refreshSampleTimestamps() {
  sampleDashboard.gateway.lastSeen = secondsAgo(4);
  for (const node of sampleDashboard.nodes) {
    if (node.status !== 'offline') node.lastSeen = secondsAgo(node.id === 'ESP-02' ? 4 : 13);
  }
}
