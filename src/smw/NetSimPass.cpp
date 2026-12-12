#include "NetSimPass.h"

#include "Determinism.h"
#include "GSGameplay.h"
#include "Resimulation.h"
#include "SimulationState.h"
#include "rollback/NetProtocol.h"
#include "rollback/RollbackSession.h"
#include "rollback/Snapshot.h"
#include "rollback/StateChecksum.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <deque>
#include <memory>

namespace netsim {
namespace {

constexpr int PEERS = 3;
constexpr double FRAME_MS = 1000.0 / 60.0;
constexpr int MAX_PREDICTION = 8;               // as far as an online match predicts, about
constexpr int RING = MAX_PREDICTION + 2;        // the snapshots kept (NetGame's: MAX_PREDICTION + 2)
constexpr int CHECKSUM_EVERY = 60;              // the determinism test's (Determinism.cpp's EVERY)

// The players' peers: player 1 here, player 2 the first simulated peer, players 3 and 4 the second
constexpr std::array<int8_t, INPUT_MAX_PLAYERS> SLOT_PEER {{0, 1, 2, 2}};

// The network between the peers: [from][to] (each way of a link alike). A good connection with a
// small spike now and then, a worse one with bigger and more frequent spikes, and the one between
// the two simulated peers in between
const Link LINKS[PEERS][PEERS] = {
    {{}, {60, 4, 4000, 80, 400}, {140, 10, 3000, 150, 300}},
    {{60, 4, 4000, 80, 400}, {}, {100, 6, 0, 0, 0}},
    {{140, 10, 3000, 150, 300}, {100, 6, 0, 0, 0}, {}},
};

// The simulated network: per one-way link, the packets on their way, in the order they're due
// (a link keeps its order: the inputs repeat in every packet, so reordering adds nothing to test)
class Hub {
public:
    void reset()
    {
        for (auto& row : m_links)
            for (LinkState& link : row)
                link = LinkState();
        for (int a = 0; a < PEERS; a++)
            for (int b = 0; b < PEERS; b++)
                m_links[a][b].rng = 0x9e3779b9u * static_cast<uint32_t>(a * PEERS + b + 1);
        m_nowMs = 0;
    }

    void setNow(uint32_t nowMs) { m_nowMs = nowMs; }

    void send(int from, int to, const uint8_t* data, size_t size)
    {
        if (from < 0 || from >= PEERS || to < 0 || to >= PEERS || from == to || size == 0)
            return;
        //(the simulated peers have no game: their checksums would be nonsense. The check is this
        //game's own confirmed checksums against the first pass)
        if (data[0] == static_cast<uint8_t>(rollback::net::MsgType::Checksum))
            return;
        LinkState& link = m_links[from][to];
        const Link& net = LINKS[from][to];
        int ms = net.pingMs / 2;
        if (net.jitterMs > 0) {
            link.rng = link.rng * 1664525u + 1013904223u;
            ms += static_cast<int>((link.rng >> 8) % static_cast<uint32_t>(2 * net.jitterMs + 1)) - net.jitterMs;
        }
        if (net.spikeEveryMs > 0 && static_cast<int>(m_nowMs % static_cast<uint32_t>(net.spikeEveryMs)) < net.spikeLengthMs)
            ms += net.spikeMs;
        uint32_t due = m_nowMs + static_cast<uint32_t>(std::max(0, ms));
        due = std::max(due, link.lastDue);
        link.lastDue = due;
        link.packets.push_back(Packet {due, std::vector<uint8_t>(data, data + size)});
    }

