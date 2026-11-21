# BreadCall Room Source Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The operator adds a BreadCall room with **room ID + key** (server defaults to `https://call.bmsolutions.vn`); BreadCamera imports every guest as its own camera automatically, keyed by slot, and never imports the return feed or directors.

**Architecture:** A show-level *room source* holds server, room and key (key DPAPI-encrypted like `passphrase`). A `BreadCallHub` per room source trades the key for a receiver token over WinHTTP (`POST /api/rooms/{room}/receiver-access`), runs **one** `lkc::Client` with no participant filter, and fans samples out by publisher identity to the slot inputs that registered with it. Its roster events tell the `CommandRouter` to add a camera for each `guest_N` slot the first time it is seen. One connection per room matters: `lkc` joins with `auto_subscribe=1`, so a connection per slot would download every guest once per slot.

**Tech Stack:** C++20 (MSVC, VS 2026), `lkc` (libdatachannel), WinHTTP (Windows, no new dependency), nlohmann::json, doctest; React UI in `ui/` (Vitest).

**Spec:** `F:\Coding\BreadMedia\Breadcall\docs\superpowers\specs\2026-11-22-room-access-and-members-design.md`, section "BreadCamera access (receiver key)" — binding. The BreadCall side is live: `POST https://call.bmsolutions.vn/api/rooms/{idOrSlug}/receiver-access` body `{"key","deviceId"?}` → 200 `{success, roomId, url, token, identity, expiresAt}` (`url` is absolute `wss://…/livekit`); 401 `{"error":"Wrong room ID or key"}`; 429 `{"error":"Too many tries. Wait a minute and try again."}` (5 failures/min/IP).

## Global Constraints

- Imported: only participants whose identity is exactly `guest_<N>`, N in 1..8. Never `node_*` (return feed: `program`, `program-audio`), `director_*`, `breadcamera_*`, or anything else.
- One `lkc::Client` per room source, shared by all its slot cameras.
- A camera is created the first time its slot is seen and is kept when the slot empties (shown Offline "no guest"), so effects, outputs and position survive a guest change. Cameras are named `<room source name> · Guest <N>`; the room source name defaults to the room ID.
- The key is a secret: add `"key"` to `kSecretKeys` (`src/core/show.h`), so it is DPAPI-encrypted on save and redacted in `getShow`.
- Exchange the key on **every** connect and reconnect; never persist a token.
- Error codes (new, in `ErrorInfo.code`): `breadcall-key` (401: "Wrong room ID or key. Check them in BreadCall room settings.") — terminal until the key changes; `breadcall-rate` (429) — retry after 60 s; `breadcall-unreachable` (network/5xx) — retry with the existing backoff.
- Legacy inputs `{kind:"breadcall", params:{url, token, slot}}` in existing show files keep working unchanged. The Add Camera dialog no longer offers them.
- `deviceId` sent to `receiver-access`: a stable per-room-source random id stored in the room source (so BreadCall shows one `breadcamera_<id>` per room, not a new one each reconnect).
- Match existing code: `bc::` types, `nlohmann::json`, doctest, the lkc threading contract in `src/io/lkc/lkc.h` (callbacks never block, never destroy the Client).
- Commit style as in recent `git log`; heredoc commit messages.

## Review Focus

1. A guest leaves and a different person joins the same slot → the same camera comes back live; no second camera is added. (Task 4 test `same slot, new guest, same camera`.)
2. The return feed (`node_agent` publishing `program`) and a director's camera are in the room → no camera for either. (Task 2 test `guestSlot ignores everything but guest_1..8`, Task 4 test `roster with node and director adds nothing`.)
3. Wrong key → every camera of that room shows `breadcall-key` and the hub stops retrying (no lockout loop against the 5/min limit). (Task 3 test `401 is terminal, 429 waits 60 s`.)
4. Removing the room source while its cameras are live → no deadlock: inputs unregister from the hub off the lkc worker. (Task 4 test `removeBreadCallRoom while live returns promptly`.)
5. `getShow` and the saved show never contain the key in plain text. (Task 1 test `room source key is a secret`.)

---

### Task 1: Show model — room sources

**Files:** `src/core/show.h`, `src/core/show.cpp` (JSON in/out, `kSecretKeys`), `tests/show_test.cpp` (or the existing show test file — `git grep -l showFromJson tests`).

**Interfaces — Produces:**
```cpp
struct BreadCallRoomSource {
  std::string id;          // newId()
  std::string name;        // shown in camera names; default = room
  std::string server = "https://call.bmsolutions.vn";
  std::string room;        // BreadCall room id or slug
  std::string key;         // secret
  std::string deviceId;    // random, stable for this source
  bool operator==(const BreadCallRoomSource&) const = default;
};
// Show gains: std::vector<BreadCallRoomSource> breadcallRooms; (JSON key "breadcallRooms", absent = empty)
```
Slot cameras use `InputConfig{kind:"breadcall", params:{"roomSource": <id>, "slot": N}}`.

