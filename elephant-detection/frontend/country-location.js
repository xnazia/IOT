/**
 * Viewer-country detection for the ELEPHANTDETECTION header.
 * Browser geolocation requires permission and a secure origin (HTTPS or localhost).
 * A country-only reverse lookup uses coordinates rounded to ~1 km, reducing
 * precision disclosed to the external geocoder. GPS coordinates are not stored.
 */
export const COUNTRY_CACHE_KEY = 'ELEPHANTDETECTION-viewer-country-v1';
export const COUNTRY_CACHE_MS = 30 * 60 * 1000;

export function getCachedCountry(storage, now = Date.now()) {
  try {
    const data = JSON.parse(storage?.getItem(COUNTRY_CACHE_KEY) || 'null');
    if (typeof data?.country === 'string' && data.country.trim() &&
        Number.isFinite(data.at) && data.at <= now && now - data.at < COUNTRY_CACHE_MS) {
      return { country: data.country.trim(), at: data.at };
    }
  } catch { /* Storage can be blocked in privacy mode. */ }
  return null;
}

export function cacheCountry(storage, country, now = Date.now()) {
  try {
    storage?.setItem(COUNTRY_CACHE_KEY, JSON.stringify({ country, at: now }));
  } catch { /* Non-essential optimization. */ }
}

export function getBrowserCoordinates(geolocation, { timeout = 12000 } = {}) {
  return new Promise((resolve, reject) => {
    if (!geolocation?.getCurrentPosition) {
      reject(new Error('Browser location is not supported or not available over this connection.'));
      return;
    }
    geolocation.getCurrentPosition(
      (position) => resolve(position.coords),
      (error) => {
        const message = error?.code === 1
          ? 'Location permission denied. Allow location access in your browser settings and retry.'
          : error?.code === 2
            ? 'Your device could not determine its location.'
            : 'Location detection timed out. Try again.';
        reject(new Error(message));
      },
      { enableHighAccuracy: false, timeout, maximumAge: 5 * 60 * 1000 }
    );
  });
}

export async function reverseLookupCountry(coords, fetchImpl = fetch) {
  const lat = Number(coords?.latitude);
  const lon = Number(coords?.longitude);
  if (!Number.isFinite(lat) || !Number.isFinite(lon) || Math.abs(lat) > 90 || Math.abs(lon) > 180) {
    throw new Error('Invalid coordinates from your device.');
  }
  // Only rounded coordinates are transmitted to the public geocoder.
  const query = new URLSearchParams({
    format: 'jsonv2', addressdetails: '1', zoom: '3', layer: 'address',
    lat: lat.toFixed(2), lon: lon.toFixed(2), 'accept-language': 'en'
  });
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), 9000);
  try {
    const response = await fetchImpl(`https://nominatim.openstreetmap.org/reverse?${query}`, {
      headers: { Accept: 'application/json' }, signal: controller.signal,
      referrerPolicy: 'strict-origin-when-cross-origin'
    });
    if (!response.ok) throw new Error('Country lookup service is unavailable.');
    const data = await response.json();
    const country = data?.address?.country;
    if (typeof country !== 'string' || !country.trim()) {
      throw new Error('Country could not be determined for this location.');
    }
    return country.trim();
  } catch (error) {
    if (error.name === 'AbortError') throw new Error('Country lookup timed out.');
    throw error;
  } finally {
    clearTimeout(timer);
  }
}

export async function detectViewerCountry(geolocation, fetchImpl = fetch) {
  const coords = await getBrowserCoordinates(geolocation);
  return reverseLookupCountry(coords, fetchImpl);
}
