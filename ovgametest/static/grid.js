// Wereldstelsel: x = RDx - 161420 (oost), z = 383770 - RDy (zuid), y = NAP. Tegelraster van PDOK in dat stelsel.
export const OXG = -285401.92 - 161420, OZG = 383770 - 903401.92, S0 = 3440.64 * 256;
export const size = z => S0 / 2 ** z;
export const col = (z, x) => Math.floor((x - OXG) / size(z));
export const row = (z, zz) => Math.floor((zz - OZG) / size(z));
export const x0 = (z, c) => OXG + c * size(z);
export const z0 = (z, r) => OZG + r * size(z);
export const rdx = x => x + 161420, rdy = z => 383770 - z;
export const photoUrl = (z, c, r) =>
  `https://service.pdok.nl/hwh/luchtfotorgb/wmts/v1_0/Actueel_orthoHR/EPSG:28992/${String(z).padStart(2, '0')}/${c}/${r}.jpeg`;
export const bgtUrl = (c, r) => `https://api.pdok.nl/kadaster/bgt/ogc/v1/tiles/NetherlandsRDNewQuad/12/${r}/${c}?f=mvt`;
export const hash = n => { let h = Math.imul(n ^ 0x9e3779b9, 0x85ebca6b); h ^= h >>> 13; h = Math.imul(h, 0xc2b2ae35); return ((h ^ h >>> 16) >>> 0) / 4294967296; };
