# Building FENTANYL-o3 1.0.1

The program is plain C (SDL2) plus a small C++ part (Plaits / Clouds by Mutable Instruments).

## For the console (RG40XX V, ROCKNIX, aarch64)

Requirements: [Zig](https://ziglang.org) (used as a C/C++ cross compiler), the SDL2 headers, and a copy of the console's
`libSDL2-2.0.so.0` (for example from `/usr/lib/` on the device) to link against. Nothing from the copy is shipped.

    SDL_INC="-I/path/to/SDL2/include/SDL2" SDL_LIB=/path/to/libSDL2-2.0.so.0 ./build.sh arm

The result is `build/arm/acid303`. To install it, build the release layout like this and copy it to the console:

    /storage/roms/ports/FENTANYL-o3.sh           (assets/FENTANYL-o3.sh)
    /storage/roms/ports/acid303/acid303         (the binary you built)
    /storage/roms/ports/acid303/logo_*.raw  jetbrainsmono_med.ttf   (from assets/)

## For your computer (testing)

Requirements: clang, clang++, SDL2 (`sdl2-config`).

    ./build.sh host
    cd assets && ../build/host/acid303 --windowed

## Test switches (environment variables)

`ACID_DEMO=1` generates two lines instead of the empty project (for screenshots); `ACID_SHOT=file.bmp` saves a screenshot after a few frames and quits; `ACID_PAGE` (0 sequencer, 1 synth, 2 generator), `ACID_MENU=1`,
`ACID_MON=1` (MIDI monitor), `ACID_AUTOPLAY=1`, `ACID_ENG=n`, `ACID_BATT=n` (simulated battery), `ACID_MIDI_DEV=/path/fifo` with
`ACID_MIDI=1` (simulated MIDI input), `ACID_DEBUG=1` (state on stderr), `ACID_SELFTEST=1` (patch save/load test),
`ACID_SPLASH=1` `ACID_SPLASH_T=ms` (intro frame), `ACID_NOSPLASH=1`.

## Layout

- `src/acid303_v3_head.c`, `src/acid303_v3_tail.c`: the application (they are concatenated into one file by `build.sh`).
  head = state, LEDs, MIDI, audio, patches, settings; tail = drawing, menu, pages, input, main loop.
- `src/acid_voice.c`: the 24 dB filter voice. `src/mi/`: the C wrapper around Plaits and Clouds.
- `third_party/x0x/`: the 303 voice and line generator from X0X (modified, see `MODIFICATIONS.txt`).
- `third_party/mi/`: Plaits, Clouds and stmlib (Mutable Instruments, MIT).
- `tools/make_logos.py`: regenerates the name artwork. `assets/`: runtime assets and the launcher.