- [ ] **Step 1: Failing tests:** round-trip a show with one room source; old show files without `breadcallRooms` load; `room source key is a secret` (Encrypt mode writes `{"$dpapi":…}`, Redact mode never contains the plain key).
- [ ] **Step 2: Run** the verification command → FAIL. **Step 3: Implement.** **Step 4: Run** → PASS. **Step 5: Commit** `feat: show holds BreadCall room sources`

---

### Task 2: lkc delivers identities and the roster

**Files:** `src/io/lkc/lkc.h`, `src/io/lkc/lkc.cpp`, `tests/lkc_test.cpp`; Create `src/io/breadcall_identity.h` (header-only) + test.

**Interfaces — Produces:**
- `VideoSample::identity` and `AudioSample::identity` (`std::string`, the resolved publisher; empty if unresolved).
- `void Client::onParticipants(std::function<void(std::vector<std::string> identities)> cb);` — the full current set of remote identities, called on the worker after every join/ParticipantUpdate that changes it; registering replays the last set (same rule as `onState`).
- `std::optional<int> bc::guestSlot(std::string_view identity)` — `"guest_3"` → 3; `guest_0`, `guest_9`, `guest_03`, `guest_`, `node_agent`, `director_x`, `breadcamera_x` → nullopt.

- [ ] **Step 1: Failing tests:** `guestSlot ignores everything but guest_1..8`; lkc unit tests (use the existing parse/fake-signal seams in `lkc_test.cpp`) that a sample carries its publisher identity and that a participant leaving updates the roster.
- [ ] **Step 2–4:** fail → implement (identity is already resolved for the subscribe filter, `resolveIdentity`; reuse it; roster from the same ParticipantInfo handling around `case 5`) → pass. Existing single-guest filtering (`subscribe`) keeps working for legacy inputs.
- [ ] **Step 5: Commit** `feat: lkc reports who published each sample and who is in the room`

---

### Task 3: Key exchange over WinHTTP

**Files:** Create `src/io/breadcall_access.h/.cpp`, `tests/breadcall_access_test.cpp`; `CMakeLists.txt` (link `winhttp`).

**Interfaces — Produces:**
```cpp
struct ReceiverGrant { std::string url, token; };
struct AccessResult { std::optional<ReceiverGrant> grant; std::optional<ErrorInfo> error; bool terminal = false; std::chrono::seconds retryAfter{0}; };
AccessResult parseReceiverAccess(int httpStatus, std::string_view body);          // pure
AccessResult requestReceiverAccess(const std::string& server, const std::string& room,
                                   const std::string& key, const std::string& deviceId);  // WinHTTP POST
```
URL: `server` (trailing `/` trimmed) + `/api/rooms/` + percent-encoded `room` + `/receiver-access`, JSON body `{"key","deviceId"}`, 10 s timeouts, TLS validation on (never disabled).

- [ ] **Step 1: Failing tests** for `parseReceiverAccess`: 200 with url/token → grant; 200 missing token → `breadcall-unreachable`, not terminal; `401 is terminal, 429 waits 60 s` (401 → `breadcall-key`, terminal; 429 → `breadcall-rate`, retryAfter 60 s); 500 → `breadcall-unreachable`, retryable; non-JSON body → `breadcall-unreachable`.
- [ ] **Step 2–4:** fail → implement → pass. `requestReceiverAccess` itself is exercised only by the acceptance check (Task 6).
- [ ] **Step 5: Commit** `feat: trade a BreadCall receiver key for a token`

---

### Task 4: BreadCallHub, slot inputs, auto-added cameras

**Files:** Create `src/io/breadcall_hub.h/.cpp`, `tests/breadcall_hub_test.cpp`; modify `src/io/breadcall_input.h/.cpp`, `src/engine/adapter_factory.cpp` (+ its header), `src/engine/command_router.cpp/.h`, `tests/command_router_test.cpp`, `tests/breadcall_input_test.cpp`.

**Interfaces — Produces:**
- `class BreadCallHub` — one per room source, owned by a registry in the adapter factory (`BreadCallHub& hubFor(const BreadCallRoomSource&)`; dropped when no input and no router listener uses it). It owns: a worker thread; the exchange (`requestReceiverAccess`, injectable `std::function` for tests); one room client (injectable factory returning an interface with `onVideo/onAudio/onState/onParticipants` — `lkc::Client` adapted); per-slot sinks.
  - `void attach(int slot, SlotListener*)` / `void detach(int slot, SlotListener*)` — safe from any thread except an lkc callback; `detach` returns only when no callback for that listener is running.
  - `void onRoster(std::function<void(std::vector<int> slots)>)` — slots present now, delivered from the hub's worker, never from an lkc callback.
  - Errors from Task 3 are forwarded to every attached slot as their state.
