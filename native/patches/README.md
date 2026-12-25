# Fixes carried on UxPlay

UxPlay (`native/third_party/UxPlay`) stays pinned at v1.73.7 (`df67c21`). That release rejects every on-screen PIN
pairing: its `raop_handlers.h` wants a 64-byte client proof, but the SRP it uses is SRP-6a with SHA-1, whose proof
is 20 bytes, so every attempt ends with "Client Authentication Failure (client_proof_len 20 invalid)". Upstream fixed
this, and more of the PIN pairing, after the release. Those commits are carried here, unchanged, until the submodule
moves to a release that holds them. A few holes have no fix upstream yet: those are carried as local patches, listed
after the upstream ones, until upstream fixes them (then the local patch is dropped for the upstream commit).

## How they are applied

- `uxplay/upstream.txt` lists the upstream commits, in order, with the paths each one carries. The `.patch` files are
  `git format-patch` files of those commits (upstream author, date and message kept), produced from the list by
  `just uxplay-patches-export`. They are never edited by hand.
- A local patch is listed there as `local <file>`, at its place in the order. It is a `git format-patch` file made
  on top of the patches before it (subject `local: ...`, our author), touches `lib/` only, and is kept as it is by
  `just uxplay-patches-export`. To change one: apply the series to a copy of `lib/` in a scratch git repository,
  commit the change on top, and write it again with `git format-patch` under the same number.
- At configure time, host and Android alike, `native/cmake/uxplay_patches.cmake` copies the submodule's `lib/` under
  the build tree, applies the patches to the copy with `git apply`, and the build uses that copy. The submodule's
  working tree is never changed. A patch that does not apply stops the configure step with its name and git's message.
- `just test-native-lib` checks that each patch still applies on top of the ones before it, that the files match
  `upstream.txt`, and that a full PIN pairing works against the patched `lib/` (`tests/lib/test_pin_pairing.c`).
  Each local patch also has tests of the hole it closes (named in the table below).
- When the submodule moves: drop each patch the new release already holds (from `upstream.txt` too), run
  `just uxplay-patches-export` and `just test-native-lib`. A local patch whose hole the release fixes is dropped too;
  one that no longer applies is made again on top of the new series.

## The patches

| # | Upstream commit | Why it is carried | Left out |
|---|-----------------|-------------------|----------|
| 0001 | `d29dfab` pairing.c: remove unused argument in srp_validate_proof | Removes the 64-byte proof check that rejects every PIN pairing (the release carries it from `e0b5309`). The commits below are written on top of it. | nothing |
| 0002 | `60e6430` Fix memory leaks in SRP6a pin-pairing mode | Checks the proof is 20 bytes (`SRP_PROOF_SIZE`), checks the sizes of the step-3 keys and of the SETUP keys before copying them, frees what PIN pairing leaked. | `uxplay.cpp` (not built here) and `lib/http_request.c` (a comment and a constant in `parse_ptth`, a function v1.73.7 does not have) |
| 0003 | `28ed70a` pairing.c fix occasional missed leading 0 (from srp6a bn) | A salt or verifier with a leading zero byte (about 2 in 256 pairings) made pairing fail. Needed by 0004. | nothing |
| 0004 | `9c7af37` pairing: send the correct salt when it has a leading zero byte | With 0003 alone, the client got a truncated salt in that case and a right PIN failed. | nothing |
| 0005 | `90adc43` raop handler_pair_setup_pin: check random pin is set | Refuses pair-setup-pin (403) when no pair-pin-start set a PIN first, rather than pairing with PIN 0000. | nothing |

### Local patches