    // Hands each session the packets due by now
    template <typename Deliver>
    void deliver(uint32_t nowMs, Deliver&& to)
    {
        for (int a = 0; a < PEERS; a++) {
            for (int b = 0; b < PEERS; b++) {
                std::deque<Packet>& q = m_links[a][b].packets;
                while (!q.empty() && static_cast<int32_t>(nowMs - q.front().due) >= 0) {
                    const Packet packet = std::move(q.front());
                    q.pop_front();
                    to(b, a, packet.data.data(), packet.data.size());
                }
            }
        }
    }

private:
    struct Packet {
        uint32_t due;
        std::vector<uint8_t> data;
    };
    struct LinkState {
        std::deque<Packet> packets;
        uint32_t lastDue = 0;
        uint32_t rng = 1;
    };
    LinkState m_links[PEERS][PEERS];
    uint32_t m_nowMs = 0;
};

// A peer's end of it (the connections are the peer ids)
class PeerTransport : public rollback::ITransport {
public:
    PeerTransport(Hub& hub, int self)
        : m_hub(hub)
        , m_self(self)
    {}
    void send(int connection, rollback::Channel, const uint8_t* data, size_t size) override { m_hub.send(m_self, connection, data, size); }
    bool poll(rollback::TransportEvent&) override { return false; }    //(the hub delivers to the sessions)
    void flush() override {}
    void disconnect(int) override {}

private:
    Hub& m_hub;
    int m_self;
};

// This game: the match itself, as NetGame runs it online (NetGameMatch.cpp)
class GameCallbacks : public rollback::ISessionCallbacks {
public:
    void saveState(int frame) override { rollback::saveState(m_snapshots[static_cast<size_t>(frame) % RING]); }
    void loadState(int frame) override
    {
        GameplayState::instance().correction().beforeRollback();
        const rollback::Snapshot& snapshot = m_snapshots[static_cast<size_t>(frame) % RING];
        if (snapshot.empty() || snapshot.tick() != frame)
            printf("netsim: ERROR: no snapshot of frame %d to roll back to\n", frame);
        rollback::loadState(snapshot);
    }
    bool advance(const InputFrame& input, bool resimulating) override
    {
        GameplayState& game = GameplayState::instance();
        if (resimulating) {
            sim::ResimulationScope scope;
            sim::detail::rollbackTick = g_sim.tick;
            game.advanceTick(input);
            sim::detail::rollbackTick = -1;
            game.correction().afterResimulatedTick();
        } else {
            sim::detail::shownTick = g_sim.tick;
            game.advanceTick(input);
            game.correction().afterTick();
        }
        //(a tick run with every input known: its state is final, as the first pass's; sampled every
        //10 ticks with its values, so a difference says what differs first, not only where)
        if (m_session && m_session->confirmedFrame() >= g_sim.tick && g_sim.tick % 10 == 0)
            determinism::sample(g_autoTestMatchesDone, g_sim.tick, rollback::peerChecksum());
        return false;    //(no barrier: the pass ends once every recorded tick is confirmed)
    }
    void setSession(const rollback::RollbackSession* session) { m_session = session; }
    uint64_t checksum() override { return rollback::peerChecksum(); }
    void onConfirmedChecksum(int frame, uint64_t sum) override { determinism::sampleConfirmed(frame, sum); }

private:
    std::array<rollback::Snapshot, RING> m_snapshots;    //(kept from match to match: their memory too)
    const rollback::RollbackSession* m_session = nullptr;
};

// A simulated peer: no game, its players' recorded inputs only
class SilentCallbacks : public rollback::ISessionCallbacks {
public:
    void saveState(int) override {}
    void loadState(int) override {}
    bool advance(const InputFrame&, bool) override { return false; }
    uint64_t checksum() override { return 0; }
};

struct Match {
    Hub hub;
    std::array<std::unique_ptr<PeerTransport>, PEERS> transports;
    std::array<SilentCallbacks, PEERS> silent;
    std::array<std::unique_ptr<rollback::RollbackSession>, PEERS> sessions;
    const std::vector<InputFrame>* inputs = nullptr;
    uint32_t frameCount = 0;    //(the network's time: frameCount * 1000 / 60 ms, in integers)
    long long framesRun = 0;
    bool done = false;
};

GameCallbacks& game()
{
    static GameCallbacks callbacks;
    return callbacks;
}
std::unique_ptr<Match> g_match;
Totals g_totals;

// The players' bytes of a peer at a frame (tick f's input: the input delay is 0, the session uses
// them for frame f itself, as the first pass did)
InputFrame inputOf(const Match& m, int peer, int frame)
{
    InputFrame in {};
    if (!m.inputs || frame < 0 || frame >= static_cast<int>(m.inputs->size()))
        return in;
    for (int slot = 0; slot < INPUT_MAX_PLAYERS; slot++)
        if (SLOT_PEER[static_cast<size_t>(slot)] == peer)
            in.players[static_cast<size_t>(slot)] = (*m.inputs)[static_cast<size_t>(frame)].players[static_cast<size_t>(slot)];
    return in;
}

void addStats(const rollback::RollbackSession& session)
{
    const rollback::RollbackSession::Stats& st = session.stats();
    g_totals.ticks += st.ticks;
    g_totals.rollbacks += st.rollbacks;
    g_totals.rollbackFrames += st.rollbackFrames;
    g_totals.maxRollback = std::max(g_totals.maxRollback, st.maxRollback);
    g_totals.resimulated += st.resimulatedTicks;
    g_totals.stallFrames += st.stallFrames;
    g_totals.skipFrames += st.skipFrames;
}
} // namespace

void start(const std::vector<InputFrame>* inputs)
{
    stop();
    auto m = std::make_unique<Match>();
    m->inputs = inputs;
    m->hub.reset();
    for (int p = 0; p < PEERS; p++) {
        m->transports[static_cast<size_t>(p)] = std::make_unique<PeerTransport>(m->hub, p);
        rollback::SessionConfig config;
        config.peerCount = PEERS;
        config.localPeer = p;
        config.slotPeer = SLOT_PEER;
        config.peerConnection = rollback::net::noConnections();
        for (int q = 0; q < PEERS; q++)
            config.peerConnection[static_cast<size_t>(q)] = q;
        config.inputDelay = 0;
        config.maxPrediction = MAX_PREDICTION;
        config.checksumInterval = CHECKSUM_EVERY;
        config.timeoutMs = 600000;    //(the simulated time: never)
        rollback::ISessionCallbacks& callbacks = p == 0 ? static_cast<rollback::ISessionCallbacks&>(game()) : m->silent[static_cast<size_t>(p)];
        m->sessions[static_cast<size_t>(p)] = std::make_unique<rollback::RollbackSession>(config, *m->transports[static_cast<size_t>(p)], callbacks, 0);
    }
    game().setSession(m->sessions[0].get());
    g_match = std::move(m);
    g_totals.matches++;
}

void frame()
{
    Match* m = g_match.get();
    if (!m || m->done)
        return;
    //(in integers: on the Xbox a double converted to an int switches the x87 to chop and back, and
    //xemu then rounds SSE floats toward zero for a while: the match plays differently)
    m->frameCount++;
    const uint32_t now = static_cast<uint32_t>(static_cast<uint64_t>(m->frameCount) * 1000u / 60u);
    m->hub.setNow(now);
    m->hub.deliver(now, [m, now](int to, int from, const uint8_t* data, size_t size) {
        m->sessions[static_cast<size_t>(to)]->onMessage(from, data, size, now);
    });
    //(the simulated peers first: what they send leaves at the same time as ours)
    for (int p = 1; p < PEERS; p++) {
        rollback::RollbackSession& s = *m->sessions[static_cast<size_t>(p)];
        s.advanceFrame(inputOf(*m, p, s.frame()), now);
    }
    rollback::RollbackSession& local = *m->sessions[0];
    const Uint64 t0 = SDL_GetTicksNS();
    local.advanceFrame(inputOf(*m, 0, local.frame()), now);
    const double ms = static_cast<double>(SDL_GetTicksNS() - t0) / 1e6;
    g_totals.frames++;
    g_totals.totalMs += ms;
    g_totals.worstMs = std::max(g_totals.worstMs, ms);
    if (ms > FRAME_MS)
        g_totals.overBudget++;
    m->framesRun++;

    const int ticks = m->inputs ? static_cast<int>(m->inputs->size()) : 0;
    if (local.confirmedFrame() >= ticks && local.frame() >= ticks) {
        m->done = true;
    } else if (m->framesRun > static_cast<long long>(ticks) * 3 + 600) {
        //(stuck: it never confirms them all; reported, and the checksums it has are compared)
        m->done = true;
        g_totals.unfinished++;
    }
}

bool finished()
{
    return !g_match || g_match->done;
}

void stop()
{
    if (!g_match)
        return;
    addStats(*g_match->sessions[0]);
    game().setSession(nullptr);
    g_match.reset();
}

const Totals& totals()
{
    return g_totals;
}

bool keptUp()
{
    return g_totals.frames > 0 && g_totals.overBudget * 100 <= g_totals.frames && g_totals.unfinished == 0;
}

std::vector<std::string> report()
{
    std::vector<std::string> lines;
    char line[200];
    const Totals& t = g_totals;
    snprintf(line, sizeof(line), "Network pass: %d matches, player 1 here, 2 and 3-4 on simulated peers", t.matches);
    lines.push_back(line);
    snprintf(line, sizeof(line), "  pings %d/%d/%d ms, spikes +%d ms every %d s and +%d ms every %d s", LINKS[0][1].pingMs,
        LINKS[0][2].pingMs, LINKS[1][2].pingMs, LINKS[0][1].spikeMs, LINKS[0][1].spikeEveryMs / 1000, LINKS[0][2].spikeMs,
        LINKS[0][2].spikeEveryMs / 1000);
    lines.push_back(line);
    snprintf(line, sizeof(line), "  %lld ticks; rollbacks %lld (avg %.1f, deepest %d ticks), %lld ticks re-simulated, stalled %lld frames",
        t.ticks, t.rollbacks, t.rollbacks > 0 ? static_cast<double>(t.rollbackFrames) / static_cast<double>(t.rollbacks) : 0.0, t.maxRollback,
        t.resimulated, t.stallFrames);
    lines.push_back(line);
    snprintf(line, sizeof(line), "  frames %lld: avg %.2f ms, worst %.1f ms, over 16.7 ms: %lld (%.2f%%)%s", t.frames,
        t.frames > 0 ? t.totalMs / static_cast<double>(t.frames) : 0.0, t.worstMs, t.overBudget,
        t.frames > 0 ? 100.0 * static_cast<double>(t.overBudget) / static_cast<double>(t.frames) : 0.0,
        t.unfinished > 0 ? (", " + std::to_string(t.unfinished) + " matches never confirmed every tick").c_str() : "");
    lines.push_back(line);
    lines.push_back(keptUp() ? "  keeps up" : "  DOESN'T KEEP UP");
    return lines;
}

} // namespace netsim
