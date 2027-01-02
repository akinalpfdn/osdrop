# Decisions

This file tracks all non-trivial technical decisions made during this project.
Entries are append-only. The stack itself is specified in `DEVPLAN.md`; only deviations and
choices the plan leaves open are logged here.

---

## 2026-11-02 — Repository visibility, branch flow and work tracking
**Chosen:** User decision: public GitHub repository `akinalpfdn/osdrop`, with the same care as Osplay. Every DEVPLAN phase is developed on its own branch (`feature/phase-XX-<slug>`) and lands through a pull request that the user merges once CI is green. Progress is tracked only in `.claude/phases/` and this file.
**Alternatives:** Private repository until MVP; committing to `main`; Lore work items.
**Why:** Matches the sibling project, whose flow worked; public repositories get unlimited Actions minutes; a PR per phase is a reviewable, revertable unit that matches the phase gates.
**Trade-offs:** Work is visible before it is usable; every phase needs a PR round-trip.
**Revisit if:** Outside contributors need a different integration model.

---

## 2026-11-02 — Production grade from the first phase
**Chosen:** User decision: no proof-of-concept or spike code. Platform risks (input capture and injection, drag capture and promise drags on both platforms) are retired by Phases 1–4, which build the production modules and end with a go/no-go gate.
**Alternatives:** Throwaway spikes in `spikes/` before implementation phases.
**Why:** Spike code tends to survive into the product untested; building the real modules behind interfaces gives the same answer and keeps the work.
**Trade-offs:** If a gate fails, more code is discarded than a spike would have produced.
**Revisit if:** A gate fails and the alternative approach is uncertain enough to need a cheap experiment first.

---

## 2026-11-02 — Code shared with Osplay is copied, not linked
**Chosen:** User decision: the reusable parts of Osplay's core (Noise handshake, cipher states, replay window, randomness injection, Asio transport base, control framing, utilities) are copied into Osdrop at one recorded Osplay commit in Phase 6, adapted (names, labels, prologue) and owned by Osdrop from then on. The source commit is recorded here when the copy happens; provenance is noted in `docs/THIRD_PARTY.md`.
**Alternatives:** A third repository with the shared library used by both projects as a submodule; Osplay as a submodule of Osdrop.
**Why:** The shared pieces are small and stable, and the protocols differ (video streams versus input, drags and files). A shared library would tie the two products' release cycles together and force a refactor of a shipped product; a whole-Osplay submodule would pull in an unrelated product and break on its protocol changes.
**Trade-offs:** A security fix has to be applied in both repositories; the copies can drift.
**Revisit if:** The copied code keeps needing the same changes in both projects.

---

## 2026-11-02 — Any number of computers in a free arrangement
**Chosen:** User decision: a group holds up to 8 computers placed freely in one shared arrangement (like a display arrangement), in every direction (Mac ↔ PC, Mac ↔ Mac, PC ↔ PC). Whichever computer's mouse and keyboard are in use drive the others.
**Alternatives:** Exactly two computers.
**Why:** Covers every desk the user has (two Macs, two PCs) and avoids a later protocol and UI change for a third computer.
**Trade-offs:** Needs group membership, a replicated arrangement and a full mesh of sessions from the start.
**Revisit if:** Real use shows groups larger than 8.

---

## 2026-11-02 — First-release scope
**Chosen:** User decision: the first release has cursor and keyboard crossing, file and folder drag and drop, a shared clipboard for text and images, and file copy-paste between computers. Dragging text selections and images, and control of the Windows lock screen and UAC prompts, are post-MVP.
**Alternatives:** Including text and image dragging and secure-desktop control in the first release.
**Why:** Copy-paste of text, images and files is what users expect next to dragging; the other two add platform work (rich drag formats, a secure-desktop input path) that the first release can do without.
**Trade-offs:** A locked PC cannot be unlocked from another computer's keyboard in the first release.
**Revisit if:** Users ask for the deferred items.

---

## 2026-11-02 — Windows input runs as SYSTEM in the user's session
**Chosen:** `OsdropService` (LocalSystem) launches `OsdropInput.exe` with a SYSTEM token into the active console session; only hooks, cursor parking and injection run there. Networking, protocol parsing, files, clipboard and drag and drop stay in the user's medium-integrity app, which talks to the input process over a per-session pipe (ACL: session user and SYSTEM; client image path verified; injection accepted only during active control).
**Alternatives:** Everything in the user's process (no control over elevated windows such as Task Manager, admin terminals and installers, and capture fails while one is focused); `uiAccess` (requires an Authenticode-signed binary, which the project does not have); the whole engine as SYSTEM.
**Why:** UIPI blocks both hooks and injection for elevated windows from a medium-integrity process; a production tool has to work over them. Keeping the network-facing code at medium integrity means a protocol bug never runs as SYSTEM, and OLE drag and drop only works between processes of the same integrity. The same service later carries secure-desktop support.
**Trade-offs:** A privileged component and an install-time service; malware already running as the user could try to drive elevated windows through the pipe (mitigated, documented in `docs/SECURITY_MODEL.md`).
**Revisit if:** A code-signing certificate allows `uiAccess` instead.

---

## 2026-11-02 — Crossing by pushing through the edge
**Chosen:** User decision (from the product description): the cursor crosses after being held at an edge and pushed for about one second; the push time is a setting, and immediate crossing is offered.
**Alternatives:** Immediate crossing as the default; crossing only with a modifier key.
**Why:** Prevents accidental crossings when aiming at an edge or a corner, as Universal Control does.
**Trade-offs:** Deliberate crossings take a moment; the default is tuned in Phase 12 on real hardware.
**Revisit if:** The default feels slow in daily use.

---

## 2026-11-02 — Branch and tag protection
**Chosen:** As in Osplay: ruleset "main protection" blocks deletion, force push and any direct update of `main`, and requires a pull request with green `macOS`, `macOS sanitizers` and `Windows` checks; ruleset "release tag protection" applies the same to creating, moving and deleting `v*` tags. The repository admin role (only `akinalpfdn`) bypasses both.
**Alternatives:** Legacy branch protection; no bypass; requiring only the `macOS` and `Windows` checks as Osplay does.
**Why:** Outside contributors work through forks and PRs; merging stays with the owner. The sanitizer job exists from the first phase here, so it is required too.
**Trade-offs:** The bypass also applies to tools acting with the owner's credentials, so PR-per-phase stays a working rule rather than something GitHub enforces against the owner.
**Revisit if:** Another person gets write access, or releases need technically immutable tags.

---

## 2026-11-02 — User decision: a guard process gives the cursor back when Osdrop hangs
**Chosen:** `OsdropCaptureGuard`, a Foundation-only tool embedded in `Contents/MacOS`, is started with the event tap and reads one-byte messages on its standard input: arm when capture starts, a heartbeat on every healthy watchdog check (every 100 ms), disarm when capture ends. Armed and silent for 2 seconds, it sends SIGKILL to Osdrop; closing Osdrop's window server connection makes macOS show and release the cursor. Capture refuses to start when the guard cannot run. The in-app watchdog also ends a capture when the event tap stays disabled for three checks.
**Alternatives:** Documenting Force Quit (⌥⌘⎋) as the way out; deferring the problem to Phase 18.
**Why:** Phase 1 measured it: with Osdrop stopped (`SIGSTOP`) during capture, the cursor stayed hidden and frozen for as long as the app was stopped, because the freeze and the hidden state belong to Osdrop's own connection. The in-app watchdog cannot help when every thread is stuck. Leaving the user without a mouse breaks the input safety invariants, and a Force Quit escape depends on the keyboard still working and on the user knowing it.
**Trade-offs:** One more process; a hung Osdrop is ended instead of waited for (it was not answering anyway). The guard's timeout must stay above the in-app watchdog's, so a hung main thread is still handled inside the app first.
**Revisit if:** macOS offers a way to freeze and hide the cursor that ends with the process's responsiveness rather than its connection.

---

## 2026-11-02 — App Nap is held off while the event tap runs
**Chosen:** `EventTapCapture` holds a `userInitiatedAllowingIdleSystemSleep` + `latencyCritical` activity from `start` to `stop`; the guard runs at user-interactive quality of service.
**Alternatives:** Relying on the app being frontmost during capture.
**Why:** A guard test in the windowless test host took 5 min 49 s instead of 2.8 s: App Nap delayed its timers by minutes. In Osdrop the same delay would make the watchdog late and could let the guard end a healthy app. Capture cannot rely on Osdrop being frontmost, because macOS 14 may refuse to activate it.
**Trade-offs:** Slightly higher energy use while the tap runs; system sleep is still allowed.
**Revisit if:** Input observation moves to a component that App Nap does not apply to.

---

## 2026-11-03 — User decision: core phases before the Windows gates
**Chosen:** With the Windows PC away, Phases 5–9 (protocol, crypto, sessions and mesh, group membership, layout and crossing) run before Phases 3 and 4 (Windows input process and drag bridge). Phases 3 and 4 run when the PC is back, and both must be done before Phase 10.
**Alternatives:** Writing Phase 3 as code only and leaving its hardware gate open; pausing until the PC is back.
**Why:** Phases 5–9 live in `core` and are verified completely on the Mac and in CI; none depends on how Windows captures input. Writing Windows input code without its gate would pile up work that a failed gate could invalidate.
**Trade-offs:** The Windows go/no-go gates are answered later, so a Windows design change would be found after the core is built (the core does not depend on it).
**Revisit if:** The PC comes back before Phase 9 ends; Phase 3 can then start at the next phase boundary.

---

## 2026-11-03 — Protocol code copied from Osplay
**Chosen:** The codec scaffolding is copied from Osplay commit `35046970f99c145d1b3e549d2362897c114af733` (its `main` on 2026-10-31) and adapted to the `osdrop` namespace: `util/expected.hpp`, `protocol/byte_io.hpp` (with `i64` added), the UTF-8 rules in `protocol/text.cpp`, the codec layout (one struct per message, shared validation for encoder and decoder), the fixture manifest format and generator layout, the fuzz replay runner and the C API's validate/reencode pair. Messages, fields and rules are Osdrop's own.
**Alternatives:** Writing the scaffolding anew; sharing it with Osplay as a library.
**Why:** The copied pieces are small, reviewed and fuzzed in Osplay; the user chose copying with provenance over linking (2026-11-02).
**Trade-offs:** A bug found in these files must be fixed in both projects.
**Revisit if:** Either project changes these files in a way the other should follow.

---

## 2026-11-03 — Coordinates are bounded to ±2^28
**Chosen:** Every `coord` on the wire lies in −2^28…2^28 (1/16 point units, ±16,777,216 points); decoders reject values outside it.
**Alternatives:** Accepting the whole `i32` range and widening every geometric computation to 64 bits.
**Why:** Layout code adds an arrangement offset, a monitor origin and a size. With the bound, any sum of three coordinates fits an `i32`, so crossing and layout code (Phase 9) cannot overflow on hostile or corrupted input, and the bound is far beyond any real desktop.
**Trade-offs:** None in practice; a desktop larger than 16 million points cannot be described.
**Revisit if:** Never expected.

---

## 2026-11-03 — Symbolic links travel as link entries
**Chosen:** A folder's manifest lists links as their own entry kind; the link's content is its target path (1–4096 bytes), fetched like a file's content.
**Alternatives:** Following links on the sender (copying what they point to); leaving links out of the protocol.
**Why:** Following links can copy files from outside the dragged folder or loop forever; dropping them silently loses data. Sending them as links leaves the choice to the receiver, which knows its platform (Windows needs a privilege to create links).
**Trade-offs:** Receivers must handle a target that points outside the tree; how they do it is decided at the start of Phase 13 (DEVPLAN).
**Revisit if:** Phase 13 decides receivers never create links; the entry kind then stays for reporting what was skipped.

---