| # | Hole it closes | Tests |
|---|----------------|-------|
| 0006 | Steps 2 and 3 of pair-setup-pin used the SRP state of step 1 without checking it exists: one request sent out of order (step 2 or 3 first, or after a refused step 2) crashed the receiver. Step 3 also ran after a step 1 alone, against a session key of zeros anyone can derive: any key was paired without the PIN. Now step 2 needs a step 1 and checks one proof per step 1, step 3 needs a verified step 2; each refusal answers 470. Upstream master has no fix (checked against `90adc43`). | `tests/lib/test_break_pairing_order.c` (every case) |
| 0007 | In PIN mode SETUP ran whether or not the connection paired: a client that skipped pair-setup-pin and pair-verify reached `report_client_request`, and the device id it claimed was all the receiver knew of it. Now each connection records whether pair-verify proved a paired key (the key of a pair-setup-pin on this connection, or one `check_register` knows); in PIN mode SETUP answers 401 without it, and `report_client_request` gets that proof as the input value of `*admit` (in every mode; `check_register` is asked in every mode too). Adapted from upstream `9f8fa5c` and `d9e4269`, which only apply on later upstream code; unlike upstream, no `check_register` callback means no stored key is accepted. | `tests/lib/test_pair_verify.c`, `tests/core/test_pin_e2e.c`, `tests/core/test_break_lib_pin.c` (`break_lib_setup_without_pairing_is_refused`) |
| 0008 | A PIN given through `raop_set_plist("pin", 10000 + code)` (the engine's own code) was never taken away after a pair-setup-pin, so one code on screen took any number of guesses, and a wrong proof reached no callback, so nothing could count or brake wrong entries. Now step 1 always takes the PIN away (one entry per PIN shown; the next try needs a new pair-pin-start), and a proof checked and found wrong calls the new `pin_entry_failed` callback. | `tests/lib/test_pin_pairing.c`, `tests/core/test_break_lib_pin.c` (the brute force cases), `tests/core/test_adapter.c`, `tests/core/test_pin.c` |
| 0009 | pair-pin-start and pair-setup-pin were answered in every access mode. Outside PIN mode lib/ drew a PIN of its own that nobody sees and no brake counts (the engine only handles PINs in PIN mode), so a client could guess it without end, pair its key and then claim any device id at SETUP. Both now answer 403 unless the receiver is in PIN mode. SETUP also told the engine only whether a paired key was proved, not which: `report_client_request` now gets the key pair-verify proved on the connection (base64, NULL when none), so the engine matches the claimed device id against the record of that key; and a key paired with the PIN on a connection may set up a session only as the device id it paired under (401 otherwise). | `tests/lib/test_pairing_identity.c`, `tests/core/test_pairing_identity.c` |
| 0010 | `http_request` accepted a request body of any size, before any pairing, growing it without bound (an `int` length, an assert on a failed `realloc`): over 8 MiB it is now a parse error and the connection is closed. The cap counts each message's own body, so a request pipelined in the same read is not counted in the first one's. Upstream master has no fix. | `tests/lib/test_http_body_cap.c`, `tests/lib/test_break3_http_body.c` |
| 0011 | A connection held the receiver from its first request with a CSeq header, before any pairing: with takeover off every other connection got 409 (one OPTIONS from a stranger locked a paired phone out), with takeover on every known connection was dropped (one OPTIONS cut the admitted session). Now only a connection SETUP admitted holds the receiver; SETUP refuses a second client with 409 (takeover off) or the admitted new client takes over (takeover on). A session id that does not match its connection (an assert that crashed builds with asserts on, the debug APK included) is answered 400. With takeover off, /pair-pin-start and /pair-setup-pin are answered 409 too while another connection's client is admitted: a stranger could show a code over the owner's stream again and again, each one a wrong entry towards the brake, and nobody could use it. SETUP checks its eiv and ekey before the client is asked about, so a SETUP refused for them (400) admits nobody and opens no session. The PIN lib/ holds, set through `raop_set_plist` from the engine's threads while the HTTP thread uses it, is atomic. Upstream master has no fix. | `tests/core/test_admission.c` (every case), `tests/core/test_break2_pairing.c` (`unadmitted_connection_does_not_hold_the_receiver`, `takeover_needs_an_admitted_client`), `tests/lib/test_pin_set_threads.c` (with ThreadSanitizer too) |
| 0012 | lib/'s "hls" gate only ignored requests with no CSeq: one with a CSeq header skipped it, its connection was typed RAOP, and every HTTP/1.1 request then reached the AirPlay video handlers before any pairing, in every mode: `/server-info` answered with the video and HLS features and the MAC address, `/reverse` switched the connection to the reverse channel, `/getProperty` and `/setProperty` answered 200. Without HLS support every HTTP/1.1 request is now ignored, CSeq or not (mirroring and audio are RTSP/1.0). `http_handler_fpsetup2` also read byte 4 of a body it never checked: a `POST /fp-setup2` with no body, or one under five bytes, crashed the receiver; it now reads the version only when the body holds it. Upstream master has no fix. | `tests/core/test_no_sent_video.c` (`cseq_video_requests_get_no_answer`, `fp_setup2_without_body_does_not_crash`) |
| 0013 | `fairplay_setup` took byte 14 of the 16-byte `POST /fp-setup` body as an index into `reply_message[4][142]` without checking it and copied 142 bytes from there into the answer: anyone on the network, before any pairing and in every access mode, could ask for a mode of 4 to 255 and get up to 36 KiB of the process memory past the array sent back, or crash the receiver. A mode with no reply is now refused like an unknown FairPlay version. Upstream master has no fix. | `tests/core/test_audit_fp_setup_mode.c` (`unknown_mode_leaks_nothing`, `known_modes_are_answered`) |
| 0014 | `httpd.c` reads each connection into one 1024-byte buffer on its stack, and two paths went past its end, before any pairing. A connection starting with `HTTP/1.1` or `EVENT/1.0` is taken for a reverse-HTTP answer: at the debug log level, a read that filled the buffer had its NUL written one byte past it (0012 does not cover this path: it runs before the request reaches `conn_request`); the bytes are now printed with their length. `on_url` (`http_request.c`) copied the 8 bytes after the URL and its space as the protocol: a URL ending where a read ends made it read up to 9 bytes past the buffer; it now copies only what the read holds. Upstream master has no fix. | `tests/core/test_lib_read_bounds.c` (`reverse_answer_filling_a_read`, `url_ending_where_a_read_ends`; caught by `just test-native-asan`) |
| 0015 | `fairplay_handshake` kept the 164-byte `POST /fp-setup` message whatever its mode byte (byte 12); the SETUP that follows decrypts the stream key with it, and `playfair_decrypt` / `generate_session_key` (`playfair/omg_hax.c`) index `message_key[4][144]` and `message_iv[4][16]` with that byte unchecked: a mode of 4 to 255 read up to 36 KiB past those tables, reachable without pairing in OPEN mode. A mode with no tables is now refused at the handshake, which keeps nothing. Upstream master has no fix. | `tests/core/test_audit_fp_handshake_mode.c` (`handshake_with_unknown_mode_is_refused`, `setup_after_unknown_mode_reads_nothing`, `known_modes_still_set_up`) |
| 0016 | `modified_md5` (`playfair/modified_md5.c`) built each input word with `blockIn[4*j] << 24` on an `int`: a byte over 127, from the client's FairPlay message before any pairing, shifted into the sign bit (undefined behaviour). Each byte is now widened to `uint32_t` first; the words are unchanged. The rest of playfair relies on signed ints wrapping: it is built with `-fwrapv` and without the sanitizer's signed-overflow check (`native/cmake/uxplay_lib.cmake`), its shifts still checked. Upstream master has no fix. | `tests/core/test_audit_fp_handshake_mode.c` (`known_modes_still_set_up` runs the decryption under `just test-native-asan`, UndefinedBehaviorSanitizer included) |
| 0017 | The timing (NTP) thread asks the client for its time (a 300 ms receive timeout), then sleeps 3 s on a condition variable. `raop_ntp_stop` only signalled that condition: a stop sent while the thread was still in its receive was lost, the thread slept its full 3 s, and the join waited with it, on the HTTP server's thread when a session's connection closed: every connection of the receiver went unanswered for 3 s, so any client allowed to SETUP could freeze it by closing at once. The stop is now a flag set under the wait's mutex and checked as its predicate. Upstream master has no fix. | `tests/core/test_ntp_stop.c` (`teardown_right_after_setup_does_not_stall`, a timing port that never answers) |

### No AirPlay video

This receiver takes no video a client sends (AirPlay video, HLS): it publishes neither features bit 0 (video) nor
bit 4 (HTTP Live Streams) and sets lib/'s "hls" to 0. In `raop.c` `conn_request`, lib/ then ignores a request with
no CSeq before any handler, and 0012 ignores every HTTP/1.1 request (each route there is an AirPlay video one), CSeq
or not. The holes of lib/'s AirPlay video code (`http_handlers.h`, `airplay_video.c`) are out of reach, so no patch
is carried for them. `tests/core/test_no_sent_video.c` checks lib/ answers none of those requests.

Not carried: `3af5c23` "fix for incorrect call to raop_authorize when pin pairing in used". It fixes
`raop_handler_authorize`, a helper added upstream by `e4602b3`, after v1.73.7. In v1.73.7 the SETUP password check only
runs when the password callback reports a password, and the engine core reports none, so the bug it fixes is not there.

## Licence

UxPlay and these patches are GPL-3.0, like this repository. Each patch keeps its upstream author.
