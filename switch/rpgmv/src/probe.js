import { log } from './log.js';
// Where a slow frame goes (diag.on only): self time of the wrapped functions.
const cost = new Map();
const stack = [];
export function probe(owner, name, label = name) {
	const real = owner?.[name];
	if (typeof real !== 'function') return;
	const c = { ms: 0, n: 0 };
	cost.set(label, c);
	owner[name] = function (...a) {
		const me = { inner: 0 };
		stack.push(me);
		const t = performance.now();
		try { return real.apply(this, a); } finally {
			const ms = performance.now() - t;
			stack.pop();
			if (stack.length) stack[stack.length - 1].inner += ms;
			c.ms += ms - me.inner; c.n++;
			if (ms > 8 && a[0]?.width && this.canvas) log(`${label} ${ms.toFixed(0)} ms: ${a[0].constructor.name} ${a[0].width}x${a[0].height} (${a.slice(1).map((v) => Math.round(v)).join(',')}) -> ${this.canvas?.width}x${this.canvas?.height} ${this.globalCompositeOperation ?? ''}`);
		}
	};
}
export function takeCosts(min = 1) {
	const out = [];
	for (const [k, c] of cost) { if (c.ms >= min) out.push(`${k} ${c.ms.toFixed(1)}/${c.n}`); c.ms = c.n = 0; }
	return out.join(', ');
}

// GPU time of each call of one frame: a finish() after every one.
let armed = false;
let last = 0;
export const armGpu = () => { armed = true; };
export function probeGpu(gl) {
	const real = {};
	for (const k of ['clear', 'drawElements', 'bindFramebuffer', 'viewport']) {
		real[k] = gl[k];
		Object.defineProperty(gl, k, { configurable: true, writable: true, value: (...a) => {
			if (!armed) return real[k].apply(gl, a);
			const t = performance.now();
			real[k].apply(gl, a);
			if (k === 'viewport') { log('gpu viewport', a.join(',')); return; }
			gl.finish();
			const ms = performance.now() - t;
			const tex = k === 'drawElements' ? ' blend ' + gl.getParameter(gl.BLEND) + ' stencil ' + gl.getParameter(gl.STENCIL_TEST) + ' scissor ' + gl.getParameter(gl.SCISSOR_TEST) : '';
			log(`gpu ${k} ${ms.toFixed(1)} ms ${k === 'bindFramebuffer' ? (a[1] ? 'target' : 'screen') : a.slice(1, 2).join(',')}${tex}`);
		} });
	}
}
export const disarmGpu = () => { if (armed) { armed = false; log('gpu frame end'); } };
