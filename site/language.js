// The English page sends a visitor on to the page in their browser's language, or in the one they picked in the menu.
// Read before the page is shown, so that it doesn't show twice.
'use strict';
const SiltaLanguage = (() => {
// The folder to go to, out of |folders|, or null to stay on the English page. |wanted| is the browser's list, first
// choice first; English in it before any language there is a page in means English.
const choose = (picked, wanted, folders) => {
	if (picked) return folders.includes(picked) ? picked : null;
	for (const tag of wanted) {
		const t = tag.toLowerCase().replaceAll('_', '-'), main = t.split('-')[0];
		if (main === 'en') return null;
		// Chinese by its script or country; Norwegian of any kind is our one; a country's own page before its language's.
		const codes = main === 'zh' ? [/hant|-(tw|hk|mo)\b/.test(t) && !/hans/.test(t) ? 'zh-hant' : 'zh-hans']
			: main === 'no' || main === 'nn' ? ['nb'] : [t, main];
		const code = codes.find(c => folders.includes(c));
		if (code) return code;
	}
	return null;
};
return { choose };
})();
if (typeof module !== 'undefined') module.exports = { SiltaLanguage };
else (() => {
	const KEY = 'silta360-language', folder = url => new URL(url).pathname.split('/').slice(-2)[0];
	// A pick is kept as the link is followed, English too: without that there would be no way back to it.
	const keep = e => {
		const link = e.target.closest && e.target.closest('details a[hreflang]');
		if (link) try { localStorage.setItem(KEY, link.hreflang === 'en' ? 'en' : folder(link.href)); } catch {}
	};
	addEventListener('click', keep);
	addEventListener('auxclick', keep);
	if (document.documentElement.lang !== 'en' || /bot|crawl|spider|slurp|preview/i.test(navigator.userAgent)) return;
	let picked;
	// Where nothing can be kept the page stays English: a pick of it could not be kept either.
	try { picked = localStorage.getItem(KEY); } catch { return; }
	const folders = [...document.querySelectorAll('link[rel=alternate][hreflang]')].filter(l => !/^(en|x-default)$/.test(l.hreflang))
		.map(l => folder(l.href));
	const code = SiltaLanguage.choose(picked, navigator.languages || [navigator.language || 'en'], folders);
	if (code) location.replace(code + '/' + location.search + location.hash);
})();
