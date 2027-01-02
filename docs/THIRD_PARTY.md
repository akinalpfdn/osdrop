# Third-party components

Licenses were reviewed on 2026-11-02, and Monocypher's and Asio's again on 2026-11-03. Each component is
re-checked when it is first added to the build (the phase is listed) and whenever its pinned
version changes.

| Component | Used for | License | Distributed with Osdrop | Added in |
|-----------|----------|---------|-------------------------|----------|
| [Monocypher](https://monocypher.org) 4.0.3 | X25519, ChaCha20-Poly1305, BLAKE2b | BSD-2-Clause or CC0-1.0 | Yes — vendored source (`core/third_party/monocypher`) | Phase 6 |
| [Asio](https://think-async.com/Asio/) 1.38.2 (standalone) | Sockets and timers in `core` | BSL-1.0 | Yes — vendored headers (`core/third_party/asio`) | Phase 7 |
| [WPF-UI](https://github.com/lepoco/wpfui) | Fluent controls, theme following | MIT | Yes — NuGet assembly | Phase 17 |
| [H.NotifyIcon.Wpf](https://github.com/HavenDV/H.NotifyIcon) 2.4.1 | Windows tray icon | MIT | Yes — NuGet assembly | Phase 0 |
| [CommunityToolkit.Mvvm](https://github.com/CommunityToolkit/dotnet) 8.4.2 | WPF view models | MIT | Yes — NuGet assembly | Phase 0 |
| [GoogleTest](https://github.com/google/googletest) 1.18.0 | C++ tests | BSD-3-Clause | No — build time only | Phase 0 |
| Noise test vectors from [cacophony](https://github.com/haskell-cryptography/cacophony) and [noise-c](https://github.com/rweather/noise-c) | Handshake tests (`core/tests/data`) | Unlicense; MIT | No — test data only | Phase 6 |
| [xUnit.net](https://xunit.net) v3 | C# tests | Apache-2.0 | No — build time only | Phase 0 |
| [XcodeGen](https://github.com/yonaskolb/XcodeGen) | Xcode project generation | MIT | No — build tool | Phase 0 |
| [Virtual Display Driver](https://github.com/VirtualDrivers/Virtual-Display-Driver) (MttVDD) 25.7.23 | Monitors for the windows a PC shares | MIT | Yes — signed release binaries, in the Windows installer | Phase 26 |
| [Inno Setup](https://jrsoftware.org/isinfo.php) | Windows installer | Inno Setup License | Installer runtime only | Phase 19 |

Release packages must include each distributed component's copyright and license text: the macOS
app in its acknowledgements resource, the Windows installer on its license page and in the install
folder.

## Virtual Display Driver

The installer bundles the official signed release, unchanged and pinned by its SHA-256
(`scripts/windows/Build-Installer.ps1`), with its MIT notice in
`licenses\VirtualDisplayDriver-LICENSE.txt`. SignPath Foundation signed it for its project. It is the
version Osplay ships, and has to stay so: both programs use one driver store and one settings file.

## Code from Osplay

Parts of [Osplay](https://github.com/akinalpfdn/osplay)'s core (MIT, same author) are copied into
`core/` and adapted. Phase 5 copied the protocol utilities (`util/expected.hpp`,
`protocol/byte_io.hpp`, the UTF-8 rules of `protocol/text.cpp`), the codec and fixture layout and
the fuzz replay runner; Phase 6 copied the Noise handshake, cipher states, replay window,
randomness injection, the identity C API and the Noise test vectors, and Phase 7 the control
framing, the clock offset estimator, traffic marking and the design of the session engine and its
Asio transport. Phase 24 copied the media code for shared windows: packetizer, retransmit cache,
reassembler, rate limiter and their tests; and into the Mac app its virtual display provider, screen
capture, H.264 encoder and stream pipeline, and into the Windows engine its Media Foundation H.264
decoder and the drawing of its viewer. Phase 26 adapted the device control of its helper service for
`OsdropService`, and copied into the Windows engine its Desktop Duplication capture, NV12 converter,
Media Foundation H.264 encoder and display scale requests, and into `windows/shared` its frame pacer
and H.264 stream helpers with their tests, and into the Mac app its VideoToolbox decoder, sample
buffer renderer and H.264 stream reading with their tests. The Osplay commit
each copy comes from is recorded in `DECISIONS.md`. A security fix in either project is checked
against the other.
