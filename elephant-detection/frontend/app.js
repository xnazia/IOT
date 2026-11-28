import { sampleDashboard, refreshSampleTimestamps } from './data.js';
import { getDashboard, acknowledgeEvent, connectDashboardStream } from './api.js';
import { COUNTRY_CACHE_MS, getCachedCountry, cacheCountry, detectViewerCountry } from './country-location.js';
import { formatLocalTime as formatTime, formatLocalDate as formatDate, localTimeZone, localTimeZoneAbbreviation } from './time.js';

const STORAGE_KEY = 'ELEPHANTDETECTION-settings-v2';
const LEGACY_KEY = 'ELEPHANTDETECTION-settings-v1';
const DEFAULT_TILES = 'https://tile.openstreetmap.org/{z}/{x}/{y}.png';
const DEFAULT_ATTRIBUTION = '© OpenStreetMap contributors';
const DEFAULT_SETTINGS = {mode:'live',apiBase:'',pollMs:15000,mapLat:'',mapLng:'',mapZoom:7,tileUrl:DEFAULT_TILES,tileAttribution:DEFAULT_ATTRIBUTION,placements:{}};
const $ = (selector) => document.querySelector(selector);
const $$ = (selector) => [...document.querySelectorAll(selector)];
const esc = (value) => String(value ?? '').replace(/[&<>"']/g, (char) => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[char]));
const icon = (name) => `<svg class="icon" aria-hidden="true"><use href="#i-${name}"/></svg>`;
const finite = (value) => value !== '' && value != null && Number.isFinite(Number(value));
const formatNum = (value, suffix='') => finite(value) ? `${Number(value)}${suffix}` : '—';

function readSettings() {
  try {
    const raw = localStorage.getItem(STORAGE_KEY);
    if (raw) return {...DEFAULT_SETTINGS, ...JSON.parse(raw)};
    const old = JSON.parse(localStorage.getItem(LEGACY_KEY) || '{}');
    return {...DEFAULT_SETTINGS, ...old};
  } catch { return structuredClone(DEFAULT_SETTINGS); }
}

const initialCountry = getCachedCountry(typeof sessionStorage !== 'undefined' ? sessionStorage : null);
const state = {
  settings: readSettings(), dashboard: structuredClone(sampleDashboard),
  selectedNodeId:'ESP-02', chartRange:'24h', eventFilter:'all', nodeSearch:'',
  connectionError:null, liveDataLoaded:false, lastFetched:new Date().toISOString(),
  map:null, markerLayer:null, tileLayer:null, mapSignature:'', pollTimer:null,
  fetchInProgress:false, refreshController:null, fetchSerial:0,
  stream:null, streamStatus:'disconnected', streamRetryTimer:null, streamRetryMs:1000, lastStreamUpdateAt:0, seenEventIds:new Set(), seenInitialized:false,
  viewerCountry:initialCountry?.country||null, countryUpdatedAt:initialCountry?.at||0,
  countryStatus:initialCountry?'ready':'loading', countryError:'', countryRequestId:0
};

function parseDate(value) { if (!value) return null; const d = new Date(value); return Number.isFinite(d.valueOf()) ? d : null; }
function relativeTime(value) { const d=parseDate(value);if(!d) return 'Never'; const s=Math.max(0,Math.round((Date.now()-d.valueOf())/1000)); return s<60?`${s}s ago`:s<3600?`${Math.floor(s/60)}m ago`:s<86400?`${Math.floor(s/3600)}h ago`:`${Math.floor(s/86400)}d ago`; }
function statusTone(status) { return ['alert','warning'].includes(status)?'alert':status==='online'?'online':'offline'; }
function statusText(status) { return status==='alert'?'Triggered':status==='online'?'Online':status==='warning'?'Warning':'Offline'; }
function badge(status) { return `<span class="status-tag ${statusTone(status)}">${esc(statusText(status))}</span>`; }
function sortEvents(events) { return [...events].sort((a,b)=>(parseDate(b.timestamp)?.valueOf()||0)-(parseDate(a.timestamp)?.valueOf()||0)); }
function unacknowledgedAlerts(){return state.settings.mode==='live'&&state.liveDataLoaded&&finite(state.dashboard.metrics?.openAlerts) ? Number(state.dashboard.metrics.openAlerts) : state.dashboard.events.filter(e=>e.type==='alert'&&!e.acknowledged).length;}
function selectedNode(){return state.dashboard.nodes.find(n=>n.id===state.selectedNodeId) || state.dashboard.nodes[0] || null;}
function makeEmptyDashboard(){return {site:{name:'Pilot Farm',country:'Kenya',timezone:'Africa/Nairobi'},gateway:{status:'offline'},nodes:[],events:[],metrics:{},activity:{}};}
function showToast(text){const el=$('#toast');el.textContent=text;el.classList.add('show');clearTimeout(showToast.timer);showToast.timer=setTimeout(()=>el.classList.remove('show'),3600);}
function updateClock(){
  const currentZone=localTimeZone();
  // If the operating system timezone changes (for example while travelling),
  // re-render historical timestamps and chart labels as well as the live clock.
  if(state.displayTimeZone && currentZone!==state.displayTimeZone){state.displayTimeZone=currentZone;renderAll();}
  else state.displayTimeZone=currentZone;
  $('#localClock').textContent=formatTime(new Date(),true);
  const zoneLabel=$('#localTimezoneLabel');
  zoneLabel.textContent=localTimeZoneAbbreviation();
  zoneLabel.title=currentZone;
  $('.header-clock').title=`Device local time · ${currentZone}`;
}
function coord(lat,lng) {return finite(lat)&&finite(lng)&&Number(lat)>=-90&&Number(lat)<=90&&Number(lng)>=-180&&Number(lng)<=180 ? [Number(lat),Number(lng)] : null;}
function nodeCoord(node) {
  const override=state.settings.placements?.[node.id];
  if(override){const c=coord(override.lat,override.lng);if(c)return c;}
  return coord(node.lat??node.latitude, node.lng??node.lon??node.longitude);
}
function siteCoord(){ return coord(state.settings.mapLat,state.settings.mapLng) || coord(state.dashboard.site?.lat??state.dashboard.site?.latitude,state.dashboard.site?.lng??state.dashboard.site?.longitude); }
function mappedNodes(){return state.dashboard.nodes.filter(n=>nodeCoord(n));}
function liveUnavailable(){return state.settings.mode==='live' && !!state.connectionError;}

function renderHeader(){
  const site=state.dashboard.site||{};
  $('#siteName').textContent=site.name||'Pilot Farm';
  const apiFallback = state.settings.mode === 'live' && state.liveDataLoaded && site.country;
  const country = state.viewerCountry || (state.countryStatus === 'loading' ? 'Locating…' : apiFallback || 'Location unavailable');
  const countryElement = $('#siteCountry');
  countryElement.textContent = country.toUpperCase();
  countryElement.title = state.viewerCountry
    ? 'Current country detected from this browser’s location (not the farm or sensor coordinates).'
    : state.countryStatus === 'loading' ? 'Requesting browser location permission.'
    : apiFallback ? `Browser location unavailable; showing gateway-reported farm country. ${state.countryError}`
    : state.countryError || 'Your browser could not determine the current country.';
  $('#retryCountry').disabled = state.countryStatus === 'loading';
  $('#lastSync').textContent=`Updated ${formatTime(state.lastFetched,true)}`;
  const src=$('#sourceBadge');src.className='source-pill';
  if(state.settings.mode==='demo'){src.textContent='SAMPLE DATA';}
  else if(state.connectionError){src.textContent='CONNECTION LOST';src.classList.add('failed');}
  else if(!state.liveDataLoaded){src.textContent='CONNECTING';}
  else {src.textContent='LIVE SENSOR DATA';src.classList.add('connected');}
  src.title=state.settings.mode==='live'?`Updates: ${state.streamStatus}; HTTP fallback every ${state.settings.pollMs/1000}s`:'Illustrative readings only';
  const n=unacknowledgedAlerts();$('#notificationCount').textContent=n;$('#notificationCount').hidden=n===0;
  const notice=$('#connectionNotice');notice.hidden=!liveUnavailable();
  if(liveUnavailable())notice.textContent=`Gateway unreachable: ${state.connectionError}. ${state.liveDataLoaded?'Last received data is retained and may be outdated.':'No live readings available.'}`;
}
async function updateViewerCountry({force=false}={}){
  if(!force && state.viewerCountry && Date.now() - state.countryUpdatedAt < COUNTRY_CACHE_MS)return;
  const requestId=++state.countryRequestId;
  state.countryStatus='loading';state.countryError='';renderHeader();
  try{
    const country=await detectViewerCountry(navigator.geolocation);
    if(requestId!==state.countryRequestId)return;
    state.viewerCountry=country;state.countryUpdatedAt=Date.now();state.countryStatus='ready';
    cacheCountry(typeof sessionStorage!=='undefined'?sessionStorage:null,country,state.countryUpdatedAt);
  }catch(error){
    if(requestId!==state.countryRequestId)return;
    state.viewerCountry=null;state.countryUpdatedAt=0;state.countryStatus='unavailable';
    state.countryError=error?.message||'Automatic location detection failed.';
  }
  renderHeader();
}

function renderKpis(){
  const d=state.dashboard;const online=d.nodes.filter(n=>n.status==='online'||n.status==='alert').length;
  const motion=finite(d.metrics?.motionEventsToday)?Number(d.metrics.motionEventsToday):d.events.filter(e=>e.type==='motion'||e.type==='alert').length;
  const alerts=unacknowledgedAlerts();
  const batteries=d.nodes.filter(n=>['online','alert'].includes(n.status)&&finite(n.batteryPct)).map(n=>Number(n.batteryPct));
  const batteryAverage=batteries.length?Math.round(batteries.reduce((a,b)=>a+b,0)/batteries.length):null;
  const cards=[
    {title:'Connected nodes',icon:'radio',value:`${online}<small> / ${d.nodes.length}</small>`,desc:`<span class="${online===d.nodes.length?'positive':'accent'}">${d.nodes.length-online} disconnected</span> · field sensors`},
    {title:'Motion detections',icon:'radar',value:motion,desc:'PIR activation events · today'},
    {title:'Open alerts',icon:'alert',value:String(alerts).padStart(2,'0'),desc:alerts?'<span class="accent">Pending operator review</span>':'<span class="positive">All reviewed</span>'},
    {title:'Average node battery',icon:'battery',value:batteryAverage===null?'—':`${batteryAverage}<small>%</small>`,desc:'Reporting detection nodes only'}
  ];
  $('#kpiGrid').innerHTML=cards.map(c=>`<article class="kpi-card"><div class="kpi-top"><span class="kpi-label">${c.title}</span>${icon(c.icon)}</div><div class="kpi-value${c.textual?' textual':''}">${c.value}</div><div class="kpi-desc">${c.desc}</div></article>`).join('');
}
function renderInspector(){
  const n=selectedNode();$('#nodeNumber').textContent=n?.id||'—';
  if(!n){$('#nodeInspector').innerHTML='<div class="inspection-empty">No sensor nodes reported. Connect a gateway in Settings to populate the registry.</div>';return;}
  const battery=finite(n.batteryPct)?Math.min(100,Math.max(0,Number(n.batteryPct))):null;
  const pir=n.pir===true?'Motion detected':n.pir===false?'Clear':'Unavailable';
  const near=finite(n.distanceCm)?`${(Number(n.distanceCm)/100).toFixed(2)} <small>m</small>`:'—';
  const gps=nodeCoord(n);
  $('#nodeInspector').innerHTML=`<div class="inspector"><div class="node-heading"><div class="node-heading-row"><div><div class="node-id">${esc(n.id)}</div><div class="node-name">${esc(n.name||n.id)}</div></div>${badge(n.status)}</div><div class="node-sector">${icon('pin')} ${esc(n.sector||n.name||'Unknown sector')}</div></div><div class="inspector-metrics"><div class="metric-mini"><div class="metric-label">${n.id==='node-02'?'Intrusion':'PIR motion'}</div><strong class="${(n.id==='node-02'?n.intrusion:n.pir)?'highlight':''}">${n.id==='node-02'?(n.intrusion===true?'Detected':n.intrusion===false?'Clear':'Unavailable'):pir}</strong></div><div class="metric-mini"><div class="metric-label">Proximity</div><strong>${near}</strong></div><div class="metric-mini"><div class="metric-label">${n.id==='node-02'?'Temperature':'Battery level'}</div><strong>${n.id==='node-02'?(n.temperatureC!=null&&finite(n.temperatureC)?Number(n.temperatureC).toFixed(1)+' °C':'—'):(battery===null?'—':battery+'%')}</strong>${n.id==='node-02'?'':`<div class="battery-track"><span style="width:${battery??0}%;background:${battery!==null&&battery<20?'#ee9380':'#70dca0'}"></span></div>`}</div><div class="metric-mini"><div class="metric-label">${n.id==='node-02'?'GPS fix':'Wi-Fi signal'}</div><strong>${n.id==='node-02'?(n.gpsValid===true?'Valid':n.gpsValid===false?'No fix':'Unavailable'):(finite(n.rssiDbm)?`${Number(n.rssiDbm)} <small>dBm</small>`:'—')}</strong></div></div><div class="inspector-foot"><div>Last node report<strong>${esc(formatDate(n.lastSeen))} ${esc(localTimeZoneAbbreviation(parseDate(n.lastSeen)||new Date()))}</strong></div><div>Map location<strong>${gps?`${gps[0].toFixed(5)}, ${gps[1].toFixed(5)}`:'Not configured'}</strong></div></div></div>`;
}
function renderNodes(){
  const list=state.dashboard.nodes.filter(n=>`${n.id||''} ${n.name||''} ${n.sector||''}`.toLowerCase().includes(state.nodeSearch.toLowerCase()));
  $('#registryCount').textContent=String(state.dashboard.nodes.length).padStart(2,'0');
  $('#nodesBody').innerHTML=list.length?list.map(n=>`<tr data-node-id="${esc(n.id)}" class="${n.id===state.selectedNodeId?'selected':''}" title="Inspect ${esc(n.name||n.id)}"><td><div class="cell-primary">${esc(n.id)}</div><div class="cell-secondary">${esc(n.name||n.sector||'—')} · ${esc(n.sector||'—')}</div></td><td>${badge(n.status)}</td><td><div class="cell-primary">${esc(relativeTime(n.lastSeen))}</div><div class="cell-secondary">${esc(formatDate(n.lastSeen))} ${esc(localTimeZoneAbbreviation(parseDate(n.lastSeen)||new Date()))}</div></td><td><span class="${n.pir===true?'cell-strong':''}">${n.pir===true?'Triggered':n.pir===false?'Clear':'—'}</span></td><td>${finite(n.distanceCm)?`${(Number(n.distanceCm)/100).toFixed(2)} m`:'—'}</td><td class="signal-battery">${formatNum(n.batteryPct,'%')}</td><td>${formatNum(n.rssiDbm,' dBm')}</td><td>${nodeCoord(n)?'<span style="color:#70dca0">● Located</span>':'<span class="location-unset">Not set</span>'}</td></tr>`).join(''):'<tr><td class="empty-row" colspan="8">No nodes match the current search.</td></tr>';
}
function chartSeries(){
  const key=state.chartRange;const provided=state.dashboard.activity?.[key];
  if(Array.isArray(provided?.labels)&&Array.isArray(provided?.values)&&provided.labels.length&&provided.values.length){
    return {labels:provided.labels.slice(0,48),values:provided.values.slice(0,48),derived:false};
  }
  // Use actual event timestamps when the backend has not provided aggregated buckets.
  const periods={'6h':6,'24h':8,'7d':7};const count=periods[key];const now=Date.now();
  const windowMs=key==='7d'?7*86400000:key==='6h'?6*3600000:24*3600000;
  const step=windowMs/count;const values=Array.from({length:count},()=>0);const labels=[];
  for(let i=0;i<count;i++){
    const t=new Date(now-windowMs+(i+1)*step);
    labels.push(key==='7d'?new Intl.DateTimeFormat('en-GB',{weekday:'short'}).format(t):new Intl.DateTimeFormat('en-GB',{hour:'2-digit',hourCycle:'h23'}).format(t));
  }
  for(const e of state.dashboard.events){if(e.type!=='alert'&&e.type!=='motion')continue;const t=parseDate(e.timestamp)?.valueOf();if(t==null||t<now-windowMs||t>now)continue;const bucket=Math.min(count-1,Math.floor((t-(now-windowMs))/step));values[bucket]++;}
  return {labels,values,derived:true};
}
function renderChart(){
  $$('[data-range]').forEach(b=>b.classList.toggle('active',b.dataset.range===state.chartRange));
  const {labels,values,derived}=chartSeries();
  const v=values.map(x=>Number.isFinite(Number(x))?Math.max(0,Number(x)):0);const width=680,height=225,left=44,right=18,top=14,bottom=35;
  const max=Math.max(4,Math.ceil(Math.max(...v,0)/4)*4);const w=width-left-right,h=height-top-bottom;
  const pts=v.map((n,i)=>[left+(v.length===1?w/2:i*w/(v.length-1)),top+h-n*h/max]);
  const line=pts.map(p=>p.join(',')).join(' ');const area=`${left},${top+h} ${line} ${left+w},${top+h}`;
  let grid='';for(let i=0;i<=4;i++){const y=top+i*h/4;grid+=`<line x1="${left}" y1="${y}" x2="${width-right}" y2="${y}" stroke="#404044" stroke-dasharray="3 5"/><text x="${left-12}" y="${y+4}" text-anchor="end" fill="#777a7d" font-size="10">${Math.round(max*(4-i)/4)}</text>`;}
  const axis=labels.map((t,i)=>{const x=left+(labels.length===1?w/2:i*w/(labels.length-1));return `<text x="${x}" y="${height-11}" text-anchor="middle" fill="#89898d" font-size="10">${esc(t)}</text>`;}).join('');
  const circles=pts.map(([x,y],i)=>`<circle cx="${x}" cy="${y}" r="3.3" fill="#70dca0" stroke="#1d1e21" stroke-width="2"><title>${esc(labels[i])}: ${v[i]} motion events</title></circle>`).join('');
  $('#activityChart').innerHTML=`<svg viewBox="0 0 ${width} ${height}" role="img" aria-label="${esc(state.chartRange)} activity: ${v.reduce((a,b)=>a+b,0)} detections"><defs><linearGradient id="chartFill" x1="0" x2="0" y1="0" y2="1"><stop offset="0" stop-color="#70dca0" stop-opacity=".3"/><stop offset="1" stop-color="#70dca0" stop-opacity="0"/></linearGradient></defs>${grid}<polygon points="${area}" fill="url(#chartFill)"/><polyline points="${line}" stroke="#70dca0" stroke-width="2.8" stroke-linejoin="round" stroke-linecap="round" fill="none"/>${circles}${axis}</svg>`;
  $('#chartCaption').textContent=`${{'6h':'Last 6 hours','24h':'Last 24 hours','7d':'Last 7 days'}[state.chartRange]}${derived?' · based on event feed':''}`;
}
function renderNetwork(){
  const g=state.dashboard.gateway||{}; const bad=liveUnavailable();
  const status=bad?'offline':g.status;
  $('#gatewayBadge').className=`status-tag ${statusTone(status)}`;
  $('#gatewayBadge').textContent=statusText(status);
  const rows=[
    ['server','Gateway device',g.name||g.id||'Not reported'],
    ['radio','MQTT broker',g.mqtt||'Not reported'],
    ['radio','Dashboard updates',state.settings.mode==='demo'?'Sample preview':state.streamStatus==='connected'?'WebSocket live':`HTTP polling (${state.settings.pollMs/1000}s), stream ${state.streamStatus}`],
    ['grid','Local storage',g.storage||'Not reported'],
    ['bell','SMS fallback',g.sms||'Not reported'],
    ['layers','Buffered messages',finite(g.queueDepth)?Number(g.queueDepth).toLocaleString():'Not reported'],
    ['clock','Last report',`${formatDate(g.lastSeen)} ${localTimeZoneAbbreviation(parseDate(g.lastSeen)||new Date())}`]
  ];
  $('#networkHealth').innerHTML=rows.map(([i,label,val])=>`<div class="network-row"><div class="left">${icon(i)}<span>${label}</span></div><div class="right">${esc(val)}</div></div>`).join('');
}
function renderEvents(){
  $$('[data-event-filter]').forEach(b=>b.classList.toggle('active',b.dataset.eventFilter===state.eventFilter));
  $('#eventsCount').textContent=String(state.dashboard.events.length).padStart(2,'0');
  const events=sortEvents(state.dashboard.events).filter(e=>state.eventFilter==='all'||e.type===state.eventFilter);
  $('#eventList').innerHTML=events.length?events.map(e=>`<article class="event-row"><div class="event-icon ${e.type==='alert'?'alert':''}">${icon(e.type==='alert'?'alert':e.type==='system'?'server':'radar')}</div><div><div class="event-title">${esc(e.title||'Sensor event')} ${e.type==='alert'&&!e.acknowledged?'<span class="status-tag alert">Review needed</span>':''}</div><div class="event-descr">${esc(e.description||'No description')}</div><div class="event-meta">${esc(e.nodeId||'—')} · ${esc(e.location||'Unknown location')} · ${esc(e.id)}</div></div><div class="event-right"><div class="event-time" title="${esc(formatDate(e.timestamp))} ${esc(localTimeZoneAbbreviation(parseDate(e.timestamp)||new Date()))}">${esc(relativeTime(e.timestamp))}</div>${e.type==='alert'?(e.acknowledged?'<span class="ack-done">✓ Acknowledged</span>':`<button class="ack-btn" data-ack-id="${esc(e.id)}" aria-label="Acknowledge ${esc(e.id)}">Acknowledge</button>`):''}</div></article>`).join(''):'<p class="empty-row">No events found for this filter.</p>';
}

function tileAttribution(){return state.settings.tileAttribution?.trim()||DEFAULT_ATTRIBUTION;}
function initMap(){
  if(state.map) return true;
  if(!window.L){$('#mapUnavailable').hidden=false;return false;}
  $('#mapUnavailable').hidden=true;
  try{
    state.map=window.L.map('liveMap',{zoomControl:false,preferCanvas:true});
    window.L.control.zoom({position:'bottomright'}).addTo(state.map);
    state.markerLayer=window.L.layerGroup().addTo(state.map);
    applyTileLayer();
    const center=siteCoord()||[0.0236,37.9062]; // Reference map only; NOT the user's farm.
    state.map.setView(center,Number(state.settings.mapZoom)||7);
    setTimeout(()=>state.map?.invalidateSize(),60);
    return true;
  } catch(err){ $('#mapUnavailable').hidden=false;return false; }
}
function applyTileLayer(){
  if(!state.map||!window.L)return;
  if(state.tileLayer)state.map.removeLayer(state.tileLayer);
  const url=state.settings.tileUrl||DEFAULT_TILES;
  state.tileLayer=window.L.tileLayer(url,{maxZoom:19,attribution:esc(tileAttribution()),crossOrigin:true});
  state.tileLayer.addTo(state.map);
  state.mapSignature=url+'|'+tileAttribution();
}
function renderMap({recenter=false}={}){
  const loc=mappedNodes();$('#mappedCount').textContent=`${loc.length} GPS ${loc.length===1?'pin':'pins'}`;
  $('#unmappedCount').textContent=`${state.dashboard.nodes.length-loc.length} without GPS`;
  $('#mapOverlayLabel').textContent=loc.length?`${loc.length} mapped sensors`:'No node GPS positions';
  const configuredCenter=siteCoord();
  $('#mapLocationHint').innerHTML=configuredCenter?'Farm center configured '+icon('target'):'Configure coordinates in Settings '+icon('arrow');
  if(!initMap())return;
  if(state.mapSignature!==(state.settings.tileUrl||DEFAULT_TILES)+'|'+tileAttribution())applyTileLayer();
  state.markerLayer.clearLayers();
  for(const n of loc){
    const latlng=nodeCoord(n);const selected=n.id===state.selectedNodeId;
    const marker=window.L.marker(latlng,{icon:window.L.divIcon({className:'',html:`<span class="map-pin ${statusTone(n.status)} ${selected?'selected':''}" aria-hidden="true">${esc(String(n.id).split('-').pop())}</span>`,iconSize:[30,30],iconAnchor:[15,15]})});
    marker.bindTooltip(`${esc(n.id)} · ${esc(n.name||n.sector||'Sensor')}`,{direction:'top',offset:[0,-15]});
    marker.on('click',()=>chooseNode(n.id,false));marker.addTo(state.markerLayer);
  }
  if(recenter||!state.hasCenteredMap){
    if(loc.length>1)state.map.fitBounds(window.L.latLngBounds(loc.map(nodeCoord)).pad(.24),{maxZoom:16});
    else if(loc.length===1)state.map.setView(nodeCoord(loc[0]),Math.max(12,Number(state.settings.mapZoom)||13));
    else state.map.setView(configuredCenter||[0.0236,37.9062],Number(state.settings.mapZoom)||7);
    state.hasCenteredMap=true;
  }
}
function chooseNode(id,pan=true){
  if(!state.dashboard.nodes.some(n=>n.id===id))return;
  state.selectedNodeId=id;renderInspector();renderNodes();renderMap();
  const n=selectedNode(),p=n?nodeCoord(n):null;if(p&&pan&&state.map)state.map.flyTo(p,Math.max(state.map.getZoom(),14),{duration:.6});
}
function centerMap(){state.hasCenteredMap=false;renderMap({recenter:true});}
function applyDashboard(data){
  // Seed on first connection: old events must not masquerade as new live alerts.
  const seen=state.seenEventIds;
  const newAlerts=state.seenInitialized
    ? data.events.filter(e=>e.type==='alert' && !e.acknowledged && !seen.has(e.id)) : [];
  data.events.forEach(e=>seen.add(e.id));state.seenInitialized=true;
  if(seen.size>1000)state.seenEventIds=new Set(data.events.map(e=>e.id));
  state.dashboard=data;state.lastFetched=new Date().toISOString();
  if(!data.nodes.some(n=>n.id===state.selectedNodeId))state.selectedNodeId=data.nodes[0]?.id||null;
  renderAll();
  if(newAlerts.length)showToast(`New intrusion alert: ${newAlerts[0].nodeId}${newAlerts.length>1?` (+${newAlerts.length-1} more)`:''}. Identity unverified.`);
}
function renderAll(){renderHeader();renderKpis();renderInspector();renderNodes();renderChart();renderNetwork();renderEvents();renderMap();}

async function refreshData({announce=false}={}){
  if(state.settings.mode==='demo'){
    state.connectionError=null;refreshSampleTimestamps();applyDashboard(structuredClone(sampleDashboard));
    if(announce)showToast('Sample data refreshed; hardware was not contacted.');return;
  }
  if(state.fetchInProgress)return;
  state.fetchInProgress=true;
  const serial=++state.fetchSerial;
  const controller=new AbortController();state.refreshController=controller;
  const startedAt=Date.now();
  const timer=setTimeout(()=>controller.abort(),12000);
  try{
    const data=await getDashboard(state.settings.apiBase,controller.signal);
    if(state.settings.mode!=='live'||serial!==state.fetchSerial)return;
    if(state.lastStreamUpdateAt>startedAt)return; // A more recent pushed snapshot wins.
    state.connectionError=null;state.liveDataLoaded=true;applyDashboard(data);
    if(announce)showToast('Gateway data received.');
  }catch(error){
    if(state.settings.mode!=='live'||serial!==state.fetchSerial)return;
    if(state.lastStreamUpdateAt>startedAt)return; // Stream still provided current data.
    state.connectionError=error.name==='AbortError'?'Request timed out':error.message;
    if(!state.liveDataLoaded)applyDashboard(makeEmptyDashboard()); else renderAll();
    if(announce)showToast(`Connection failed: ${state.connectionError}`);
  }finally{clearTimeout(timer);if(serial===state.fetchSerial){state.fetchInProgress=false;state.refreshController=null;}}
}
function resetPolling(){clearInterval(state.pollTimer);state.pollTimer=setInterval(()=>refreshData(),state.settings.pollMs);}
function stopStream(){
  clearTimeout(state.streamRetryTimer);state.streamRetryTimer=null;
  const ws=state.stream;state.stream=null;
  if(ws){ws.onclose=null;ws.onmessage=null;ws.onerror=null;ws.close();}
  state.streamStatus='disconnected';
}
function startStream(){
  if(state.settings.mode!=='live' || state.stream || state.streamRetryTimer)return;
  if(typeof WebSocket==='undefined'){state.streamStatus='unsupported';renderNetwork();return;}
  try{
    const ws=connectDashboardStream(state.settings.apiBase);state.stream=ws;
    state.streamStatus='connecting';renderNetwork();
    ws.onopen=()=>{if(ws!==state.stream)return;state.streamStatus='connected';state.streamRetryMs=1000;renderNetwork();};
    ws.onmessage=event=>{
      if(ws!==state.stream||state.settings.mode!=='live')return;
      try{
        const packet=JSON.parse(event.data);
        if(packet.type!=='dashboard'||!packet.data||!Array.isArray(packet.data.nodes)||!Array.isArray(packet.data.events)||!packet.data.gateway)return;
        state.connectionError=null;state.liveDataLoaded=true;state.lastStreamUpdateAt=Date.now();applyDashboard(packet.data);
      }catch(error){console.warn('Invalid dashboard stream frame',error);}
    };
    ws.onclose=()=>{
      if(ws!==state.stream)return;
      state.stream=null;state.streamStatus='retrying';renderNetwork();
      if(state.settings.mode==='live'){
        state.streamRetryTimer=setTimeout(()=>{
          state.streamRetryTimer=null;startStream();
        },state.streamRetryMs);
        state.streamRetryMs=Math.min(30000,state.streamRetryMs*2);
        refreshData(); // HTTP may remain available even while the stream reconnects.
      }
    };
    ws.onerror=()=>{ /* Browser fires onclose after a transport error. */ };
  }catch(error){state.streamStatus='unsupported';console.warn('WebSocket unavailable',error);renderNetwork();}
}
function openSettings(tab='connection'){$('#settingsMessage').textContent='';renderSettings();switchSettingsTab(tab);$('#settingsDialog').showModal();}
function closeSettings(){$('#settingsDialog').close();}
function switchSettingsTab(tab){
  $$('[data-settings-tab]').forEach(b=>{const on=b.dataset.settingsTab===tab;b.classList.toggle('active',on);b.setAttribute('aria-selected',String(on));});
  $('#settingsPanelConnection').hidden=tab!=='connection';$('#settingsPanelMap').hidden=tab!=='map';
}
function renderSettings(){
  const s=state.settings;$$('input[name="dataMode"]').forEach(r=>r.checked=r.value===s.mode);
  $('#apiBase').value=s.apiBase||'';$('#pollInterval').value=String(s.pollMs);
  $('#mapLat').value=s.mapLat??'';$('#mapLng').value=s.mapLng??'';
  $('#mapZoom').value=String(s.mapZoom||7);$('#tileUrl').value=s.tileUrl||DEFAULT_TILES;
  $('#tileAttribution').value=s.tileAttribution||DEFAULT_ATTRIBUTION;
  $('#placementEditor').innerHTML=state.dashboard.nodes.length?state.dashboard.nodes.map(n=>{
    const p=s.placements?.[n.id]||{};const existing=nodeCoord(n);
    return `<div class="placement-row" data-placement-id="${esc(n.id)}"><div class="placement-label"><strong>${esc(n.id)}</strong> ${esc(n.name||n.sector||'')} <span>${existing?'GPS available':'No GPS'}</span></div><div class="placement-fields"><label>Latitude<input class="field-input" type="number" step="any" min="-90" max="90" data-coord="lat" value="${esc(p.lat??'')}" placeholder="Latitude"></label><label>Longitude<input class="field-input" type="number" step="any" min="-180" max="180" data-coord="lng" value="${esc(p.lng??'')}" placeholder="Longitude"></label></div></div>`;
  }).join(''):'<p class="settings-help">No nodes available. Configure the gateway connection first.</p>';
  $('#placementCount').textContent=`${Object.keys(s.placements||{}).length} browser override(s)`;
}
function validatedPair(lat,lng,label){
  if(lat===''&&lng==='')return null;
  const c=coord(lat,lng);
  if(!c)throw new Error(`${label}: enter both latitude (-90 to 90) and longitude (-180 to 180), or leave both blank.`);
  return {lat:c[0],lng:c[1]};
}
function validateSettings(){
  const mode=$('input[name="dataMode"]:checked')?.value||'demo';
  const apiBase=$('#apiBase').value.trim();
  if(apiBase){const u=new URL(apiBase);if(!['http:','https:'].includes(u.protocol))throw new Error('API URL must start with http:// or https://.');if(u.username||u.password)throw new Error('Do not embed passwords in the API URL.');}
  const pollMs=Number($('#pollInterval').value);if(![5000,15000,30000,60000].includes(pollMs))throw new Error('Invalid refresh interval.');
  const center=validatedPair($('#mapLat').value.trim(),$('#mapLng').value.trim(),'Farm center');
  const mapZoom=Number($('#mapZoom').value);
  const tileUrl=$('#tileUrl').value.trim()||DEFAULT_TILES;
  if(!/^https?:\/\//i.test(tileUrl)||!['{z}','{x}','{y}'].every(token=>tileUrl.includes(token)))throw new Error('Tile URL requires http(s) and {z}, {x}, {y} placeholders.');
  const tileParsed=new URL(tileUrl);if(tileParsed.username||tileParsed.password)throw new Error('Do not include credentials in the tile URL.');
  const tileAttribution=$('#tileAttribution').value.trim()||DEFAULT_ATTRIBUTION;
  const placements={};
  $$('.placement-row').forEach(row=>{const pair=validatedPair(row.querySelector('[data-coord="lat"]').value.trim(),row.querySelector('[data-coord="lng"]').value.trim(),row.dataset.placementId);if(pair)placements[row.dataset.placementId]=pair;});
  return {mode,apiBase,pollMs,mapLat:center?.lat??'',mapLng:center?.lng??'',mapZoom,tileUrl,tileAttribution,placements};
}
async function saveSettings(e){
  e.preventDefault();const msg=$('#settingsMessage');msg.classList.remove('error');
  try{
    const next=validateSettings(),prev=state.settings;
    localStorage.setItem(STORAGE_KEY,JSON.stringify(next));state.settings=next;
    const switched=next.mode!==prev.mode||next.apiBase!==prev.apiBase;
    if(switched){stopStream();state.refreshController?.abort();state.fetchSerial++;state.fetchInProgress=false;state.connectionError=null;state.liveDataLoaded=false;state.lastStreamUpdateAt=0;state.seenEventIds=new Set();state.seenInitialized=false;if(next.mode==='live')state.dashboard=makeEmptyDashboard();}
    resetPolling();
    if(next.mode==='demo')await refreshData();else if(switched)await refreshData();else renderAll();
    if(next.mode==='live')startStream();
    state.hasCenteredMap=false;renderAll();
    msg.textContent='Settings saved successfully.';showToast('Dashboard settings saved.');closeSettings();
  }catch(error){msg.classList.add('error');msg.textContent=error.message;}
}
async function testConnection(){
  const msg=$('#settingsMessage');msg.classList.remove('error');msg.textContent='Testing endpoint…';
  try{const base=$('#apiBase').value.trim();if(base){const u=new URL(base);if(!['http:','https:'].includes(u.protocol))throw new Error('Invalid endpoint URL');}
    const controller=new AbortController();const t=setTimeout(()=>controller.abort(),9000);
    try{const d=await getDashboard(base,controller.signal);msg.textContent=`API reachable: ${d.nodes.length} nodes, ${d.events.length} events.`;}
    finally{clearTimeout(t);}
  }catch(error){msg.classList.add('error');msg.textContent=`Connection test failed: ${error.name==='AbortError'?'Request timed out':error.message}`;}
}
async function markAcknowledged(id){
  const e=state.dashboard.events.find(item=>item.id===id);if(!e||e.acknowledged)return;
  if(state.settings.mode==='live'){
    try{await acknowledgeEvent(state.settings.apiBase,id);}catch(error){showToast(`Acknowledgement not saved: ${error.message}`);return;}
  }else{const sample=sampleDashboard.events.find(item=>item.id===id);if(sample)sample.acknowledged=true;}
  e.acknowledged=true;if(state.settings.mode==='live'&&finite(state.dashboard.metrics?.openAlerts))state.dashboard.metrics.openAlerts=Math.max(0,state.dashboard.metrics.openAlerts-1);
  renderHeader();renderKpis();renderEvents();showToast(`${id} acknowledged.`);
}
function downloadCsv(file,columns,rows){
  const cell=v=>`"${String(v??'').replace(/"/g,'""')}"`;
  const output='\ufeff'+[columns,...rows].map(r=>r.map(cell).join(',')).join('\r\n');
  const url=URL.createObjectURL(new Blob([output],{type:'text/csv;charset=utf-8;'}));
  const a=document.createElement('a');a.href=url;a.download=file;document.body.append(a);a.click();a.remove();setTimeout(()=>URL.revokeObjectURL(url),1000);
}
function exportNodes(){downloadCsv('ELEPHANTDETECTION-nodes.csv',['Source','ID','Name','Sector','Status','Last seen UTC','PIR','Distance cm','Battery %','RSSI dBm','Latitude','Longitude'],state.dashboard.nodes.map(n=>[state.settings.mode,n.id,n.name,n.sector,n.status,n.lastSeen,n.pir,n.distanceCm,n.batteryPct,n.rssiDbm,...(nodeCoord(n)||['',''])]));}
function exportEvents(){downloadCsv('ELEPHANTDETECTION-events.csv',['Source','Event ID','Type','Severity','Title','Description','Node','Location','Timestamp UTC','Acknowledged'],sortEvents(state.dashboard.events).map(e=>[state.settings.mode,e.id,e.type,e.severity,e.title,e.description,e.nodeId,e.location,e.timestamp,e.acknowledged]));}
function bindEvents(){
  document.addEventListener('click',e=>{
    const node=e.target.closest('[data-node-id]');if(node)chooseNode(node.dataset.nodeId);
    const ack=e.target.closest('[data-ack-id]');if(ack)markAcknowledged(ack.dataset.ackId);
    const range=e.target.closest('[data-range]');if(range){state.chartRange=range.dataset.range;renderChart();}
    const filter=e.target.closest('[data-event-filter]');if(filter){state.eventFilter=filter.dataset.eventFilter;renderEvents();}
  });
  $('#refreshButton').addEventListener('click',()=>refreshData({announce:true}));
  $('#retryCountry').addEventListener('click',()=>updateViewerCountry({force:true}));
  $('#exportButton').addEventListener('click',exportEvents);
  $('#downloadNodes').addEventListener('click',exportNodes);
  $('#downloadEvents').addEventListener('click',exportEvents);
  $('#nodeSearch').addEventListener('input',e=>{state.nodeSearch=e.target.value;renderNodes();});
  $('#notificationButton').addEventListener('click',()=>$('#events').scrollIntoView({behavior:'smooth'}));
  $('#openSettings').addEventListener('click',()=>openSettings());
  $('#mapLocationHint').addEventListener('click',()=>openSettings('map'));
  $('#centerMap').addEventListener('click',centerMap);
  $('#closeSettings').addEventListener('click',closeSettings);
  $('#cancelSettings').addEventListener('click',closeSettings);
  $('#testConnection').addEventListener('click',testConnection);
  $('#settingsForm').addEventListener('submit',saveSettings);
  $$('[data-settings-tab]').forEach(tab=>tab.addEventListener('click',()=>switchSettingsTab(tab.dataset.settingsTab)));
  $('#resetSettings').addEventListener('click',()=>{if(!confirm('Reset dashboard settings, API connection and manually entered map coordinates?'))return;localStorage.removeItem(STORAGE_KEY);state.settings=structuredClone(DEFAULT_SETTINGS);state.hasCenteredMap=false;state.connectionError=null;state.liveDataLoaded=false;state.lastStreamUpdateAt=0;state.seenEventIds=new Set();state.seenInitialized=false;stopStream();state.dashboard=makeEmptyDashboard();renderSettings();refreshData();startStream();resetPolling();$('#settingsMessage').textContent='Settings reset to defaults.';});
  // Header anchors navigate sections, not separate pages.
  $$('.nav-link').forEach(link=>link.addEventListener('click',()=>{$$('.nav-link').forEach(x=>x.classList.toggle('active',x===link));}));
}
function start(){
  bindEvents();updateClock();setInterval(updateClock,1000);
  renderAll();resetPolling();
  updateViewerCountry();
  const refreshCountryIfStale=()=>{
    if(!document.hidden && state.viewerCountry && state.countryStatus!=='loading' && Date.now()-state.countryUpdatedAt>=COUNTRY_CACHE_MS){
      updateViewerCountry();
    }
  };
  document.addEventListener('visibilitychange',refreshCountryIfStale);
  setInterval(refreshCountryIfStale,60 * 1000);
  if(state.settings.mode==='live'){state.dashboard=makeEmptyDashboard();state.liveDataLoaded=false;refreshData();startStream();}
  window.addEventListener('load',()=>{if(!state.map)renderMap();else state.map.invalidateSize();});
  window.addEventListener('resize',()=>state.map?.invalidateSize());
}
start();
