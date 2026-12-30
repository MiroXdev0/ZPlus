import { createServer } from "node:http";
import { readFile } from "node:fs/promises";
import { extname, join, normalize } from "node:path";
import { fileURLToPath } from "node:url";
const root = fileURLToPath(new URL(".", import.meta.url));
const types = { ".html":"text/html; charset=utf-8", ".css":"text/css; charset=utf-8", ".js":"text/javascript; charset=utf-8", ".svg":"image/svg+xml", ".xml":"application/xml" };
createServer(async (req,res) => {
  const pathname = decodeURIComponent(new URL(req.url,"http://localhost").pathname);
  const path = pathname === "/" ? "/" : normalize(pathname);
  const file = path === "/" ? "index.html" : path.replace(/^[/\\]+/,"");
  try { const body = await readFile(join(root,file)); res.writeHead(200,{"content-type":types[extname(file)] ?? "application/octet-stream","x-content-type-options":"nosniff"}); res.end(body); }
  catch { res.writeHead(404,{"content-type":"text/plain; charset=utf-8"}); res.end("Not found"); }
}).listen(Number(process.env.PORT ?? 8000),()=>console.log(`Z+ website at http://localhost:${process.env.PORT ?? 8000}`));