## 2026-11-03 — One fuzz target per decoder
**Chosen:** Separate libFuzzer targets for control messages, input datagrams, transfer messages (manifests included) and the TXT record parser, each run for 30 seconds in CI with its own corpus seeded from the fixtures. Every target checks that whatever decodes re-encodes to the same bytes.
**Alternatives:** One target that feeds every input to every decoder (Osplay's layout).
**Why:** Each decoder keeps its own coverage feedback and iteration rate; a single target would spend most of its time on prefixes that only one decoder accepts.
**Trade-offs:** Two minutes of CI time instead of one.
**Revisit if:** CI time becomes a constraint.

---

## 2026-11-03 — Crypto code copied from Osplay
**Chosen:** `core/src/crypto/{primitives,noise}` and the replay window and datagram sealing (now `input_crypto`), the identity C API, the random-source adapter, the Noise vector file and its extraction script, the crypto fuzz target and the Swift `DeviceIdentity`/`SystemRandom` wrappers are copied from Osplay commit `35046970f99c145d1b3e549d2362897c114af733`. Changes: the `osdrop` namespace, the `Osdrop control v1` prologue (Osplay's is empty), Osdrop's labels, keys for input datagrams and transfer streams instead of media, keyed BLAKE2b for per-stream keys, and session keys wiped on destruction. Monocypher 4.0.3 is vendored unmodified, checked against the release archive's SHA-256.
**Alternatives:** A new implementation; libsodium or the platforms' crypto libraries.
**Why:** The Osplay code reproduces the published Noise vectors and has been fuzzed; one C library builds identically on both platforms. The user chose copying with provenance (2026-11-02).
**Trade-offs:** A fix in either project must be checked against the other.
**Revisit if:** Monocypher publishes a security release, or Osplay changes these files.

---

## 2026-11-03 — Transfer stream IDs are split by handshake role
**Chosen:** The session's initiator opens transfer streams with odd IDs and the responder with even IDs; an ID is never reused within a session. Each direction of a stream uses the key derived from its sender's transfer base key and the stream ID.
**Alternatives:** IDs unique per direction only (the first draft); a random 16-byte stream nonce in TransferHello.
**Why:** With IDs unique only per direction, both sides could open a stream 1; frames each side sends would then use the same key on two connections whose counters both start at 0, reusing ChaCha20-Poly1305 nonces. Parity makes (direction, stream ID) unique without extra bytes on the wire.
**Trade-offs:** The session layer must enforce the parity; the codec cannot, as it does not know the role.
**Revisit if:** Streams need to be opened by a third party (not planned).

---

## 2026-11-03 — One I/O thread for the whole mesh
**Chosen:** `AsioNode` runs every connection, input socket and timer of a computer on one I/O thread owned by `core`; mesh and session logic stay sans-I/O. The timer waits for the mesh's next deadline instead of ticking. The session engine, control framing, clock offset estimator and traffic marking follow Osplay commit `35046970f99c145d1b3e549d2362897c114af733`; Asio 1.38.2 is vendored unmodified, checked against the release archive's SHA-256.
**Alternatives:** One thread per session (Osplay's layout); a thread pool.
**Why:** Up to seven sessions plus transfer streams fit easily in one thread (258 MB/s on loopback in a release build, control latency under 1 ms while a stream is saturated), and one thread means no locks in the mesh. A deadline timer lets an idle laptop sleep between heartbeats.
**Trade-offs:** A slow operation on the I/O thread delays every peer, so file reading and pasteboard work must stay off it (Phase 13 reads files on platform threads).
**Revisit if:** Profiling shows the I/O thread saturated during transfers.

---

## 2026-11-03 — Peer loss after 750 ms, session end after 10 s
**Chosen:** Heartbeats go out after 250 ms without traffic. A peer silent for 750 ms is reported unresponsive and input to and from it stops; the session itself closes only after 10 s of silence.
**Alternatives:** One timeout for both (1 s would tear down sessions on every Wi-Fi stall, 10 s would leave keys held for 10 s).
**Why:** The DEVPLAN requires peer loss detected within one second for input safety, and Osplay showed Wi-Fi stalls of several hundred milliseconds from AWDL. Separating the two keeps input safe without reconnect churn.
**Trade-offs:** Four small frames per second per idle peer.
**Revisit if:** Real Wi-Fi measurements show stalls longer than 750 ms that are not losses.

---

## 2026-11-03 — Session pairs: lower device ID dials, the same rule resolves duplicates
**Chosen:** The member with the lower device ID dials; the higher one dials too after 3 s without a session. When two connections between a pair authenticate, both keep the newer one if the same side dialled both, otherwise the one the lower device ID dialled, and close the other with a new Bye reason 7.
**Alternatives:** Both always dial and keep the first established; a coordinator.
**Why:** The rule is deterministic on both sides from facts both know, so they never close different connections; the fallback covers a computer that cannot see the other's advertisement. "Newer wins" for the same dialler replaces a connection the other side has already given up.
**Trade-offs:** A connection established moments earlier can be replaced in a dial race at startup.
**Revisit if:** Field logs show repeated duplicate closes.

---

## 2026-11-03 — Protocol fixes found while building sessions
**Chosen:** Transfer message types move to 0x81–0x88, SessionSetup gains `listen_port`, Bye gains reason 7 (duplicate connection).
**Alternatives:** Telling transfer streams apart by length; a second listener for transfer streams; learning the port from discovery.
**Why:** The shared listener must classify a connection by its first frame, and Hello and TransferHello both had type 0x01. A computer that was dialled knows its peer's address but not its listener. Closing a duplicate needs a reason that is neither an error nor a reconnect trigger.
**Trade-offs:** None; the protocol is not frozen before the first release.
**Revisit if:** —

---

## 2026-11-03 — Traffic marking on macOS only
**Chosen:** Input sockets are marked `NET_SERVICE_TYPE_VO` and control connections `NET_SERVICE_TYPE_SIG` on macOS; Windows sockets stay unmarked.
**Alternatives:** DSCP through qWAVE or a Group Policy QoS rule on Windows.
**Why:** Osplay measured that marking halves Wi-Fi loss on a Mac. On Windows, qWAVE marks only for administrators or with a policy the installer would have to add.
**Trade-offs:** Windows input datagrams get no Wi-Fi priority.
**Revisit if:** Windows loss measurements in Phase 18 call for it; the installer could then add a QoS policy.

---

## 2026-11-03 — The mesh's C API covers lifecycle, discovery and pairing only
**Chosen:** `osdrop_mesh_*` creates and destroys the mesh, feeds discovery, pairs, disconnects and reports peer state, statistics and log lines. Application messages, motion and transfer streams stay inside `core`, where Phases 8–14 consume them.
**Alternatives:** Raw message and stream functions for the platforms.
**Why:** The roster, layout, crossing and transfer engines live in `core`; platforms will never build protocol messages themselves, so a raw channel would be dead API.
**Trade-offs:** Phases 8–14 extend this API with typed functions as they arrive.
**Revisit if:** A platform feature needs a message `core` does not interpret.

---

## 2026-11-03 — The roster keeps one pairing and one revocation per device
**Chosen:** For each device the roster keeps its newest pairing and its newest revoked epoch; the device is a member while the pairing's epoch is higher. A revocation therefore covers every pairing up to its epoch.
**Alternatives:** A plain two-phase set of (device ID, epoch) pairs, where each revocation names one pairing.
**Why:** Merging stays a per-device maximum, so it converges in any order (property-tested over random operations and merges), and the roster never grows with re-pairings. A plain set would let an older, never-revoked pairing of the same device keep it in the group after its newest pairing was revoked.
**Trade-offs:** Revocations of devices that never come back are kept forever (20 bytes each; 255 fit in one message, more are split).
**Revisit if:** Groups accumulate enough revocations for the roster sync to matter.

---

## 2026-11-03 — Core decides trust; platforms only store the group state
**Chosen:** The group layer in `core` answers every trust query from its roster and hands its state to the platform as versioned bytes for the Keychain or DPAPI. The C API's trust callback, `osdrop_mesh_set_group` and `osdrop_mesh_disconnect` are gone; `group_changed`, `left_group`, members, revoke, leave and permissions replace them.
**Alternatives:** Keeping the roster in each platform and asking it per connection, as Phase 7's callback did.
**Why:** The merge and revocation rules are security decisions that must be identical on both platforms and are tested once in `core`. The platforms already store the identity key; the state belongs next to it.
**Trade-offs:** The state format is versioned, and a state from a newer Osdrop is refused rather than read.
**Revisit if:** A platform needs to inspect the roster without starting the mesh.

---

## 2026-11-03 — Only members speak for the group
**Chosen:** A RosterState is merged only from a current member and only for this computer's group. A computer in no group adopts a roster only from the computer it has just paired with, and only if it lists both of them with this computer's own key. A peer that advertises this group but is missing from the roster is refused with NOT_TRUSTED until a member's roster names it.
**Alternatives:** Accepting rosters from anyone who advertises the group ID.
**Why:** The group ID is public in every Bonjour record, so it proves nothing; trust comes only from users confirming a code with some member.
**Trade-offs:** A new member is refused by members that have not yet heard of it, for as long as the introduction takes to arrive; the mesh then dials it again.
**Revisit if:** Introductions turn out to be slow in practice (Phase 18 measurements).

---

## 2026-11-03 — Permissions are announced and enforced
**Chosen:** A computer clears the Capabilities bits of features it denies a member and sends Capabilities again in the established session when they change; independently, it refuses Enter (Refuse 3), drops input, forwarded drag offers and clipboard announcements, and answers clipboard requests with NOT_PERMITTED.
**Alternatives:** Only announcing (trusting peers to comply), or only enforcing (peers learn by being refused).
**Why:** Announcing lets a well-behaved peer avoid offering what will be refused (no wall at an edge the user is not allowed through); enforcing covers peers that do not comply.
**Trade-offs:** Capabilities is no longer a one-time setup message; receivers must replace it.
**Revisit if:** Another feature needs per-member permissions.

---

## 2026-11-03 — At most 8 members, one pairing prompt at a time
**Chosen:** A group takes at most 8 members (GROUP_FULL beyond that), and a computer shows one pairing code at a time (PEER_BUSY for others meanwhile). Two members adding computers at once may take a group past 8; nobody is removed then.
**Alternatives:** No limit; a strict limit enforced by removing members after a merge.
**Why:** Every member keeps a session with every other, so the mesh grows quadratically; 8 covers a desk or a small studio. One prompt at a time keeps a stranger on the LAN from flooding the user with codes. Removing members after a merge would be surprising and order-dependent.
**Trade-offs:** The limit can be exceeded by concurrent pairings.
**Revisit if:** Users ask for larger groups.

---

## 2026-11-03 — Monitors carry native rectangles on the wire
**Chosen:** ScreenReport gives each monitor a logical frame and a native rectangle (macOS points, Windows physical pixels). The controller moves a remote cursor in native units and between that computer's monitors as its system does; positions on the wire are native.
**Alternatives:** Logical frames only, with remote cursors moving in logical units and each endpoint converting.
**Why:** A Windows desktop with mixed scales has no logical space in which its monitors line up the way Windows moves the cursor between them; moving in logical units would make the cursor jump along every boundary between a 150% and a 100% monitor. The acceptance criterion asks for the platforms' own behaviour.
**Trade-offs:** 16 more bytes per monitor; the protocol changed before its first release (fixtures regenerated).
**Revisit if:** A platform appears whose cursor space is neither points nor pixels.

---

## 2026-11-03 — Core derives Windows logical frames
**Chosen:** `osdrop_layout_derive_frames` builds logical frames from physical rectangles and scales: the primary at its scaled origin, each touching monitor attached along the shared edge, starting as far along it as in pixels, scaled by the monitor it attaches to.
**Alternatives:** Dividing every rectangle by its own scale (leaves gaps and overlaps with mixed scales); one scale for the whole desktop (wrong sizes).
**Why:** The arrangement needs one rigid logical desktop per computer, with monitors that touch in pixels touching in points. The rule lives in core so it is tested on macOS and is the same for every Windows build.
**Trade-offs:** Rings of four or more monitors with mixed scales can come out with small overlaps; crossings still use each monitor's own conversion.
**Revisit if:** Users report arrangements that look wrong in the editor.

---

## 2026-11-03 — One layout document, newest wins, members place themselves
**Chosen:** The layout document is replaced as a whole; the newer (revision, author) wins and, for a repeated pair, the placements that sort first. A member missing from the document adds itself to the right of everything. Joining or leaving a group starts from an empty document. Editors publish only valid arrangements (INVALID_LAYOUT, code 31); receivers accept any well-formed one.
**Alternatives:** Per-placement merges; a designated member that places newcomers; refusing invalid documents on receipt.
**Why:** Arrangements are edited rarely and as a whole, so last writer wins is what users expect, and it converges in every order (property-tested, and fuzzed with repeated revisions). Self-placement needs no coordinator. Screens change after an arrangement is made, so validity cannot be a condition for accepting one.
**Trade-offs:** Two simultaneous edits keep only one. Newcomers that place themselves at once may each publish once more before the document settles.
**Revisit if:** The arrangement editor needs collaborative editing.

---

## 2026-11-03 — Edge push defaults: 1 s, 32 units, 300 ms pauses
**Chosen:** The cursor crosses after pushing against an edge with a neighbour for 1 s and 32 logical units, with no pause longer than 300 ms; immediate mode crosses at once.
**Alternatives:** Distance only (as some KVM tools do); time only.
**Why:** The user described crossing as pushing for about one second. The distance keeps a hand resting on a mouse at the edge from crossing; the pause limit lets a push continue across a short lift of the mouse.
**Trade-offs:** Defaults until Phase 12 makes them settings; values may change after the Phase 11 hardware runs.
**Revisit if:** Testing on the reference hardware feels slow or accidental.

---

## 2026-11-03 — The crossing engine stays inside core until Phase 11
**Chosen:** The C API gains screens, the arrangement, checks and Windows frame derivation; the crossing engine has no C API yet.
**Alternatives:** Exposing motion in and crossings out now.
**Why:** Phase 11 builds the controller around capture, Enter and Leave in core; the engine's shape for the platforms comes from that work, not before it.
**Trade-offs:** None for the platforms until Phase 11.
**Revisit if:** Phase 10 needs a crossing preview in the UI.

---

## 2026-11-03 — The Windows group logic is portable C++
**Chosen:** `GroupEngine` (starting the mesh from stored state, wiring DNS-SD to it, nearby computers, storing and advertising the group) lives in `windows/shared` behind small `Discovery` and `StateStore` interfaces; the engine DLL only adds DNS-SD, DPAPI, monitors and the C API.
**Alternatives:** Writing it inside the engine against Win32 directly.
**Why:** The PC is verified by CI only. Portable logic builds, lints and runs on the Mac, including two real meshes pairing over loopback, so most mistakes are found before a CI round.
**Trade-offs:** Two thin interfaces that only the engine implements.
**Revisit if:** The engine grows logic that cannot be separated from Win32.

---

## 2026-11-03 — Platforms pass every discovery to core and re-register on group changes
**Chosen:** The apps hand every Bonjour result to core, which dials only computers advertising its own group. When the group changes, the app withdraws its registration and registers again with the new `grp` value.
**Alternatives:** Filtering in the apps; updating the TXT record in place.
**Why:** One rule for whom to dial, in core. A new registration makes every browser see a removal and an addition and resolve the record again on both platforms' DNS-SD APIs, so members learn the new group and dial; Windows' DNS-SD has no record update.
**Trade-offs:** A short gap in the advertisement after each group change.
**Revisit if:** Browsers miss the change in practice (Phase 18 measurements).

---

## 2026-11-03 — Temporary pairing UI on both platforms
**Chosen:** A pairing window with the code and Pair / Don't Pair on both computers; members and nearby computers in the Mac menu and in a Windows window opened from the tray; a Mesh window in debug builds.
**Alternatives:** Building the final UI now.
**Why:** DEVPLAN keeps the final UI for Phases 16 and 17; Phase 10 needs only enough to pair, revoke and see the mesh on real hardware.
**Trade-offs:** Replaced later; strings and view models carry over.
**Revisit if:** The final UI starts earlier.

---

## 2026-11-03 — Received files are not marked
**Chosen:** User decision: received files get no quarantine attribute on macOS and no Mark of the Web on Windows.
**Alternatives:** Marking them as AirDrop and browsers do (DEVPLAN's default).
**Why:** The files come from the user's own computers in their own group, paired with a code; the user does not want Gatekeeper and SmartScreen prompts on their own files.
**Trade-offs:** A file that was itself downloaded on the sending computer loses its mark on the way; malware moved between one's own computers opens without the system's warning.
**Revisit if:** Groups come to include computers of other people.

---

## 2026-11-03 — Links inside folders are recreated only within their item
**Chosen:** User decision: a link inside a sent folder is recreated when its target names another entry of the same item, with the target rewritten to the mapped names; other links are skipped and counted, as are links Windows does not let the user create. A path offered as an item is followed when it is a link.
**Alternatives:** Following links on the sending side; recreating every link as it was; skipping all links.
**Why:** Following links can pull in whole trees from elsewhere, or loop. Recreating any target lets a sender plant links to places outside the destination. Within the item, links keep working after the copy, as in a Finder or Explorer copy of the folder.
**Trade-offs:** Links to things outside the item do not arrive; the user is told how many.
**Revisit if:** Users need links to shared locations (a network drive both computers mount).

---

## 2026-11-03 — File work on its own thread; the receiver pauses its stream
**Chosen:** Reading, hashing, writing and scanning run on one file thread per computer; results come back to the I/O thread. A receiver whose disk falls behind stops reading the stream (a new `pause_reading` in the transport), so TCP holds the sender back.
**Alternatives:** File I/O on the I/O thread; ranged requests as a window; a pool of file threads.
**Why:** The I/O thread carries input, and disk writes can block for tens of milliseconds under writeback. Pausing the socket bounds the receiver's memory without protocol changes, whereas ranged windows would make the sender hash the whole file for every range (ContentEnd covers the whole entry).
**Trade-offs:** One thread serializes all transfers' file work; a slow scan of a huge folder delays other transfers' reads.
**Revisit if:** Several simultaneous transfers stay below the throughput target (Phase 18).

---

## 2026-11-03 — A failed transfer removes everything it created
**Chosen:** On any failure, cancellation from either side, lost peer or quit, the receiver removes the temporaries and every file, link and folder the transfer created, newest first, before reporting the end.
**Alternatives:** Removing only the file being written and keeping finished ones.
**Why:** The phase's acceptance asks that cancelling leaves nothing behind, and a half-copied folder looks complete in Finder and Explorer while it is not.
**Trade-offs:** A large folder cancelled near its end must be sent again in full; there is no resume.
**Revisit if:** Users ask to resume large transfers.

---

## 2026-11-03 — The sender checks that a file did not change since the scan
**Chosen:** Before ContentEnd the sender compares the file's size and modification time with the manifest and sends IO_ERROR when they differ; digests computed once are reused for later requests of the entry.
**Alternatives:** Trusting the digest alone; snapshotting files before sending.
**Why:** The digest is computed from what is read, so it cannot tell a file that changed while it was being read; size and time can, at no cost. Reusing digests keeps a ranged request from rereading the whole file.
**Trade-offs:** A change that keeps both size and time (rare; tools that restore times) is caught by the receiver only when a cached digest no longer matches.
**Revisit if:** Snapshots become available (APFS clones, VSS) for the drag source.

---

## 2026-11-04 — Copies from other computers are fetched at once and written as real data
**Chosen:** User decisions after a spike on the M3 Air: Finder does not paste a file promise from the general pasteboard ("nothing to paste"), and macOS asked for a lazily provided `public.file-url` 0.03 s after it was written, before any paste (Handoff on, no clipboard manager running). So a copy on another computer is fetched in the background as soon as it is announced, within limits (text 16 MiB, images 64 MiB, files 512 MiB; settings in Phase 16), and written to the pasteboard or clipboard as real data once everything arrived; files are staged in a temporary folder and placed as file URLs (Mac) or CF_HDROP (PC). The same on both platforms (user, for Windows as well).
**Alternatives:** Lazy data providers and delayed rendering with on-demand fetches (DEVPLAN's plan); file promises; a File Provider extension on the Mac; OLE virtual files on Windows; no file paste on the Mac.
**Why:** Lazily provided data is requested at once on such Macs anyway, and a provider would block the main thread for the whole download. Real data never makes a paste wait and never hangs when the source disappears. Plain Win32 can be written without the PC; OLE virtual files could not be tried.
**Trade-offs:** Every copy is transferred even when it is never pasted (bounded by the limits). Copies over the limits do not reach the clipboard; drag and drop moves them. Explorer and Finder show progress only for the local copy from the staging folder.
**Revisit if:** Users copy large files often without pasting them, or Phase 18 measurements show the traffic matters.

---

## 2026-11-04 — Clip IDs from the wall clock make the newest copy win everywhere
**Chosen:** A copy's clip ID is microseconds since 1970, but always above every clip ID the computer has seen; members keep the copy with the highest (clip ID, device ID).
**Alternatives:** The last announcement to arrive wins; a vector clock.
**Why:** With arrival order, two copies made within a round trip leave members disagreeing. The rule needs no new fields (clip IDs were already "a new value for every change") and lets a copy made after hearing another win even on a computer whose clock runs behind.
**Trade-offs:** Of two copies made at nearly the same moment on computers whose clocks differ, the one with the later clock wins, not necessarily the one made last.
**Revisit if:** Users see a copy lose to an earlier one in practice.

---

## 2026-11-04 — Concealed copies are never read, and copies are read only while a member is connected
**Chosen:** A copy marked concealed or transient (nspasteboard.org types and older password manager types on the Mac; the exclusion and history/cloud formats on Windows) is not read at all; any copy is read only while a member that shares clipboards is connected.
**Alternatives:** Reading everything and filtering in core; marking sensitive copies on the receiving side.
**Why:** The acceptance requires that passwords never leave the computer; not reading them at all is the simplest guarantee. Not reading copies while alone avoids needless work and the Files and Folders prompt for copied files.
**Trade-offs:** A copy made while no member was connected is not shared when one connects later; copy again.
**Revisit if:** Users expect the clipboard to sync on connect.

---

## 2026-11-04 — Input control logic lives in core, not in each app
**Chosen:** A `control` layer in core is controller and endpoint at once: it takes all physical input, drives the crossing engine, sends Enter, Leave, motion and events, injects through the platform, keeps the ledger of held keys and buttons and every safety rule (peer loss, local takeover, refusals). The apps capture, inject, hide the cursor, register hotkeys and show state. User decision: Phase 11 is done now for core and the Mac, with the PC side after Phase 3.
**Alternatives:** DEVPLAN's first layout, an `InputController` on each platform (Swift and C++) with core providing the crossing engine and message types.
**Why:** The rules are the same on both platforms and are the riskiest part of the phase (stuck keys, input that never comes back). One implementation runs in the simulated network, where 1000 crossings with keys and buttons held and every way out can be tested without hardware; the Windows engine gets the same behaviour by forwarding events.
**Trade-offs:** Every mouse event of a computer in a group goes through core's I/O thread, also while the cursor is home; a thread hop per event.
**Revisit if:** The hop shows up in the latency measurements.

---

## 2026-11-04 — No crossing while a mouse button is held
**Chosen:** Edges are walls while any button is physically held, at home or on another computer.
**Alternatives:** Crossing with the button and pressing it again on the other side.
**Why:** The press went to one computer; carrying it would leave the button down there (or a drag half done) until Phase 14's drag and drop moves drags across properly.
**Trade-offs:** A drag that reaches an edge stops there.
**Revisit if:** Phase 14 carries drags across edges.

---

## 2026-11-04 — One controller at a time; a busy computer refuses
**Chosen:** An endpoint controlled by one computer answers another's Enter with Refuse 4 (busy); so does a computer whose own input is on another computer. The same controller may enter again with a new control_id.
**Alternatives:** The newest controller wins.
**Why:** Two people would fight over one cursor; local input already ends control, so the person at the computer keeps the last word.
**Trade-offs:** Two controllers cannot hand a computer over without one leaving first.
**Revisit if:** Users ask for shared control.

---

## 2026-11-04 — Keys held while crossing are released on the computer the cursor leaves
**Chosen:** When the cursor leaves home, the keys held there are released on this computer (the platform posts their release) and the held modifiers travel in Enter, so the other computer presses them; their physical release then goes to the other computer. Coming back, nothing is pressed again at home.
**Alternatives:** Leaving local keys alone; refusing to cross with a key held.
**Why:** The capture swallows the physical release, so without it Shift or Command would stay down on the computer left behind.
**Trade-offs:** A modifier held while coming back home is not held at home until pressed again (Phase 12 input fidelity).
**Revisit if:** Phase 12 adds modifier state sync.

---

## 2026-11-04 — Default hotkeys: ⌃⌥⌘⎋ returns the cursor, ⌃⌥⌘L locks it
**Chosen:** Control, Option and Command with Escape bring the cursor home (the Phase 1 release chord, which also ends any capture); with L they lock the cursor to the computer it is on, or unlock it. Both are kept by Osdrop and never reach apps or other computers.
**Alternatives:** Registered global hotkeys (Carbon `RegisterEventHotKey`); configurable keys now.
**Why:** The event tap already sees every key in both modes, so no second mechanism is needed, and the chords are unlikely to clash with app shortcuts. Settings come with Phase 16.
**Trade-offs:** The chords are fixed until then.
**Revisit if:** Users report clashes.

---

## 2026-11-04 — Shortcuts keep their place between a Mac and a PC
**Chosen:** User decision at the start of Phase 12: by default the controller swaps Control and Command/Windows (HID 0xE0 ↔ 0xE3, 0xE4 ↔ 0xE7) when the cursor is on a computer of the other platform, so ⌘C copies on a PC and Ctrl+C on a PC keyboard copies on a Mac; ⌥ stays Alt. Mac ↔ Mac and PC ↔ PC pass keys unchanged. Each computer's setting decides how its own keyboard behaves elsewhere, so the two directions are set apart.
**Alternatives:** Keys by position (⌘ is the Windows key), kept as the other setting.
**Why:** People switch between the two with their habits, not with key positions; the swap is the same both ways, so one rule serves both directions.
**Trade-offs:** Shortcuts that use the Windows key (Win+E, Win+L) are typed with Control on a Mac keyboard.
**Revisit if:** Users ask for per-key remapping.

---

## 2026-11-04 — Caps Lock travels as a state
**Chosen:** Enter carries the controller's Caps Lock (a byte that was reserved); the endpoint sets it and turns it over on each Caps Lock press, which it never injects as a key; a controller that comes back sets its own Caps Lock as it left the endpoints. On the Mac it is read and set with `IOHIDGet/SetModifierLockState`.
**Alternatives:** Forwarding Caps Lock as key presses.
**Why:** macOS does not toggle Caps Lock for a posted key event, and a press that reaches a computer whose state differs would invert the user's intent.
**Trade-offs:** A protocol change (unreleased, fixtures updated).
**Revisit if:** Num Lock or Scroll Lock need the same.

---

## 2026-11-04 — A line is a notch everywhere; a trackpad point is 1/48 of a Windows notch
**Chosen:** Scrolling travels as content movement; lines map to wheel notches (WHEEL_DELTA 120) and points to 2.5 wheel units, with fractions carried between events. Mac ↔ Mac passes values unchanged.
**Alternatives:** Mapping lines to Windows' lines per notch; pixels from the target's line height.
**Why:** A notch then scrolls as the target's own settings say, and trackpad steps stay fine. The point ratio approximates three lines of a typical Windows app per notch.
**Trade-offs:** The point ratio is an estimate until the PC is back.
**Revisit if:** K7 on the PC feels too fast or slow.

---

## 2026-11-04 — Input settings live in preferences until the settings window
**Chosen:** The modifier mapping, push time, immediate crossing, crossing modifier and per-computer pointer speed are read from UserDefaults keys under `input.` at start and handed to core; Phase 16 adds the window that writes them.
**Alternatives:** Waiting for Phase 16 to make them settable.
**Why:** Core and the tests need the settings now, and the hardware rows can be run with `defaults write`.
**Trade-offs:** Changes take effect at the next start until the window exists.
**Revisit if:** Phase 16.

---

## 2026-11-05 — The Mac interface follows Osplay's
**Chosen:** Settings as tabs of grouped forms, an onboarding window for permissions, a menu bar panel with Settings and Quit as icons, launch at login, a daily update check against GitHub releases, copy diagnostics and log export, reused from Osplay's macOS app and adapted.
**Alternatives:** A design of its own.
**Why:** The two apps are siblings with the same users; the same patterns are proven and cost less.
**Trade-offs:** Osdrop inherits Osplay's limits (no in-app updater, the update check needs GitHub).
**Revisit if:** Either app gets a design of its own.

---

## 2026-11-05 — The arrangement editor snaps computers together
**Chosen:** A computer moves as a whole and, when dropped, snaps against the nearest edge of another computer, keeping at least a sliver of that edge in common; core checks the result and the editor goes back to the arrangement in force when it is refused.
**Alternatives:** Free placement with a warning; moving single monitors.
**Why:** Core refuses computers that touch no other one, and a computer's own monitors are arranged by its system.
**Trade-offs:** A gap between computers cannot be drawn on purpose.
**Revisit if:** Users want walls between computers that sit side by side.

---

## 2026-11-05 — Renaming this computer restarts the mesh
**Chosen:** The name others see is a setting; changing it starts core's mesh again, so every session reconnects with the new name in Hello.
**Alternatives:** A core command that sends the new name to connected members.
**Why:** The name travels only in Hello; a restart reuses the existing reconnect path and needs no protocol change.
**Trade-offs:** Control, transfers and clipboard fetches in progress end when the name changes.
**Revisit if:** Renaming becomes frequent.

---

## 2026-11-07 — A forwarded drag offer names its source
**Chosen:** DragOffer carries the device ID of the computer the drag started on (zero without a drag); the group drops a forwarded offer whose source may not send files to this computer.
**Alternatives:** The controller relays the contents itself; the target asks the controller where the drag came from.
**Why:** When a third computer controls the source, the target must fetch from the source, and only the controller knows which computer that is. The protocol is unreleased, so the field is added in place.
**Trade-offs:** 16 bytes more per offer; the largest offer holds slightly shorter names.
**Revisit if:** Contents ever need to travel through the controller (computers that cannot reach each other).

---

## 2026-11-07 — The source keeps its drag held at the edge until the outcome
**Chosen:** A drag waits at the edge it left with its button down (parked) until the computer it was dropped on reports the outcome: then the source releases the button over Osdrop's edge panel, which accepts the drop as a copy or refuses it so the drag slides back. A computer whose own drag was offered keeps the left button held when its controller leaves; the controller carries the drag on, and sends the cancellation itself when the cursor comes home another way than through an edge.
**Alternatives:** Ending the source's drag at the crossing (accepted at the edge), so the outcome no longer matters to the source.
**Why:** A drop that takes nothing must slide back (DEVPLAN Phase 2), and a drag carried back to its source must go on there as if it never left.
**Trade-offs:** The source's button stays down while the drag is away; local input on the source, or losing its controller, slides the drag back. If the outcome is lost, the source's drag waits until one of those happens.
**Revisit if:** Hardware tests show a source app that ends its drag on its own while the button is held elsewhere.

---

## 2026-11-07 — Drags from the controller come home as a drop target
**Chosen:** When the cursor comes back to the controller through an edge with a drag from another computer, the controller becomes the target (it starts a drag under the cursor while the user still holds the button); coming home any other way cancels the drag.
**Alternatives:** Cancel every drag that comes home.
**Why:** "Any member can be the target" includes the computer whose mouse is in use; Universal Control works the same way.
**Trade-offs:** The platform starts a drag while the physical button is already down; this is a hardware-test item on each platform.
**Revisit if:** A platform cannot start a drag from that state.

---

## 2026-11-07 — Items of a dropped drag stay offered for a while
**Chosen:** After a drop, the source keeps the items available until 16 newer drags have been dropped; a drag that ended any other way is withdrawn at once.
**Alternatives:** Withdrawing when the target reports completion (no such message); a time limit.
**Why:** The target fetches as long as the drop target asks for the files, and the source cannot tell when that ends; a count bounds what the sender keeps without cutting a slow copy short.
**Trade-offs:** A 17th drop during a still running copy of the first one cuts that copy.
**Revisit if:** The protocol gains a message for a finished fetch.

---

## 2026-11-07 — Promised files are taken at the edge when the drag is wanted
**Chosen:** User decision: a drag of files that exist only once it is dropped (Photos, Mail attachments) is reported to core as promised; when a push at an edge wants it, the source drops it on a target of Osdrop's own at the cursor, receives the files into staging and offers them, and the drag goes on as files. Such a drag cannot slide back on the source.
**Alternatives:** Not supporting such drags (drop on the desktop first); receiving every promised drag at its start.
**Why:** Photos and Mail are common sources, and their files cannot be read before a drop; receiving only at the push keeps drags that stay on the Mac untouched.
**Trade-offs:** The cursor waits at the edge while the files are received (Photos may download originals from iCloud first); a cancelled drop leaves the original where it was but the drag is already over.
**Revisit if:** macOS offers promised content without a drop.

---

## 2026-11-07 — Transfers in the menu, both directions
**Chosen:** User decision: the menu lists transfers in both directions with progress and a cancel button, and a notification tells when one ends or fails. Core's sender reports each member's fetch of an item (`SendProgress`: sending, done, stopped); cancelling a send withdraws the whole drag. Notifications go through Notification Center, which asks the user once, at the first transfer that ends.
**Alternatives:** Finder's own progress on the receiving side only; cancelling a send for one member.
**Why:** DEVPLAN asks for progress and cancel on both sides; the sender is the only place that sees what goes out, and a drag usually goes to one member, so withdrawing it is the cancel the user means.
**Trade-offs:** A send cannot tell a member that stopped asking from one that failed: both show as not finished. Cancelling a send also stops other members fetching the same drag.
**Revisit if:** Drags are commonly dropped on several computers at once.

---

## 2026-11-07 — Copied files on their way show themselves
**Chosen:** User decision after the Mac ↔ PC run: while another computer's copied files are fetched, both computers show a small window in the screen's corner with their progress and a cancel button, a notification tells when they can be pasted, and the clipboard's notices (too large, out of reach) are notifications too. A paste before then still gives the clipboard's previous content.
**Alternatives:** Pasting at paste time with Explorer's own progress (virtual files; needs Phase 4's machinery, and Finder takes no promises); clearing the old clipboard as soon as a copy is announced.
**Why:** The fetch-first design (2026-11-04) left the user pasting the old content with no sign that files were coming. Clearing the old clipboard would break CL7 (a copy whose source is gone keeps the previous clipboard).
**Trade-offs:** A paste during the fetch still gives the old content; the window only tells the user to wait.
**Revisit if:** Phase 4 brings virtual files on the PC: Explorer could then paste while the files arrive.

---

## 2026-11-07 — The same copy again is not offered again
**Chosen:** User decision: a computer does not announce a copy that is the same as the one it last announced (the same contents, and the same files by path, size and modification time) while no other computer's copy came in between; the others already have it, so nothing is fetched again.
**Alternatives:** A cache on the receiving side that reuses files whose list (names, sizes, times) did not change.
**Why:** Copying a file twice is common, and a large file was fetched again in full. Skipping the announcement needs no protocol or engine change.
**Trade-offs:** A file changed without its size or modification time changing is not sent again. When something else was copied in between, the file is fetched again.
**Revisit if:** Repeated fetches still show up in use; the receiving cache would cover them.

---

## 2026-11-08 — A removed computer pairs again with a code
**Chosen:** User decision: a revoked device that has left the group gets a pairing code like any other computer, from either side; its new pairing has an epoch above its revocation. A revoked device that still claims the group is refused as before (NOT_TRUSTED).
**Alternatives:** Only a member may start the new pairing; or a revoked device never comes back, and the group has to be formed again.
**Why:** G4 on hardware: after removing the PC, the Mac refused it before any code, so it could never rejoin, although DEVPLAN says a revoked device comes back by pairing again. Refusing it gained nothing: a new key pairs as an unknown computer anyway, and both users still confirm the code.
**Trade-offs:** Someone at a removed computer can show a pairing code on members again; it goes nowhere unless a member accepts it.
**Revisit if:** Removed computers prompt members unwanted; a member-side block list would then be the answer.

---

## 2026-11-08 — Blocks are carried in the roster
**Chosen:** User decision: a block is group-wide. The roster keeps each device's newest block entry (a version and blocked or unblocked, with its name for the list); a blocked device is no member and every member refuses it before any code. It is chosen at removal ("Remove and Block") and at an incoming code ("Block"), and undone from the blocked list on any member. A computer keeps its blocks, but one of itself, when it leaves the group, and brings them into the next group it joins.
**Alternatives:** A block only on the computer that sets it (no protocol change, but the blocked computer can still prompt the other members); no list, only a wait after a refused code.
**Why:** Letting removed computers pair again (same day) opened code spam; a block that every member honours stops it in one place. Versioned entries merge like the rest of the roster, so an unblock spreads and a member that missed it cannot undo it.
**Trade-offs:** A new identity (Osdrop reinstalled, its key store cleared) is a new device and is not blocked. RosterState and the stored group state change format (version 2; version 1 is still read). Blocks a computer brings into another group apply there too.
**Revisit if:** Users are blocked by new identities in practice; a pairing wait for refused codes would then help.

---

## 2026-11-08 — Hidden cursors come back three ways
**Chosen:** OsdropInput hides the cursor by replacing every system cursor with a transparent one and restores the copies it saved. A marker file records that they are hidden: after a crash the next OsdropInput reloads the cursors, and the pipe's client, which runs as the user, reloads them too when the pipe breaks.
**Alternatives:** Only `SPI_SETCURSORS` on release; a full-screen window with no cursor.
**Why:** As SYSTEM, `SPI_SETCURSORS` reads SYSTEM's registry, so it brings back the default scheme, not the user's; only the user's own process gets their scheme back. A full-screen window takes the foreground from the user's app.
**Trade-offs:** After a crash with no client running (the developer tool killed too), the user gets the default cursors until they sign in again or change the scheme.
**Revisit if:** Code signing allows `uiAccess`: the user's own process could then hide and restore the cursors.

---

## 2026-11-08 — The input pipe admits Osdrop's own executables only, one client at a time
**Chosen:** A client must run in OsdropInput's session as its user and be `Osdrop.exe` or `OsdropInputTool.exe` from OsdropInput's own folder; the pipe has one instance, created once per process. The shell's build copies the input process, the service and the tool next to `Osdrop.exe`, so development uses the same check as an installed copy.
**Alternatives:** Any process of the session's user (the ACL alone); a shared secret handed to the app.
**Why:** DEVPLAN's security model: malware running as the user must not reach a SYSTEM injector. The install folder needs an administrator to write to; a secret the user's processes can read protects nothing.
**Trade-offs:** The tool and Osdrop cannot use the input process at the same time; the hardware rows quit Osdrop first.
**Revisit if:** Osdrop needs a second client (a helper of the drag bridge), or code signing allows checking signatures instead of paths.

---

## 2026-11-08 — Phase 3 makes the PC controllable; the PC controlling others is Phase 11's Windows half
**Chosen:** The engine's `InputBridge` injects what a controlling computer sends and reports this PC's own input during control, and the PC announces OSDROP_FEATURE_TAKES_CONTROL. Watching all of the PC's input for crossings from its edges, capture and the hotkeys stay with the Windows half of the controller (Phase 11), on top of the same input process.
**Alternatives:** Both directions in this phase.
**Why:** The feature bit means "injects input", the phase's gate is capture and injection over elevated windows, and the bridge is what lets a Mac's cursor cross in. The controller needs an observing mode in OsdropInput and crossing tests of its own.
**Trade-offs:** Until then a PC's own mouse cannot cross to a Mac.
**Revisit if:** The user wants both directions in one step.
User decision (same day): after the hardware rows pass, the PC controlling others is added to the Phase 3 PR.

---

## 2026-11-09 — The PC watches its own input through OsdropInput, measured from where the cursor is
**Chosen:** While a member is connected, the engine asks OsdropInput to watch (Watch): the hooks report every movement as where Windows takes the cursor and how far it moved from where it is when the hook runs, and every button, wheel and key, without swallowing them. The engine keeps the position on a monitor and hands it all to core. While captured, movement is measured the same way, so the park point and apps that move the cursor do not matter; for 2 ms after Osdrop moves the cursor itself, movement is not reported.
**Alternatives:** Hooks in the engine (medium integrity); Raw Input for movement; deltas from one hook position to the next.
**Why:** A medium-integrity hook hears nothing while an elevated window has the keyboard, so crossings and held keys would fail over Task Manager or an administrator terminal. A low-level hook sees where the cursor would go before Windows keeps it on a monitor, so a push against an outer edge still moves, as core's edge push needs; position-to-position deltas would be zero there. Raw Input gives device counts without the pointer settings and arrives apart from the hooks.
**Trade-offs:** Osdrop's own process now receives keys typed into elevated windows while a member is connected (SECURITY_MODEL.md). Absolute pointing devices (pen tablets, remote sessions) cannot push past an edge, as on any system that reads positions.
**Revisit if:** A hook ever reports positions already kept on a monitor; then Raw Input would carry the push.

---

## 2026-11-09 — PC chords: Ctrl+Alt+Win with Esc returns, with K locks; OsdropInput ends a capture by itself
**Chosen:** The Mac's ⌃⌥⌘ chords on the same physical keys: Ctrl+Alt+Win+Esc brings the cursor home, Ctrl+Alt+Win+K locks it (L belongs to Windows: Win+L locks the PC and no hook can take it). OsdropInput's hook matches them while it watches or captures and swallows the completing key; at home it then presses an unassigned key (VK 0xE8) so releasing Win or Alt opens no menu. During capture the return chord, or a heartbeat missing for 1 s (the engine sends one every 250 ms), ends the capture inside OsdropInput, with the cursor where it left; the engine then brings the cursor home in core.
**Alternatives:** Chords in the engine; RegisterHotKey; ending a capture only when core says so.
**Why:** Only the hook sees keys while they are swallowed, and the way out must work when the engine or core hangs, as the Mac's tap and capture guard do.
**Trade-offs:** The chords are fixed until the Windows settings (Phase 17).
**Revisit if:** Users report clashes with Ctrl+Alt+Win+K or Esc.

---

## 2026-11-09 — The Windows interface follows Osplay's shell; the engine reports the input state
**Chosen:** The shell is Osplay's: WPF-UI following the system theme live, a tray icon whose click opens a panel above the taskbar, a tabbed Settings window, settings in `%APPDATA%\Osdrop\settings.json`, one instance per session. Its contents are the Mac's, tab for tab. The engine reports what the panel needs from its own state (`osdrop_engine_get_input_state` and INPUT_CHANGED) instead of passing core's control callbacks through; a new name restarts the engine, as the Mac restarts its mesh. While OsdropInput does not answer, the panel names the cause from the service manager and repairs it by running `OsdropService.exe --install` elevated. The tray icon is the Mac menu bar glyph, drawn into .ico files by a script, and filled while another computer controls the PC.
**Alternatives:** A main window instead of a tray panel; core's callbacks forwarded one by one to C#; a repair that starts the service through the service manager (needs the same elevation, cannot install a missing one).
**Why:** The two Osdrop apps and the two sibling products should look and behave alike. The shell must read the state again after it starts or restarts the engine, which events alone cannot give; one state call can.
**Trade-offs:** Renaming drops every session for a moment.
**Revisit if:** The panel grows past what a tray panel holds; then a main window.

---

## 2026-11-09 — The PC's chords are settings, as on the Mac
**Chosen:** User decision: the return and lock chords can be changed in Settings › Input. The shell records a key by its scan code with Ctrl, Alt, Shift and Windows; the engine refuses a pair the hook cannot match (no Ctrl, Alt or Windows, a modifier as the key, a key without a place in the key table, the same chord twice) and sends the pair to OsdropInput in a SetChords request, again after every reconnect. OsdropInput uses the defaults until a client sends chords and after it goes. With the same key, the chord with more modifiers is matched first, so both stay reachable. In the recorder Escape alone cancels; with modifiers it is recorded.
**Alternatives:** Fixed chords shown in Settings (the earlier entry's trade-off).
**Why:** Both apps should work the same way, and a chord can clash with an app the user relies on.
**Trade-offs:** A combination Windows takes for itself (Win+L, some Win+letter shortcuts) never reaches the recorder, so it cannot be chosen.
**Revisit if:** Users need a chord with a key outside the key table.

---

## 2026-11-09 — No crossing while a game holds the cursor
**Chosen:** User decision: while an application holds the cursor in a rectangle smaller than the desktop (ClipCursor, as full-screen games do to keep it on their monitor), the PC's cursor crosses to no other computer. The engine reads the rectangle every 100 ms while watching; the forwarder then keeps positions in it and reports only the movement inside it, so a push at its edge moves nothing and core sees no crossing. A setting in Settings › Input turns it off; it is on by default.
**Alternatives:** Detecting full-screen applications (QUNS states); a list of games; leaving it to the lock chord.
**Why:** The low-level hook sees where the cursor would go before Windows applies the rectangle, so a held cursor still pushed past the edge and crossed. Holding the cursor is exactly how a game says it should not leave; full-screen detection misses borderless games and catches videos.
**Trade-offs:** Games in a window that do not hold the cursor still let it cross (the lock chord covers them). Up to 100 ms after a game takes the cursor, a push can still cross.
**Revisit if:** A game holds the cursor in a way GetClipCursor does not show, or users report Mac games letting the cursor cross.

---

## 2026-11-09 — The PC's drags are virtual files; its drop targets show while the left button is down
**Chosen:** A drag Osdrop starts on the PC offers its files as virtual files (FILEGROUPDESCRIPTORW and one FILECONTENTS stream per file) with IDataObjectAsyncCapability, plus CF_HDROP to staged copies up to 64 MB. The drop targets along the edges are shown while the left button is down, polled every 30 ms, instead of only during an OLE drag.
**Alternatives:** CF_HDROP only, staging everything at the drop; detecting OLE drags (Windows has no drag pasteboard to watch); a shell extension.
**Why:** Virtual files let Explorer pull the content as it copies, with its own progress and without Osdrop holding the drop, which the 10 GB criterion needs; CF_HDROP alone would stage everything before Explorer can start. Windows gives no notice that an OLE drag began, but every drag holds the left button, and the targets take nothing but drops.
**Trade-offs:** A descriptor holds 259 characters of path, so deeper files are left out of a drag (counted). Folder trees from other computers need their manifest before the drop (Phase 14). While the left button is down, a 6-pixel strip at an outer edge belongs to Osdrop.
**Revisit if:** Users report the strips getting in the way of something done at a screen edge with the button held.

---

## 2026-11-09 — Phones receive files dropped on a corner, after 1.0
**Chosen:** User decision: after 1.0, Android and then iPhone apps join the group as receive-only members; a file dragged to a corner of a Mac or PC chosen for a phone goes to it (Phases 20–22). The phone app must be open on the phone; while it is closed, the corner shows nothing.
**Alternatives:** Leaving phones to LocalSend or Quick Share; a background receiver on Android.
**Why:** The same paired group and the drag gesture Osdrop already has replace sending files through a messenger, which recompresses them. Requiring the app open keeps iOS and Android alike and avoids background services.
**Trade-offs:** Two more apps to build and ship; a phone receives nothing while its app is closed.
**Revisit if:** Users want the phone to receive with the app closed (Android foreground service).

---

## 2026-11-10 — Drops on the PC stream into Explorer as the files arrive
**Chosen:** User decision: a drag from another computer is received at once into a staging folder, and Explorer copies each file from there while it arrives (virtual files whose streams follow the file core is writing). Core reports a received item's entries before any content (`transfer_planned`) and every chunk on disk (`entry_written`); a file's last byte waits for core's check.
**Alternatives:** Receiving everything first and handing Explorer the finished files (no core change).
**Why:** A 10 GB drop shows Explorer's own progress and cancel from the first byte instead of waiting for the whole download; the Phase 4 decision chose virtual files for this.
**Trade-offs:** Each file is written twice (staging, then the destination), at the same time, so the staging volume (`%TEMP%`) needs room for the drag until the drop finished. A failed transfer leaves Explorer a read error, not a short file.
**Revisit if:** Core gains a receive that writes into a sink the platform supplies, so the bytes go straight to the destination.

---

## 2026-11-10 — A hold window keeps a PC's drag while the cursor is away
**Chosen:** When the cursor crosses with a drag of the PC, a drop target is placed at the capture's park point before the cursor is parked there; the outcome releases the left button over it (or over the edge strip, when the cursor came back first).
**Alternatives:** Parking the cursor at the edge (captured movement toward the edge would be clipped there); not parking while a drag is carried.
**Why:** The OLE drag follows the cursor, so the parked cursor would carry the drag to whatever window sits at the monitor's centre and drop the files there.
**Trade-offs:** One more invisible window during such a capture.
**Revisit if:** Captured movement no longer needs the cursor parked away from the edges.

---

## 2026-11-10 — The input pipe keeps a parked drag's button (version 2)
**Chosen:** The engine sends core's releases before EndControl instead of dropping them; `HoldDrag` keeps an injected left button that core left down past EndControl, and `ReleaseDrag` releases the left button in any state. The pipe's version is 2.
**Alternatives:** OsdropInput leaving every button down at EndControl and trusting the engine; the engine pressing the button again after the control.
**Why:** A drag started on the PC under remote control waits at the edge with its button down while the controller carries it on; releasing everything at EndControl dropped it at the edge at once.
**Trade-offs:** The service must be reinstalled with the shell: a version 1 OsdropInput refuses the new engine.
**Revisit if:** Another state needs a button kept past the control.

---

## 2026-11-10 — Drags arriving on the PC offer paths only up to 16 MB
**Chosen:** A drag from another computer is also offered as CF_HDROP to the received files when its items add up to 16 MB or less; an app that asks for the paths waits until everything arrived.
**Alternatives:** The 64 MB cap of local drags; no CF_HDROP for arriving drags.
**Why:** Explorer and other targets may read CF_HDROP while the drag only hovers over them, and then wait for the whole download; 16 MB keeps that wait short on Wi-Fi while photos, documents and most installers still reach apps that take only paths.
**Trade-offs:** Larger drags reach only apps that take virtual files.
**Revisit if:** Hovering over Explorer with a small arriving drag stalls noticeably, or users miss paths for larger drags.

---

## 2026-11-10 — Work goes to dev without CI; main gets it through a release PR
**Chosen:** User decision: day-to-day work is committed straight to `dev`, with no feature branches, pull requests or CI runs. When a release is prepared, `dev` goes to `main` through a pull request, and CI runs there and on `main`.
**Alternatives:** A branch and a PR per phase with CI on every push (each round took 15–17 minutes, 12 of them clang-tidy on Windows); faster CI (clang-tidy in parallel and only on changed files) with the PR flow kept.
**Why:** Waiting for CI rounds slowed development more than anything else; the PC builds the Windows code itself when it is tested.
**Trade-offs:** clang-tidy findings, MSVC-only errors and slow-runner test failures surface late, in one batch on the release PR. `dev` has no protection against a bad push.
**Revisit if:** The release PR keeps collecting many fixes, or a second contributor joins.

---

## 2026-11-11 — A drag that comes home to the PC is pressed by OsdropInput while the hand holds it (input pipe version 3)
**Chosen:** User decision: when the PC's own mouse carries a drag from another computer back to the PC, the engine sends `PressForDrag` (x, y), and OsdropInput moves the cursor there and presses the left button only while the hook last saw the PC's own left button down; the hand's release then ends the drag. If the button was let go between the check and the press, the press is undone. Rejected with NotHeld otherwise. The pipe's version is 3.
**Alternatives:** SendInput from Osdrop.exe itself (no protocol change, but injection outside the input process and a left button left down if the hand lets go first); allowing a plain Press outside control and capture.
**Why:** Such a drag arrives with the PC neither controlled nor capturing (the capture just ended), so the press that starts it was refused twice, by the engine's bridge and by OsdropInput, and the drag ended as "did not start" (hardware test 2026-11-10). Tying the press to the physical button keeps the invariant that nothing Osdrop presses stays down.
**Trade-offs:** The service must be reinstalled with the shell again. A release already queued but not yet seen by the hook when the press is made can still leave the button down until the next click.
**Revisit if:** A drag that comes home stays stuck or fails to start in hardware tests.

---

## 2026-11-11 — The window a drag that comes home starts from covers the desktop
**Chosen:** User decision: for a drag that arrives from another computer, the starter window covers the whole virtual desktop (alpha 1, topmost) instead of 16 px around the arrival point, and `PressForDrag` carries no point: OsdropInput presses where the cursor is. A press refused (NotHeld) or not sent cancels the drag at once, so no later click starts it.
**Alternatives:** Moving the cursor back to the arrival point in the same SendInput as the press (the previous entry); a small window moved under the cursor before the press.
**Why:** Measured on hardware: the drag started in 1 of 5 attempts, exactly when the cursor was still on the 16 px window at the press. The hand moves the mouse 28–160 px within the ~15 ms before the press, and the move back in the same SendInput did not bring the press onto the window. A window that covers the desktop takes the press wherever the cursor is, and the cursor does not jump back to the edge.
**Trade-offs:** For those milliseconds every click on the PC goes to Osdrop's window. Why the move back did not work is not known.
**Revisit if:** Clicks right after a drag arrives go missing, or a multi-monitor setup with mixed scaling shows the covering window wrong.

---

## 2026-11-12 — Input datagrams are signs of life; the 750 ms peer-loss threshold stays
**Chosen:** User decision: every input datagram that opens (authentic, not a replay) counts as hearing from the peer, and InputHello goes every 250 ms for the whole session instead of every 5 s once bound. A peer is unresponsive after 750 ms with neither; the session still times out after 10 s without control bytes.
**Alternatives:** Raising `unresponsive_after` to 2 s (one constant, but DEVPLAN's "mouse back within one second" becomes two); both together.
**Why:** On the home Wi-Fi a Mac and a PC reported each other unresponsive every 10 s to 2 min for 1.1–1.4 s (172 times in one Mac log from 21:37 to 12:30 the next day), and each one brought a controlled cursor home. The control connection's counters showed 74 ms average round trip and 2 % of bytes resent: on a connection that carries only heartbeats, TCP resends a lost segment only after about a second, while the next datagram gets through.
**Trade-offs:** Keys and buttons travel on the control connection, so during such a stall they still arrive late; only the cursor no longer goes home. If the Wi-Fi stops entirely for longer than 750 ms, the peer is still reported unresponsive. Four more small datagrams a second per peer.
**Revisit if:** Hardware logs still show "Peer unresponsive" during normal use on Wi-Fi.

---

## 2026-11-12 — InputHello every 25 ms for the whole session, so a Mac on Wi-Fi stays on channel
**Chosen:** User decision: once the peer's InputHello has arrived, each side sends one every 25 ms (was 250 ms) for as long as the session lasts.
**Alternatives:** Waiting 2 s instead of 750 ms before the cursor comes home and held input is released (no battery cost, but DEVPLAN's one-second rule becomes two and the cursor still freezes); both; an opt-in helper that turns AWDL off; leaving it.
**Why:** After InputHello became a sign of life, the PC never saw the Mac unresponsive, but the Mac still saw the PC unresponsive every 1–5 min for about 1.3 s. A capture on the wired PC showed it never stopped sending (largest gap 0.27 s). The Mac's kernel log showed why: every ~1 s macOS counts the Wi-Fi packets, calls the traffic real-time above about 50 in and out together, and otherwise lets AWDL take the radio off the network's channel; an idle session (30–45 a second) kept flipping between the two, and traffic to the Mac was held for over a second after a flip. At 25 ms a session carries about 100 packets a second.
**Trade-offs:** About 4 KB/s each way per peer, about 40 wakeups a second per peer, and a Mac's Wi-Fi radio stays awake during a session, which costs battery (not measured yet). The threshold is undocumented macOS behaviour and may change.
**Revisit if:** A battery measurement shows a large cost, or Mac logs still show the traffic leaving real-time during a session.

---

## 2026-11-12 — The core is optimized in Debug builds of the apps
**Chosen:** User decision: the Mac app (SwiftPM, `-O2` for the Debug configuration) and the Windows build (`OSDROP_CORE_OPTIMIZE_DEBUG`, `/O2` without `/RTC1`) compile the core optimized in Debug; the apps' own code stays unoptimized. The core's own CMake presets keep plain Debug for its tests and sanitizers.
**Alternatives:** Running hardware tests on Release builds; optimizing only Monocypher (24 MB/s, not enough).
**Why:** A 110 MB transfer on loopback ran at 17 MB/s in Debug and 241 MB/s in Release. The user measured 4–5 s for 110 MB between the Mac and the PC, both on Debug builds, and took it for the network.
**Trade-offs:** Stepping through core code in a debugger is harder in the apps; the core's unit tests are still the place to debug it.
**Revisit if:** A core bug shows only in the apps and needs a debugger there.

---

## 2026-11-12 — A Mac that sleeps leaves the mesh until it wakes; AWDL switch gets its own phase
**Chosen:** User decisions: (1) a computer that goes to sleep tells its peers so and closes its sessions, and the peers do not dial it again until it announces that it is awake; on waking it reconnects by itself (both platforms). (2) An opt-in switch that keeps AWDL off while Osdrop runs, as its own phase after Phase 15.
**Alternatives:** Leaving sleep to Phase 19; reverting the 25 ms InputHello; waiting 2 s before the cursor comes home.
**Why:** The 47 s "Peer unresponsive" cycle seen after the 25 ms change was the Mac sleeping, not Wi-Fi: the PC's traffic woke it about 2 s after every sleep (`pmset -g log`, "DarkWake … wifibt"), so a Mac with a peer never stays asleep (20–48 wakes an hour overnight against about 4). With the user at the Mac, the 25 ms change brought interruptions from every 1–5 min to one in 26 min. With AWDL turned off by hand the mouse was visibly smoother; transfers were not faster (that was the Debug build, entry above).
**Trade-offs:** While the AWDL switch is on, AirDrop, AirPlay and Sidecar do not work; it needs administrator approval once.
**Revisit if:** A sleeping computer still wakes for Osdrop traffic, or AWDL stays a problem with the switch on.

---

## 2026-11-12 — Every address of a peer is dialled; a sleeping computer stays out until its user wakes it
**Chosen:** User decision, all three of: (1) a dial tries each resolved address with its own attempt, the next one 250 ms later or at once on failure, families alternating (RFC 8305), first to connect wins; (2) from close_all(sleeping) until an explicit resume the mesh dials nobody and ends any session a peer opens with Bye 3; (3) a computer withdraws its advertisement when it goes to sleep and advertises again on waking, so peers dial it too.
**Alternatives:** Only (1) and (2), leaving the woken computer's own dial as the only way back; withdrawing and re-advertising on waking with a 2 s gap instead of withdrawing at sleep.
**Why:** In the sleep test the Mac's Bye reached the PC, but after waking every dial timed out: `akinalp.local` resolved to the PC's IPv6 link-local address first, the PC dropped it silently, and one 5 s timer covered every address, so IPv4 was never tried. During a dark wake the Mac also dialled (Bonjour reported the PC again); a session opened there is left without a Bye when the Mac sleeps again, the PC redials, and the 47 s wake cycle returns. Withdrawing at sleep lets peers see the computer come back without a timer; members are listed from the group, not from discovery, so the UI does not change.
**Trade-offs:** A peer that dials in a dark wake is told "sleeping" only after a handshake, which wakes the radio once; a peer that misses the withdrawal still relies on the woken computer's dial.
**Revisit if:** A woken computer stays disconnected, or a sleeping one keeps waking for Osdrop traffic.

---

## 2026-11-20 — The AWDL switch is a launchd daemon in the app bundle
**Chosen:** An SMAppService daemon (`OsdropNetworkHelper`, `Contents/Library/LaunchDaemons`) that runs `ifconfig awdl0 down` while the app holds one XPC connection asking for it, turns AWDL off again whenever the routing socket shows it back, and lets it up when the connection ends or, after its own crash, on its next start (a mark in /var/run). It answers only Osdrop's app signed by its own team, read from its own signature. The setting is off by default and named for the user's gain ("Improve the connection over Wi-Fi", user wording).
**Alternatives:** An `osascript … with administrator privileges` prompt on every launch; a sudoers entry; a privileged helper with SMJobBless (deprecated).
**Why:** One approval in Login Items, no password per launch, and AWDL comes back whenever Osdrop goes, crash included. The user's manual test (2026-11-12) showed macOS does not bring AWDL back by itself, so restoring is the helper's job.
**Trade-offs:** AirDrop, AirPlay and Sidecar stop while it is on; ad hoc builds cannot run the helper (the setting then reports a failure).
**Revisit if:** macOS offers an API to pause AWDL for an app, or AWDL stays a problem with the switch on.

---

## 2026-11-21 — Uninstalling keeps the user's data
**Chosen:** The Windows uninstaller removes the program, the service, the firewall rule, the "Start with Windows" entry and the service's logs in `%ProgramData%\Osdrop`, and keeps `%APPDATA%\Osdrop` (identity, group state, settings) and `%LOCALAPPDATA%\Osdrop` (the app's logs). Moving the Mac app to the Trash likewise keeps its Keychain items and preferences.
**Alternatives:** Delete everything; ask in the uninstaller.
**Why:** Reinstalling, or upgrading by removing and installing again, keeps the pairings: the other computers still trust this identity, whereas a new one would leave a stale member on each of them to remove by hand. Found during the 0.1.0 installer run; it had not been written down.
**Trade-offs:** A complete removal takes deleting those two folders by hand.
**Revisit if:** Users ask for a complete removal; then the uninstaller asks whether to delete them.

---

## 2026-11-22 — The Mac parks its captured cursor and freezes it again
**Chosen:** While its input is used elsewhere, the Mac moves its hidden cursor to the middle of the display it is on, as the PC does (not with a mouse button held: a drag waits at the edge), and the event tap freezes it there again whenever a captured movement shows it moved.
**Alternatives:** Leave the cursor frozen at the edge it crossed (before); take the foreground with the invisible key window on every crossing.
**Why:** A tester with the Mac above the PC saw the Mac's cursor move along with the PC's. `CGAssociateMouseAndMouseCursorPosition` holds only "while an application is in the foreground" (SDK header), and Osdrop is a background menu bar app. What brought another app forward in the tester's case is not known; the likely triggers sit at the edge the cursor was left on: the Dock at the bottom, and Quick Note, macOS's default bottom-right hot corner. Parking removes those; refreezing covers the rest.
**Trade-offs:** One more warp per crossing. Whether macOS also shows the hidden cursor again cannot be read reliably (`CGCursorIsVisible` is no longer supported), so a re-shown cursor stays visible, though frozen, until the cursor comes home.
**Revisit if:** The log shows "The cursor followed the mouse during a capture" often, or a cursor visible during a capture is reported.

---

## 2026-11-22 — An endpoint that stops hearing its controller tells it with LocalTakeover
**Chosen:** When a controlled computer finds its controller unresponsive, it releases what it holds and ends the control as before, and now also sends LocalTakeover with the control's ID, which the session delivers once messages flow again.
**Alternatives:** A new message or Refuse reason for "stopped hearing you"; keeping the control through short silences.
**Why:** A tester's PC saw the Mac go quiet for 140 ms (2026-11-22) and ended the control; the Mac had not noticed, kept the cursor on the PC and captured the user's keyboard and mouse for 35 minutes until it was restarted. LocalTakeover already ends a capture without a notice on both apps, and 0.1.0 peers understand it; a new message would not reach them.
**Trade-offs:** The controller's log and notice cannot tell this from the endpoint's own user taking over; core's log on the endpoint says which it was. Short Wi-Fi silences still end the control: the cursor comes home.
**Revisit if:** Users find the cursor coming home after Wi-Fi hiccups disruptive; then the endpoint could keep a control through a silence shorter than a second.

---

## 2026-11-23 — The Mac freezes its captured cursor in place, without warping
**Chosen:** The captured cursor stays where it crossed, and the tap freezes it again where it is when it follows the mouse; it is never warped while captured. This replaces the parking of 2026-11-22.
**Alternatives:** Keep parking and subtract the warp from the next delta, as SDL does.
**Why:** macOS adds a warp's distance to the next mouse event's delta. Parking warped the cursor from the edge to the middle, which threw the cursor on the PC back to the Mac; the warp home threw it over again, about a hundred times a second (797 captures in 40 minutes, 2026-11-23). Keys reached the PC, the mouse never stayed. Subtracting the warp would be needed at both ends of every capture and is easy to get wrong.
**Trade-offs:** The Dock and hot corners can still react to a cursor left at an edge; when that brings another app forward, the tap freezes the cursor again.
**Revisit if:** The log shows "The cursor followed the mouse during a capture" often.

---

## 2026-11-23 — Work reaches dev through a branch and a pull request, without CI
**Chosen:** User decision, correcting the entry of 2026-11-10: each piece of work is on its own branch from `dev` (`git checkout -b <branch> --no-track origin/dev`) and reaches `dev` through a pull request; no CI runs on those pull requests, and nothing is committed straight to `dev`. When a release is prepared, `dev` goes to `main` through a pull request, and CI runs there and on `main`.
**Alternatives:** Committing straight to `dev`, as done from 2026-11-10 to 2026-11-23; CI on every pull request into `dev`.
**Why:** On 2026-11-10 the user asked for a `dev` branch without CI. The entry of that day also dropped branches and pull requests, which the user had not asked for. CI stays off for `dev` for the reason given then: each round took 15–17 minutes.
**Trade-offs:** Each change needs a branch and a pull request. clang-tidy findings and MSVC-only errors still surface late, on the release pull request.
**Revisit if:** A second contributor joins; then pull requests into `dev` run CI too.

---

## 2026-11-23 — The Mac keeps an event source that stops macOS ignoring the mouse after a warp
**Chosen:** The injector keeps a `CGEventSource` of the combined session state with its local events suppression interval at zero for as long as it runs. Coming home, the warp is then followed by no pause.
**Alternatives:** Reconnecting the mouse right after the warp alone (09f7253, which assumed it ends the pause); the deprecated global `CGSetLocalEventsSuppressionInterval(0)`, as Barrier does; posting a mouse move through the injection source instead of warping.
**Why:** The user still saw the cursor wait at the edge for about half a second after coming home with the Mac's trackpad, and the PC's mouse did not, whose moves on the Mac are injected through a source without suppression. Defi measured the same pause with the warp and the reconnection in place (gaps of 254–265 ms, 84 suppressed movements) and none with this source. It uses no deprecated or private call.
**Trade-offs:** Movement still in flight at the warp now lands at the place the cursor came home; the capture already drops the next delta. The source's effect on warps is measured by others, not documented by Apple.
**Revisit if:** The cursor still waits after coming home; then measure when it first moves after the warp.

---

## 2026-11-23 — The menu opens by itself at the first start and when Osdrop is opened again
**Chosen:** User decision: the Mac's menu bar window and the PC's tray panel open by themselves once at the first start (on the Mac after the permissions window, when that shows) and whenever Osdrop is opened again while it runs. SwiftUI's `MenuBarExtra` has no call that opens it, so the Mac clicks the menu bar icon's button up to macOS 26 and, from macOS 27, where that button does nothing, begins AppKit's expanded interface session through the private `_beginExpandedInterfaceSession:` (`MenuOpener`; user decision after the click failed on macOS 27.2); the PC shows its panel at the first start (`AppSettings.HasShownPanel`), and already did on a second start. Both ship in 0.1.1.
**Alternatives:** A welcome window or a notification at the first start; building the Mac's menu bar item on `NSStatusItem` with a panel of Osdrop's own, which public API can open but whose look and behavior would have to be rebuilt; the MenuBarExtraAccess package, which makes the same private call; leaving the Mac menu closed on macOS 27; opening only at the first start.
**Why:** People who installed Osdrop did not notice that it was installed: nothing but an icon appeared, and Windows 11 puts new tray icons behind the ^ button. The menu shows where Osdrop lives and what it does. Opening it on a second start is what the PC already did.
**Trade-offs:** The Mac relies on AppKit internals: the menu bar window's private `statusItem`, and on macOS 27 the private session call. Each is used only while it is there with the signature it has in macOS 27.2, so a later release that changes them leaves the menu closed, with a line in the log, and cannot crash the app. People upgrading see the menu open once. The app hosts its own unit tests, so it skips this there (`TestHost`).
**Revisit if:** The log shows "Opening the menu by itself showed no window" or "This macOS release has no known way to open the menu by itself"; then build the menu bar item on `NSStatusItem`.

---

## 2026-11-23 — The app starts empty when it hosts the unit tests
**Chosen:** User decision: `OsdropMain` starts an empty app (one empty Settings scene: no menu bar icon, no window) when Xcode runs the unit tests inside the app (`TestHost`, from Xcode's test variables), and Osdrop otherwise.
**Alternatives:** Guarding each launch step in `OsdropApp` (the menu, the group, the AWDL switch, the staging cleanup, the permissions window, the update check); a separate host app target for the tests.
**Why:** The tests ran inside a full Osdrop: it joined the user's group with this Mac's Keychain identity, which took the PC's session from the Osdrop already running (2026-11-23 18:09:42), emptied that Osdrop's drag staging folder in the shared temporary folder, and could open the permissions window or check for updates. Guarding each step misses the next one added; a second app target is more to build and sign.
**Trade-offs:** The tests no longer exercise `OsdropApp`'s wiring; it is covered by the manual matrix. Should Xcode stop setting those variables, the full app runs again; a test checks the host has no menu bar icon.
**Revisit if:** A test needs the running app; then it builds what it needs itself.

---

## 2026-11-23 — Phones exchange files through a corner box, Android first, in 0.2.0
**Chosen:** User decisions, changing the plan of 2026-11-09: phones come in 0.2.0, after the 0.1.1 release, not after 1.0. A phone sends and receives files: a file dragged to the phone's corner on a Mac or PC goes to the phone, and a file the phone sends (share sheet, a computer picked there) opens a box at that corner, from which it is dragged out. The phone is reachable only while Osdrop is open on it; there is no clipboard with phones yet. Android comes first, as an APK on the GitHub release signed with the release keystore; Google Play and the iPhone come later.
**Alternatives:** Receive-only phones (the plan of 2026-11-09); the mobile app before the 0.1.1 release; a background service on Android that keeps the phone reachable; placing the phone on an edge in the arrangement instead of a corner; clipboard now, sent from the phone with one tap; Google Play from the start, which would make the app leave received APKs to the Files app.
**Why:** The user moves photos and APKs between the phone and the computers by hand today. 0.1.1 carries fixes the tester needs, so it ships first. A corner does not collide with crossing at an edge. Android and iOS let no app read the clipboard in the background, so phone clipboard would need a tap, and files matter more. A background service costs battery and a Play review justification.
**Trade-offs:** With the app closed the phone's corner takes nothing. `REQUEST_INSTALL_PACKAGES` needs a declaration when the app moves to Google Play.
**Revisit if:** Users expect the phone to be reachable with the app closed, or ask for the clipboard.

---

## 2026-11-25 — On the PC, the engine owns a phone's corner and places the WPF box
**Chosen:** A phone's corner is a target window of the engine's `EdgeTargets`, above the edge strips and shown with them while the left button is held; it reports drags reaching and leaving it and sends a drop to the phone itself. The shell's box is a WPF window whose handle the shell passes with the corner; the engine places it in the chosen corner in physical pixels and grows the corner's target over it. While a drag hovers, the box is click-through, so the target under it keeps the drag; dragging a file out of the box clears the corners until the drag ends.
**Alternatives:** A WPF drop target in the corner and a box placed by WPF.
**Why:** The WPF shell is system-DPI aware, so its coordinates are scaled on a monitor of another DPI, while the engine's targets thread works in physical pixels. The engine's targets already read virtual files (Outlook attachments, zip folders), refuse Osdrop's own drags and keep a fixed order above the edge strips; a second target in WPF would repeat that and race the strips for the top.
**Trade-offs:** The box's place is decided on another thread than the one that owns it (`SWP_ASYNCWINDOWPOS`): it can show for a frame where WPF guessed before the engine moves it.
**Revisit if:** The shell becomes per-monitor DPI aware.

---

## 2026-11-25 — The iPhone app: platform 4, in the Mac project, sharing through the App Group
**Chosen:** iOS is platform 4 in protocol minor 1, which is not released yet, so Android and iOS arrive together; every client treats both as phones, and phones list and pair with computers only. The iPhone app is an iOS target of the Mac's XcodeGen project (`macos/OsdropPhone`, bundle `com.akinalpfdn.osdrop.ios`), as Osplay builds its iPad app, and compiles the Mac's Bonjour and Keychain sources unchanged. The share extension never touches the network: it copies the shared files into the App Group (`group.com.akinalpfdn.osdrop`) with the computer they go to, and the app sends them while it is open. Received files land in the app's Documents folder, which the Files app shows; photos and videos go to Photos when the user asks.
**Alternatives:** A protocol minor 2 for iOS; a separate Xcode project for the phone; a share extension that runs its own mesh and sends at once; saving every received photo to Photos by itself.
**Why:** Minor 1 has not shipped, so a second minor only adds a compatibility rule nobody needs. One project keeps one core package build and one set of signing settings. An extension has a tight memory limit and is ended when the sheet closes, while a send lasts as long as the computer fetches; it would also need the identity and group state shared with it. Writing to Photos needs a permission the user grants for a reason they can see.
**Trade-offs:** A file shared while Osdrop is closed waits until the app is opened. The Mac's sources the phone builds must stay free of AppKit.
**Revisit if:** iOS gives share extensions longer network time, or users expect files to leave without opening the app.

---

## 2026-12-31 — Windows move between computers as a live picture, through a virtual display
**Chosen:** User decision: a window dragged through the edge opens as a window on the other computer and is used from there, while its app keeps running where it was. This changes the scope, which said that no pixels are sent. The window moves to a virtual display made for it, so it leaves its own computer's screen; that display is captured, encoded and shown in an ordinary window. Mac to PC comes first and ends with a go/no-go on text sharpness and latency; then dragging, PC to Mac, and every direction. Windows gets Osplay's signed Virtual Display Driver, so Osdrop is no longer driver-free there. The code is copied from Osplay at a recorded commit, as before.
**Alternatives:** Leaving it to Osplay; capturing the window where it stands on the Mac's screen; building the drag first.
**Why:** The gesture, the arrangement and the input control are Osdrop's, and Osplay sends no input by design. A window captured in place would stay on the Mac's screen, and clicks sent to it would need it in front there. Menus and dialogs open on the same virtual display, so they are captured too. Text sharpness decides whether the feature is worth using, so it is tested before the drag is built.
**Trade-offs:** Osdrop needs Screen Recording permission on the Mac and a driver on Windows. The computer that runs the app has one cursor and one keyboard focus, so nobody else can use it meanwhile. The private `CGVirtualDisplay` API can break with a macOS release.
**Revisit if:** The Phase 24 test finds text too soft or the latency too high, or macOS drops the virtual display API.

---

## 2026-12-31 — Pictures of shared windows: Osplay's media code, on the input socket with keys of their own
**Chosen:** `core/src/media/{access_unit,packetizer,reassembler,retransmit_cache,rate_limiter}` and their tests are copied from Osplay commit `a0dba1ad486dbf2fa960b6812551500795c9023a` and adapted: streams became windows with a u32 ID, and the reassembler bounds its unfinished frames when a fragment arrives instead of only on its timer. Video datagrams use the session's input socket with their own keys, sequence and replay window. Protocol minor 2 adds them, the messages 0x60–0x65 and Capabilities bit 5, which is never announced to a peer of an older minor.
**Alternatives:** A second UDP socket per session; video under the input keys and sequence; video over a transfer stream (TCP).
**Why:** One socket needs no second port, token or firewall state and already follows the peer to a new address. Sharing the input's sequence would let a large frame push pointer motion out of the replay window. TCP would hold every later frame behind one lost segment. Any number of fragments can arrive between two timer ticks, and a faulty member could have made the original hold gigabytes. A peer of minor 1 ends the session on an unknown feature bit.
**Trade-offs:** Video and input share the socket's buffers, so a burst of video can delay a pointer datagram; large frames need pacing, as in Osplay, when windows are sent.
**Revisit if:** Pointer latency rises while a window is shared.

---

## 2026-12-31 — A shared window takes input like an ordinary window
**Chosen:** User decision: the cursor stays on the computer that shows the window. The window receives mouse, scroll and key events as any window does, and they are sent to the computer the app runs on, which injects them at the matching point of the virtual display. A click gives the window the keyboard.
**Alternatives:** The cursor entering the picture crosses to the virtual display, as it crosses a screen edge.
**Why:** Windows already knows which window is under the cursor, which has the keyboard and what covers it, so Alt+Tab and overlapping windows work without rules of Osdrop's own.
**Trade-offs:** With the mouse on the Mac, events travel to the PC and back. The Mac then has to accept injected input while its own is captured, which is not measured yet. The cursor's shape has to be sent to the window.
**Revisit if:** macOS does not apply injected input during a capture, or the round trip is felt.

---

## 2026-12-31 — Shared windows: loss repair, pacing and limits
**Chosen:** As Osplay repairs its streams: one request for missing fragments, then a keyframe, and the last fragment repeated while a window is still. Large frames leave at a fixed 100 Mbit/s. A computer shares at most 4 windows and shows at most 8. The windows permission is on by default, like the others, and the stored group state becomes version 3.
**Alternatives:** Pacing by the encoder's bitrate and the frame interval, as Osplay does; no limits.
**Why:** Osplay spreads every frame over half a frame interval, which adds up to 8 ms to each; a window is typed into, so its small frames must leave at once, and 100 Mbit/s is far above what a window's encoder produces. The limits bound the memory a faulty member can claim.
**Trade-offs:** An older Osdrop refuses a version 3 group state instead of reading it, so the group cannot be used after going back to one. On a network slower than 100 Mbit/s keyframes can still be lost and repaired.
**Revisit if:** Phase 24's Wi-Fi measurements show loss after keyframes.

---

## 2026-12-31 — A shared Mac window gets a display of its own, off a corner of the desktop
**Chosen:** One virtual display per window, sized to the window plus a menu bar, placed diagonally off a corner of the user's displays, set for the session only and left out of the screens other computers see. The whole display is captured, menu bar included. Osplay's provider, capture, encoder and pipeline are copied from its commit `a0dba1ad486dbf2fa960b6812551500795c9023a`, with its guard against displays that share a unit number.
**Alternatives:** One large virtual display for every window; capturing the window alone (`SCContentFilter(desktopIndependentWindow:)`); a display beside the desktop, where macOS puts a new one.
**Why:** A display of its own keeps windows from covering each other and makes resizing one of them independent of the rest. Capturing the window alone leaves out its menus, popups and dialogs, and the other computer would have no way to the app's menu bar. A display along an edge catches the user's cursor and blocks the crossing to another computer there.
**Trade-offs:** The menu bar takes room in the picture. Making a display makes macOS rearrange for a moment. The encoder's limit (measured: 4096×2304 on an M3) means windows larger than 2048×1152 points are captured at one pixel per point.
**Revisit if:** macOS does not keep a display that touches the others in one point only, or the text of large windows is too soft.

---

## 2026-12-31 — A shared window on the PC: its input, its cursor and how its picture is drawn
**Chosen:** The window's input has messages of its own (0x66–0x69, WindowMotion) and a ledger of what is down on the owner. The cursor travels as one of 14 kinds, and each computer draws its own. The PC's window opens in front without the keyboard, at the size it has on the Mac. Its picture is converted at its own size and scaled by Direct2D. Osplay's decoder and viewer drawing are copied from its commit `a0dba1ad486dbf2fa960b6812551500795c9023a`, without its overlay, statistics and cursor pictures.
**Alternatives:** Reusing Enter and the control layer for a window; sending the cursor's picture; scaling in the video processor; a WPF window with the picture inside.
**Why:** Control means one controller and one endpoint with a captured cursor; a window has neither, and several can be open. System cursors follow the PC's own size and theme. The video processor's scaler differs between drivers and softens text. The engine's thread is per-monitor DPI aware, which the WPF shell is not.
**Trade-offs:** An app's own cursor pictures show as an arrow, and Windows has no grabbing hand. When the picture changes size, the PC asks for one more keyframe, because the news and the frames travel apart.
**Revisit if:** Text is too soft in a window that is not shown pixel for pixel, or apps with their own cursors turn out to matter.

---

## 2026-12-31 — A window dragged across an edge is handed over, not carried
**Chosen:** Every crossing with a window ends its move on one side and starts one on the other. The edges, the push and the probe are those of file drags; three small messages say that a window is moved, that it was taken and that a button holds one on its way. The PC presses the real left button on the window's title bar once it is there. The Mac moves a returning window through Accessibility instead of pressing. A dragged window opens on the PC at once, black until its picture comes.
**Alternatives:** Treating the window as an item of a file drag, with a parked drag and an outcome; pressing the title bar on the Mac as well; opening the window only with its picture.
**Why:** A window exists on one computer at a time, so there is nothing to park or to cancel, and a lost computer already sends windows home. On the PC the title bar is Osdrop's own, and the system's move loop brings snapping. On the Mac the title bar is the app's: a press may land on a tab and tear it off. A display takes about 1.3 s to be ready, too long for a cursor that carries nothing visible.
**Trade-offs:** A returning window follows the cursor at 60 steps a second through its app, which a slow app shows. A shared window cannot go straight to a third computer (Phase 27). A window returns at the size it had on the Mac, not at the one it was given on the PC.
**Revisit if:** The black second is disturbing (a still picture could be sent first), or the way back looks jerky.

---

## 2027-01-01 — Osdrop's virtual monitors use the driver's second hardware ID
**Chosen:** Osdrop creates its Virtual Display Driver devices with the hardware ID `MttVDD`, which the signed INF lists besides `Root\MttVDD`. Osplay's own devices keep `Root\MttVDD`. Before a device starts, Osdrop writes its modes into the shared settings file and keeps the modes it finds there.
**Alternatives:** Sharing `Root\MttVDD` and changing Osplay to recognise its devices by their `DeviceGroupId`; a renamed copy of the driver; an IddCx driver of Osdrop's own.
**Why:** Osplay's helper enables, disables and counts every `Root\MttVDD` device, released versions included, so only an ID it does not look for keeps the two apart without an Osplay update. Measured: Windows installs the driver on the device, and a restart of OsplayHelper leaves it running. A renamed or new driver needs a signature of its own.
**Trade-offs:** Both programs still share one driver package and one settings file. They have to use the same driver version, and removing the driver with Osplay takes it from Osdrop, which has to install it again. If both write the settings at the same moment, a device can start without its mode; the mode has to be checked and the start repeated.
**Revisit if:** A later driver version drops the second ID, or a session of each at the same time shows a conflict.

---

## 2027-01-01 — OsdropService controls the virtual monitors through a pipe of its own
**Chosen:** `OsdropService` starts and stops the driver's devices for one client over `\\.\pipe\com.akinalpfdn.osdrop.monitors`. A monitor lives as long as the client's connection. Each start names one exact size; another size means a second monitor, to which the window moves before the first one goes. The settings file is changed only while a device starts and then put back. The device control is adapted from Osplay's helper at commit `a0dba1ad486dbf2fa960b6812551500795c9023a`.
**Alternatives:** More commands on the input pipe, carried out by OsdropInput; a list of common sizes per monitor, switched while it runs; leaving Osdrop's modes in the settings file.
**Why:** A slow or failed device change must not hold up the mouse and keyboard, and OsdropInput stays small. Only a start offers a size nobody listed, and with two monitors the window is never without one. A file that is put back leaves Osplay with exactly what it wrote.
**Trade-offs:** Resizing takes about as long as starting a device (0.3 s measured), and for a moment there are two monitors.
**Revisit if:** Resizing feels slow; switching between listed sizes took 0.15 to 0.3 s without a start.

---

## 2027-01-01 — Osdrop brings its own copy of the driver package
**Chosen:** The installer bundles the pinned, signed Virtual Display Driver release that Osplay ships, adds it to the driver store without touching existing devices, and leaves a copy next to the service. The service adds that copy again when the package is missing and replaces a device whose package is gone. Uninstalling removes the package only when Windows reports that no device uses it.
**Alternatives:** Relying on Osplay's installation; only reporting the missing driver and asking for a repair; leaving the package behind on every uninstall; trusting the driver's publisher from the installer.
**Why:** Osplay's released uninstaller force-removes the package for every program, and that cannot be changed for versions already out. Windows itself knows whether a device still has the driver, so Osdrop needs no record of who installed it. Trusting a publisher is the user's choice.
**Trade-offs:** About 130 KB more in the installer. Both programs have to move to a new driver version together. On a PC where nobody accepted the publisher permanently, the service cannot add the package again and the installer has to run.
**Revisit if:** Osplay stops removing the package by force, or the driver gets a Microsoft signature.

---

## 2027-01-02 — A shared PC window gets a monitor of its own at 200%, with a black backdrop
**Chosen:** One virtual monitor per window, of twice the window's pixels at 200%, 48 points higher than the picture, diagonally off a corner of the desktop. Another size is another monitor. A black window covers the monitor behind the shared one. Capture, converter, encoder, frame pacer, stream helpers and display scale requests are copied from Osplay commit `06d3c1d7269f7d8c8568d9702e63147641b54a82`; the commit named for the earlier copies is not in this PC's clone.
**Alternatives:** The scale of the user's own monitor; hiding the taskbar on the virtual monitor; Windows Graphics Capture of the window alone; leaving the wallpaper visible at the edges.
**Why:** A Mac's display shows two pixels per point, and a picture made at 100% is soft there. Windows has no setting that keeps the taskbar off one monitor only. Capturing the window alone leaves out its menus and dialogs, as on the Mac. In the first trial an animated wallpaper behind the window's round corners caused 30 pictures a second of a window that stood still.
**Trade-offs:** Windows smaller than 800x640 points are made that large, because Windows offers no 200% below. Windows larger than 2048x1152 points are sent at a smaller scale. Apps that do not follow a change of scale look blurred or wrongly sized while they are away.
**Revisit if:** Resizing feels slow, or an app that matters does not take the change of scale.

---

## 2027-01-02 — Everything about sharing a PC window runs on one thread
**Chosen:** `SharingHost` owns the windows, their monitors and the borrowed input on one thread; everyone else leaves work for it. Only the picture of each window has a thread of its own.
**Alternatives:** A thread per window; starting monitors in the background and handling what arrives meanwhile.
**Why:** The rules for putting a window back hold only if nothing else happens in between. In one order, a window that is closed, resized or refused while its monitor starts needs no states of its own. Core's threads and the input bridge never wait for it.
**Trade-offs:** While a window is sent or resized (measured: up to 2 s for sending, up to 4.7 s for another size), input for the other shared windows waits. A service that does not answer holds everything up for 15 s, once; after that its connection counts as broken.
**Revisit if:** Using one window while another is resized turns out to matter.

---

## 2027-01-02 — The service wakes the driver's pipes while it stops a virtual monitor
**Chosen:** While `OsdropService` stops or removes a device of the Virtual Display Driver, it connects to `\\.\pipe\MTTVirtualDisplayPipe` every 20 ms and closes the connection again, without sending anything and as an anonymous client.
**Alternatives:** Installing devices disabled, and waiting 2 s before the first stop (both tried: Windows started the device anyway, and it hung again); all devices in one host process; a fixed driver of Osdrop's own.
**Why:** The driver ends by connecting to its own pipe and waiting without a limit for the thread behind it. Every host process has a pipe of that name, and Windows connects to the one that waited longest. With two monitors the newer one therefore wakes the older one's thread and hangs until Windows ends its process after 60 s. The hangs of both trials fit this to the second, and a model of the driver's code hangs the same way and ends within 62 ms with the connections. The third trial, with them, ran without a hang. One shared process would mix the monitors' modes.
**Trade-offs:** It depends on the name of the driver's pipe. Osplay's helper does not do this, so it can hang when it stops a monitor while an older one of Osdrop's runs; not measured yet.
**Revisit if:** A signed driver release ends its thread in another way, or Osplay hangs next to Osdrop.

---

## 2027-01-02 — Osdrop puts the PC's own monitors back when a virtual one moved them
**Chosen:** User decision. Osdrop notes where the user's monitors are before it starts or stops a virtual one, and within three seconds of that puts back every one Windows moved, together with the virtual monitors, in one unsaved change of the display configuration. The virtual ones stand in a diagonal row off one corner, without a row or column of pixels in common with another monitor. What moves later counts as the user's own change and stays.
**Alternatives:** No resizing while several windows are away; leaving it as a known problem.
**Why:** Windows rearranges the desktop for a set of monitors it has not seen. With three virtual ones it kept the PC's second monitor out of its place for 7 s, and with it the windows there and the edges other computers are reached through; with this, 1.5 s in all. Windows closes the gap between monitors that share a row or column, so only a diagonal row stays where it is put. Without resizing, sending a third window would still do it.
**Trade-offs:** The monitors can still move for a moment. A change the user makes in Settings within those three seconds is undone. Osdrop changes the place of monitors that are not its own.
**Revisit if:** Windows or a graphics driver does not take the arrangement, or the short movement disturbs.

---

## 2027-01-02 — The Mac shows windows of other computers as ordinary windows, with Osplay's decoder
**Chosen:** One `NSWindow` per window, whose picture is decoded with VideoToolbox and shown in an `AVSampleBufferDisplayLayer` away from the main thread. The decoder, the renderer and the reading of H.264 units are copied from Osplay commit `06d3c1d7269f7d8c8568d9702e63147641b54a82`. Changed in the copy: after a frame that failed, the next keyframe gets a new decoding session; the picture's size is checked before a session is made; start codes are found with `memchr`; the last frame is kept and shown again when macOS dropped it.
**Alternatives:** Drawing with Metal; `AVSampleBufferDisplayLayer` decoding by itself.
**Why:** The path is in use in Osplay. A window that stands still sends no frames, so the last one has to be at hand here. Osplay keeps a session that failed when the stream's parameters stay the same; whether that session can work again is not documented (not measured, and not changed there).
**Trade-offs:** How the layer scales a picture that does not match the display's pixels, as on a screen that is not Retina, is macOS' choice.
**Revisit if:** The picture is not sharp enough on an external monitor.

---

## 2027-01-02 — A shown window brings Osdrop into the Dock, with the app's own icon
**Chosen:** User decision: the icon of the app on the other computer. Osdrop has a Dock icon while it shows windows, and the owner sends the app's icon in a new message, WindowIcon (PNG, at most 32 KB and 256 pixels a side).
**Alternatives:** Osdrop's own icon in the Dock; no Dock icon, which leaves the windows out of ⌘Tab.
**Why:** A window on a Mac has no icon; the Dock and ⌘Tab have. A Mac without the PC's app has no icon for it, so it has to travel.
**Trade-offs:** One process has one icon: with several windows it is the one used last, and the name next to it stays Osdrop. The image comes from another computer and is decoded by ImageIO after its type and size were checked.
**Revisit if:** Several windows at once turn out to be common; a helper process per window would give each its own icon and name.

---

## 2027-01-02 — ⌘Q in a shown window gives it back
**Chosen:** While a window of another computer has the keyboard, every key goes there except ⌘Q, which gives the window back, as Alt+F4 does on a PC.
**Alternatives:** Sending ⌘Q on (Ctrl+Q on a PC); letting the Mac quit Osdrop; keeping the Mac's own ⌘W, ⌘H and ⌘M.
**Why:** ⌘Q means "close this app", and the app the user sees is the window. Quitting Osdrop would end every connection. ⌘W, ⌘H and ⌘M have meanings of their own in the other computer's apps.
**Trade-offs:** An app that uses Ctrl+Q does not get it from a Mac. The window is minimised with its button only.
**Revisit if:** Users miss the Mac's own window shortcuts.

---

## 2027-01-02 — A PC window dragged to the Mac follows the cursor without a press
**Chosen:** The window opens with its title bar under the cursor and Osdrop moves it until the button goes up, as it does with a Mac window that comes back.
**Alternatives:** Pressing the left button on its title bar, as the PC does, so that macOS moves it.
**Why:** One way of holding a window on the Mac instead of two, and the one that is in use. No press can land on a title bar button, and a window let go before it came needs no release.
**Trade-offs:** macOS does not offer to tile the window during that first drag, only when it is moved again.
**Revisit if:** Users expect to tile a window while it arrives.
