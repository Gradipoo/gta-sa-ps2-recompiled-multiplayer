// The meeting point's whole logic (README.md), the same on Cloudflare (worker.mjs) and on any computer with Node (node.mjs).
//
// Two games that cannot find each other leave sealed boxes here: the host a card (its name, how many play) and one with its addresses,
// each guest one with its own addresses. A guest gets the card first, the host's addresses only for its own. The boxes are encrypted with a key made from the join code, which this server never gets. It sees: a room number made from the code
// with a slow hash, the size of the boxes (always the same), and the address a request comes from, like every web server.
// No names, no accounts, no log. A room is forgotten kRoomMs after its host's last sign of life, a guest's box after kGuestMs.
//
//   POST /v1/host   room=R&card=C&box=B   opens or renews a room   ok SECONDS / one line for each guest's new box
//   POST /v1/join   room=R                asks what game it is     ok SECONDS / card         none: no such room
//   POST /v1/join   room=R&guest=G&box=B  wants in                 ok SECONDS seen|waiting / the host's box
//   POST /v1/gone   room=R                the host has ended       ok
//   GET  /stats                           how much it is used      one line a day: plain totals, for everybody to read
// SECONDS: when to ask again. Everything is lower case hex: R 32 digits, G 16, C kCardDigits, B kBoxDigits.

export const kBoxDigits = 272, kCardDigits = 176;
export const kMostBytes = 600;
export const kRoomMs = 150_000, kGuestMs = 30_000;
const kMostRooms = 2000, kMostGuests = 8;
export const kStatsMs = 60_000; // an answer to /stats is used again that long
const kSameGuestMs = 60_000;
const kPerAddress = 90, kTogether = 1500; // requests a minute
const kBusyMs = 3 * 60_000, kOftenS = 5, kSeldomS = 30; // a host asks often while friends are likely to come; a room outlives a lost renewal

const kForm = new RegExp(`^room=([0-9a-f]{32})(?:(?:&guest=([0-9a-f]{16})|&card=([0-9a-f]{${kCardDigits}}))&box=([0-9a-f]{${kBoxDigits}}))?$`);

// { what, room, ... } or null: not a request this server knows
export function parse(path, body) {
  const m = body.length <= kMostBytes && kForm.exec(body);
  if (!m) return null;
  const [, room, guest, card, box] = m;
  if (path === "/v1/host" && card) return { what: "host", room, card, box };
  if (path === "/v1/join" && !card) return { what: "join", room, guest, box };
  if (path === "/v1/gone" && !box) return { what: "gone", room };
  return null;
}

// who asks, for the limit: an IPv4 address, or the first half of an IPv6 one (one home has all of that)
export function askerOf(address) {
  return address.includes(":") && !address.includes(".") ? address.split(":").slice(0, 4).join(":") : address;
}

export class Rooms {
  // room -> { since, until, card, box, guests: { G: { until, box, seen } } }. `changed`: the rooms to write to a disk, if there is one
  rooms = new Map();
  changed = new Set();
  // "2026-12-17" (UTC) -> { games, guests, most }: totals, nothing about anybody. `countedAnew`: the days to write to a disk
  days = new Map();
  countedAnew = new Set();
  #asked = new Map();
  #minute = 0;
  #perAddress;

  constructor(perAddress = kPerAddress) {
    this.#perAddress = perAddress;
  }

