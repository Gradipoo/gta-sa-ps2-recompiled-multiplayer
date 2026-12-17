// `node test.mjs`: the server's own checks, no network needed beyond this computer. The rooms with a made-up clock, the Worker with a
// stand-in for Cloudflare's Durable Object (it sleeps and wakes), and node.mjs as a real server.
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { fileURLToPath } from "node:url";
import { Rooms, parse, askerOf, kBoxDigits, kCardDigits, kRoomMs, kGuestMs } from "./rooms.mjs";
import worker, { Meeting } from "./worker.mjs";

const R = "0".repeat(31) + "1", G = "a".repeat(16), B = "b".repeat(kBoxDigits), C = "c".repeat(kBoxDigits), D = "d".repeat(kCardDigits);
const host = (room = R, box = B) => ({ what: "host", room, card: D, box }), join = (guest, box, room = R) => ({ what: "join", room, guest, box });
let checks = 0;
const check = async (name, what) => { await what(); ++checks; console.log("ok   " + name); };

await check("only the exact form is read", () => {
  assert.deepEqual(parse("/v1/host", `room=${R}&card=${D}&box=${B}`), host());
  assert.deepEqual(parse("/v1/join", `room=${R}&guest=${G}&box=${B}`), join(G, B));
  assert.ok(parse("/v1/join", `room=${R}`) && parse("/v1/gone", `room=${R}`));
  for (const [path, body] of [["/v1/host", `room=${R}`], ["/v1/host", `room=${R}&guest=${G}&box=${B}`], ["/v1/join", `room=${R}&card=${D}&box=${B}`], ["/v1/join", `room=${R}&box=${B}`], ["/v1/host", `room=${R}&box=${B}`],
    ["/v1/gone", `room=${R}&card=${D}&box=${B}`], ["/v1/other", `room=${R}`], ["/v1/join", `room=${R.toUpperCase()}x`], ["/v1/join", `room=${R}\n`],
    ["/v1/join", `room=${R}&room=${R}`], ["/v1/host", `room=${R}&card=${D}&box=${B}0`], ["/v1/host", `room=${R}&box=${B.slice(1)}`], ["/v1/join", ""],
    ["/v1/join", "x".repeat(5000)], ["/v1/join", `room=__proto__`]]) assert.equal(parse(path, body), null, path + " " + body.slice(0, 60));
});

await check("a guest gets the host's box, the host each guest's once", () => {
  const r = new Rooms();
  assert.deepEqual(r.answer(join(), "1", 0), [404, "none\n"]);
  assert.deepEqual(r.answer(host(), "1", 0), [200, "ok 5\n"]);
  assert.deepEqual(r.answer(join(), "2", 1), [200, `ok 5\n${D}\n`]);
  assert.deepEqual(r.answer(join(G, C), "2", 2), [200, `ok 5 waiting\n${B}\n`]);
  assert.deepEqual(r.answer(host(), "1", 3), [200, `ok 5\n${C}\n`]);
  assert.deepEqual(r.answer(host(), "1", 4), [200, "ok 5\n"]);
  assert.deepEqual(r.answer(join(G, C), "2", 5), [200, `ok 5 seen\n${B}\n`]);
  assert.deepEqual(r.answer(join(G, B), "2", 6), [200, `ok 5 waiting\n${B}\n`], "a new box is a new message");
  assert.deepEqual(r.answer({ what: "gone", room: R }, "1", 7), [200, "ok\n"]);
  assert.deepEqual(r.answer(join(), "2", 8), [404, "none\n"]);
});

await check("rooms and boxes run out", () => {
  const r = new Rooms();
  r.answer(host(), "1", 0), r.answer(join(G, C), "2", 0);
  assert.deepEqual(r.answer(host(), "1", kGuestMs + 1), [200, "ok 5\n"], "the guest's box is too old");
  assert.equal(r.answer(join(), "2", kRoomMs + 1)[0], 404);
  r.answer(host(), "1", 10 * 60_000), r.tidy(13 * 60_000);
  assert.equal(r.rooms.size, 0);
  for (let t = 0; t <= 3600; t += 30) assert.equal(r.answer(host(), "1", 1e9 + t * 1000)[0], 200);
  assert.equal(r.answer(join(), "2", 1e9 + 3601_000)[0], 200, "a host that renews stays");
  assert.match(r.answer(host(), "1", 1e9 + 3602_000)[1], /^ok 30/, "a quiet room asks seldom");
});

