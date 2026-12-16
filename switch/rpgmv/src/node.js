// The Node side of NW.js that MV games use: path, fs, zlib, crypto, process.
import { Buffer } from 'buffer';
import { unzlibSync, zlibSync, inflateSync, deflateSync, gunzipSync, gzipSync } from 'fflate';
import { sha256 } from '@noble/hashes/sha2';
import { sha1, md5 } from '@noble/hashes/legacy';

// --- path: Windows rules (a "device:" prefix is absolute) with "/" separators.
const split = (p) => {
	const m = /^([a-zA-Z0-9]+:)?(\/*)(.*)$/s.exec(String(p).replace(/\\/g, '/'));
	return { dev: m[1] || '', abs: !!(m[2] || m[1]), rest: m[3] };
};
const squash = (rest, abs) => {
	const out = [];
	for (const s of rest.split('/')) {
		if (!s || s === '.') continue;
		if (s === '..') { if (out.length && out[out.length - 1] !== '..') out.pop(); else if (!abs) out.push(s); }
		else out.push(s);
	}
	return out.join('/');
};
export const path = {
	sep: '/', delimiter: ';',
	normalize(p) {
		const { dev, abs, rest } = split(p);
		const body = squash(rest, abs);
		const tail = /[\\/]$/.test(p) && body ? '/' : '';
		return dev + (abs ? '/' : '') + body + tail || '.';
	},
	isAbsolute: (p) => split(p).abs,
	join: (...a) => path.normalize(a.filter((s) => s !== '').join('/') || '.'),
	resolve(...a) {
		let out = '';
		for (let i = a.length - 1; i >= 0; i--) {
			if (!a[i]) continue;
			out = out ? a[i] + '/' + out : a[i];
			if (path.isAbsolute(a[i])) break;
		}
		if (!path.isAbsolute(out)) out = cwd + '/' + out;
		return path.normalize(out).replace(/(.)\/$/, '$1');
	},
	dirname(p) {
		const s = path.normalize(p).replace(/\/$/, '');
		const i = s.lastIndexOf('/');
		return i < 0 ? '.' : s[i - 1] === ':' || i === 0 ? s.slice(0, i + 1) : s.slice(0, i);
	},
	basename(p, ext) {
		const b = String(p).replace(/\\/g, '/').replace(/\/+$/, '').split('/').pop();
		return ext && b.endsWith(ext) ? b.slice(0, -ext.length) : b;
	},
	extname(p) { const b = path.basename(p); const i = b.lastIndexOf('.'); return i > 0 ? b.slice(i) : ''; },
	relative(a, b) {
		const x = path.resolve(a).split('/'), y = path.resolve(b).split('/');
		while (x.length && y.length && x[0].toLowerCase() === y[0].toLowerCase()) { x.shift(); y.shift(); }
		return [...x.map(() => '..'), ...y].join('/');
	},
};
path.win32 = path.posix = path;

// --- fs. The game folder is read-only and indexed at build time: lookups cost
// no I/O, and names match in any case, as on Windows.
let cwd = 'romfs:/game';
const files = new Map(); // lower-case path -> { path, size }
const dirs = new Map(); // lower-case path -> { path, names }
let gameRoot = '';
let trace = null;
export const traceLookups = (f) => { trace = f; };

export function mountGame(root, list) {
	gameRoot = root.toLowerCase();
	cwd = root;
	dirs.set(gameRoot, { path: root, names: new Set() });
	for (const [rel, size] of list) {
		const full = root + '/' + rel;
		files.set(full.toLowerCase(), { path: full, size });
		let child = full;
		for (;;) {
			const up = child.slice(0, child.lastIndexOf('/'));
			const name = child.slice(up.length + 1);
			let d = dirs.get(up.toLowerCase());
			const known = !!d;
			if (!d) dirs.set(up.toLowerCase(), (d = { path: up, names: new Set() }));
			d.names.add(name);
			if (known || up.length <= root.length) break;
			child = up;
		}
	}
}
const inGame = (p) => p.toLowerCase().startsWith(gameRoot);
const fail = (code, call, p) => Object.assign(new Error(`${code}: ${call} '${p}'`), { code, syscall: call, path: p });
/** Real path of a file, as the device spells it. */
export function realPath(p) {
	const full = path.resolve(p);
	return inGame(full) ? files.get(full.toLowerCase())?.path ?? null : full;
}
const stats = (dir, size, mtime = 0) => ({
	size, mtimeMs: mtime, ctimeMs: mtime, birthtimeMs: mtime,
	mtime: new Date(mtime), ctime: new Date(mtime), birthtime: new Date(mtime),
	isFile: () => !dir, isDirectory: () => dir, isSymbolicLink: () => false,
});
const S_IFDIR = 0o040000;
function rawStat(full) {
	if (inGame(full)) {
		const key = full.toLowerCase();
		const f = files.get(key);
		if (f) return stats(false, f.size);
		return dirs.has(key) ? stats(true, 0) : null;
	}
	try {
		const s = Switch.statSync(full);
		return s ? stats((s.mode & 0o170000) === S_IFDIR, s.size, Number(s.mtime) * 1000) : null;
	} catch { return null; }
}
const encoding = (o) => (typeof o === 'string' ? o : o?.encoding);
const bytes = (data, o) => (typeof data === 'string' ? Buffer.from(data, encoding(o) || 'utf8') : data);

export const fs = {
	constants: { F_OK: 0, R_OK: 4, W_OK: 2, X_OK: 1 },
	existsSync(p) {
		const found = rawStat(path.resolve(p)) !== null;
		trace?.(p, found);
		return found;
	},
	accessSync(p) { if (!fs.existsSync(p)) throw fail('ENOENT', 'access', p); },
	statSync(p) { const s = rawStat(path.resolve(p)); if (!s) throw fail('ENOENT', 'stat', p); return s; },
	readdirSync(p, o) {
		const full = path.resolve(p);
		let names;
		if (inGame(full)) names = dirs.has(full.toLowerCase()) ? [...dirs.get(full.toLowerCase()).names] : null;
		else { try { names = Switch.readDirSync(full); } catch { names = null; } }
		if (!names) throw fail('ENOENT', 'scandir', p);
		names = names.map((n) => (typeof n === 'string' ? n : n.name)).sort();
		return o?.withFileTypes ? names.map((name) => Object.assign(rawStat(full + '/' + name) ?? stats(false, 0), { name })) : names;
	},
	readFileSync(p, o) {
		const full = realPath(p);
		const data = full && Switch.readFileSync(full);
		if (!data) throw fail('ENOENT', 'open', p);
		const b = Buffer.from(data);
		const e = encoding(o);
		return e ? b.toString(e) : b;
	},
	writeFileSync(p, data, o) {
		const full = path.resolve(p);
		if (inGame(full)) throw fail('EROFS', 'open', p);
		// Through a temporary file: a power cut must not leave half a save.
		const tmp = full + '.tmp';
		Switch.writeFileSync(tmp, bytes(data, o));
		try { Switch.removeSync(full); } catch {}
		Switch.renameSync(tmp, full);
	},
	appendFileSync(p, data, o) {
		const full = path.resolve(p);
		if (inGame(full)) throw fail('EROFS', 'open', p);
		Switch.appendFileSync(full, bytes(data, o));
	},
	mkdirSync(p) { Switch.mkdirSync(path.resolve(p)); },
	unlinkSync(p) { if (!fs.existsSync(p)) throw fail('ENOENT', 'unlink', p); Switch.removeSync(path.resolve(p)); },
	renameSync(a, b) { try { Switch.removeSync(path.resolve(b)); } catch {} Switch.renameSync(path.resolve(a), path.resolve(b)); },
	copyFileSync(a, b) { fs.writeFileSync(b, fs.readFileSync(a)); },
};
fs.lstatSync = fs.statSync;
fs.rmdirSync = fs.rmSync = (p) => Switch.removeSync(path.resolve(p));
fs.promises = {};
for (const k of ['access', 'stat', 'lstat', 'readdir', 'readFile', 'writeFile', 'appendFile', 'mkdir', 'unlink', 'rename', 'copyFile', 'rmdir']) {
	const sync = fs[k + 'Sync'];
	fs.promises[k] = async (...a) => sync(...a);
	fs[k] = (...a) => {
		const cb = typeof a[a.length - 1] === 'function' ? a.pop() : () => {};
		let err = null, out;
		try { out = sync(...a); } catch (e) { err = e; }
		setTimeout(() => cb(err, out), 0);
	};
}
fs.exists = (p, cb) => setTimeout(() => cb(fs.existsSync(p)), 0);

// --- zlib, crypto
const B = (f) => (d) => Buffer.from(f(typeof d === 'string' ? Buffer.from(d) : d));
export const zlib = {
	inflateSync: B(unzlibSync), deflateSync: B(zlibSync),
	inflateRawSync: B(inflateSync), deflateRawSync: B(deflateSync),
	gunzipSync: B(gunzipSync), gzipSync: B(gzipSync),
};
const hashes = { sha256, sha1, md5 };
export const crypto = {
	createHash(name) {
		const make = hashes[String(name).toLowerCase().replace('-', '')];
		if (!make) throw new Error('Digest method not supported: ' + name);
		const h = make.create();
		return {
			update(d, enc) { h.update(typeof d === 'string' ? Buffer.from(d, enc || 'utf8') : new Uint8Array(d.buffer ?? d, d.byteOffset ?? 0, d.byteLength)); return this; },
			digest(enc) { const b = Buffer.from(h.digest()); return enc ? b.toString(enc) : b; },
		};
	},
	randomBytes: (n) => Buffer.from(globalThis.crypto.getRandomValues(new Uint8Array(n))),
};
export { Buffer };
