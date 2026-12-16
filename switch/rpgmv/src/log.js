// Log to the SD card, batched: a write per line would stall frames.
const LIMIT = 512 * 1024;
const T0 = Date.now();
let file = null;
let queue = [];
let written = 0;

const show = (v) => {
	if (v instanceof Error) return v.stack || String(v);
	if (typeof v === 'object' && v !== null) {
		try { return JSON.stringify(v).slice(0, 400); } catch { return String(v); }
	}
	return String(v);
};

export function openLog(path) {
	file = path;
	try { Switch.writeFileSync(file, ''); } catch { file = null; }
}

export function flushLog() {
	if (!file || queue.length === 0) return;
	const text = queue.join('');
	queue = [];
	written += text.length;
	try { Switch.appendFileSync(file, text); } catch {}
	if (written > LIMIT) file = null; // a runaway error must not fill the card
}

export function log(...args) {
	if (!file) return;
	queue.push(`[${((Date.now() - T0) / 1000).toFixed(2)}] ${args.map(show).join(' ')}\n`);
}
export function logNow(...args) { log(...args); flushLog(); }