await check("floods end at the limits", () => {
  let r = new Rooms(), ok = 0;
  for (let i = 0; i < 1000; ++i) ok += r.answer(join(), "1", 0)[0] !== 429;
  assert.equal(ok, 90);
  assert.equal(r.answer(join(), "2", 0)[0], 404, "another address is not held up");
  for (let i = 0; i < 5000; ++i) r.answer(join(), "1", 0);
  assert.equal(r.answer(join(), "3", 0)[0], 404, "what one address asks too much does not use up the others' share");
  assert.equal(r.answer(join(), "1", 60_000)[0], 404, "a minute later it goes on");
  r = new Rooms(), ok = 0;
  for (let i = 0; i < 5000; ++i) ok += r.answer(join(), "ip" + i, 0)[0] !== 429;
  assert.equal(ok, 1500);
  r = new Rooms();
  for (let i = 0; i < 2500; ++i) r.answer(host(i.toString(16).padStart(32, "0")), "ip" + i, (i / 1000 | 0) * 60_000 % 80_000);
  assert.ok(r.rooms.size <= 2000);
  r = new Rooms(), r.answer(host(), "1", 0), ok = 0;
  for (let i = 0; i < 50; ++i) ok += r.answer(join(i.toString(16).padStart(16, "0"), C), "g" + i, 0)[0] === 200;
  assert.equal(ok, 8);
  assert.equal(askerOf("2001:db8:1:2:3:4:5:6"), askerOf("2001:db8:1:2:ffff::1"));
  assert.equal(askerOf("::ffff:1.2.3.4"), "::ffff:1.2.3.4");
});

await check("totals for a day: new games, guests, the most at once", () => {
  const r = new Rooms(), day = 86_400_000, t = 20_000 * day, name = (n) => n.toString(16).padStart(32, "0"), guest = (n) => n.toString(16).padStart(16, "0");
  const today = () => r.stats().split("\n")[1];
  r.answer(join(), "9", t), assert.equal(r.days.size, 0, "a look at a room that is not there counts nothing");
  r.answer(host(), "1", t), r.answer(host(R, C), "1", t + 1000), r.answer(host(), "1", t + 60_000);
  assert.equal(today(), "2024-10-04 1 0 1", "a renewal and a new box are the same game");
  r.answer(join(), "2", t + 60_000), assert.equal(today(), "2024-10-04 1 0 1", "who only looks is no guest");
  r.answer(join(guest(1), C), "2", t + 60_000), r.answer(join(guest(1), C), "2", t + 65_000);
  for (let i = 2; i < 6; ++i) r.answer(host(), "1", t + 60_000 + i * 25_000), r.answer(join(guest(i), C), "2", t + 60_000 + i * 25_000);
  assert.equal(today(), "2024-10-04 1 1 1", "one who tries for minutes counts once");
  r.answer(host(), "1", t + 220_000), r.answer(host(), "1", t + 250_000), r.answer(join(guest(9), C), "3", t + 260_000), assert.equal(today(), "2024-10-04 1 2 1");
  r.answer(host(name(7)), "4", t + 260_000), assert.equal(today(), "2024-10-04 2 2 2");
  r.answer({ what: "gone", room: name(7) }, "4", t + 261_000), r.answer(host(name(8)), "4", t + 262_000), assert.equal(today(), "2024-10-04 3 2 2", "one after the other is not at once");
  r.answer(host(name(8)), "4", t + day - 1000), r.tidy(t + day + 1000), assert.equal(today(), "2024-10-05 0 0 1", "past midnight: a game of both days, opened on the first");
  for (let i = 2; i < 200; ++i) r.answer(host(), "1", t + i * day), r.tidy(t + i * day + 100_000);
  assert.equal(r.days.size, 200), assert.match(r.stats(), /\n2024-10-04 \d+ 2 \d+\n/, "every day is kept");
  assert.match(r.stats(), /^day\(UTC\) games guests most_games_at_once\n(\d{4}-\d\d-\d\d \d+ \d+ \d+\n){200}total \d+ \d+ \d+\n$/, "numbers and nothing else");
});

