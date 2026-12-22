// The same meeting point without Cloudflare, for the tests: `node node.mjs` (Node 20 or newer, no packages). It listens on this computer only.
// PORT=8787, HOST=127.0.0.1. (On the internet it would need a web server with a certificate in front of it.)
import { createServer } from "node:http";
import { Rooms, parse, askerOf, kMostBytes } from "./rooms.mjs";

const rooms = new Rooms(Number(process.env.PER_ADDRESS) || undefined); // the game's tests all come from one address
const port = Number(process.env.PORT ?? 8787), host = process.env.HOST ?? "127.0.0.1";

const server = createServer({ requestTimeout: 10_000, headersTimeout: 5_000, maxHeaderSize: 8192 }, (request, response) => {
  const say = (status, body) => {
    response.writeHead(status, { "content-type": "text/plain", "cache-control": "no-store" }).end(body);
  };
  if (request.method === "GET" && request.url === "/") return say(200, "meeting point: ok\n");
  if (request.method === "GET" && request.url === "/stats") return say(200, rooms.stats()); // since it was started
  const length = Number(request.headers["content-length"] ?? NaN);
  if (request.method !== "POST" || !(length > 0 && length <= kMostBytes)) return say(400, "bad\n");
  let body = "";
  request.setEncoding("latin1");
  request.on("data", (more) => (body += more));
  request.on("end", () => {
    const ask = parse(request.url, body);
    if (!ask) return say(400, "bad\n");
    // the web server in front says who asks; nobody else is believed
    const near = /^(::ffff:)?127\.|^::1$/.test(request.socket.remoteAddress ?? "");
    const said = near ? String(request.headers["x-forwarded-for"] ?? "").split(",").pop().trim() : "";
    say(...rooms.answer(ask, askerOf(said || request.socket.remoteAddress || ""), Date.now()));
    rooms.changed.clear(); // there is no disk
  });
});
server.maxConnections = 500;
setInterval(() => rooms.tidy(Date.now()), 60_000).unref();
server.listen(port, host, () => console.log(`meeting point: http://${host}:${server.address().port}/`));
