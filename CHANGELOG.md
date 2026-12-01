# Changelog

## Unreleased (after 1.0.1)

### Low-latency MIDI clock input
- MIDI input is read by a dedicated thread woken by `poll()`; clock ticks, START, CONTINUE and STOP are handled on arrival instead of once per frame (about 16 ms).
- The tempo is computed from `CLOCK_MONOTONIC` microsecond arrival times of the ticks.
- Step requests reach the audio callback through atomics, without taking the audio lock for each tick.
- MIDI output is written by the same thread, without waiting for the next frame.
- Audio buffer reduced from 512 to 128 samples (11.6 ms to 2.9 ms). `ACID_BUF` overrides it (for example `ACID_BUF=256` if the sound crackles).
- Not changed: 24 ppqn, one step per 6 ticks, START / CONTINUE / STOP behaviour.
- Not yet measured end to end with the Digitakt; to be confirmed by listening.

## 1.0.1
- Shows PORT BUSY when another program holds the MIDI port.
- Action info window moved to the top; screenshots in the README and the manual.

## 1.0
- First release.
