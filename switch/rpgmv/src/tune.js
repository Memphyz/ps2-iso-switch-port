// MV functions replaced in memory, where the console pays far more than a PC.

// Before the renderer exists. Pixi batches up to 16 textures and picks one per
// pixel in a chain of ifs. Units move up the chain at each scene change, and a
// full-screen layer went from 1 to 4 ms. One texture per batch costs a few more
// draw calls and keeps the shader flat.
export function tuneRenderer() {
	if (globalThis.PIXI?.settings) PIXI.settings.SPRITE_MAX_TEXTURES = 1;
}

// After the engine started: its own setup resets some of these.
export function tuneEngine() {
	const { Bitmap, Graphics } = globalThis;
	// The wait for the screen happens inside the first GL call of a frame. MV
	// takes it for a slow drawing and skips the next one, so frames were lost
	// with time to spare. Late frames still catch up: the updates are timed.
	if (Graphics) Graphics._maxSkip = 0;

	// The blur behind the menus: MV sums 18 full-screen copies (two 3x3 boxes),
	// 320 ms here. Half size and back, with filtering, looks the same in two.
	if (Bitmap) Bitmap.prototype.blur = function () {
		const w = this.width, h = this.height;
		const half = new OffscreenCanvas(Math.max(1, w >> 1), Math.max(1, h >> 1));
		const c = half.getContext('2d');
		c.imageSmoothingEnabled = true;
		c.drawImage(this._canvas, 0, 0, w, h, 0, 0, half.width, half.height);
		const out = this._context;
		out.save();
		out.setTransform(1, 0, 0, 1, 0, 0);
		out.globalAlpha = 1;
		out.imageSmoothingEnabled = true;
		out.globalCompositeOperation = 'copy';
		out.drawImage(half, 0, 0, half.width, half.height, 0, 0, w, h);
		out.restore();
		this._setDirty();
	};
}
