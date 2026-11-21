# C1 manual check — BreadCall guests as cameras (owner)

A person does this with **two real remote guests**; it is not self-certified (roadmap C1 row, design §9). The
automated acceptance (`tests/e2e_c1_test.cpp`) drives synthetic publishers against a local LiveKit; this checklist is
the human gate on real guests and the full stage pipeline.

## Setup

- A reachable BreadCall room and two guests joining it with the normal BreadCall web client.
- In BreadCall room settings, copy the **BreadCamera link** (room id + receiver key).
- In BreadCamera, Add camera → **BreadCall room**, paste the link. The Room ID and Key fill in; the server stays
  `https://call.bmsolutions.vn` (under Advanced if the deployment differs). No token, no `wss://` URL, no slot field.
- One room source per room: every guest in the room becomes its own BreadCamera camera automatically, named
  `<room name> · Guest N`. Give any of those cameras effects (Matte, Background, Colour) as with any other camera.

## Steps

1. **Every guest appears on its own.** With two guests in the room, both appear as separate BreadCamera cameras and
   are live; enable Matte + Background on one guest camera and see the effect applied to that guest's picture (and
   audio meters move for that camera).
2. **Only guests are imported.** A guest who has not joined does not appear; when they join, their camera appears.
   The return feed (`program` / `program-audio`) and a director's camera never become BreadCamera cameras.
3. **Slot 2 stays slot 2 across a guest change.** With Guest 2 live, have that person leave and a **different** guest
   join slot 2. The Guest 2 camera comes back live with the new person's picture — the camera, its effects and its
   tally do not change position, and no new camera is added.
4. **BreadCamera sends nothing back.** In the BreadCall room, BreadCamera's receiver does not appear as a normal
   participant (hidden) and publishes no camera or microphone track. Guests see no return picture or audio from
   BreadCamera, and cannot hear or see it.
5. **Record**: date, room, guests (who/what device), which steps passed, and anything that looked wrong (delay, a
   guest that never appeared, effects that did not apply). Also record a wrong-key check (the room refuses with
   "Wrong room ID or key" and no camera retries) and a **Change key** check after regenerating the receiver key in
   BreadCall (the room reconnects).