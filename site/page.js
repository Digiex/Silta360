// Asks the public relays who is hosting and shows it. There is no server behind this page.
'use strict';
(() => {
// The built-in list of src/relay.c. A console uses three at a time and the rest as spares; this page reads them all.
const RELAYS = ['wss://nos.lol', 'wss://relay.nostr.net', 'wss://relay.snort.social', 'wss://relay.ditto.pub',
	'wss://nostr.mom'];
const ART = 'https://xenia-manager.github.io/x360db/titles/';
// Original Xbox games' covers, from xdb (github.com/xemu-project/xdb).
const ORIGINAL_ART = 'https://raw.githubusercontent.com/xemu-project/xdb/main/titles/';
const CARDS = 24, EARLIER = 12, SLITS = 12;
const { List, read, isEntry, roomName, request } = SiltaGames;
const query = new URLSearchParams(location.search), tests = query.has('tests');
const $ = id => document.getElementById(id), body = document.body;
const make = (tag, name, text) => { const x = document.createElement(tag); if (name) x.className = name; if (text) x.textContent = text; return x; };
const now = () => Math.floor(Date.now() / 1000);
// The page's texts, in its language, with their {0} and {1} filled in; and a count's, in the form the count takes.
const words = JSON.parse($('words').textContent), forms = new Intl.PluralRules(document.documentElement.lang);
const text = (key, ...values) => words[key].replace(/\{(\d)\}/g, (all, i) => values[i]);
const count = (key, n) => text(Object.hasOwn(words, key + '.' + forms.select(n)) ? key + '.' + forms.select(n) : key + '.other', n);
const sentences = (...all) => all.reduce((before, next) => before + (before.endsWith('\u3002') ? '' : ' ') + next);
const players = n => count('players', n);
const list = new List();

// --- The relays ---

const seen = new Set(), waiting = [];
let working = false;
// Checking signatures takes time, so the page gets a turn after every 12 ms of it. Not after every entry: a page
// in the background waits up to a second for each turn.
async function work() {
	if (working) return;
	working = true;
	let since = performance.now();
	for (let item; (item = waiting.shift());) {
		if (item.done) { item.done(); continue; }
		try {
			const record = read(item.entry, now());
			if (record && list.isNews(record) && await SiltaSign.entryIsSigned(item.entry)) {
				list.add(record);
				soon();
			}
		} catch (e) { console.warn('An entry could not be checked', e); }
		if (performance.now() - since > 12) {
			await new Promise(next => setTimeout(next));
			since = performance.now();
		}
	}
	working = false;
}
class Relay {
	up = false; answered = false; failed = false; wait = 2000;
	constructor(url) { this.url = url; }
	open() {
		clearTimeout(this.timer);
		if (this.socket) return;
		const socket = this.socket = new WebSocket(this.url);
		// Ten seconds to connect and hand over the list.
		const slow = setTimeout(() => socket.close(), 10000);
		socket.onopen = () => { this.up = true; this.wait = 2000; socket.send(request(now())); soon(); };
		socket.onmessage = m => {
			if (typeof m.data !== 'string' || m.data.length > 20000) return;
			let message;
			try { message = JSON.parse(m.data); } catch { return; }
			if (!Array.isArray(message)) return;
			if (message[0] === 'EVENT' && isEntry(message[2]) && waiting.length < 1000) {
				// The same entry comes from every relay. The signature tells a changed one from the real one.
				const key = message[2].id + message[2].sig;
				if (seen.has(key)) return;
				if (seen.size > 5000) seen.clear();
				seen.add(key);
				waiting.push({ entry: message[2] });
				work();
			} else if (message[0] === 'EOSE') {
				waiting.push({ done: () => { this.answered = true; soon(); } });
				clearTimeout(slow);
				work();
			} else if (message[0] === 'CLOSED') socket.close();
		};
		socket.onclose = () => {
			clearTimeout(slow);
			if (this.socket !== socket) return;
			this.socket = null; this.up = false; this.failed = true;
			this.timer = setTimeout(() => this.open(), this.wait);
			this.wait = Math.min(this.wait * 2, 60000);
			soon();
		};
	}
	close() {
		clearTimeout(this.timer);
		const socket = this.socket;
		this.socket = null; this.up = false;
		if (socket) socket.close();
	}
	again() { this.wait = 2000; this.failed = false; if (!this.up) { this.close(); this.open(); } }
}
const relays = RELAYS.map(url => new Relay(url));
// A page left in the background lets the relays go after five minutes and asks again when it is looked at.
let rest;
document.addEventListener('visibilitychange', () => {
	clearTimeout(rest);
	if (document.hidden) rest = setTimeout(() => relays.forEach(r => r.close()), 300000);
	else { relays.forEach(r => { if (!r.up) r.again(); }); soon(); }
});

// --- Names and pictures from x360db ---

const names = new Map();
// The game's real name. What the host called it is used only where neither list knows the game: x360db, and for
// an original Xbox game xdb, whose info.json has it as "name".
function nameOf(game) {
	if (!names.has(game.title)) {
		names.set(game.title, '');
		const read = (address, pick) => fetch(address).then(r => r.ok ? r.json() : null).then(info => {
			const name = info && pick(info);
			return typeof name === 'string' && name.trim() ? SiltaGames.clean(name, 80) : '';
		}).catch(() => '');
		const original = originalArt(game.title, 'info.json');
		read(ART + game.title + '/info.json', info => info.title && info.title.full)
			.then(name => name || (original ? read(original, info => info.name) : ''))
			.then(name => { if (name) { names.set(game.title, name); soon(); } });
	}
	return names.get(game.title) || game.name || text('game', game.title);
}
// An original Xbox game's title id has a game number below 2000, where Xbox 360 games' start. xdb's folders are
// the id's two publisher letters, then that number in decimal: 58580002 is XX/002.
// xdb's file for an original Xbox game: its cover (cover_front.jpg, cover_front_thumbnail.jpg) or the picture the
// game itself carries for the console's lists (xtimage.png). '' for an Xbox 360 game.
function originalArt(title, file) {
	if (!/^[0-9A-F]{8}$/.test(title)) return '';
	const letters = String.fromCharCode(parseInt(title.slice(0, 2), 16), parseInt(title.slice(2, 4), 16)), number = parseInt(title.slice(4), 16);
	return /^[A-Z0-9]{2}$/.test(letters) && number < 2000 ? ORIGINAL_ART + letters + '/' + String(number).padStart(3, '0') + '/' + file : '';
}
const originalCover = title => originalArt(title, 'cover_front_thumbnail.jpg');
// One address after another, until a picture loads.
function tryEach(picture, addresses) {
	const next = () => { const address = addresses.shift(); if (address) picture.src = address; else picture.onerror = null; };
	picture.onerror = next;
	next();
}
// The ship stays until the picture is there, and for good if there is none.
function art(host, title, file, name) {
	const picture = make('img', name);
	picture.alt = '';
	picture.referrerPolicy = 'no-referrer';
	picture.onload = () => host.classList.add(name + '-ok');
	// x360db has the original Xbox games that were sold again for the Xbox 360; xdb has the others: their covers,
	// and for an icon the game's own picture, or the cover where xdb lacks that.
	const others = file === 'boxart.jpg' ? [originalCover(title)] : file === 'icon.png' ? [originalArt(title, 'xtimage.png'), originalCover(title)] : [];
	tryEach(picture, [ART + title + '/artwork/' + file].concat(others.filter(Boolean)));
	return picture;
}
const ship = (title, lit) => $((lit ? 'lit' : 'dim') + parseInt(title.slice(-4), 16) % 3).content.cloneNode(true);

// --- The page ---

function ago(at) {
	const minutes = Math.floor((now() - at) / 60);
	return minutes < 1 ? text('now') : minutes < 60 ? text('minutes', minutes) : minutes < 24 * 60 ? text('hours', Math.floor(minutes / 60))
		: minutes < 48 * 60 ? text('yesterday') : count('days', Math.floor(minutes / (24 * 60)));
}
const set = (x, shown) => { if (x.textContent !== shown) x.textContent = shown; };
const many = game => game.lobbies.length > 1 ? text('who', players(game.players), count('inLobbies', game.lobbies.length)) : players(game.players);
const lobbyName = l => l.code ? l.label : l.lobby > 1 ? text('sharedNumber', l.lobby) : text('shared');

function newCard(game) {
	const li = make('li'), card = make('button', 'card'), inside = make('span', 'in');
	li.append(card);
	card.append(inside);
	inside.append(art(li, game.title, 'background.jpg', 'bg'), art(li, game.title, 'boxart.jpg', 'cv'), ship(game.title, true),
		make('span', 'nm'), make('span', 'who'), make('span', 'slits'), make('span', 'seen'));
	card.onclick = () => openGame(game.title);
	return li;
}
function fillCard(li, game) {
	const part = name => li.querySelector('.' + name), key = JSON.stringify(game.lobbies);
	set(part('nm'), nameOf(game));
	set(part('who'), many(game));
	set(part('seen'), text('seen', ago(game.at)));
	if (li.dataset.key === key) return;
	const before = {}, slits = part('slits');
	const known = li.dataset.key !== undefined;
	slits.querySelectorAll('.lob').forEach(x => before[x.dataset.lobby] = +x.dataset.players);
	li.dataset.key = key;
	slits.textContent = '';
	let more = false;
	for (const l of game.lobbies.slice(0, 4)) {
		const id = l.code || String(l.lobby), title = make('span', 'lb'), row = make('span', 'lob');
		title.append(make('span', '', lobbyName(l)), ' ', make('b', '', l.code));
		row.dataset.lobby = id;
		row.dataset.players = l.players;
		row.setAttribute('aria-hidden', 'true');
		for (let i = 0; i < SLITS; i++) {
			const slit = make('i', i < l.players ? 'l' : '');
			slit.style.setProperty('--i', i);
			if (known && i < l.players && i >= (before[id] || 0)) { slit.classList.add('new'); more = true; }
			row.append(slit);
		}
		slits.append(title, row);
	}
	if (game.lobbies.length > 4) slits.append(make('span', 'lb', text('more', game.lobbies.length - 4)));
	li.classList.remove('hit');
	if (more) { void li.offsetWidth; li.classList.add('hit'); }
}
function newRow(game) {
	const li = make('li'), row = make('button');
	li.append(row);
	row.append(art(li, game.title, 'icon.png', 'ic'), ship(game.title, false), make('span', 'nm'), make('span', 'seen'));
	row.onclick = () => openGame(game.title);
	return li;
}
function fillRow(li, game) {
	set(li.querySelector('.nm'), nameOf(game));
	set(li.querySelector('.seen'), ago(game.at));
}
// Items keep their elements, so focus, pictures and animations stay when the list changes.
function sync(ul, games, create, fill) {
	const old = new Map([...ul.children].map(li => [li.dataset.title, li]));
	games.forEach((game, i) => {
		let li = old.get(game.title);
		old.delete(game.title);
		if (!li) { li = create(game); li.dataset.title = game.title; }
		if (ul.children[i] !== li) ul.insertBefore(li, ul.children[i] || null);
		li.classList.toggle('big', ul.id === 'live' && i === 0);
		fill(li, game);
	});
	old.forEach(li => li.remove());
}

let first = 0, lost = 0, shown = { live: [], past: [] };
function render() {
	const up = relays.filter(r => r.up).length, answered = relays.filter(r => r.answered).length;
	set($('relays'), text('relays', up, RELAYS.length));
	shown = list.view(now(), tests);
	const { live, past } = shown, total = live.reduce((sum, g) => sum + g.players, 0);
	if (answered && !first) first = Date.now();
	lost = up ? 0 : lost || Date.now();
	// The first relay's answer is shown a moment later, so that the others can add to it. An old list is not
	// shown for long once every relay is gone.
	const settled = answered === RELAYS.length || (first && Date.now() - first > 1200) || (first && live.length);
	const offline = !up && (first ? Date.now() - lost > 30000 : relays.every(r => r.failed));
	body.dataset.state = offline ? 'offline' : !settled ? 'loading' : live.length ? 'live' : 'quiet';
	if (first && !settled) setTimeout(soon, 1300);
	set($('count'), text('count', players(total), count('inGames', live.length)));
	set($('last'), past.length ? text('last', nameOf(past[0]), ago(past[0].at)) : text('none'));
	sync($('live'), live.slice(0, CARDS), newCard, fillCard);
	sync($('past'), past.slice(0, EARLIER), newRow, fillRow);
	set($('more'), live.length > CARDS ? count('moreGames', live.length - CARDS) : '');
	$('earlier').hidden = !past.length;
	if ($('game').open) fillGame();
}
let planned = 0;
const soon = () => { if (!planned) planned = setTimeout(() => { planned = 0; render(); }, 60); };

// --- How to join one game ---

const box = $('game');
let chosen = { title: '', key: '' };
function openGame(title) {
	chosen = { title, key: null };
	box.classList.remove('dbg-ok', 'dcv');
	$('lobbies').textContent = '';
	$('lobbies').dataset.key = '';
	const old = $('scenery'), picture = make('img');
	picture.id = 'scenery';
	picture.alt = '';
	picture.referrerPolicy = 'no-referrer';
	// xdb has no wide pictures: an original Xbox game shows its cover there, whole.
	const cover = originalArt(title, 'cover_front.jpg');
	picture.onload = () => { box.classList.add('dbg-ok'); box.classList.toggle('dcv', picture.src === cover); };
	tryEach(picture, [ART + title + '/artwork/background.jpg', cover].filter(Boolean));
	old.replaceWith(picture);
	fillGame();
	box.showModal();
}
const keyOf = l => l.code || String(l.lobby);
function fillGame() {
	const game = shown.live.concat(shown.past).find(g => g.title === chosen.title);
	if (!game) return;
	const lobbies = game.lobbies;
	if (chosen.key === null) chosen.key = lobbies.length ? keyOf(lobbies[0]) : '';
	const lobby = lobbies.find(l => keyOf(l) === chosen.key), closed = chosen.key && !lobby;
	set($('name'), nameOf(game));
	set($('who'), lobbies.length ? many(game) : text('lastHosted', ago(game.at)));
	const key = JSON.stringify(lobbies), group = $('lobbies');
	if (group.dataset.key !== key) {
		const focused = document.activeElement && document.activeElement.dataset.lobby;
		group.dataset.key = key;
		group.textContent = '';
		if (lobbies.length > 1 || (lobbies[0] && lobbies[0].code)) for (const l of lobbies) {
			const button = make('button');
			button.type = 'button';
			button.dataset.lobby = keyOf(l);
			button.append(lobbyName(l) + ' ', make('b', '', l.code), make('small', '', players(l.players)));
			button.onclick = () => { chosen.key = keyOf(l); fillGame(); };
			group.append(button);
			if (focused === keyOf(l)) button.focus();
		}
	}
	for (const button of group.children) button.setAttribute('aria-pressed', String(button.dataset.lobby === chosen.key));
	set($('xbox'), closed ? text('closed') : sentences(text('start'), !lobby ? text('wait')
		: lobbies.length > 1 && lobby.code ? text('pick', lobby.code) : lobby.code ? text('joins', lobby.code) : text('rest')));
	const room = closed ? '' : roomName(game.title, lobby);
	// xenia-edge runs Xbox 360 games only.
	$('xenia').hidden = !!closed || !!originalCover(game.title);
	if ($('room').textContent !== room) { $('room').textContent = room; set($('copy').firstChild, text('copy')); }
}
$('close').onclick = () => box.close();
box.onclick = e => { if (e.target === box) box.close(); };
$('copy').onclick = async () => {
	let done = true;
	try { await navigator.clipboard.writeText($('room').textContent); } catch { done = false; getSelection().selectAllChildren($('room')); }
	set($('copy').firstChild, text(done ? 'copied' : 'press'));
};
$('retry').onclick = () => { lost = Date.now(); relays.forEach(r => r.again()); render(); };

// --- Motion: follows the system until the visitor chooses ---

const less = matchMedia('(prefers-reduced-motion: reduce)');
let choice = null;
try { choice = localStorage.getItem('motion'); } catch {}
const motion = () => {
	const on = choice ? choice === 'on' : !less.matches;
	body.classList.toggle('still', !on);
	set($('motion'), text(on ? 'motionOff' : 'motionOn'));
};
less.onchange = motion;
$('motion').onclick = () => {
	choice = body.classList.contains('still') ? 'on' : 'off';
	try { localStorage.setItem('motion', choice); } catch {}
	motion();
};
motion();

relays.forEach(r => r.open());
render();
setInterval(render, 15000);
})();