- `BreadCallInput` gains a constructor `(GpuDevice&, TexturePool&, BreadCallHub&, int slot)`; decode path unchanged; the legacy `(url, token, slot)` constructor stays.
- Router commands:
  - `addBreadCallRoom {server?, room, key, name?}` → validates (room 1..200 chars, key 1..64, server `https://` or `http://`, 1..512), does one `requestReceiverAccess` and refuses with its message on `breadcall-key`/`breadcall-rate`, then stores the source (new `id`, random `deviceId`) → `{id}`.
  - `updateBreadCallRoom {id, key?, name?, server?}`; `removeBreadCallRoom {id}` → removes the source **and** its slot cameras.
  - Roster handling: for each slot with no camera whose input is `{roomSource:id, slot:N}`, add `CameraConfig{name: "<name> · Guest N", input: …}` through the same path as `addCamera` and `fx_.showChanged`.
  - `validateInput` for `kind:"breadcall"` accepts either the legacy `{url, token, slot}` or `{roomSource, slot}` where `roomSource` must exist in the show.

- [ ] **Step 1: Failing tests** (fake client + fake exchange):
  - hub: one client for three attached slots; samples from `guest_2` reach only slot 2; samples from `node_agent` reach nobody; 401 from the exchange puts every slot in `breadcall-key` and no second exchange happens until `updateBreadCallRoom` changes the key; 429 waits 60 s (inject the clock).
  - router: `roster with node and director adds nothing`; roster `[1,3]` adds two cameras named `Studio · Guest 1` and `Studio · Guest 3`; `same slot, new guest, same camera` (roster `[1]`, `[]`, `[1]` → still one camera, same id); `removeBreadCallRoom while live returns promptly` (completes within 2 s with an attached, streaming fake); `addBreadCallRoom` with a wrong key returns the 401 message and stores nothing.
- [ ] **Step 2–4:** fail → implement → pass. The roster → router hop must not run on the lkc worker (lkc threading contract) and must not hold the hub lock while calling the router.
- [ ] **Step 5: Commit** `feat: a BreadCall room imports its guests as cameras`

---

### Task 5: UI — add a BreadCall room

**Files:** `ui/src/dialogs/AddCameraDialog.tsx` + test, `ui/src/errors.ts` + test; the camera list / settings component that lists sources (`git grep -n "removeCamera" ui/src` to find it) + test.

- [ ] **Step 1: Failing tests:**
  - The `breadcall` kind shows **Room ID** and **Key** only; **Server** sits under "Advanced" prefilled `https://call.bmsolutions.vn`. No URL, token or slot fields.
  - Pasting a BreadCall link `https://call.bmsolutions.vn/room/morning-x7#receiver=abcd-efgh` into Room ID fills Room ID `morning-x7`, Key `abcd-efgh` and Server `https://call.bmsolutions.vn`.
  - Submit sends `addBreadCallRoom {server, room, key, name}` (name defaults to the room ID); a server error shows inline (e.g. "Wrong room ID or key").
  - Copy below the form: "Every guest in the room appears as its own camera. The return feed is never imported."
  - The sources list shows each room source with **Change key** and **Remove room** (confirm: "Removes the room and its guest cameras.").
  - `errors.ts` maps `breadcall-key`, `breadcall-rate`, `breadcall-unreachable` to plain sentences.
- [ ] **Step 2–4:** fail → implement → pass: `cd ui && npm test && npm run build`.
- [ ] **Step 5: Commit** `feat: add a BreadCall room with its ID and key`

---

### Task 6: Acceptance (owner judges)

- [ ] Extend `tests/e2e_c1_test.cpp` (local LiveKit, synthetic publishers): publishers `guest_1`, `guest_2`, `node_agent` (`program`) and `director_x` with a fake exchange that returns a local token → exactly two cameras appear, each live with its own guest's picture. Record numbers in the report; do not mark it passed.
- [ ] Update `docs/superpowers/manual-checks/c1-breadcall.md`: setup becomes "In BreadCall room settings, copy the BreadCamera link; in BreadCamera, Add camera → BreadCall room, paste it." Steps 1–5 keep their intent (all guests appear on their own, slot stays slot, nothing sent back).
- [ ] Commit `test: BreadCall room source acceptance and manual check`
