// The browser side MV expects: a small DOM, XMLHttpRequest, WebGL 1 over the
// console's WebGL 2, Web Audio with the decoding done natively, the gamepad.
import { realPath } from './node.js';
import { log } from './log.js';

const g = globalThis;
const noop = () => {};
export const stats = { uploads: 0, uploadMs: 0, uploadMax: 0, draws: 0, total: 0 };
const define = (k, value) => Object.defineProperty(g, k, { value, writable: true, configurable: true, enumerable: true });

// --- events
function eventTarget(o) {
	const map = new Map();
	o.addEventListener = (t, f) => { if (!map.has(t)) map.set(t, []); map.get(t).push(f); };
	o.removeEventListener = (t, f) => { const a = map.get(t); const i = a ? a.indexOf(f) : -1; if (i >= 0) a.splice(i, 1); };
	o.dispatchEvent = (e) => { for (const f of [...(map.get(e.type) || [])]) (typeof f === 'function' ? f : f.handleEvent).call(o, e); return true; };
	return o;
}

// --- URLs and reads: relative ones belong to the page's folder
let base = '';
export const setBase = (dir) => { base = dir; };
const isUrl = (u) => /^(blob|data|https?):/.test(u);
const toFile = (u) => {
	let p = u.split(/[?#]/)[0];
	try { p = decodeURI(p); } catch {}
	return realPath(/^[a-z0-9]+:\//i.test(p) ? p : base + '/' + p);
};
async function readBytes(url) {
	const file = toFile(url);
	const data = file && (await Switch.readFile(file));
	if (!data) throw Object.assign(new Error('not found: ' + url), { status: 404 });
	return data;
}
// A local file comes whole, with no body stream: reading one from a Response
// never ended here, and the audio waited for it in silence.
const localResponse = (data) => ({
	ok: true, status: 200, statusText: 'OK', headers: new Headers(), body: null,
	arrayBuffer: async () => data, blob: async () => new Blob([data]),
	text: async () => new TextDecoder().decode(data), json: async () => JSON.parse(new TextDecoder().decode(data)),
});
const nativeFetch = g.fetch;
define('fetch', async (input, init) => {
	const url = typeof input === 'string' ? input : input.href ?? input.url;
	if (isUrl(url)) return nativeFetch(input, init);
	if (!url) return new Response('');
	try { return localResponse(await readBytes(url)); }
	catch (e) { if (e.status === 404) return new Response('', { status: 404 }); throw e; }
});

class XHR {
	constructor() { eventTarget(this); this.readyState = 0; this.status = 0; this.responseType = ''; this.response = null; this.responseText = ''; }
	open(method, url, isAsync = true) { this._url = String(url); this._async = isAsync; this.readyState = 1; }
	overrideMimeType() {}
	setRequestHeader() {}
	getResponseHeader() { return null; }
	getAllResponseHeaders() { return ''; }
	abort() { this._aborted = true; }
	_done(data, status) {
		if (this._aborted) return;
		this.status = status;
		this.readyState = 4;
		if (data) {
			if (this.responseType === 'arraybuffer') this.response = data;
			else if (this.responseType === 'blob') this.response = new Blob([data]);
			else {
				this.responseText = new TextDecoder().decode(data);
				this.response = this.responseType === 'json' ? JSON.parse(this.responseText) : this.responseText;
			}
		}
		const fire = (type) => { const e = { type, target: this, currentTarget: this }; this['on' + type]?.(e); this.dispatchEvent(e); };
		fire('readystatechange');
		fire(data ? 'load' : 'error');
		fire('loadend');
	}
	send() {
		if (!this._async) {
			const file = toFile(this._url);
			const data = file && Switch.readFileSync(file);
			return this._done(data || null, data ? 200 : 404);
		}
		const read = isUrl(this._url) ? nativeFetch(this._url).then((r) => r.arrayBuffer()) : readBytes(this._url);
		read.then((d) => { const t = performance.now(); this._done(d, 200); const ms = performance.now() - t; if (ms > 15) log(`file ${this._url}: ${(d.byteLength / 1024) | 0} KB handled in ${ms | 0} ms`); }, (e) => { log('xhr', this._url, e); this._done(null, e.status || 0); });
	}
}
define('XMLHttpRequest', XHR);

// --- scripts: global code, as a <script> has it. An indirect eval keeps
// top-level const/let/class to itself, so those names are handed to the global.
export function runScript(code, name) {
	const names = [...code.matchAll(/^(?:const|let|class)\s+([A-Za-z_$][\w$]*)/gm)].map((m) => m[1]);
	const share = names.map((n) => `try{globalThis.${n}=${n}}catch(e){}`).join('');
	(0, eval)(`${code}\n;${share}\n//# sourceURL=${name}`);
}
let chain = Promise.resolve();
export const scriptsDone = () => chain;
function insertScript(el) {
	if (!el.src) { runScript(el.textContent || el.text || el.innerHTML || '', 'inline.js'); return; }
	const src = String(el.src);
	chain = chain.then(async () => {
		try {
			const code = new TextDecoder().decode(await readBytes(src));
			try { runScript(code, src); } catch (e) { log('script', src, e); }
			el.onload?.({ type: 'load', target: el });
		} catch (e) { log('script', src, e); el.onerror?.({ type: 'error', target: el }); }
	});
}

// --- elements
function dress(el, tag) {
	eventTarget(el);
	el.tagName = tag.toUpperCase();
	Object.assign(el, {
		style: {}, id: '', className: '', children: [], childNodes: [], parentNode: null,
		offsetLeft: 0, offsetTop: 0, clientWidth: 0, clientHeight: 0,
		classList: { add: noop, remove: noop, contains: () => false, toggle: noop },
		setAttribute(k, v) { this[k] = v; }, getAttribute(k) { return this[k] ?? null; }, removeAttribute: noop,
		appendChild(c) { this.children.push(c); c.parentNode = this; if (c.tagName === 'SCRIPT') insertScript(c); return c; },
		insertBefore(c) { return this.appendChild(c); },
		removeChild(c) { const i = this.children.indexOf(c); if (i >= 0) this.children.splice(i, 1); c.parentNode = null; return c; },
		remove() { this.parentNode?.removeChild(this); },
		getElementsByTagName: () => [], querySelector: () => null, querySelectorAll: () => [],
		getBoundingClientRect: () => ({ left: 0, top: 0, right: 1280, bottom: 720, width: 1280, height: 720 }),
		focus: noop, blur: noop, click: noop, contains: () => false,
	});
	return el;
}
function makeCanvas() {
	let c;
	// Dead canvases only go away with a collection, and V8 does not see their
	// native size: when one cannot be made, collect and try again.
	try { c = new OffscreenCanvas(1, 1); } catch { g.gc?.(); c = new OffscreenCanvas(1, 1); }
	dress(c, 'canvas');
	const native = c.getContext;
	c.getContext = (kind, o) => (/webgl/.test(kind) ? (kind === 'webgl2' ? null : webgl(c)) : native.call(c, kind, o));
	c.toDataURL = () => 'data:,';
	return c;
}
function makeMedia(tag) {
	return dress({ canPlayType: (t) => (/ogg/.test(t) ? 'probably' : ''), play: () => Promise.resolve(), pause: noop, load: noop, volume: 1, currentTime: 0, paused: true }, tag);
}
export function installDom(title) {
	define('window', g);
	define('self', g);
	define('top', g);
	define('innerWidth', 1280);
	define('innerHeight', 720);
	define('devicePixelRatio', 1);
	for (const k of ['moveBy', 'moveTo', 'resizeBy', 'resizeTo', 'focus', 'blur', 'scrollTo']) define(k, noop);
	define('alert', (m) => log('alert:', m));
	define('confirm', () => false);
	define('location', { href: 'file:///www/index.html', search: '', hash: '', protocol: 'file:', host: '', origin: 'file://', pathname: '/www/index.html', reload: () => Switch.exit() });
	define('HTMLCanvasElement', OffscreenCanvas);
	define('HTMLImageElement', Image);
	define('HTMLVideoElement', class HTMLVideoElement {});
	define('HTMLElement', class HTMLElement {});
	define('WebGLRenderingContext', WebGL2RenderingContext);
	const head = dress({}, 'head'), body = dress({}, 'body'), html = dress({}, 'html');
	define('document', eventTarget({
		head, body, documentElement: html, title, hidden: false, visibilityState: 'visible', readyState: 'complete', currentScript: null,
		createElement(tag) {
			const t = String(tag).toLowerCase();
			if (t === 'canvas') return makeCanvas();
			if (t === 'img') return new Image();
			if (t === 'audio' || t === 'video') return makeMedia(t);
			if (t === 'style') return dress({ sheet: { insertRule: noop, cssRules: [] } }, t);
			return dress({ textContent: '', innerHTML: '' }, t);
		},
		createTextNode: (data) => ({ data, nodeValue: data }),
		getElementById: () => null, querySelector: () => null, querySelectorAll: () => [],
		getElementsByTagName: (t) => (t === 'head' ? Object.assign([head], { item: () => head }) : t === 'body' ? [body] : t === 'script' ? [{ src: 'js/main.js' }] : []),
		hasFocus: () => true, execCommand: () => false,
		fonts: { ready: Promise.resolve({ check: () => true }), check: () => true, load: () => Promise.resolve([]), add: (f) => fonts.add(f) },
	}));
	// Nothing reads a decode worker here: the streams below decode natively.
	define('Worker', class { constructor() { eventTarget(this); } postMessage() {} terminate() {} });
}

// --- WebGL 1 on the screen's WebGL 2 context. GLSL ES 1.00 shaders and the
// WebGL 1 calls are a subset of it; the extensions Pixi asks for are core there.
let gl = null;
function webgl(canvas) {
	if (gl) return gl;
	gl = screen.getContext('webgl2');
	if (!gl) { log('no WebGL 2: the console is in applet mode'); return null; }
	stats.gl = gl;
	log('GL', gl.getParameter(gl.VERSION), gl.getParameter(gl.RENDERER));
	const vao = {
		VERTEX_ARRAY_BINDING_OES: 0x85b5,
		createVertexArrayOES: () => gl.createVertexArray(), deleteVertexArrayOES: (a) => gl.deleteVertexArray(a),
		bindVertexArrayOES: (a) => gl.bindVertexArray(a), isVertexArrayOES: (a) => gl.isVertexArray(a),
	};
	const ext = { OES_vertex_array_object: vao, OES_element_index_uint: {}, OES_standard_derivatives: {}, WEBGL_lose_context: { loseContext: noop, restoreContext: noop } };
	Object.defineProperty(gl, 'getExtension', { value: (n) => ext[n] ?? null });
	Object.defineProperty(gl, 'getSupportedExtensions', { value: () => Object.keys(ext) });
	try { Object.defineProperty(gl, 'canvas', { value: canvas }); } catch {}
	for (const name of ['texImage2D', 'texSubImage2D']) {
		const real = gl[name];
		Object.defineProperty(gl, name, { value: (...a) => {
			const t = performance.now();
			real.apply(gl, a);
			const ms = performance.now() - t;
			stats.uploads++; stats.uploadMs += ms; if (ms > stats.uploadMax) stats.uploadMax = ms;
		} });
	}
	const draw = gl.drawElements;
	Object.defineProperty(gl, 'drawElements', { configurable: true, writable: true, value: (a, b, c, d) => { stats.draws++; stats.total++; draw.call(gl, a, b, c, d); } });
	return gl;
}

// --- audio
export function installAudio() {
	const Native = g.AudioContext;
	define('AudioContext', class extends Native {
		createPanner() {
			const p = this.createStereoPanner();
			p.setPosition = (x) => { p.pan.value = Math.max(-1, Math.min(1, x)); };
			return p;
		}
	});
}
/** In place of the game's JavaScript Vorbis decoder: same interface, ffmpeg behind it. */
export const nativeVorbis = {
	decodeStream(emit) {
		let parts = [];
		return ({ data, eof }) => {
			if (data) parts.push(new Uint8Array(data).slice()); // an ArrayBuffer or a view
			if (!eof) return;
			const size = parts.reduce((n, p) => n + p.length, 0);
			const all = new Uint8Array(size);
			let at = 0;
			for (const p of parts) { all.set(p, at); at += p.length; }
			parts = [];
			const t = performance.now();
			g.WebAudio._context.decodeAudioData(all.buffer).then((b) => {
				const data = [];
				for (let i = 0; i < b.numberOfChannels; i++) data.push(b.getChannelData(i));
				if (size > 300000) log('audio', `${(size / 1024) | 0} KB, ${b.duration.toFixed(1)} s, decoded in ${(performance.now() - t) | 0} ms`);
				emit({ data, sampleRate: b.sampleRate, eof: false });
				emit({ eof: true });
			}, (error) => { log('audio', error); emit({ error }); });
		};
	},
};

// --- gamepad: the right button (A) confirms and the bottom one (B) cancels,
// the console's own convention; "+" opens the menu. The standard mapping is by
// position, so A and B trade places. X is the menu and Y runs.
export function installPad() {
	const real = navigator.getGamepads.bind(navigator);
	const order = [1, 0, 2, 3, 4, 5, 6, 7, 8, 3, 10, 11, 12, 13, 14, 15, 16];
	const off = { pressed: false, touched: false, value: 0 };
	const value = () => {
		const out = [];
		for (const p of real()) {
			if (!p) { out.push(null); continue; }
			const buttons = order.map((i) => p.buttons[i] ?? off);
			if (p.buttons[9]?.pressed) buttons[3] = p.buttons[9];
			out.push({ id: p.id, index: p.index, connected: p.connected, mapping: 'standard', timestamp: p.timestamp, axes: p.axes, buttons });
		}
		return out;
	};
	Object.defineProperty(navigator, 'getGamepads', { value, configurable: true, writable: true });
	// nx.js leaves the app on "+" unless this event is refused.
	g.addEventListener('beforeunload', (e) => e.preventDefault());
}
// The AudioStreaming plugin's own decoder is WebAssembly, which is off here: it
// cannot run, yet its script loads late and writes decodeStream on whatever
// object has the name. So the name is taken for good and the object is frozen.
export function useNativeVorbis() {
	if (!g.WebAudio) return;
	Object.freeze(nativeVorbis);
	Object.defineProperty(g, 'stbvorbis', { get: () => nativeVorbis, set() {}, configurable: true });
}
