// Boots an RPG Maker MV game made for NW.js, from romfs:/game (the NSP) or the
// SD card (development). The game's files are used as they are.
import { Buffer, path, fs, zlib, crypto, mountGame, traceLookups } from './node.js';
import { openLog, log, logNow, flushLog } from './log.js';
import * as browser from './browser.js';
import { probe, takeCosts, probeGpu, armGpu, disarmGpu } from './probe.js';
import { tuneEngine, tuneRenderer } from './tune.js';
import { keepClocks, current } from './clocks.js';
import game from '#game'; // { title, data, host(env) }: per game, build/<game>/

const g = globalThis;
const DATA = game.data; // sdmc:/switch/<game>
try { Switch.mkdirSync(DATA); } catch {}
openLog(DATA + '/log.txt');
g.addEventListener('error', (e) => logNow('error', e.error ?? e.message));
g.addEventListener('unhandledrejection', (e) => logNow('rejection', e.reason));
for (const k of ['log', 'info', 'warn', 'error', 'debug']) console[k] = (...a) => log(`console.${k}`, ...a);

const exists = (p) => { try { return !!Switch.statSync(p); } catch { return false; } };

// A save goes to <name>.tmp and is then renamed (node.js). If the power went out
// between the two steps, the .tmp is the only copy; before that, it is a half one.
function recoverSaves(dir) {
	for (const name of Switch.readDirSync(dir) ?? []) {
		const p = dir + '/' + name;
		if (Switch.statSync(p)?.mode & 0x4000) { recoverSaves(p); continue; }
		if (!name.endsWith('.tmp')) continue;
		const real = p.slice(0, -4);
		if (exists(real)) Switch.removeSync(p); else Switch.renameSync(p, real);
		log('recovered', name, exists(real));
	}
}

