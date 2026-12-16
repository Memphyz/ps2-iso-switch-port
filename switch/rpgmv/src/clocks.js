// CPU at 1785 MHz (stock maximum): JavaScript, image decoding and texture
// conversion all run there. GPU at 768 MHz, the docked clock: at the handheld
// one, screens with several full-size layers stay at 30 frames. The system
// drops both after HOME, sleep or a dock change, so they are checked again.
import { log } from './log.js';

const WANT = [['cpu', 0x40000001, 1785000000], ['gpu', 0x40000002, 768000000]]; // PcvModuleId
let sessions = null;
export const current = {};

const rate = (s) => { const hz = new Uint32Array(1); s.dispatchOut(8, hz.buffer); return hz[0]; };
export function keepClocks() {
	if (sessions === false) return;
	try {
		if (!sessions) {
			const clkrst = new Switch.Service('clkrst');
			sessions = WANT.map(([name, id, hz]) => {
				const s = new Switch.Service();
				clkrst.dispatchIn(0, new Uint32Array([id, 3]).buffer, { outObjects: [s] });
				return { name, hz, s };
			});
		}
		for (const { name, hz, s } of sessions) {
			const now = rate(s);
			current[name] = now / 1e6;
			if (now >= hz) continue;
			s.dispatchIn(7, new Uint32Array([hz]).buffer);
			log(`${name} ${(now / 1e6) | 0} -> ${(rate(s) / 1e6) | 0} MHz`);
		}
	} catch (e) { log('clocks', e); sessions = false; }
}