await check("the Worker, also when its object sleeps in between", async () => {
  const disk = new Map();
  let alarm = null, object = null, writes = 0, asked = 0;
  const wake = async () => {
    let ready;
    object = new Meeting({
      storage: {
        list: async () => structuredClone(disk), getAlarm: async () => alarm, setAlarm: async (t) => { alarm = t; },
        put: async (k, v) => { ++writes, disk.set(k, structuredClone(v)); }, delete: async (k) => disk.delete(k),
      },
      blockConcurrencyWhile: (f) => (ready = f()),
    });
    await ready;
  };
  const env = { MEETING: { idFromName: (n) => n, get: () => ({ fetch: async (u, o) => { ++asked; if (!object) await wake(); return object.fetch(new Request(u, o)); } }) } };
  const ask = async (path, body, more = {}) => {
    const a = await worker.fetch(new Request("https://x.example" + path, { method: "POST", body, headers: { "content-length": String(body.length), "cf-connecting-ip": "192.0.2.1", ...more } }), env);
    return [a.status, await a.text()];
  };
  assert.deepEqual(await ask("/v1/host", `room=${R}&card=${D}&box=${B}`), [200, "ok 5\n"]);
  object = null;
  assert.deepEqual(await ask("/v1/join", `room=${R}&guest=${G}&box=${C}`), [200, `ok 5 waiting\n${B}\n`]);
  object = null;
  assert.deepEqual(await ask("/v1/host", `room=${R}&card=${D}&box=${B}`), [200, `ok 5\n${C}\n`]);
  object = null;
  assert.deepEqual(await ask("/v1/join", `room=${R}&guest=${G}&box=${C}`), [200, `ok 5 seen\n${B}\n`]);
  const before = asked;
  assert.equal((await ask("/v1/host", "room=1"))[0], 400);
  assert.equal((await ask("/v1/host", `room=${R}&card=${D}&box=${B}`, { "content-length": "999999" }))[0], 400);
  assert.equal((await worker.fetch(new Request("https://x.example/v1/host"), env)).status, 400);
  assert.equal(await (await worker.fetch(new Request("https://x.example/"), env)).text(), "meeting point: ok\n");
  assert.equal(asked, before, "what is malformed does not reach the object");
  assert.ok(alarm > 0 && writes < 8);
  const stats = async (from = "192.0.2.7") => worker.fetch(new Request("https://x.example/stats", { headers: { "cf-connecting-ip": from } }), env);
  object = null;
  const first = await stats(), reached = asked;
  assert.match(await first.text(), /^day\(UTC\) .*\n\d{4}-\d\d-\d\d 1 1 1\ntotal 1 1 1\n$/, "the totals survive the sleep");
  for (let i = 0; i < 50; ++i) assert.equal((await stats()).status, 200);
  assert.equal(asked, reached, "fifty more questions in the same minute do not reach the object");
  assert.equal((await worker.fetch(new Request("https://x.example/stats", { method: "POST", body: "x" }), env)).status, 400);
  env.PER_ADDRESS = { limit: async ({ key }) => ({ success: key !== "192.0.2.1" }) };
  assert.equal((await ask("/v1/join", `room=${R}`))[0], 429);
  assert.equal(asked, reached, "Cloudflare's counter comes first");
  disk.get(R).until = 0, object = null, await wake(), await object.alarm();
  assert.deepEqual([...disk.keys()].map((k) => k.slice(0, 4)), ["day:"], "the alarm clears the disk, only the day's totals stay");
  writes = 0, object = null, env.PER_ADDRESS = undefined;
  for (let i = 0; i < 80; ++i) await ask("/v1/host", `room=${i.toString(16).padStart(32, "e")}&card=${D}&box=${B}`);
  assert.ok(writes <= 82, "a flood of new rooms: the totals are written once, not each time");
  await object.alarm(), assert.ok(disk.size > 80);
});

await check("node.mjs answers like the Worker", async () => {
  const child = spawn(process.execPath, [fileURLToPath(new URL("node.mjs", import.meta.url))], { env: { ...process.env, PORT: "0" }, stdio: ["ignore", "pipe", "inherit"] });
  try {
    const url = await new Promise((done) => child.stdout.once("data", (d) => done(/http:\S+/.exec(String(d))[0])));
    const ask = async (path, body, from = "192.0.2.9") => {
      const a = await fetch(url + path, { method: "POST", body, headers: { "x-forwarded-for": "1.1.1.1, " + from } });
      return [a.status, await a.text()];
    };
    assert.equal(await (await fetch(url)).text(), "meeting point: ok\n");
    assert.deepEqual(await ask("v1/host", `room=${R}&card=${D}&box=${B}`), [200, "ok 5\n"]);
    assert.deepEqual(await ask("v1/join", `room=${R}`), [200, `ok 5\n${D}\n`]);
    assert.match(await (await fetch(url + "stats")).text(), / 1 0 1\ntotal 1 0 1\n$/);
    assert.deepEqual(await ask("v1/join", "x".repeat(100_000)), [400, "bad\n"]);
    let last;
    for (let i = 0; i < 100; ++i) last = await ask("v1/join", `room=${R}`);
    assert.equal(last[0], 429);
    assert.equal((await ask("v1/join", `room=${R}`, "192.0.2.10"))[0], 200);
  } finally {
    child.kill();
  }
});
console.log(`${checks} checks passed`);
