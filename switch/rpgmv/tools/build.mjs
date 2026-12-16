// Builds an MV game for the console:
//   node tools/build.mjs <game> [--embed]
// The game's own part stays out of the repository, in build/<game>/:
//   game.json  { "title", "author", "version", "titleId", "source": "<folder with www/>", "exclude": [regex] }
//   game.js    default export { title, data, host(env) }: modules only that game asks for
//   icon.jpg
// Out: build/<game>/app/romfs (main.js, nxjs.ini; with --embed, the game too)
// and build/<game>/sd/game, the folder for the SD card in development.
import { build } from 'esbuild';
import { cpSync, existsSync, linkSync, copyFileSync, mkdirSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { dirname, join, relative } from 'node:path';
import { fileURLToPath } from 'node:url';

const here = join(dirname(fileURLToPath(import.meta.url)), '..');
const name = process.argv[2];
const embed = process.argv.includes('--embed');
const work = join(here, '..', '..', 'build', name);
const conf = JSON.parse(readFileSync(join(work, 'game.json'), 'utf8'));
const app = join(work, 'app');
rmSync(app, { recursive: true, force: true });
mkdirSync(join(app, 'romfs'), { recursive: true });

await build({
	entryPoints: [join(here, 'src', 'main.js')], outfile: join(app, 'romfs', 'main.js'), bundle: true, format: 'esm', target: 'es2022',
	alias: { '#game': join(work, 'game.js') }, define: { global: 'globalThis' }, legalComments: 'none',
});
cpSync(join(here, 'nxjs.ini'), join(app, 'romfs', 'nxjs.ini'));
if (existsSync(join(work, 'icon.jpg'))) cpSync(join(work, 'icon.jpg'), join(app, 'icon.jpg'));
writeFileSync(join(app, 'package.json'), JSON.stringify({ name, version: conf.version, description: conf.title, private: true, nacp: { id: conf.titleId, title: conf.title, author: conf.author, version: conf.version, startupUserAccount: 0, userAccountSaveDataSize: 0 } }, null, 2));

const skip = (conf.exclude || []).map((r) => new RegExp(r));
const list = [];
const walk = (dir) => { for (const e of readdirSync(dir, { withFileTypes: true })) { const p = join(dir, e.name); if (e.isDirectory()) walk(p); else { const rel = relative(conf.source, p).replace(/\\/g, '/'); if (!skip.some((r) => r.test(rel))) list.push([rel, statSync(p).size]); } } };
walk(join(conf.source, 'www'));
const out = embed ? join(app, 'romfs', 'game') : join(work, 'sd', 'game');
rmSync(out, { recursive: true, force: true });
for (const [rel] of list) {
	const to = join(out, rel);
	mkdirSync(dirname(to), { recursive: true });
	try { linkSync(join(conf.source, rel), to); } catch { copyFileSync(join(conf.source, rel), to); }
}
writeFileSync(join(out, 'index.json'), JSON.stringify(list));
console.log(`${list.length} files, ${(list.reduce((n, f) => n + f[1], 0) / 1048576).toFixed(0)} MB -> ${relative(process.cwd(), out)}`);