async function boot() {
	keepClocks();
	for (const e of Switch.readDirSync(DATA) ?? []) {
		if (e === 'game') continue;
		try { if (Switch.statSync(DATA + '/' + e)?.mode & 0x4000) recoverSaves(DATA + '/' + e); } catch (err) { log('recover', err); }
	}
	const root = exists('romfs:/game/index.json') ? 'romfs:/game' : DATA + '/game';
	mountGame(root, JSON.parse(new TextDecoder().decode(Switch.readFileSync(root + '/index.json'))));
	const www = root + '/www';
	if (exists(DATA + '/probe.on')) traceLookups((p, found) => { if (/languages[\\/].+\.(png|ogg)|languages.+img/i.test(p)) log('translated?', p, found); });
	browser.setBase(www);
	browser.installDom(game.title);
	browser.installAudio();
	browser.installPad();

	const win = { on() {}, once() {}, focus() {}, show() {}, close: () => Switch.exit(), moveBy() {}, moveTo() {}, resizeBy() {}, resizeTo() {}, enterFullscreen() {}, leaveFullscreen() {}, toggleFullscreen() {}, isFullscreen: true, x: 0, y: 0, width: 1280, height: 720, isDevToolsOpen: () => false, showDevTools() {}, closeDevTools() {} };
	g.nw = { App: { argv: [], manifest: {}, dataPath: DATA, quit: () => { flushLog(); Switch.exit(); }, clearCache() {} }, Window: { get: () => win }, Screen: { Init() {}, screens: [], on() {} } };
	g.process = {
		platform: 'win32', arch: 'x64', version: 'v12.0.0', versions: { node: '12.0.0', nw: '0.38.0' }, pid: 1,
		env: { LOCALAPPDATA: DATA, APPDATA: DATA, USERPROFILE: DATA, HOME: DATA }, argv: ['Game'], execPath: root + '/Game', cwd: () => root,
		mainModule: { filename: www + '/index.html' }, on() {}, exit: () => { flushLog(); Switch.exit(); },
		nextTick: (f, ...a) => queueMicrotask(() => f(...a)), memoryUsage: () => ({ heapUsed: 0, heapTotal: 0, rss: 0 }),
		hrtime: Object.assign((p) => { const t = performance.now(); const s = Math.floor(t / 1e3), n = Math.floor((t % 1e3) * 1e6); return p ? [s - p[0] - (n < p[1] ? 1 : 0), (n - p[1] + 1e9) % 1e9] : [s, n]; }, { bigint: () => BigInt(Math.round(performance.now() * 1e6)) }),
	};
	g.Buffer = Buffer;
	g.global = g;
	const modules = { path, fs, zlib, crypto, buffer: { Buffer }, 'nw.gui': g.nw, os: { platform: () => 'win32', homedir: () => DATA, tmpdir: () => DATA, type: () => 'Windows_NT', release: () => '10', arch: () => 'x64', EOL: '\n' } };
	Object.assign(modules, game.host?.({ log, Buffer, path, fs, DATA }));
	g.require = (name) => {
		const m = modules[name] ?? modules[path.basename(name)];
		if (!m) { log('require: no', name); throw new Error(`Cannot find module '${name}'`); }
		return m;
	};

	for (const m of fs.readFileSync(www + '/fonts/gamefont.css', 'utf8').matchAll(/font-family:\s*["']?([^;"']+)["']?;\s*src:\s*url\(["']?([^"')]+)/g))
		fonts.add(new FontFace(m[1].trim(), fs.readFileSync(www + '/fonts/' + m[2]).buffer));

	const html = fs.readFileSync(www + '/index.html', 'utf8');
	for (const m of html.matchAll(/<script[^>]+src="([^"]+)"/g)) browser.runScript(fs.readFileSync(www + '/' + m[1], 'utf8'), m[1]);
	await browser.scriptsDone();
	browser.useNativeVorbis();
	log('scripts loaded');
	watch();
	tuneRenderer();
	g.onload?.({ type: 'load' });
	tuneEngine();
	flushLog();
}

function probes() {
	const gl = screen.getContext('webgl2') && WebGL2RenderingContext.prototype;
	probe(g.SceneManager, 'updateMain'); probe(g.SceneManager, 'updateScene'); probe(g.SceneManager, 'updateManagers');
	probe(g.Graphics, 'render');
	for (const k of ['clear', 'drawElements', 'texImage2D', 'bufferData', 'bufferSubData', 'linkProgram', 'bindFramebuffer', 'readPixels']) probe(gl, k, 'gl.' + k);
	const c2d = OffscreenCanvasRenderingContext2D.prototype;
	for (const k of ['fillText', 'strokeText', 'measureText', 'drawImage', 'getImageData', 'putImageData', 'clearRect', 'fillRect']) {
		const owner = Object.hasOwn(c2d, k) ? c2d : Object.getPrototypeOf(c2d);
		probe(owner, k, '2d.' + k);
	}
	probe(g.Input, 'update', 'Input'); probe(navigator, 'getGamepads');
	probe(g.Window_Message?.prototype, 'update', 'Window_Message'); probe(g.Spriteset_Map?.prototype, 'update', 'Spriteset_Map'); probe(g.Game_Map?.prototype, 'update', 'Game_Map');
	probe(g.Bitmap?.prototype, '_createCanvas', 'Bitmap.create'); probe(g.Bitmap?.prototype, 'blt');
}

// diag.on: frame times, memory, sound and the scene, every 5 s. probe.on, with it:
// a line for each slow frame with its costs, and GPU time per draw (much slower).
function watch() {
	const { stats } = browser;
	const raf = g.requestAnimationFrame;
	const detail = exists(DATA + '/diag.on');
	const deep = exists(DATA + '/probe.on');
	if (deep) probes();
	let n = 0, busy = 0, worst = 0, since = performance.now(), long = 0;
	let gpuReady = false, gpu = 0, jobs = 0, calls = 0;
	// Sounds started, with the loudest sample of their data (the runtime has no
	// analyser), and the clock of the audio context: it stops if the output does.
	let sounds = 0, peak = 0;
	if (detail) {
		const start = AudioBufferSourceNode.prototype.start;
		AudioBufferSourceNode.prototype.start = function (...a) {
			sounds++;
			const d = this.buffer?.getChannelData(0);
			for (let i = 0; d && i < d.length; i += 101) if (Math.abs(d[i]) > peak) peak = Math.abs(d[i]);
			return start.apply(this, a);
		};
	}
	const audio = () => { const w = g.WebAudio, c = w?._context; return `sounds ${sounds} peak ${peak.toFixed(2)} gain ${w?._masterGainNode?.gain.value} clock ${c?.currentTime.toFixed(1)} ${c?.state}`; };
	let lastHeap = 0, gcs = 0;
	const mb = (b) => (b / 1048576).toFixed(1);
	const memory = () => { const m = Switch.memoryUsage(); return `js ${mb(m.usedHeapSize)} ext ${mb(m.externalMemory)} native ${mb(m.nativeHeapUsed)}`; };
	let frame = -1, start = 0, ms = 0, up = 0;
	// A game may ask for several callbacks a frame; those of one frame share its time.
	const close = (now) => {
		let heap = '';
		if (detail) {
			const used = Switch.memoryUsage().usedHeapSize;
			if (used < lastHeap) { gcs++; heap = `, heap ${mb(lastHeap)} -> ${mb(used)} MB`; }
			lastHeap = used;
		}
		n++; busy += ms; if (ms > worst) worst = ms;
		if (now - start > 25) long++;
		if (deep && ms > 25) log(`slow frame ${ms.toFixed(0)} ms, uploads ${(stats.uploadMs - up).toFixed(0)} ms${heap} | ${takeCosts()}`); else if (deep) takeCosts();
		if (deep && n % 60 === 30 && stats.gl) { const t = performance.now(); stats.gl.finish(); gpu = performance.now() - t; calls = jobs; }
		jobs = 0;
		if (deep && stats.gl) {
			if (!gpuReady) { gpuReady = true; probeGpu(stats.gl); }
			disarmGpu();
			if (n === 100) armGpu();
		}
		if (now - since > 5000) {
			if (detail) log(`${((n * 1000) / (now - since)).toFixed(1)} fps, frame ${(busy / n).toFixed(1)} ms, worst ${worst.toFixed(0)}, late ${long}, uploads ${stats.uploads} in ${stats.uploadMs.toFixed(0)} ms (max ${stats.uploadMax.toFixed(0)}), gpu wait ${gpu.toFixed(1)} ms at ${current.gpu}, callbacks ${calls}, ${audio()}, gcs ${gcs}, mem ${memory()}, draws/frame ${(stats.draws / n).toFixed(0)}, ${g.SceneManager?._scene?.constructor?.name}`);
			flushLog();
			keepClocks();
			n = busy = worst = long = gcs = sounds = peak = 0; since = now;
			stats.uploads = stats.uploadMs = stats.uploadMax = stats.draws = 0;
		}
	};
	// MV skips drawing some passes; nothing is swapped then, so nothing waits for
	// the screen and the loop would run free. Such a pass waits out its 1/60 s.
	const pause = new Int32Array(new SharedArrayBuffer(4));
	let drawn = 0;
	g.requestAnimationFrame = (f) => raf((t) => {
		let now = performance.now();
		if (t !== frame) {
			const rest = 16.2 - (now - start);
			if (stats.total === drawn && rest > 1) { Atomics.wait(pause, 0, 0, rest); now = performance.now(); }
			drawn = stats.total;
		}
		if (t !== frame) { if (frame >= 0) close(now); frame = t; start = now; ms = 0; up = stats.uploadMs; }
		jobs++;
		f(now);
		ms += performance.now() - now;
	});
}

boot().catch((e) => logNow('boot', e));