  #tooMany(from, now) {
    const minute = Math.floor(now / 60_000);
    if (minute !== this.#minute) (this.#minute = minute), this.#asked.clear();
    const one = (this.#asked.get(from) ?? 0) + 1, all = (this.#asked.get("") ?? 0) + 1;
    if (one > this.#perAddress || all > kTogether) return true; // not counted: one address alone cannot use up what all have together
    this.#asked.set(from, one), this.#asked.set("", all);
    return false;
  }

  #count(now, what) {
    const name = new Date(now).toISOString().slice(0, 10);
    let day = this.days.get(name);
    if (!day) this.days.set(name, (day = { games: 0, guests: 0, most: 0 })); // every day stays: some ten thousand numbers in ten years
    if (what) ++day[what];
    let open = 0;
    if (what !== "guests") for (const room of this.rooms.values()) open += room.until > now;
    if (!what && open <= day.most) return;
    day.most = Math.max(day.most, open);
    this.countedAnew.add(name);
  }

  // the newest day first, all of them, then everything together
  stats() {
    const lines = [...this.days].sort().reverse().map(([name, d]) => `${name} ${d.games} ${d.guests} ${d.most}`);
    const all = { games: 0, guests: 0, most: 0 };
    for (const d of this.days.values()) (all.games += d.games), (all.guests += d.guests), (all.most = Math.max(all.most, d.most));
    return ["day(UTC) games guests most_games_at_once", ...lines, `total ${all.games} ${all.guests} ${all.most}`].join("\n") + "\n";
  }

  // forgets what is over; true: something is left
  tidy(now) {
    for (const [name, room] of this.rooms) if (room.until <= now) this.rooms.delete(name), this.changed.add(name);
    if (this.rooms.size) this.#count(now); // a game that runs past midnight is one of the new day's "at once"
    return this.rooms.size > 0;
  }

  // `ask` from parse(); [HTTP status, text]
  answer(ask, from, now) {
    if (this.#tooMany(from, now)) return [429, "busy\n"];
    let room = this.rooms.get(ask.room);
    if (room && room.until <= now) this.rooms.delete(ask.room), this.changed.add(ask.room), (room = undefined);
    if (ask.what === "gone") {
      if (this.rooms.delete(ask.room)) this.changed.add(ask.room);
      return [200, "ok\n"];
    }
    if (ask.what === "host") {
      const opens = !room;
      if (opens) {
        if (this.rooms.size >= kMostRooms) this.tidy(now);
        if (this.rooms.size >= kMostRooms) return [429, "busy\n"];
        this.rooms.set(ask.room, (room = { since: now, until: 0, card: "", box: "", guests: {} }));
      }
      let write = room.box !== ask.box || room.card !== ask.card || room.until - now < kRoomMs / 2; // not every renewal is written to the disk
      (room.card = ask.card), (room.box = ask.box);
      if (write) room.until = now + kRoomMs;
      if (opens) this.#count(now, "games");
      const boxes = [];
      let guests = 0;
      for (const [name, g] of Object.entries(room.guests)) {
        if (g.until <= now) { delete room.guests[name]; write = true; continue; }
        ++guests;
        if (!g.seen) boxes.push(g.box), (g.seen = write = true);
      }
      if (write) this.changed.add(ask.room);
      const often = guests > 0 || now - room.since < kBusyMs;
      return [200, [`ok ${often ? kOftenS : kSeldomS}`, ...boxes].join("\n") + "\n"];
    }
    if (!room) return [404, "none\n"];
    if (!ask.guest) return [200, `ok ${kOftenS}\n${room.card}\n`];
    const before = room.guests[ask.guest];
    if (!before || before.until <= now) {
      for (const [name, g] of Object.entries(room.guests)) if (g.until <= now) delete room.guests[name];
      if (Object.keys(room.guests).length >= kMostGuests) return [429, "busy\n"];
    }
    // Who tries again has a new number, and nothing here can tell two guests apart: who comes within a minute of the last one counts as the same
    if (!before) {
      if (!(now - room.tried < kSameGuestMs)) this.#count(now, "guests");
      room.tried = now;
    }
    const seen = before?.seen && before.box === ask.box; // the host has had it
    room.guests[ask.guest] = { until: now + kGuestMs, box: ask.box, seen: !!seen };
    this.changed.add(ask.room);
    return [200, `ok ${kOftenS} ${seen ? "seen" : "waiting"}\n${room.box}\n`];
  }
}
