// Convert XNB pictures to PNG (and fonts to PNG + JSON) with the xnb npm package.
// Usage: node xnb2png.mjs <outdir> <file.xnb>...
import { unpackToFiles } from "xnb";
import { readFile, writeFile, mkdir } from "node:fs/promises";
import path from "node:path";

const [outDir, ...files] = process.argv.slice(2);
await mkdir(outDir, { recursive: true });
let ok = 0, fail = 0;
for (const f of files) {
	const base = path.basename(f, ".xnb");
	try {
		const outs = await unpackToFiles(await readFile(f), { fileName: base });
		for (const { data, extension } of outs)
			if (extension === "png" || extension === "json")
				await writeFile(path.join(outDir, `${base}.${extension}`), Buffer.from(await (data.arrayBuffer ? data.arrayBuffer() : data)));
		ok++;
	} catch (e) {
		console.log("FAIL", base, e.message);
		fail++;
	}
}
console.log(`converted ${ok}, failed ${fail}`);
