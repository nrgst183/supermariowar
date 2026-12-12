#pragma once

#include "InputFrame.h"

#include <string>
#include <vector>

// THE DETERMINISM TEST'S NETWORK PASS (--at-determinism 2: its second pass)
//
// The first pass plays the suite's matches offline and records every tick's input (all four
// players' bytes, the CPU players' too: their AI runs outside the simulation, CpuDriver.h). This
// pass plays the same matches again from those inputs, but as an online match would: the players
// are split between three peers, the local one (this game: player 1) and two simulated ones
// (players 2, and 3 and 4), each running its own rollback session (RollbackSession.h) over a
// simulated network with a set ping, a little jitter and regular ping spikes. The simulated peers
// only send their players' recorded inputs; this game receives them late, predicts them, and rolls
// back and re-simulates when a prediction was wrong, exactly as online.
//
// It checks two things:
//  - the result: the state checksum of every confirmed frame (every 60 ticks) must be the first
//    pass's (Determinism.cpp compares them as it does any later pass): a rollback and its
//    re-simulation must give the state the match would have had with the inputs on time;
//  - keeping up: each frame's real time (its rollback, the re-simulated ticks, the frame's own tick
//    and the snapshots) against the 60 Hz frame. A frame over it is a frame the game would drop
//    online.
//
// The network's time is simulated (a frame is 1/60 s of it): the matches run as fast as they go.
namespace netsim {

// The simulated network (milliseconds; a ping is the round trip)
struct Link {
    int pingMs = 0;
    int jitterMs = 0;        // +- on each one-way delay
    int spikeEveryMs = 0;    // a spike starts this often (0: none)
    int spikeMs = 0;         // added to each one-way delay during a spike
    int spikeLengthMs = 0;
};

// A match of the network pass starts (Determinism.cpp: the recorded inputs of the same match)
void start(const std::vector<InputFrame>* inputs);
// One frame of it (GameplayState::update, instead of the offline tick)
void frame();
// Every recorded tick confirmed: the match is over
bool finished();
// The match is over or abandoned: the sessions go
void stop();

// Totals over the pass, for the report
struct Totals {
    long long frames = 0;
    long long ticks = 0;
    long long rollbacks = 0;
    long long rollbackFrames = 0;
    int maxRollback = 0;
    long long resimulated = 0;
    long long stallFrames = 0;
    long long skipFrames = 0;
    long long overBudget = 0;    // frames longer than 1/60 s
    double worstMs = 0;
    double totalMs = 0;
    int matches = 0;
    int unfinished = 0;          // matches that ran out of frames before confirming every tick
};
const Totals& totals();
// The report's lines: the network, then the totals, then whether it keeps up
std::vector<std::string> report();
// Whether it kept up: at most 1 in 100 frames over the 60 Hz frame
bool keptUp();

} // namespace netsim
