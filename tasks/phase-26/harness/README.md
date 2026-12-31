# The harness, as the reviewer ran it

Not part of the build. A starting point for task 01's host test, kept as it was run on
31 December on a Linux host with g++ 13.

- `mock.h` — what stands in for FreeRTOS and the rest of `WalterModem`: the buffer pool
  (eight buffers of 1540 bytes, as the library's), a queue that collects what the parser
  hands on, and the declarations of the functions lifted.
- `cuts.cpp` — the record of 31 December as a stream, cut in the receive task's own
  rhythm and by a seeded generator; counts the buffers that are exactly `OK`.
- `one_cut.cpp` — one answer, one forced cut at every position.

**The parser itself is not here.** It was lifted from the library at 1.5.0, unedited:
lines 1032 to 1446 of `src/WalterModem.cpp` (`_getFreeBuffer`'s body to the end of
`_parseRxData`), written to `parser_lifted.inc` behind `mock.h`, whose last line is that
first function's signature.

```
sed -n '1032,1446p' managed_components/dptechnics__walter-modem/src/WalterModem.cpp > parser_lifted.inc
g++ -std=c++17 -O1 -o cuts cuts.cpp && ./cuts
g++ -std=c++17 -O1 -o one_cut one_cut.cpp && ./one_cut
```

**What bit:** `_receivedPayloadSize` is a `size_t` filled by `sscanf("%d")`. On a host of
64 bits that writes four bytes of eight and the test dies or lies. The mock makes it 32
bits and sets `SIZE_MAX` to `0xFFFFFFFFu`, as on the board.

**What it printed, unpatched:** about 1 880 of 40 040 cuts lose an `OK`, whatever the
read's length; with one forced cut, exactly the cut at header + payload + 1 (and the one
128 bytes before it). With both changes of task 01: none.

A test by line numbers is the reviewer's shortcut and no way to keep a test: task 01
builds its test from the file the board builds.
