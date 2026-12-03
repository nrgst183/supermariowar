// NetGame (NetGame.h): starting a match, and joining one in progress

#include "NetGame.h"

#include "CmdArgs.h"
#include "FPSLimiter.h"
#include "GSGameplay.h"
#include "Resimulation.h"
#include "SimulationState.h"

#include "SeriesState.h"

#ifndef NETWORK_DISABLED
#include "EnetTransport.h"
#include "LanDiscovery.h"
#endif

#ifdef SMW_XBOX
#include <SDL3/SDL.h>
#include <algorithm>
#include <bit>
#include <cstdio>
#endif

#include "NetGameInternal.h"

namespace rollback {

// ---- starting a match

uint8_t NetGame::matchPeers() const
{
    //(watching a match we joined: no session yet, only the host's)
    if (inMatch() && !m_session)
        return 1;
    if (inMatch()) {
        uint8_t mask = 0;
        for (int p = 0; p < net::MAX_PEERS; p++) {
            if (p == m_session->config().localPeer || m_session->config().peerConnection[static_cast<size_t>(p)] >= 0)
                mask |= static_cast<uint8_t>(1u << p);
        }
        return mask;
    }
    //The match being started: the host and every peer with a slot
    uint8_t mask = 1;
    for (const MatchSlot& slot : m_config.slots) {
        if (slot.peer >= 0 && slot.peer < net::MAX_PEERS)
            mask |= static_cast<uint8_t>(1u << slot.peer);
    }
    return mask;
}

void NetGame::applyLobbySlots(std::array<int8_t, INPUT_MAX_PLAYERS>& peerOfSlot)
{
    //The players and teams of the lobby, as the team select menu would set them
    for (int t = 0; t < 4; t++)
        game_values.teamcounts[t] = 0;
    short teams = 0;
    for (int team = 0; team < 4; team++) {
        short members = 0;
        for (int k = 0; k < INPUT_MAX_PLAYERS; k++) {
            const LobbySlot& slot = m_lobby->slot(k);
            if (slot.kind != SlotKind::Empty && slot.team == team && members < 3)
                game_values.teamids[teams][members++] = static_cast<short>(k);
        }
        if (members > 0)
            game_values.teamcounts[teams++] = members;
    }
    g_sim.score_cnt = teams;

    for (int k = 0; k < INPUT_MAX_PLAYERS; k++) {
        const LobbySlot& slot = m_lobby->slot(k);
        //(a bot peer's players: CPU players, driven by that peer, --net-bot)
        game_values.playercontrol[k] = slot.kind == SlotKind::Human ? (slot.bot ? 2 : 1) : slot.kind == SlotKind::Cpu ? 2 : 0;
        peerOfSlot[static_cast<size_t>(k)] = slot.kind == SlotKind::Human ? slot.peer : -1;
        game_values.colorids[k] = game_values.teamcolors ? slot.team : slot.color;
    }
}

bool NetGame::startMatch(std::string& error)
{
    if (!m_lobby || !isHost()) {
        error = "only the host starts matches";
        return false;
    }
    //A series keeps its players (the ready flags were for its first match)
    if (m_series.active ? m_lobby->phase() != NetLobby::Phase::Lobby : !m_lobby->canStart(error)) {
        if (m_series.active)
            error = "a match is already starting";
        return false;
    }

    SetGameModeSettingsFromMenu();
    std::array<int8_t, INPUT_MAX_PLAYERS> peerOfSlot {{-1, -1, -1, -1}};
    if (m_series.active)
        applySeriesSlots(peerOfSlot);
    else
        applyLobbySlots(peerOfSlot);

    //A fresh seed from the host's generator: every peer seeds with it
    const uint32_t seed = static_cast<uint32_t>(RandomNumberGenerator::gameplay().getInteger(0x7fffffff));
    if (!captureMatchConfig(m_config, peerOfSlot, seed, m_lobby->inputDelay(), error))
        return false;
    m_config.frameLimit = cmd::g_autotest.enabled ? cmd::g_autotest.frames : 0;
    m_config.gameOverTicks = cmd::g_autotest.enabled ? AUTOTEST_GAME_OVER_TICKS : GAME_OVER_TICKS;

    m_matchId++;
    m_ackedMask = 1;
    m_startSent = false;
    m_mapFile.reset();
    m_startMs = monotonicMs();
    m_lastMatchError.clear();
    m_lobby->setPhase(NetLobby::Phase::Starting);
    m_lobby->setStatus("Starting the match...");
    m_lobby->addEvent(LobbyEvent::Type::MatchStarting, -1, "");
    m_lobby->sendConfig(m_matchId, m_config.serialize());
    m_transport->flush();
    float rtt = 0;
    float jitter = 0;
    m_lobby->worstRtt(rtt, jitter);
    printf("netplay: match %d: sent the config to %d peer(s), input delay %d (%s; worst round trip %.0f ms, jitter %.1f ms)\n", m_matchId,
        std::popcount(matchPeers()) - 1, m_config.inputDelay, m_lobby->inputDelayIsAuto() ? "auto" : "fixed", rtt, jitter);
    return true;
}

void NetGame::hostUpdateStart(uint32_t nowMs)
{
    const uint8_t peers = matchPeers();
    for (int p = 1; p < net::MAX_PEERS; p++) {
        if (((peers >> p) & 1) && !m_lobby->peer(p).present) {
            abortStart(p, peerName(p) + " left");
            return;
        }
    }
    //(the host begins half the worst round trip after sending Start: as the farthest peer gets it, so
    //all start together; else the host runs that far ahead and stalls at the start, waiting for them)
    if (m_startSent) {
        if (static_cast<int32_t>(nowMs - m_beginAtMs) >= 0)
            beginMatch();
        return;
    }
    if ((m_ackedMask & peers) == peers) {
        m_lobby->sendStart(m_matchId);
        m_transport->flush();
        float rtt = 0, jitter = 0;
        m_lobby->worstRtt(rtt, jitter);
        m_startSent = true;
        m_beginAtMs = nowMs + static_cast<uint32_t>(std::clamp(rtt / 2.0f, 0.0f, 250.0f));
        if (m_beginAtMs == nowMs)
            beginMatch();
        return;
    }
    //(signed: a match started again during this pump has a start time after nowMs)
    if (static_cast<int32_t>(nowMs - m_startMs) > static_cast<int32_t>(START_TIMEOUT_MS)) {
        for (int p = 1; p < net::MAX_PEERS; p++) {
            if (((peers >> p) & 1) && !((m_ackedMask >> p) & 1)) {
                abortStart(p, peerName(p) + " didn't accept the match in time");
                return;
            }
        }
    }
}

void NetGame::abortStart(int culprit, const std::string& reason)
{
    printf("netplay: match %d doesn't start: %s\n", m_matchId, reason.c_str());
    if (isHost())
        m_lobby->sendMatchAbort(m_matchId, culprit, reason);
    m_mapFile.reset();
    returnToLobby(reason);

    //A series goes on without a peer that is gone: the same match again, with its players as CPU players
    if (m_series.active && isHost() && culprit > 0 && culprit < net::MAX_PEERS && !m_series.startRetried) {
        //(a peer that another one lost: out of the lobby too, as when we lose it)
        m_series.startRetried = true;
        if (m_lobby->peer(culprit).present)
            m_lobby->removePeer(culprit, "lost the connection", true);
        seriesPeerGone(culprit);
        std::string error;
        if (startMatch(error))
            printf("netplay: series: starting the match again without %s\n", peerName(culprit).c_str());
        else
            endSeries("the match couldn't start: " + error);
    } else if (m_series.active && isHost()) {
        endSeries("the match couldn't start: " + reason);
    }
}

// Joiner: checks the config the host sent
void NetGame::processConfig()
{
    m_pendingConfig = false;
    m_configAccepted = false;
    m_waitingForMap = false;
    m_lobby->setPhase(NetLobby::Phase::Starting);
    m_lobby->addEvent(LobbyEvent::Type::MatchStarting, -1, "");
    m_lobby->setStatus("Starting the match...");

    if (!m_config.deserialize(m_configBytes.data(), m_configBytes.size())) {
        m_lobby->sendConfigAck(m_matchId, NetLobby::ACK_REFUSED, "the match config is malformed (another game version?)");
        returnToLobby("The match config is malformed");
        return;
    }
    //(no players of ours in it: we watch it instead, as soon as it's being played (pump))
    if (m_config.series.empty()) {
        bool ours = false;
        for (const MatchSlot& slot : m_config.slots)
            ours |= slot.control == 1 && slot.peer == localPeer();
        if (!ours) {
            printf("netplay: match %d has no players of ours: watching it\n", m_matchId);
            returnToLobby("");
            return;
        }
    }
    if (!m_config.series.empty()) {
        //Our own series state, to compare with the host's when the match starts
        m_world.end();
        prepareSeriesStateForMatch(m_config.gameMode);
        m_series.localStateHash = seriesStateHash(captureSeriesState());
    }
    std::string error;
    bool needMap = false;
    if (!checkMatchConfig(m_config, error, &needMap)) {
        if (needMap && !mapDownloadsOn()) {
            printf("netplay: match %d: %s, and map downloads are off\n", m_matchId, error.c_str());
            m_lobby->sendConfigAck(m_matchId, NetLobby::ACK_NO_MAP, error);
            returnToLobby("You don't have this map, and your map downloads are turned off");
            return;
        }
        if (needMap) {
            printf("netplay: match %d: %s, asking the host for it\n", m_matchId, error.c_str());
            m_waitingForMap = true;
            m_lobby->sendConfigAck(m_matchId, NetLobby::ACK_NEED_MAP, error);
            m_lobby->setStatus("Downloading the map...");
            return;
        }
        printf("netplay: refusing match %d: %s\n", m_matchId, error.c_str());
        m_lobby->sendConfigAck(m_matchId, NetLobby::ACK_REFUSED, error);
        returnToLobby("Can't play this match: " + error);
        return;
    }
    recheckConfig();
}

// Joiner: the config is fine (the map was there, or has arrived): accept it
void NetGame::recheckConfig()
{
    std::string error;
    if (!checkMatchConfig(m_config, error)) {
        m_lobby->sendConfigAck(m_matchId, NetLobby::ACK_REFUSED, error);
        returnToLobby("Can't play this match: " + error);
        return;
    }
    //Every peer of the match must be reachable from here
    for (const MatchSlot& slot : m_config.slots) {
        if (slot.peer >= 0 && slot.peer != localPeer() && !m_lobby->mesh().peerConnected(slot.peer)) {
            error = "no connection to " + peerName(slot.peer);
            m_lobby->sendConfigAck(m_matchId, NetLobby::ACK_REFUSED, error);
            returnToLobby("Can't play this match: " + error);
            return;
        }
    }
    m_configAccepted = true;
    m_lobby->sendConfigAck(m_matchId, NetLobby::ACK_OK, "");
}

void NetGame::returnToLobby(const std::string& abortReason)
{
    if (!m_lobby || m_lobby->phase() == NetLobby::Phase::Closed)
        return;
    const bool wasInMatch = m_lobby->phase() == NetLobby::Phase::InMatch;
    m_lobby->setPhase(NetLobby::Phase::Lobby);
    m_lobby->setStatus(abortReason);
    m_configAccepted = false;
    m_waitingForMap = false;
    if (!abortReason.empty()) {
        m_lastMatchError = abortReason;
        m_lobby->addEvent(LobbyEvent::Type::MatchAborted, -1, abortReason);
    }
    if (wasInMatch) {
        m_lobby->clearReady();
        //(in a series, the menus go on with it)
        if (!m_series.active)
            m_lobby->addEvent(LobbyEvent::Type::ReturnedToLobby, -1, abortReason);
    }
}

void NetGame::beginMatch()
{
    //(a new match: nobody has ended it, nor gone out of sync in it)
    m_endAtFrame = -1;
    m_desyncFrame = -1;
    //Parse the host's own config from the bytes too: every peer starts from the same copy
    const std::vector<uint8_t> bytes = m_config.serialize();
    MatchConfig config;
    config.deserialize(bytes.data(), bytes.size());
    m_config = config;

    //The peers of this match: the host and every peer that drives a slot
    SessionConfig session;
    session.peerCount = net::MAX_PEERS;
    session.localPeer = m_lobby->localPeer();
    const std::array<int, net::MAX_PEERS> connections = m_lobby->mesh().peerConnections();
    //The host's machine plays the CPU players: their AI's buttons are its input (CpuDriver.h); a bot
    //peer's own (--net-bot) its machine does
    for (int k = 0; k < INPUT_MAX_PLAYERS; k++) {
        const MatchSlot& slot = config.slots[static_cast<size_t>(k)];
        session.slotPeer[static_cast<size_t>(k)] = slot.control == 2 ? (slot.peer > 0 ? slot.peer : 0) : slot.peer;
    }
    int peers = 1;
    for (int p = 0; p < net::MAX_PEERS; p++) {
        bool inMatch = p == 0;
        for (const MatchSlot& slot : config.slots)
            inMatch |= slot.peer == p;
        if (p != session.localPeer && inMatch) {
            session.peerConnection[static_cast<size_t>(p)] = connections[static_cast<size_t>(p)];
            peers++;
        }
    }
    session.inputDelay = config.inputDelay;
    session.maxPrediction = MAX_PREDICTION;
    //(time sync: the clock slows a little below this, see advance())
    session.skipThreshold = 3.0f;
    session.checksumInterval = std::max(0, cmd::g_net.checksumInterval);
    session.timeoutMs = static_cast<uint32_t>(std::max(500, cmd::g_net.timeoutMs));
    session.matchId = m_matchId;

    m_session.reset();
    m_matchesStarted++;
    for (int p = 0; p < net::MAX_PEERS; p++)
        m_matchNames[static_cast<size_t>(p)] = peerName(p);
    m_lostSeen = 0;
    m_dropsSeen = 0;
    m_dropNotice.clear();
    m_abortText.clear();
    m_closeAfterMatch.clear();
    m_waiting = false;
    m_lastMatchError.clear();
    printf("netplay: match %d starts: mode %d, map %s, %d peers, local peer %d, input delay %d\n", m_matchId, config.gameMode,
        config.mapRef.c_str(), peers, session.localPeer, session.inputDelay);
    //(who plays each slot, and whose machine drives it: a --net-bot peer drives its CPU players)
    std::string slotList;
    for (int k = 0; k < INPUT_MAX_PLAYERS; k++) {
        const MatchSlot& slot = config.slots[static_cast<size_t>(k)];
        if (slot.control == 0)
            continue;
        slotList += " P" + std::to_string(k + 1) + (slot.control == 2 ? " CPU" : " human") + " (peer " +
                    std::to_string(session.slotPeer[static_cast<size_t>(k)]) + ")";
    }
    printf("netplay: match %d slots:%s\n", m_matchId, slotList.c_str());
    if (!config.series.empty()) {
        //Every peer must have come to the same series state
        const uint64_t hostHash = seriesStateHash(config.series);
        const uint64_t localHash = isHost() ? hostHash : m_series.localStateHash;
        printf("modesum: series match %d before %016llx\n", m_series.matches + 1, static_cast<unsigned long long>(localHash));
        if (localHash != hostHash)
            printf("netplay: SERIES DESYNC before series match %d: local state %016llx, the host's %016llx (playing from the host's)\n",
                m_series.matches + 1, static_cast<unsigned long long>(localHash), static_cast<unsigned long long>(hostHash));
        m_series.startRetried = false;
        m_world.end();
    }

    m_lobby->setPhase(NetLobby::Phase::InMatch);
    m_lobby->setRound(m_matchId);
    m_lobby->setStatus("");
    m_lobby->addEvent(LobbyEvent::Type::MatchStarted, -1, "");
    m_mapFile.reset();

    //The replay (match history): the names and skins of the players
    std::array<std::string, INPUT_MAX_PLAYERS> names;
    std::array<std::string, INPUT_MAX_PLAYERS> skins;
    for (int k = 0; k < INPUT_MAX_PLAYERS; k++) {
        const MatchSlot& slot = config.slots[static_cast<size_t>(k)];
        if (slot.control == 0)
            continue;
        names[static_cast<size_t>(k)] = slot.peer >= 0 ? m_matchNames[static_cast<size_t>(slot.peer)] : "CPU";
        skins[static_cast<size_t>(k)] = m_lobby->slotSkinPath(k);
    }
    replay::beginOnline(bytes, names, skins);

    startConfiguredMatch(config);
    GameplayState::instance().correction().reset();
    FPSLimiter::instance().setTickStretch(1.0f);

    m_session = std::make_unique<RollbackSession>(session, *m_transport, *this, monotonicMs());
    m_inMatch = true;
    m_spectating = false;
    m_late = Late::None;
    m_handApplied = 0;
    m_lateJoiners = {};
    m_timing = Timing();
    m_timing.startMs = monotonicMs();
    m_timing.lastStatsMs = m_timing.startMs;
}

// ---- joining a match in progress (RollbackSession's JOINING)

void NetGame::watchMatchInProgress()
{
    if (!m_lobby || isHost() || inMatch() || !m_lobby->matchBeingPlayed() || m_lobby->phase() != NetLobby::Phase::Lobby || m_late != Late::None)
        return;
    m_late = Late::Asked;
    m_lateWantsPlay = false;
    const uint8_t message = static_cast<uint8_t>(net::MsgType::LateJoin);
    m_lobby->sendGameMessage(0, &message, 1);
    m_lobby->setStatus("Watching the match...");
    printf("netplay: watching the match being played\n");
}

void NetGame::joinMatchInProgress()
{
    if (!m_lobby || isHost() || inMatch() || !m_lobby->matchBeingPlayed() || m_lobby->phase() != NetLobby::Phase::Lobby || m_late != Late::None)
        return;
    m_late = Late::Asked;
    m_lateWantsPlay = true;
    const uint8_t message = static_cast<uint8_t>(net::MsgType::LateJoin);
    m_lobby->sendGameMessage(0, &message, 1);
    m_lobby->setStatus("Asking to join the match...");
    printf("netplay: asking to join the match in progress\n");
}

bool NetGame::slotHandedOver(int slot) const
{
    return m_session && inMatch() && m_session->handoverFrame(slot) >= 0;
}

std::string NetGame::matchSkinPath(int slot) const
{
    if (!m_lobby || slot < 0 || slot >= INPUT_MAX_PLAYERS)
        return {};
    if (m_session && m_session->handoverFrame(slot) >= 0)
        return m_lobby->peerSkinPath(m_session->slotOwner(slot), 0);
    const MatchSlot& s = m_config.slots[static_cast<size_t>(slot)];
    if (s.control != 1 || s.peer < 0)
        return {};
    //(a peer's players are its slots in order: the how many-th of them this one is)
    int index = 0;
    for (int k = 0; k < slot; k++)
        index += m_config.slots[static_cast<size_t>(k)].control == 1 && m_config.slots[static_cast<size_t>(k)].peer == s.peer;
    return m_lobby->peerSkinPath(s.peer, index);
}

void NetGame::handOverSlots(uint8_t slotMask)
{
    GameplayState::instance().handOverToHumans(slotMask);
}

int NetGame::connectionOf(int peer)
{
    if (!m_lobby || peer < 0 || peer >= net::MAX_PEERS || !m_lobby->mesh().peerConnected(peer))
        return -1;
    return m_lobby->mesh().peerConnections()[static_cast<size_t>(peer)];
}

// The host: the match's confirmed ticks to each joiner catching up
void NetGame::hostLateUpdate(uint32_t /*nowMs*/)
{
    const std::vector<replay::TickRecord>* ticks = replay::recordedTicks();
    if (!ticks || !m_session)
        return;
    const int confirmed = std::min({m_session->confirmedFrame(), m_session->frame(), static_cast<int>(ticks->size())});
    for (int p = 1; p < net::MAX_PEERS; p++) {
        LateJoiner& late = m_lateJoiners[static_cast<size_t>(p)];
        if (!late.streaming)
            continue;
        if (!m_lobby->peer(p).present) {
            late = LateJoiner();
            continue;
        }
        //(at most a few messages a frame: a long match comes in a second or so)
        for (int message = 0; message < 8 && late.sent < confirmed; message++) {
            const int count = std::min(confirmed - late.sent, 240);
            uint8_t buffer[20 + 240 * 5];
            net::ByteWriter w(buffer, sizeof(buffer));
            w.u8(static_cast<uint8_t>(net::MsgType::LateTicks));
            w.u8(m_matchId);
            w.u32(static_cast<uint32_t>(late.sent));
            w.u16(static_cast<uint16_t>(count));
            for (int k = 0; k < count; k++) {
                const replay::TickRecord& tick = (*ticks)[static_cast<size_t>(late.sent + k)];
                for (uint8_t b : tick.input.players)
                    w.u8(b);
                w.u8(tick.cpuMask);
            }
            w.u32(static_cast<uint32_t>(confirmed));
            m_lobby->sendGameMessage(p, w.data(), w.size());
            late.sent += count;
        }
    }
}

// The host: a joiner caught up to frame `start` and wants to play: a CPU player's slot from the
// next frame of our input, or none (it watches)
void NetGame::hostJumpIn(int peer, int start, int rttMs, uint32_t nowMs)
{
    int slot = -1;
    int from = -1;
    //(a lost peer of the match whose drop isn't agreed yet: its slots aren't the CPU's yet, nor
    //could the new peer's session be told when they are; it watches, and plays from the next match)
    bool undecided = false;
    for (int p = 0; p < net::MAX_PEERS && m_session; p++)
        undecided |= ((m_session->lostPeers() >> p) & 1) && m_session->dropFrame(p) < 0;
    bool tooOld = false;
    if (inMatch() && m_session && !undecided) {
        //(from when it will have caught up: how far behind it is, and the way here and back, in frames)
        const int lead = (m_session->frame() - start) + rttMs / 16 + 6;
        const std::string name = peerName(peer);
        //Their own player back, if they were in this match and lost (REJOINING: the same name); else a
        //CPU player's slot; else a lost player's that the CPU plays
        for (int pass = 0; pass < 3 && from < 0; pass++) {
            for (int k = 0; k < INPUT_MAX_PLAYERS && from < 0; k++) {
                const MatchSlot& s = m_config.slots[static_cast<size_t>(k)];
                const bool lostPlayer = s.control == 1 && m_session->reclaimable(k);
                bool wanted = false;
                if (pass == 0)
                    wanted = lostPlayer && s.peer >= 0 && m_matchNames[static_cast<size_t>(s.peer)] == name;
                else if (pass == 1)
                    wanted = s.control == 2 && s.peer <= 0 && !((g_sim.cpuTakeover >> k) & 1);
                else
                    wanted = lostPlayer;
                if (!wanted)
                    continue;
                from = m_session->handOver(k, peer, start, nowMs, lead);
                slot = from >= 0 ? k : -1;
                //(it isn't caught up yet: the others no longer have their inputs from where it is)
                tooOld |= from < 0 && start < m_session->frame() - RollbackSession::INPUT_HISTORY / 4;
            }
        }
    }
    if (slot < 0 && tooOld)
        slot = -2;
    uint8_t buffer[64];
    net::ByteWriter w(buffer, sizeof(buffer));
    w.u8(static_cast<uint8_t>(net::MsgType::JumpInReply));
    w.u8(m_matchId);
    w.i8(static_cast<int8_t>(slot));
    w.u32(static_cast<uint32_t>(std::max(0, from)));
    w.u32(static_cast<uint32_t>(start));
    uint8_t count = 0;
    for (int k = 0; k < INPUT_MAX_PLAYERS && m_session; k++)
        count += m_session->handoverFrame(k) >= 0;
    w.u8(count);
    for (int k = 0; k < INPUT_MAX_PLAYERS && m_session; k++) {
        if (m_session->handoverFrame(k) < 0)
            continue;
        w.u8(static_cast<uint8_t>(k));
        w.i8(static_cast<int8_t>(m_session->slotOwner(k)));
        w.u32(static_cast<uint32_t>(m_session->handoverFrame(k)));
        w.u32(static_cast<uint32_t>(m_session->handoverStart(k)));
    }
    //(the drops decided so far: the new peer's session counts those peers as gone, see REJOINING)
    uint8_t drops = 0;
    for (int p = 0; p < net::MAX_PEERS && m_session; p++)
        drops += m_session->dropFrame(p) >= 0;
    w.u8(drops);
    for (int p = 0; p < net::MAX_PEERS && m_session; p++) {
        if (m_session->dropFrame(p) < 0)
            continue;
        w.u8(static_cast<uint8_t>(p));
        w.u32(static_cast<uint32_t>(m_session->dropFrame(p)));
    }
    m_lobby->sendGameMessage(peer, w.data(), w.size());
    if (slot >= 0)
        m_lateJoiners[static_cast<size_t>(peer)].streaming = false;    //(it plays: it gets the inputs from now on)
    printf("netplay: peer %d joins match %d: %s\n", peer, m_matchId,
        slot == -2 ? "not caught up yet (it is to try again)" : slot >= 0 ? ("player " + std::to_string(slot + 1) + " from frame " + std::to_string(from) + " (it caught up to " + std::to_string(start) + ")").c_str()
                  : "no CPU player to take over, it watches");
}

// Joiner: the first of the match's ticks came: start it as the others did, and catch up (spectate)
void NetGame::startLateMatch()
{
    for (int p = 0; p < net::MAX_PEERS; p++)
        m_matchNames[static_cast<size_t>(p)] = peerName(p);
    std::array<std::string, INPUT_MAX_PLAYERS> names;
    std::array<std::string, INPUT_MAX_PLAYERS> skins;
    m_inMatch = true;    //(the skins: the match's players', matchSkinPath)
    m_spectating = true;
    m_session.reset();
    for (int k = 0; k < INPUT_MAX_PLAYERS; k++) {
        const MatchSlot& slot = m_config.slots[static_cast<size_t>(k)];
        if (slot.control == 0)
            continue;
        names[static_cast<size_t>(k)] = slot.peer >= 0 && slot.control == 1 ? m_matchNames[static_cast<size_t>(slot.peer)] : "CPU";
        skins[static_cast<size_t>(k)] = matchSkinPath(k);
    }
    printf("netplay: match %d in progress: catching up (%zu ticks so far)\n", m_matchId, m_lateTicks.size());
    replay::beginOnline(m_lateConfigBytes, names, skins);
    startConfiguredMatch(m_config);
    GameplayState::instance().correction().reset();
    FPSLimiter::instance().setTickStretch(1.0f);
    m_late = Late::Watching;
    m_handApplied = 0;
    m_lobby->setRound(m_matchId);
    m_lobby->setPhase(NetLobby::Phase::InMatch);
    m_timing = Timing();
    m_timing.startMs = monotonicMs();
    m_timing.lastStatsMs = m_timing.startMs;
    m_lobby->setStatus("");
}

// Joiner, watching: the confirmed ticks the host sent (far behind: many at once, silently); caught
// up, it asks for a player
void NetGame::spectate(Outcome& outcome)
{
    const int have = static_cast<int>(m_lateTicks.size());
    //(the host's match ended, and we've had all of its ticks: it ended here too, or never will)
    if (!m_lobby->matchBeingPlayed() && have - g_sim.tick <= 0) {
        endMatchHere(outcome);
        return;
    }
    if (m_late == Late::Jumping)
        return;    //(waiting for the host's answer, at the frame we told it)
    const int behind = have - g_sim.tick;
    const int run = behind > 12 ? std::min(behind, 2000) : std::min(behind, 1);
    for (int k = 0; k < run; k++) {
        const replay::TickRecord& tick = m_lateTicks[static_cast<size_t>(g_sim.tick)];
        if (tick.cpuMask & 0x0F & ~g_sim.cpuTakeover)
            GameplayState::instance().takeOverByCpu(tick.cpuMask & 0x0F);
        if ((tick.cpuMask >> 4) & ~g_sim.humanTakeover)
            GameplayState::instance().handOverToHumans(static_cast<uint8_t>(tick.cpuMask >> 4));
        if (behind - k > 3) {
            sim::ResimulationScope scope;    //(caught up silently: not seen nor heard)
            GameplayState::instance().advanceTick(tick.input);
        } else {
            sim::detail::shownTick = g_sim.tick;
            GameplayState::instance().advanceTick(tick.input);
        }
        outcome.ticks++;
        if (matchEndRequested()) {
            endMatchHere(outcome);
            return;
        }
    }
    //Caught up: a player of our own (the host answers with a slot, or none)
    if (m_lateWantsPlay && have - g_sim.tick <= 2 && have >= m_lateHostFrame - 2 && g_sim.tick > 0) {
        m_late = Late::Jumping;
        uint8_t buffer[8];
        net::ByteWriter w(buffer, sizeof(buffer));
        w.u8(static_cast<uint8_t>(net::MsgType::JumpIn));
        w.u8(m_matchId);
        w.u32(static_cast<uint32_t>(g_sim.tick));
        w.u16(static_cast<uint16_t>(std::clamp(m_lobby->peer(0).pingMs, 0, 2000)));    //(our round trip to the host)
        m_lobby->sendGameMessage(0, w.data(), w.size());
        printf("netplay: caught up to frame %d of match %d, asking for a player\n", g_sim.tick, m_matchId);
    }
}

// The match ended where we watched it (the host's ticks reached its end)
void NetGame::endMatchHere(Outcome& outcome)
{
    printf("netplay: match %d ended at frame %d (watched)\n", m_matchId, g_sim.tick);
    outcome.ended = true;
    m_inMatch = false;
    m_endAtFrame = -1;
    m_spectating = false;
    m_late = Late::None;
    m_matchEndMs = monotonicMs();
    returnToLobby("");
}

// Joiner: the host gave us a CPU player's slot from frame `from`: our session starts where we
// caught up to (`start`, where we stopped)
void NetGame::beginLateSession(int slot, int from, int start, const std::array<SessionConfig::Handover, INPUT_MAX_PLAYERS>& handovers,
    const std::array<int, net::MAX_PEERS>& drops)
{
    if (g_sim.tick != start || start <= 0 || start > static_cast<int>(m_lateTicks.size())) {
        printf("netplay: ERROR: the host's handover is for frame %d, we're at %d\n", start, g_sim.tick);
        m_late = Late::Watching;
        m_lateWantsPlay = false;
        return;
    }
    SessionConfig session;
    session.peerCount = net::MAX_PEERS;
    session.localPeer = m_lobby->localPeer();
    const std::array<int, net::MAX_PEERS> connections = m_lobby->mesh().peerConnections();
    for (int k = 0; k < INPUT_MAX_PLAYERS; k++) {
        const MatchSlot& s = m_config.slots[static_cast<size_t>(k)];
        session.slotPeer[static_cast<size_t>(k)] = s.control == 2 ? (s.peer > 0 ? s.peer : 0) : s.peer;
    }
    session.handovers = handovers;
    session.handovers[static_cast<size_t>(slot)] = {static_cast<int8_t>(session.localPeer), from, start};
    session.dropFrames = drops;
    for (int p = 0; p < net::MAX_PEERS; p++) {
        bool inMatch = p == 0;
        for (int k = 0; k < INPUT_MAX_PLAYERS; k++)
            inMatch |= session.slotPeer[static_cast<size_t>(k)] == p || session.handovers[static_cast<size_t>(k)].peer == p;
        if (p != session.localPeer && inMatch)
            session.peerConnection[static_cast<size_t>(p)] = connections[static_cast<size_t>(p)];
    }
    session.inputDelay = m_config.inputDelay;
    session.maxPrediction = MAX_PREDICTION;
    session.skipThreshold = 3.0f;
    session.checksumInterval = std::max(0, cmd::g_net.checksumInterval);
    session.timeoutMs = static_cast<uint32_t>(std::max(500, cmd::g_net.timeoutMs));
    session.matchId = m_matchId;
    session.startFrame = start;
    session.startInput = m_lateTicks[static_cast<size_t>(start - 1)].input;
    m_session = std::make_unique<RollbackSession>(session, *m_transport, *this, monotonicMs());
    m_spectating = false;
    m_late = Late::Playing;
    m_lateTicks.clear();
    printf("netplay: playing match %d as player %d from frame %d (caught up to %d)\n", m_matchId, slot + 1, from, start);
}

// Every peer: the players who joined during the match, shown with their names and skins
void NetGame::applyHandovers(uint32_t nowMs)
{
    for (int k = 0; k < INPUT_MAX_PLAYERS && m_session; k++) {
        const uint8_t bit = static_cast<uint8_t>(1u << k);
        if (m_session->handoverFrame(k) < 0 || (m_handApplied & bit))
            continue;
        m_handApplied |= bit;
        const int peer = m_session->slotOwner(k);
        if (peer < 0 || peer >= net::MAX_PEERS)
            continue;
        //(the config stays as the match started: it goes to the next one who joins)
        m_matchNames[static_cast<size_t>(peer)] = peerName(peer);
        loadMatchSkin(k, game_values.colorids[k]);
        m_dropNotice = peerName(peer) + " joined - takes over player " + std::to_string(k + 1);
        m_dropNoticeMs = nowMs;
        const std::string skin = matchSkinPath(k);
        printf("netplay: %s plays player %d from frame %d (skin: %s)\n", peerName(peer).c_str(), k + 1, m_session->handoverFrame(k),
            skin.empty() ? "the default" : skin.c_str());
    }
}

} // namespace rollback
