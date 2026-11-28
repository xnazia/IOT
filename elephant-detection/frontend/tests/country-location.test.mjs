import test from 'node:test';
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {
  COUNTRY_CACHE_MS, COUNTRY_CACHE_KEY,
  getCachedCountry, cacheCountry, getBrowserCoordinates,
  reverseLookupCountry, detectViewerCountry
} from '../country-location.js';

function fakeStorage(){
  const values=new Map();
  return {getItem:key=>values.get(key)??null,setItem:(key,value)=>values.set(key,value)};
}

const swissPosition = {coords:{latitude:47.05097,longitude:8.30923}};
const fakeGeolocation = {getCurrentPosition:(success)=>success(swissPosition)};

test('viewer-country lookup uses browser position and only transmits rounded coordinates',async()=>{
  let requested;
  const result=await detectViewerCountry(fakeGeolocation, async(url, options)=>{
    requested=new URL(url);
    assert.equal(options.referrerPolicy,'strict-origin-when-cross-origin');
    return {ok:true,json:async()=>({address:{country:'Switzerland'}})};
  });
  assert.equal(result,'Switzerland');
  assert.equal(requested.origin,'https://nominatim.openstreetmap.org');
  assert.equal(requested.searchParams.get('zoom'),'3');
  assert.equal(requested.searchParams.get('lat'),'47.05');
  assert.equal(requested.searchParams.get('lon'),'8.31');
  assert.ok(!requested.href.includes('47.05097'));
});

test('location permission denied returns a clear error without guessing country',async()=>{
  const denied={getCurrentPosition:(_success,failure)=>failure({code:1})};
  await assert.rejects(getBrowserCoordinates(denied),/permission denied/i);
  await assert.rejects(getBrowserCoordinates(undefined),/not supported/i);
});

test('reverse lookup rejects failed services or responses without a country',async()=>{
  await assert.rejects(reverseLookupCountry({latitude:47,longitude:8},async()=>({ok:false})),/unavailable/i);
  await assert.rejects(reverseLookupCountry({latitude:47,longitude:8},async()=>({ok:true,json:async()=>({address:{}})})),/could not be determined/i);
  await assert.rejects(reverseLookupCountry({latitude:91,longitude:8}),/Invalid coordinates/i);
});

test('country-only session cache expires and does not retain GPS coordinates',()=>{
  const storage=fakeStorage();
  const now=1770000000000;
  cacheCountry(storage,'Switzerland',now);
  assert.deepEqual(getCachedCountry(storage,now+2000),{country:'Switzerland',at:now});
  assert.equal(getCachedCountry(storage,now+COUNTRY_CACHE_MS+1),null);
  const payload=storage.getItem(COUNTRY_CACHE_KEY);
  assert.ok(!payload.includes('latitude')&&!payload.includes('longitude'));
});

test('site header country has refresh and does not unconditionally render Kenya',async()=>{
  const html=await readFile(new URL('../index.html',import.meta.url),'utf8');
  const js=await readFile(new URL('../app.js',import.meta.url),'utf8');
  assert.match(html,/id="siteCountry"/);
  assert.match(html,/id="retryCountry"/);
  assert.match(js,/detectViewerCountry\(navigator\.geolocation\)/);
  assert.match(js,/countryStatus === 'loading'/);
  assert.doesNotMatch(js,/site\.country\|\|'Kenya'/);
});
