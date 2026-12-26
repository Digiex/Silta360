// The public list of hosted games, by the same rules as the console's (src/directory.c). Anyone can publish an
// entry, so every field is a claim: it is bounded and cleaned here, and shown as plain text.
'use strict';
(root => {
const KIND = 31360, FRESH = 330, KEPT = 3 * 24 * 3600, AHEAD = 120, LOBBY_PLAYERS = 64, RECORDS = 500;
const CODE = /^[A-HJ-NP-Z]{5}$/;

// No control characters, nothing that turns the direction of the text around it, and not too long.
function clean(text, most) {
	const plain = text.toWellFormed ? text.toWellFormed() : text;
	return Array.from(plain.replace(/[\p{Cc}\p{Cf}\p{Zl}\p{Zp}\p{Co}\p{Cn}\p{Cs}]/gu, '')
		.replace(/(\p{M}{2})\p{M}+/gu, '$1').replace(/\s+/g, ' ').trim()).slice(0, most).join('');
}
const count = text => { const digits = /^\d{1,4}/.exec(text); return digits ? +digits[0] : 0; };

// Whether it has the shape of an entry at all; what is in it is not looked at.
const isEntry = e => !!e && typeof e === 'object' && e.kind === KIND && Number.isSafeInteger(e.created_at) &&
	/^[0-9a-f]{64}$/.test(e.id) && /^[0-9a-f]{64}$/.test(e.pubkey) && /^[0-9a-f]{128}$/.test(e.sig) &&
	typeof e.content === 'string' && e.content.length <= 2000 && Array.isArray(e.tags) && e.tags.length <= 32 &&
	e.tags.every(t => Array.isArray(t) && t.length <= 8 && t.every(v => typeof v === 'string' && v.length <= 1000));

// One host's word about one game, or null.
function read(e, now) {
	if (!isEntry(e) || e.created_at > now + AHEAD || e.created_at < now - KEPT) return null;
	const tag = {};
	for (const [name, value] of e.tags) if (value !== undefined && !Object.hasOwn(tag, name)) tag[name] = value;
	if (!/^[0-9a-f]{8}$/i.test(tag.d || '') || /^0+$/.test(tag.d)) return null;
	const code = CODE.test(tag.code || '') ? tag.code : '', lobby = count(tag.lobby || '1');
	return { host: e.pubkey, title: tag.d.toUpperCase(), at: e.created_at, name: clean(tag.title || '', 40), code,
		label: code ? clean(tag.name || '', 32) : '', lobby: lobby >= 1 && lobby <= 8 ? lobby : 1,
		players: Math.min(Math.max(count(tag.players || '1'), 1), LOBBY_PLAYERS), hosting: tag.status === 'hosting' };
}

class List {
	records = new Map();
	// Whether the record is news: a relay may hand over an older entry after a newer one.
	isNews(r) {
		const known = this.records.get(r.host + r.title);
		return !known || known.at < r.at;
	}
	add(r) {
		if (!this.isNews(r)) return false;
		this.records.set(r.host + r.title, r);
		if (this.records.size > RECORDS) {
			let oldest;
			for (const [key, x] of this.records) if (!oldest || x.at < oldest[1].at) oldest = [key, x];
			this.records.delete(oldest[0]);
		}
		return true;
	}
	// The games with a host there now, the fullest first, and the ones hosted before that, the latest first.
	view(now, tests = false) {
		const games = new Map();
		for (const r of [...this.records.values()].sort((a, b) => b.at - a.at)) {
			if (r.at < now - KEPT || (r.title.startsWith('F0') && !tests)) continue;
			let game = games.get(r.title);
			if (!game) games.set(r.title, game = { title: r.title, name: '', at: r.at, players: 0, lobbies: new Map() });
			game.name = game.name || r.name;
			if (!r.hosting || now - r.at > FRESH) continue;
			const key = r.code || r.lobby, lobby = game.lobbies.get(key);
			if (lobby) lobby.players = Math.max(lobby.players, r.players);
			else game.lobbies.set(key, { code: r.code, label: r.label, lobby: r.lobby, players: r.players });
		}
		const all = [...games.values()];
		for (const game of all) {
			game.lobbies = [...game.lobbies.values()].sort((a, b) => b.players - a.players || (a.code < b.code ? -1 : 1));
			game.players = game.lobbies.reduce((sum, l) => sum + l.players, 0);
		}
		return { live: all.filter(g => g.lobbies.length).sort((a, b) => b.players - a.players || b.at - a.at),
			past: all.filter(g => !g.lobbies.length) };
	}
}

// The lobby's name as a room, for xenia-edge.
const roomName = (title, lobby) => 'Silta360 lobby ' + title +
	(lobby && lobby.code ? ' ' + lobby.code : lobby && lobby.lobby > 1 ? ' ' + lobby.lobby : '');

const request = now => JSON.stringify(['REQ', 'games', { kinds: [KIND], since: now - KEPT, limit: 200 }]);

root.SiltaGames = { KIND, KEPT, clean, isEntry, read, List, roomName, request };
})(typeof module === 'object' ? module.exports : window);
