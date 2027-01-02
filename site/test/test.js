// node site/test/test.js [BIP 340's test-vectors.csv] [--live]
'use strict';
const assert = require('node:assert'), fs = require('node:fs');
const { verify, entryIsSigned } = require('../schnorr.js').SiltaSign;
const { read, List, roomName, isEntry, request, KEPT } = require('../games.js').SiltaGames;
const { choose } = require('../language.js').SiltaLanguage;
const NOW = 1800000000, id = n => n.toString(16).padStart(64, '0');
const entry = (host, tags, at = NOW - 10, more = {}) => ({ id: id(1), pubkey: id(host), sig: '0'.repeat(128), kind: 31360,
	created_at: at, content: '', tags: Object.entries({ d: '4D5307E6', title: 'Halo 3', lobby: '1', players: '2', status: 'hosting', ...tags }), ...more });
const view = (entries, now = NOW, tests) => {
	const list = new List();
	for (const e of entries) { const r = read(e, now); if (r) list.add(r); }
	return list.view(now, tests);
};
const FOLDERS = ['fi', 'nb', 'pt', 'pt-br', 'sr', 'zh-hans', 'zh-hant'];
const checks = {
	'the browser\'s language': () => {
		const to = (...wanted) => choose(null, wanted, FOLDERS);
		assert.equal(to('fi-FI', 'en'), 'fi');
		assert.equal(to('en-US', 'fi'), null);
		assert.equal(to('lv', 'fi'), 'fi');
		assert.equal(to('lv'), null);
		assert.equal(to(), null);
		assert.deepEqual([to('pt-BR'), to('pt-PT'), to('pt')], ['pt-br', 'pt', 'pt']);
		assert.deepEqual([to('no'), to('nn-NO'), to('nb')], ['nb', 'nb', 'nb']);
		assert.deepEqual([to('zh'), to('zh-CN'), to('zh-TW'), to('zh-Hant-HK'), to('zh-Hans-HK')], ['zh-hans', 'zh-hans', 'zh-hant', 'zh-hant', 'zh-hans']);
		assert.equal(to('sr-Latn-RS'), 'sr');
	},
	'a language picked before the browser\'s': () => {
		assert.equal(choose('fi', ['pt'], FOLDERS), 'fi');
		assert.equal(choose('en', ['fi'], FOLDERS), null);
		assert.equal(choose('gone', ['fi'], FOLDERS), null);
	},
	'one host': () => {
		const v = view([entry(1, { code: 'KRTWM', name: 'Friday' })]);
		assert.deepEqual(v.live[0].lobbies, [{ code: 'KRTWM', label: 'Friday', lobby: 1, players: 2 }]);
		assert.equal(v.past.length, 0);
	},
	'two lobbies of one game, fullest first': () => {
		const v = view([entry(1, { code: 'KRTWM' }), entry(2, { code: 'ABCDE', players: '5' })]);
		assert.equal(v.live.length, 1);
		assert.equal(v.live[0].players, 7);
		assert.equal(v.live[0].lobbies[0].code, 'ABCDE');
	},
	'two hosts of one shared lobby count once': () => assert.equal(view([entry(1, { players: '3' }), entry(2, {})]).live[0].players, 3),
	'the newest entry of a host wins, in any order': () => {
		const open = entry(1, {}, NOW - 60), ended = entry(1, { status: 'ended' }, NOW - 20);
		for (const all of [[open, ended], [ended, open]]) assert.equal(view(all).live.length, 0);
	},
	'fresh for 330 seconds, kept for three days': () => {
		assert.equal(view([entry(1, {}, NOW - 330)]).live.length, 1);
		assert.equal(view([entry(1, {}, NOW - 331)]).past.length, 1);
		assert.equal(view([entry(1, {}, NOW - KEPT - 1)]).past.length, 0);
		assert.equal(read(entry(1, {}, NOW + 121), NOW), null);
	},
	'test titles are hidden unless asked for': () => {
		const e = [entry(1, { d: 'F0000001' })];
		assert.equal(view(e).live.length, 0);
		assert.equal(view(e, NOW, true).live.length, 1);
	},
	'hostile text is cleaned': () => {
		const r = read(entry(1, { code: 'KRTWM', name: '\u202Eevil\u0000\n  x' + 'y'.repeat(100), title: 'a' + '\u0301'.repeat(50) }), NOW);
		assert.ok(r.label.startsWith('evil') && r.label.length === 32 && !/[\u202E\0\n]/.test(r.label));
		assert.equal(r.name.length, 3);
	},
	'claims are bounded': () => {
		assert.equal(read(entry(1, { players: '9999' }), NOW).players, 64);
		assert.equal(read(entry(1, { players: '-3' }), NOW).players, 1);
		assert.equal(read(entry(1, { lobby: '77' }), NOW).lobby, 1);
		assert.equal(read(entry(1, { code: 'IOIOI', name: 'x' }), NOW).label, '');
	},
	'titles are eight hex digits, as they end up in addresses': () => {
		for (const d of ['../../x', '4D5307E', '4D5307E6/', '00000000', '']) assert.equal(read(entry(1, { d }), NOW), null);
	},
	'misshapen entries are refused': () => {
		for (const more of [{ id: 'x' }, { pubkey: 5 }, { sig: 'Z'.repeat(128) }, { kind: 1 }, { created_at: '5' }, { tags: 'x' },
			{ tags: [['d', 5]] }, { tags: [null] }, { tags: Array(33).fill(['a']) }, { content: null }])
			assert.equal(isEntry(entry(1, {}, NOW, more)), false);
		for (const e of [null, 5, 'x', [], {}]) assert.equal(isEntry(e), false);
		assert.equal(read(entry(1, {}, NOW, { tags: [['__proto__', 'x'], ['d']] }), NOW), null);
	},
	'a flood keeps the newest': () => {
		const v = new List();
		for (let i = 1; i <= 2000; i++) v.add(read(entry(i, {}, NOW - 2100 + i), NOW));
		assert.equal(v.records.size, 500);
		assert.ok(Math.min(...[...v.records.values()].map(r => r.at)) === NOW - 599);
	},
	'room names': () => {
		assert.equal(roomName('4D5307E6', { code: 'KRTWM', lobby: 1 }), 'Silta360 lobby 4D5307E6 KRTWM');
		assert.equal(roomName('4D5307E6', { code: '', lobby: 2 }), 'Silta360 lobby 4D5307E6 2');
		assert.equal(roomName('4D5307E6', { code: '', lobby: 1 }), 'Silta360 lobby 4D5307E6');
	},
};
(async () => {
	for (const [name, check] of Object.entries(checks)) { check(); console.log('ok  ' + name); }
	const file = process.argv.slice(2).find(a => !a.startsWith('--'));
	if (file) {
		let n = 0;
		for (const line of fs.readFileSync(file, 'utf8').trim().split(/\r?\n/).slice(1)) {
			const [index, , key, , message, signature, result] = line.toLowerCase().split(',');
			assert.equal(await verify(message, key, signature), result === 'true', 'vector ' + index);
			n++;
		}
		console.log('ok  ' + n + ' BIP 340 vectors');
	}
	if (process.argv.includes('--live')) for (const url of ['wss://nos.lol', 'wss://relay.nostr.net', 'wss://relay.snort.social', 'wss://relay.ditto.pub', 'wss://nostr.mom']) {
		const all = await new Promise((done, fail) => {
			const w = new WebSocket(url), got = [];
			setTimeout(() => fail(new Error(url + ' timed out')), 12000).unref();
			w.onopen = () => w.send(request(Math.floor(Date.now() / 1000)));
			w.onerror = () => fail(new Error(url));
			w.onmessage = m => { const d = JSON.parse(m.data); if (d[0] === 'EVENT') got.push(d[2]); if (d[0] === 'EOSE') { w.close(); done(got); } };
		});
		const started = performance.now();
		let good = 0, caught = 0;
		for (const e of all) {
			assert.ok(isEntry(e));
			good += await entryIsSigned(e);
			caught += !await entryIsSigned({ ...e, tags: [...e.tags, ['players', '9']] });
			caught += !await entryIsSigned({ ...e, sig: e.sig.slice(0, -1) + (e.sig.endsWith('0') ? '1' : '0') });
		}
		assert.equal(good, all.length);
		assert.equal(caught, all.length * 2);
		console.log(`ok  ${url}: ${good} real entries signed, ${caught} changed ones caught, ${((performance.now() - started) / all.length / 3).toFixed(1)} ms each`);
	}
})().catch(e => { console.error(e); process.exit(1); });
