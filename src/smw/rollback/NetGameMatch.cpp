// NetGame (NetGame.h): the match: advancing it, lost peers, leaving, the overlays' numbers, the
// rollback session's callbacks

#include "NetGame.h"

#include "CmdArgs.h"
#include "GameMode.h"
#include "FPSLimiter.h"
#include "GSGameplay.h"
#include "Resimulation.h"
#include "SimulationState.h"
#include "StateChecksum.h"

#include "SeriesState.h"

#ifndef NETWORK_DISABLED
#include "EnetTransport.h"
#include "LanDiscovery.h"
#endif

#ifdef SMW_XBOX
#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#endif

#include "NetGameInternal.h"

namespace rollback {

void NetGame::endMatchForEveryone()
{
    if (!m_session || !isHost() || !inMatch() || m_endAtFrame >= 0)
        return;
    //(far enough ahead that nobody has confirmed it yet: our inputs reach that far at most, plus a
    //second for the message to get there)
    const int frame = m_session->frame() + inputDelay() + 60;
    m_endAtFrame = frame;
    uint8_t buffer[8];
    net::ByteWriter w(buffer, sizeof(buffer));
    w.u8(static_cast<uint8_t>(net::MsgType::MatchEnd));
    w.u8(m_matchId);
    w.u32(static_cast<uint32_t>(frame));
    m_lobby->sendGameMessage(-1, w.data(), w.size());
    printf("netplay: the host ends match %d at frame %d\n", m_matchId, frame);
}

void NetGame::setPaused(bool paused)
{
    if (m_session && isHost() && inMatch())
        m_session->setHold(paused);
}

int NetGame::holdFrame() const
{
    return m_session && inMatch() ? m_session->holdFrame() : -1;
}

bool NetGame::held() const
{
    return m_session && inMatch() && m_session->held();
}

NetGame::Outcome NetGame::advance(const InputFrame& localInput)
{
    Outcome outcome;
    //(cut off from the match: it ends here, the rejoin brings us back into it; see RECONNECTING)
    if (m_reconnect.kind == Reconnect::Kind::Rejoin && inMatch()) {
        endMatchToReconnect();
        outcome.failed = true;
        return outcome;
    }
    //(joined during the match: watching it, or catching up, until we play)
    if (m_spectating && inMatch()) {
        pump();
        if (inMatch())
            spectate(outcome);
        return outcome;
    }
    if (!m_session || !inMatch())
        return outcome;

    const Clock::time_point start = Clock::now();
    pump();
    if (!inMatch())
        return outcome;
    const uint32_t now = monotonicMs();
    const FrameResult result = m_session->advanceFrame(localInput, now);
    //(joined during the match, still behind the others: a few more ticks, to catch up)
    FrameResult extra;
    for (int k = 0; k < 5 && m_session->config().startFrame > 0 && m_session->behindFrames(now) > 1.5f && result.ticks > 0; k++) {
        extra = m_session->advanceFrame(localInput, now);
        if (extra.ticks == 0)
            break;
    }
    if (isHost())
        hostLateUpdate(now);
    applyHandovers(now);
    {
        static bool wasHeld = false;
        if (m_session->held() != wasHeld) {
            wasHeld = m_session->held();
            printf(wasHeld ? "netplay: held by the host's pause at frame %d\n" : "netplay: the host's pause ended at frame %d\n", m_session->frame());
        }
    }
    updateLostPeers(now);
    m_transport->flush();

    //Time sync, smoothly: while we run ahead of the others, our ticks get a little longer (up to 10%:
    //a frame regained in 10 ticks), so they catch up without a skipped tick (a visible hitch; the
    //session only skips when far ahead)
    {
        const float ahead = m_session->aheadFrames();
        const float stretch = ahead > 0.25f ? 1.0f + std::min(0.1f, (ahead - 0.25f) * 0.08f + 0.02f) : 1.0f;
        FPSLimiter::instance().setTickStretch(stretch);
    }

    const double seconds = secondsSince(start);
    m_timing.updateSeconds += seconds;
    m_timing.maxUpdateSeconds = std::max(m_timing.maxUpdateSeconds, seconds);
    m_timing.updates++;

    //What the overlay shows while the match waits for late inputs
    if (result.ticks > 0) {
        m_waiting = false;
    } else if (result.stalled == StallReason::WaitingForInputs || result.stalled == StallReason::Barrier) {
        if (!m_waiting) {
            m_waiting = true;
            m_waitStartMs = now;
        }
        m_waitPeers = m_session->laggingPeers();
    }

    outcome.ticks = result.ticks;
    const int frame = m_session->frame();
    if (cmd::g_net.statsInterval > 0 && result.ticks > 0 && frame % cmd::g_net.statsInterval == 0)
        printStats(false);

    if (result.matchEnded) {
        printf("netplay: match %d ended at confirmed frame %d\n", m_matchId, frame);
        if (m_series.active) {
            //The menus between the matches use the gameplay generator too: from the same seed everywhere
            m_series.matches++;
            RandomNumberGenerator::gameplay().seed(static_cast<uint32_t>(peerChecksum() ^ (peerChecksum() >> 32)) ^ m_series.seed);
        }
        m_matchEndMs = monotonicMs();
        printStats(true);
        outcome.ended = true;
        m_waiting = false;
        m_inMatch = false;
        m_endAtFrame = -1;
    FPSLimiter::instance().setTickStretch(1.0f);
        returnToLobby("");
        if (!m_closeAfterMatch.empty()) {
            printf("netplay: session closed: %s\n", m_closeAfterMatch.c_str());
            if (m_lobby->phase() == NetLobby::Phase::Closed)
                m_lobby->setStatus(m_closeAfterMatch + " (the match was played to its end)");
        }
    } else if (m_session->state() == RollbackSession::State::Failed) {
        onSessionFailed();
        outcome.failed = true;
    }
    return outcome;
}

// The lost peers of the running match (see LOST PEERS in RollbackSession.h):
// tells about them, and the host removes them from the lobby
void NetGame::updateLostPeers(uint32_t nowMs)
{
    const uint8_t lost = m_session->lostPeers();
    if (lost == m_lostSeen && m_dropsSeen == m_lostSeen)
        return;

    for (int p = 0; p < net::MAX_PEERS; p++) {
        const uint8_t bit = static_cast<uint8_t>(1u << p);
        const std::string& name = m_matchNames[static_cast<size_t>(p)];
        if ((lost & bit) && !(m_lostSeen & bit)) {
            m_lostSeen |= bit;
            const char* reason = m_session->lostReason(p);
            printf("netplay: peer %d (%s) %s at frame %d: the match goes on without it\n", p, name.c_str(), reason, m_session->frame());
            if (isHost() && p > 0 && m_lobby->peer(p).present)
                m_lobby->removePeer(p, std::string(reason) == "timed out" ? "timed out" : "left the match", true);
            if (!isHost() && p == 0 && m_closeAfterMatch.empty())
                m_closeAfterMatch = "Lost the connection to the host";
            //(said at once: who it was; once the others agree on where it stopped, the CPU's takeover)
            const bool left = std::string(reason) == "left";
            m_dropNotice = p == 0 ? std::string(left ? "The host left" : "Lost the connection to the host") + " - the match goes on"
                                  : name + (left ? " left" : " lost the connection");
            m_dropNoticeMs = nowMs;
        }
        const int dropFrame = m_session->dropFrame(p);
        if (dropFrame >= 0 && !(m_dropsSeen & bit)) {
            m_dropsSeen |= bit;
            int slots = 0;
            for (int8_t slotPeer : m_session->config().slotPeer)
                slots += slotPeer == p;
            printf("netplay: peer %d dropped from frame %d: %d player(s) played by the CPU\n", p, dropFrame, slots);
            m_dropNotice = name + (slots > 0 ? " disconnected - CPU takes over" : " disconnected");
            m_dropNoticeMs = nowMs;
        }
    }
}

// Our session can't go on: the others dropped us (we were cut off or too
// late), or inputs of a lost peer are missing here. We leave the match and
// the lobby; the others play on without us.
void NetGame::onSessionFailed()
{
    const int culprit = m_session->failedPeer();
    const std::string what = culprit == localPeer() ? std::string("You ") + m_session->failReason()
                                                    : "Can't go on: " + std::string(m_session->failReason());
    printf("netplay: leaving the match at frame %d: %s\n", m_session->frame(), what.c_str());
    printStats(true);
    m_waiting = false;
    m_inMatch = false;
    m_endAtFrame = -1;
    FPSLimiter::instance().setTickStretch(1.0f);
    if (m_series.active) {
        //The match doesn't count: its state isn't the same everywhere. Back to the series state it started from.
        applySeriesState(m_config.series);
        game_values.gamemode->gameover = false;
        game_values.gamemode->winningteam = -1;
        printf("netplay: series: the aborted match doesn't count\n");
    }
    m_lobby->sendMatchAbort(m_matchId, localPeer(), what);
    m_lobby->leave(culprit == localPeer() ? "was dropped from the match" : "left the match", true);
    m_transport->flush();
    m_lastMatchError = what;
    m_lobby->setStatus(what);
    //(we were dropped: cut off for a moment; back into the lobby, and into the match: RECONNECTING)
    if (culprit == localPeer() && !isHost() && cmd::g_net.reconnect != 0 && m_access != LobbyAccess::Nobody && !m_joinedHost.empty() &&
        !m_series.active)
        beginReconnect(static_cast<int>(Reconnect::Kind::Rejoin), m_joinedHost, m_joinedPort, 60000, true, "You were dropped from the match", monotonicMs());
}

bool NetGame::peerLost(int peer) const
{
    return m_inMatch && m_session && peer >= 0 && peer < net::MAX_PEERS && (m_session->lostPeers() & (1u << peer)) != 0;
}

NetGame::DropNotice NetGame::dropNotice() const
{
    DropNotice notice;
    if (!inMatch() || m_dropNotice.empty())
        return notice;
    notice.text = m_dropNotice;
    notice.ageMs = monotonicMs() - m_dropNoticeMs;
    return notice;
}

void NetGame::onMatchLeft()
{
    setSimulationPlayerDevices(nullptr);
}

void NetGame::leaveMatch(const char* reason)
{
    printf("netplay: leaving the match at frame %d (%s)\n", m_session ? m_session->frame() : -1, reason);
    if (m_session)
        printStats(true);
    m_session.reset();
    m_inMatch = false;
    m_endAtFrame = -1;
    FPSLimiter::instance().setTickStretch(1.0f);
    m_lastMatchError = std::string("You left the match (") + reason + ")";
    if (m_lobby) {
        m_lobby->leave(reason, true);
        m_lobby->setStatus(m_lastMatchError);
    }
    if (m_transport)
        m_transport->flush();
}

void NetGame::endSession(const std::string& reason)
{
    if (!m_lobby || m_lobby->phase() == NetLobby::Phase::Closed)
        return;
    m_lobby->leave(reason, false, true);    //(for everyone: no new host)
    m_transport->flush();
}

bool NetGame::readyForMatch() const
{
    const int wanted = hostedAfterMigration() ? migratedMembers() : cmd::g_net.peers;
    if (!isHost() || m_lobby->phase() != NetLobby::Phase::Lobby || m_lobby->memberCount() < wanted)
        return false;
    std::string why;
    return m_lobby->everyoneReady(why) && m_lobby->pingsMeasured();
}

bool NetGame::matchDrained()
{
    pump();
    if (!m_session || m_session->drained())
        return true;
    //Don't wait forever for a peer that stopped answering
    return monotonicMs() - m_matchEndMs > QUIT_WAIT_MS;
}

bool NetGame::canQuit()
{
    pump();
    if (monotonicMs() - m_closeMs >= QUIT_WAIT_MS)
        return true;
    //Messages still delayed by the network condition simulator (testing)
    if (m_transport && !m_transport->idle())
        return false;
    return !m_session || m_session->drained() || m_session->state() != RollbackSession::State::Ended;
}

// ---- overlays

NetGame::WaitInfo NetGame::waitInfo() const
{
    WaitInfo info;
    if (!inMatch() || !m_waiting)
        return info;
    info.waiting = true;
    info.peers = m_waitPeers;
    info.waitingMs = monotonicMs() - m_waitStartMs;
    return info;
}

int NetGame::peerPingMs(int peer) const
{
    if (peer < 0 || peer >= net::MAX_PEERS || peer == localPeer())
        return -1;
    if (inMatch() && m_session) {
        if (m_session->config().peerConnection[static_cast<size_t>(peer)] < 0)
            return -1;
        return static_cast<int>(m_session->stats().peers[static_cast<size_t>(peer)].rttMs + 0.5f);
    }
    return m_lobby ? m_lobby->peer(peer).pingMs : -1;
}

int NetGame::inputDelay() const
{
    if (inMatch() && m_session)
        return m_session->config().inputDelay;
    if (inMatch())
        return m_config.inputDelay;
    return m_lobby ? m_lobby->inputDelay() : 0;
}

// ---- ISessionCallbacks

bool NetGame::matchEndRequested() const
{
    //The match fades out to leave (e.g. the world map's forced end)
    if (game_values.screenfade == 255 && (game_values.appstate == AppState::StartGame || game_values.appstate == AppState::EndGame))
        return true;

    //Settings of the match config: the same on every peer
    if (g_sim.gameoverTick >= 0 && g_sim.tick >= g_sim.gameoverTick + m_config.gameOverTicks)
        return true;

    //(the host ended it: at the frame it said, on every machine)
    if (m_endAtFrame >= 0 && g_sim.tick >= m_endAtFrame)
        return true;

    return m_config.frameLimit > 0 && g_sim.tick >= m_config.frameLimit;
}

void NetGame::saveState(int frame)
{
    const Clock::time_point start = Clock::now();
    rollback::saveState(m_snapshots[static_cast<size_t>(frame) % SNAPSHOT_RING]);
    m_timing.saveSeconds += secondsSince(start);
    m_timing.saves++;
}

void NetGame::loadState(int frame)
{
    const Clock::time_point start = Clock::now();
    const Snapshot& snapshot = m_snapshots[static_cast<size_t>(frame) % SNAPSHOT_RING];
    //(where the players were drawn: a correction glides from there, GameplayCorrection.h)
    GameplayState::instance().correction().beforeRollback();
    if (snapshot.empty() || snapshot.tick() != frame)
        printf("netplay: ERROR: no snapshot of frame %d to roll back to\n", frame);
    rollback::loadState(snapshot);
    m_timing.loadSeconds += secondsSince(start);
    m_timing.loads++;
}

bool NetGame::advance(const InputFrame& input, bool resimulating)
{
    const Clock::time_point start = Clock::now();
    //(a tick shown before by the run-ahead: seen and heard then, see GameplayTick.cpp)
    const bool shownAhead = !resimulating && g_sim.tick <= sim::detail::aheadTick;
    if (resimulating || shownAhead) {
        sim::ResimulationScope scope;
        sim::detail::rollbackTick = g_sim.tick;    //(its late sounds: Resimulation.h)
        GameplayState::instance().advanceTick(input);
        sim::detail::rollbackTick = -1;
        if (resimulating)
            GameplayState::instance().correction().afterResimulatedTick();
        else
            GameplayState::instance().correction().afterTick();
    } else {
        sim::detail::shownTick = g_sim.tick;
        GameplayState::instance().advanceTick(input);
        GameplayState::instance().correction().afterTick();
    }
    m_timing.simSeconds += secondsSince(start);
    m_timing.simTicks++;
    return matchEndRequested();
}

uint64_t NetGame::checksum()
{
    return peerChecksum();
}

void NetGame::takeOverSlots(uint8_t slotMask)
{
    GameplayState::instance().takeOverByCpu(slotMask);
}

void NetGame::onConfirmedChecksum(int frame, uint64_t sum)
{
    replay::recordChecksum(frame, sum);
    printf("netsum: match %d frame %d %016llx\n", m_matchId, frame, static_cast<unsigned long long>(sum));
}

void NetGame::onDesync(int frame, int peer, uint64_t local, uint64_t remote)
{
    if (m_desyncFrame < 0 || m_desyncMatch != m_matchId) {
        m_desyncFrame = frame;
        m_desyncPeer = peer;
        m_desyncMatch = m_matchId;
    }
    printf("netplay: DESYNC at frame %d with peer %d: local checksum %016llx, peer's %016llx\n", frame, peer,
        static_cast<unsigned long long>(local), static_cast<unsigned long long>(remote));
}

void NetGame::printStats(bool final)
{
    if (!m_session)
        return;

    const RollbackSession::Stats& st = m_session->stats();
    const SessionConfig& config = m_session->config();
    const uint32_t now = monotonicMs();
    auto us = [](double seconds, int64_t count) { return count > 0 ? seconds * 1e6 / static_cast<double>(count) : 0.0; };
    auto remote = [&config](int p) { return p != config.localPeer && config.peerConnection[static_cast<size_t>(p)] >= 0; };

    if (!final) {
        const double elapsed = std::max(0.001, static_cast<double>(now - m_timing.lastStatsMs) / 1000.0);
        printf("netstats: frame %d confirmed %d | rollbacks %.1f/s avg %.1f max %d | stalls %lld skips %lld |", m_session->frame(),
            std::min(m_session->confirmedFrame(), m_session->frame()), static_cast<double>(st.rollbacks - m_timing.lastRollbacks) / elapsed,
            st.rollbacks ? static_cast<double>(st.rollbackFrames) / static_cast<double>(st.rollbacks) : 0.0, st.maxRollback,
            static_cast<long long>(st.stallFrames), static_cast<long long>(st.skipFrames));
        for (int p = 0; p < config.peerCount; p++) {
            if (remote(p))
                printf(" p%d rtt %.0fms adv %+.1f", p, st.peers[static_cast<size_t>(p)].rttMs, st.peers[static_cast<size_t>(p)].advantage);
        }
        printf(" | up %.2f kB/s | cpu %.0f us/frame\n", static_cast<double>(st.bytesSent - m_timing.lastBytes) / elapsed / 1000.0,
            us(m_timing.updateSeconds, m_timing.updates));
        m_timing.lastStatsMs = now;
        m_timing.lastBytes = st.bytesSent;
        m_timing.lastRollbacks = st.rollbacks;
        return;
    }

    const double seconds = std::max(0.001, static_cast<double>(now - m_timing.startMs) / 1000.0);
    printf("netmatch: match %d frames %d in %.1fs | delay %d | rollbacks %lld (%.2f/s, avg %.2f frames, max %d) resimulated %lld | "
           "stalls %lld skips %lld barrier-waits %lld | checksums compared %lld, desyncs %lld | sent %lld packets %.2f kB/s\n",
        m_matchId, m_session->frame(), seconds, config.inputDelay, static_cast<long long>(st.rollbacks), static_cast<double>(st.rollbacks) / seconds,
        st.rollbacks ? static_cast<double>(st.rollbackFrames) / static_cast<double>(st.rollbacks) : 0.0, st.maxRollback,
        static_cast<long long>(st.resimulatedTicks), static_cast<long long>(st.stallFrames), static_cast<long long>(st.skipFrames),
        static_cast<long long>(st.barrierFrames), static_cast<long long>(st.checksumsCompared), static_cast<long long>(st.desyncs),
        static_cast<long long>(st.packetsSent), static_cast<double>(st.bytesSent) / seconds / 1000.0);
    printf("netcpu: match %d update %.1f us avg (max %.0f us) | tick %.1f us | save %.1f us | load %.1f us | ticks per update %.2f\n", m_matchId,
        us(m_timing.updateSeconds, m_timing.updates), m_timing.maxUpdateSeconds * 1e6, us(m_timing.simSeconds, m_timing.simTicks),
        us(m_timing.saveSeconds, m_timing.saves), us(m_timing.loadSeconds, m_timing.loads),
        m_timing.updates ? static_cast<double>(m_timing.simTicks) / static_cast<double>(m_timing.updates) : 0.0);
    printf("netfeel: match %d corrections smoothed %d drawn at once %d\n", m_matchId, GameplayState::instance().correction().smoothed(),
        GameplayState::instance().correction().snapped());
    for (int p = 0; p < config.peerCount; p++) {
        if (remote(p))
            printf("netpeer: match %d peer %d rtt %.0f ms advantage %+.2f\n", m_matchId, p, st.peers[static_cast<size_t>(p)].rttMs,
                st.peers[static_cast<size_t>(p)].advantage);
    }
}

} // namespace rollback
