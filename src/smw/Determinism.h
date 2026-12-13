#pragma once

// The determinism test (--autotest --at-determinism N): a fixed suite of matches (maps with moving
// platforms and circling hazards, in the modes whose objects move by sin, cos and atan2), CPU players
// only, the default settings and a seed of their own for each match. The state checksum every 60
// ticks of each.
//
// The suite runs N times (2: the second must give the first's checksums: the same machine, the same
// results), and the checksums are compared with a reference (--at-determinism-ref FILE, written by
// another build with --at-determinism-out: the PC's, for the Xbox). The result is printed, written
// to determinism_result.txt in the settings folder and, on the Xbox, shown on the screen (it has
// no console); a PC run's exit code is 0 if everything matched.
//
// The wide suite (--at-determinism-matches 100): those 10, then matches on many maps (the busiest) in
// every mode in turn; the same reference (its first 10 matches are the suite's), checksums only past
// the 10. The report lists every match that differs.
//
// With 2 passes, the second is the NETWORK PASS (NetSimPass.h): the first pass's inputs, recorded,
// played again by three peers (this game and two simulated ones) over a simulated network with set
// pings and ping spikes, rolling back and re-simulating as online. Its confirmed checksums must be the
// first pass's, and its frames must keep up with 60 Hz (--at-determinism-net 0: a plain second pass).
//
// The Xbox has no command line: a build with -DSMW_XBOX_DETERMINISM_TEST=ON puts the arguments
// (tests/determinism/xbox_args.txt) and the PC's reference on its disc. The all-checks disc
// (-DSMW_XBOX_ARGS_FILE=tests/xbox/all_checks.txt) runs the memory and frame-rate stages (--at-match
// everything), then the wide suite, with one report at the end.

#include "InputFrame.h"

#include <cstdint>
#include <string>
#include <vector>

namespace determinism {

/// Whether the test runs (--at-determinism): sets the auto-play's options for it (call after the
/// command line is read)
bool configure();
bool active();

/// The match `index` (0-based, the passes one after the other): its map and mode, and its seed
/// (the gameplay random numbers start from it)
std::string mapOf(int index);
int modeOf(int index);
void matchStarting(int index);

/// The FPU modes found at the start of a tick (before being set as the simulation needs them):
/// the report lists the ones seen
void noteFpu(unsigned short x87, unsigned int mxcsr);
/// The test: the FPU modes checked at a point of a tick (`where`); the report names the first point
/// where they weren't the simulation's any more, and how often
void checkFpu(const char* where);

/// A state checksum of the match being played, `frame` ticks in
void sample(int index, int frame, uint64_t sum);

/// The network pass (see above): whether the match `index` is one of it
bool networkPass(int index);
/// What match `index` is, for the test's status line: its pass and number in the suite
std::string describe(int index);
/// The first pass: the input of a match's tick, kept for the network pass (in tick order)
void recordInput(int index, int tick, const InputFrame& input);
/// A match's recorded inputs, a tick each (the network pass plays them)
const std::vector<InputFrame>* recordedInputs(int index);
/// The network pass: a confirmed frame's checksum (the session's), of the match being played
void sampleConfirmed(int frame, uint64_t sum);

/// All matches played: compares, writes and prints the result
void finish();
bool finished();
bool passed();
/// The result, a line each (for the screen)
const std::vector<std::string>& report();
/// The all-checks run (--at-match everything with it): the test over, the checks after it go on; its
/// result stays (report(), passed()), but it's no longer active() nor finished() (no result screen)
void detach();

} // namespace determinism
