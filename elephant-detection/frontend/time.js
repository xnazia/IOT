/** Display timestamps in the viewer's device timezone, not the farm's timezone.
 * UTC/offset-aware ISO dates from the API remain authoritative.
 * Browser Intl automatically handles local daylight saving time transitions.
 */
export function localTimeZone(){
  return Intl.DateTimeFormat().resolvedOptions().timeZone || 'Local';
}

export function localTimeZoneAbbreviation(date=new Date()){
  const part=new Intl.DateTimeFormat('en-US',{timeZoneName:'short'}).formatToParts(date).find(p=>p.type==='timeZoneName');
  return part?.value || 'Local';
}

function parseDate(value){
  if(!value)return null;
  const date=value instanceof Date?value:new Date(value);
  return Number.isFinite(date.valueOf())?date:null;
}

export function formatLocalTime(value,seconds=false){
  const date=parseDate(value);
  return date?new Intl.DateTimeFormat('en-GB',{hour:'2-digit',minute:'2-digit',...(seconds?{second:'2-digit'}:{}),hourCycle:'h23'}).format(date):'—';
}

export function formatLocalDate(value){
  const date=parseDate(value);
  return date?new Intl.DateTimeFormat('en-GB',{day:'2-digit',month:'short',hour:'2-digit',minute:'2-digit',hourCycle:'h23'}).format(date):'No report';
}
