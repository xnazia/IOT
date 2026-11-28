import test from 'node:test';
import assert from 'node:assert/strict';
import { mock } from 'node:test';
import { readFile } from 'node:fs/promises';
import { sampleDashboard } from '../data.js';
import { getDashboard, acknowledgeEvent, connectDashboardStream } from '../api.js';

const html = () => readFile(new URL('../index.html', import.meta.url), 'utf8');
const js = () => readFile(new URL('../app.js', import.meta.url), 'utf8');

test('sample telemetry preserves existing ELEPHANTDETECTION node names and timestamps', () => {
  assert.deepEqual(sampleDashboard.nodes.map(n => n.id), ['ESP-01', 'ESP-02', 'ESP-03', 'ESP-04']);
  assert.deepEqual(sampleDashboard.nodes.map(n => n.name), ['North Ridge', 'East Boundary', 'River Edge', 'West Fence']);
  for (const n of sampleDashboard.nodes) {
    assert.ok(n.sector && n.name);
    assert.ok(Number.isFinite(new Date(n.lastSeen).valueOf()));
  }
});

test('no animal species is stated as confirmed by PIR + ultrasonic data', () => {
  assert.match(sampleDashboard.events.find(e=>e.type==='alert').description, /unverified/i);
});

test('single-page dashboard has no navigation sidebar or hidden page route', async () => {
  const markup = await html();
  assert.match(markup, /ELEPHANTDETECTION/);
  assert.doesNotMatch(markup, /class="sidebar"|class="page hidden"|data-page-target/);
  for (const id of ['coverage', 'nodes', 'activity', 'events', 'system', 'openSettings', 'settingsDialog', 'liveMap', 'nodesBody']) {
    assert.match(markup, new RegExp(`id="${id}"`));
  }
  for (const phrase of ['Protecting the edge', 'OFFLINE-FIRST SYSTEM', 'DISPLAY TIMES: EAST AFRICA TIME', 'DEMO MODE']) {
    assert.ok(!markup.includes(phrase));
  }
});

test('Leaflet stable CDN and official OpenStreetMap tile template configured', async () => {
  const markup = await html(); const script = await js();
  assert.match(markup, /leaflet@1\.9\.4\/dist\/leaflet\.js/);
  assert.match(markup, /sha256-p4NxAoJBhIIN\+hmNHrzRCf9tD\/miZyoHS5obTRR9BMY=/);
  assert.match(script, /https:\/\/tile\.openstreetmap\.org\/\{z\}\/\{x\}\/\{y\}\.png/);
  assert.match(script, /node\.lat\?\?node\.latitude/);
  assert.match(script, /settings\.placements/);
});

test('API adapter requests configured aggregated endpoint', async () => {
  const fetchMock = mock.method(globalThis, 'fetch', async url => {
    assert.equal(url, 'http://pi.local:1880/api/dashboard');
    return {ok:true,json:async()=>({gateway:{},nodes:[],events:[]})};
  });
  try { const result=await getDashboard('http://pi.local:1880/');assert.deepEqual(result.nodes,[]); }
  finally {fetchMock.mock.restore();}
});

test('API adapter rejects malformed backend data', async () => {
  const fetchMock=mock.method(globalThis,'fetch',async()=>({ok:true,json:async()=>({nodes:[]})}));
  try {await assert.rejects(getDashboard(''),/Invalid API response/);}
  finally {fetchMock.mock.restore();}
});

test('event acknowledgement uses POST and encoded ID', async () => {
  const fetchMock=mock.method(globalThis,'fetch',async(url,options)=>{
    assert.equal(url,'/api/events/EV-42%2F7/ack');assert.equal(options.method,'POST');return {ok:true};
  });
  try {await acknowledgeEvent('','EV-42/7');}finally{fetchMock.mock.restore();}
});


test('dashboard uses ED monogram and green theme with red critical alerts', async () => {
  const markup=await html();
  const css=await readFile(new URL('../styles.css',import.meta.url),'utf8');
  assert.match(markup, /class="brand-mark" aria-hidden="true">ED<\/span>/);
  assert.match(css, /--accent:\s*#70dca0/);
  assert.match(css, /\.map-pin\.alert\s*\{\s*background:\s*var\(--red\)/);
  assert.doesNotMatch(css, /#f2ad64|#ffbe77|--amber:/);
  assert.match(markup, /id="localClock"/);
  assert.match(markup, /id="localTimezoneLabel"/);
});

test('browser-local time formatting follows the host timezone rather than Kenya time', async () => {
  const {spawnSync}=await import('node:child_process');
  const folder=new URL('../',import.meta.url).pathname;
  const code="import {formatLocalTime,localTimeZone,localTimeZoneAbbreviation} from './time.js'; console.log(JSON.stringify({time:formatLocalTime('2026-10-30T19:00:00Z',true),zone:localTimeZone(),short:localTimeZoneAbbreviation(new Date('2026-10-30T19:00:00Z'))}));";
  function result(tz){
    const r=spawnSync(process.execPath,['--input-type=module','-e',code],{cwd:folder,env:{...process.env,TZ:tz},encoding:'utf8'});
    assert.equal(r.status,0,r.stderr);return JSON.parse(r.stdout.trim());
  }
  const zurich=result('Europe/Zurich'),vancouver=result('America/Vancouver');
  assert.equal(zurich.time,'20:00:00');
  assert.equal(vancouver.time,'12:00:00');
  assert.equal(zurich.zone,'Europe/Zurich');
  assert.equal(vancouver.zone,'America/Vancouver');
  assert.ok(zurich.short && vancouver.short);
});


test('WebSocket adapter uses ws for HTTP, wss for HTTPS, and same-origin by default', () => {
  const savedSocket = globalThis.WebSocket;
  const urls = [];
  globalThis.WebSocket = class { constructor(url) { urls.push(url); } };
  try {
    connectDashboardStream('http://pi.local:8765/');
    connectDashboardStream('https://farm.example/');
    connectDashboardStream('');
    assert.deepEqual(urls, [
      'ws://pi.local:8765/api/ws',
      'wss://farm.example/api/ws',
      'ws://localhost/api/ws'
    ]);
  } finally { globalThis.WebSocket = savedSocket; }
});
