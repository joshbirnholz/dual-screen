# GameShare relay for Age of Decomp

Experimental Linux host. Use with the [matching game branch](https://github.com/joshbirnholz/age-of-decomp/tree/experiment/dualscreen-gameshare). Rebuild the game from that branch. An older two-window build will ignore the bridge.

## Build on Linux

Use CMake 3.18+, C++17, pkg-config, SDL2, zlib, OpenGL and FFmpeg development files (libavcodec, libavutil, libswscale). Build against the host distribution's library versions. From the Dualscreen repository root run

```sh
cmake -S gameshare -B build-gs -DCMAKE_BUILD_TYPE=Release
cmake --build build-gs -j4
ctest --test-dir build-gs --output-on-failure
cd build-gs
```

For a game-side build alone use -DBRIDGE_ONLY=ON. The normal Dualscreen application build is unchanged.

## Play

If using the SteamOS archive, extract it on a Linux filesystem and open a terminal in the extracted directory. The relay in that archive needs libavcodec.so.62, libavutil.so.60 and libswscale.so.9.

1. Use a trusted private LAN. Anyone who can join the advertised session can receive the guest stream and control Player 2. Stop any other Dualscreen host. Run one copy of `./dualscreen-gameshare` and leave it open.
2. In another terminal in the same directory run `export AOD_DUALSCREEN="$PWD/libds_gameshare.so"`. Launch the rebuilt game from that shell, as the same user and with the same XDG_RUNTIME_DIR. Only point this variable at a trusted library. The game loads native code from it.
3. Connect a Dualscreen companion to **GameShare**. Use the bottom / GamePad screen. The Wii U profile carries the 16:9 image and both sticks. The relay grants only the bottom screen even if a client requests the top one.
4. Continue the game and select GameShare (Local) with Player 1. A physical second controller may still be needed for entry. Media begins when both endpoints are connected. Keep the main game visible, in SDR, with frame generation off.
5. End co-op in the game. Restart the relay for another session. Ctrl+C stops the relay. To restore normal local output, unset AOD_DUALSCREEN and restart the game.

The guest feed is 1280×720 RGBA before encoding, with 48 kHz stereo. It uses the game's own guest image and mix. No display capture, virtual controller, motion or rumble. The host never receives Player 1 media. During a disconnect guest audio stays silent locally, remote input releases and the local second pad can take over. Shift+F10 toggles a local video preview. The plugin retries the local link while the game session is running.

## Tests

Run tests with no active game or other relay. The CTest bridge test uses the same local socket. For a network smoke test, build the optional target with `cmake --build build-gs --target loopback -j4` from the repository root. Start the relay, then run `./loopback` from the build directory. It uses synthetic pixels, stereo PCM and button presses with a real CompanionSession on localhost. It checks the guest-only grant, decoded dimensions, audio and return input. This test opens the normal LAN host and needs a trusted network.
