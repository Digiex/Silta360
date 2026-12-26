// Checks a Nostr entry's id and signature (BIP 340 over secp256k1), so a relay can't make entries up or change them.
// Only public data is handled here, so nothing needs to run in constant time.
'use strict';
(root => {
const P = 2n ** 256n - 2n ** 32n - 977n;
const N = 0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEBAAEDCE6AF48A03BBFD25E8CD0364141n;
const G = [0x79BE667EF9DCBBAC55A06295CE870B07029BFCDB2DCE28D959F2815B16F81798n,
	0x483ADA7726A3C4655DA4FBFC0E1108A8FD17B448A68554199C47D08FFB10D4B8n];
const mod = a => { const r = a % P; return r < 0n ? r + P : r; };
const power = (base, exponent) => {
	let result = 1n;
	for (base = mod(base); exponent; exponent >>= 1n) {
		if (exponent & 1n) result = result * base % P;
		base = base * base % P;
	}
	return result;
};

// Points as [X, Y, Z], standing for (X / Z^2, Y / Z^3); null is the point at infinity.
function double(p) {
	if (!p || !p[1]) return null;
	const [x, y, z] = p, yy = y * y % P, s = 4n * x * yy % P, m = 3n * x * x % P, x3 = mod(m * m - 2n * s);
	return [x3, mod(m * (s - x3) - 8n * yy * yy), 2n * y * z % P];
}
function add(p, q) {
	if (!p) return q;
	if (!q) return p;
	const zz1 = p[2] * p[2] % P, zz2 = q[2] * q[2] % P;
	const u1 = p[0] * zz2 % P, u2 = q[0] * zz1 % P;
	const s1 = p[1] * zz2 % P * q[2] % P, s2 = q[1] * zz1 % P * p[2] % P;
	if (u1 === u2) return s1 === s2 ? double(p) : null;
	const h = mod(u2 - u1), r = mod(s2 - s1), hh = h * h % P, hhh = hh * h % P, v = u1 * hh % P;
	const x3 = mod(r * r - hhh - 2n * v);
	return [x3, mod(r * (v - x3) - s1 * hhh), h * p[2] % P * q[2] % P];
}
// The point with this x and an even y.
function lift(x) {
	if (x >= P) return null;
	const c = (x * x % P * x + 7n) % P, y = power(c, (P + 1n) / 4n);
	return y * y % P !== c ? null : [x, y & 1n ? P - y : y, 1n];
}

const bytes = hex => Uint8Array.from(hex.match(/../g) || [], b => parseInt(b, 16));
const hex = buffer => Array.from(new Uint8Array(buffer), b => b.toString(16).padStart(2, '0')).join('');
const sha256 = async data => hex(await crypto.subtle.digest('SHA-256', data));
let tag;

// All three as lower-case hex: 32 bytes, 32 bytes, 64 bytes.
async function verify(message, key, signature) {
	const p = lift(BigInt('0x' + key)), r = BigInt('0x' + signature.slice(0, 64)), s = BigInt('0x' + signature.slice(64));
	if (!p || r >= P || s >= N) return false;
	tag = tag || await sha256(new TextEncoder().encode('BIP0340/challenge'));
	const e = (N - BigInt('0x' + await sha256(bytes(tag + tag + signature.slice(0, 64) + key + message))) % N) % N;
	// s * G - e * P, both in one pass.
	const g = [G[0], G[1], 1n], both = add(g, p);
	let sum = null;
	for (let bit = 255n; bit >= 0n; bit--) {
		sum = double(sum);
		const a = s >> bit & 1n, b = e >> bit & 1n;
		if (a || b) sum = add(sum, a && b ? both : a ? g : p);
	}
	if (!sum) return false;
	const inverse = power(sum[2], P - 2n), square = inverse * inverse % P;
	return sum[0] * square % P === r && !(sum[1] * square % P * inverse % P & 1n);
}

// Whether the entry is what its publisher signed.
async function entryIsSigned(entry) {
	const text = JSON.stringify([0, entry.pubkey, entry.created_at, entry.kind, entry.tags, entry.content]);
	return await sha256(new TextEncoder().encode(text)) === entry.id && verify(entry.id, entry.pubkey, entry.sig);
}

root.SiltaSign = { verify, entryIsSigned };
})(typeof module === 'object' ? module.exports : window);
