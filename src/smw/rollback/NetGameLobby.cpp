// NetGame (NetGame.h): the main loop, reconnecting, the lobby's events and messages

#include "NetGame.h"

#include "CmdArgs.h"
#include "FileList.h"
#include "GameMode.h"
#include "FPSLimiter.h"
#include "MapList.h"
#include "SimulationState.h"

#include "SeriesState.h"

#ifndef NETWORK_DISABLED
#include "EnetTransport.h"
#include "LanDiscovery.h"
#endif

#ifdef SMW_XBOX
#include <SDL3/SDL.h>
#endif

#include <fstream>
#include <algorithm>
#include <cstdio>

#include "NetGameInternal.h"

namespace rollback {

// ---- the main loop

void NetGame::pump()
{
    if (!m_lobby)
        return;

    const uint32_t now = monotonicMs();
#ifndef NETWORK_DISABLED
    //System link: the searches of the local network get this game
    if (isHost() && lanResponder().isOpen() && m_lobby->phase() != NetLobby::Phase::Closed) {
        lan::HostInfo info;
        info.port = m_transport ? m_transport->localPort() : DEFAULT_LOBBY_PORT;
        info.name = m_lobby->peer(m_lobby->localPeer()).name;
        if (info.name.empty())
            info.name = "Player 1";
        info.members = static_cast<uint8_t>(m_lobby->memberCount());
        info.maxMembers = static_cast<uint8_t>(net::MAX_MEMBERS);
        info.inMatch = m_lobby->phase() != NetLobby::Phase::Lobby;
        info.build = GIT_REVISION;
        info.mode = m_lobby->modeName();
        info.map = m_lobby->mapName();
        for (int s = 0; s < 4; s++)
            info.players += m_lobby->slot(s).kind != SlotKind::Empty;
        //(a lobby that edits together: the list says so, and whether the host is in the editor now)
        info.activity = m_editActivity == 2 ? lan::ACTIVITY_WORLD_EDITOR : m_editActivity == 1 ? lan::ACTIVITY_MAP_EDITOR : lan::ACTIVITY_MATCHES;
        info.editing = m_editRunning;
        lanResponder().answer(info);
    }
#endif
    //Host: someone who joins during a match gets an id that isn't one of the match's (a lost peer's
    //stays lost: REJOINING in RollbackSession.h)
    if (isHost())
        m_lobby->mesh().setReservedIds(inMatch() && m_session ? static_cast<uint8_t>(matchPeers() | m_session->lostPeers()) : 0);

    LobbyGameEvent event;
    while (m_lobby->poll(event, now))
        handle(event, now);

    if (m_lobby->phase() == NetLobby::Phase::Closed) {
        if (!m_wasClosed) {
            m_wasClosed = true;
            m_closeMs = now;
            if (!reconnecting())
                planReconnect(now);
        }
    } else {
        updateSkins(now);
        updateMapCheck();
        updateTheater(now);
        //(no players of ours: the matches are watched, each from its start or when we came)
        if (!isHost() && m_lobby->localPeer() >= 0 && m_lobby->peer(m_lobby->localPeer()).localPlayers == 0 && !inMatch()
            && m_late == Late::None && m_lobby->matchBeingPlayed() && m_lobby->phase() == NetLobby::Phase::Lobby)
            watchMatchInProgress();
        //Joiner: a config that arrived while the previous match was still ending
        //(or while the world map still has ticks to run before it)
        if (m_pendingConfig && !inMatch() && !(m_world.active() && m_world.pending() > 0))
            processConfig();
        if (isHost() && m_lobby->phase() == NetLobby::Phase::Starting)
            hostUpdateStart(now);
        if (isHost() && m_lobby->phase() == NetLobby::Phase::Lobby)
            updateMatchInfo(now);
    }

    seriesUpdate();

    //After a match: keep sending until the others have every input they need
    if (m_session && m_session->state() == RollbackSession::State::Ended && !inMatch())
        m_session->idle(now);

    m_lobby->update(now);
    m_transport->flush();

    if (reconnecting())
        updateReconnect(now);
}

// ---- reconnecting (see RECONNECTING in NetGame.h)

// The lobby just closed: whether, and where, we try to get back in
void NetGame::planReconnect(uint32_t nowMs)
{
    if (!m_lobby || cmd::g_net.reconnect == 0 || m_access == LobbyAccess::Nobody || m_editActivity != 0)
        return;
    using Cause = NetLobby::CloseCause;
    const Cause cause = m_lobby->closeCause();
    const int successor = m_lobby->successor();
    using Kind = Reconnect::Kind;
    if ((cause == Cause::HostLeft || cause == Cause::HostLost) && successor >= 0) {
        if (successor == localPeer()) {
            beginReconnect(static_cast<int>(Kind::Rehost), "", m_transport ? m_transport->localPort() : 0, 15000, false,
                "The host is gone: you host the lobby now", nowMs);
        } else {
            std::string host;
            uint16_t port = 0;
            if (m_lobby->peerAddress(successor, host, port))
                beginReconnect(static_cast<int>(Kind::JoinNewHost), host, port, 30000, false, "The host is gone: " + peerName(successor) + " hosts the lobby now",
                    nowMs);
        }
        return;
    }
    if ((cause == Cause::HostLost || cause == Cause::Dropped) && !isHost() && !m_joinedHost.empty()) {
        //(a match was being played: our player back in it, once in)
        beginReconnect(static_cast<int>(Kind::Rejoin), m_joinedHost, m_joinedPort, 60000, inMatch() || m_lobby->matchBeingPlayed() || m_late != Late::None,
            cause == Cause::Dropped ? "You were dropped" : "Lost the connection to the host", nowMs);
    }
}

void NetGame::beginReconnect(int kind, const std::string& host, uint16_t port, uint32_t forMs, bool joinMatch, const std::string& why, uint32_t nowMs)
{
    Reconnect rc;
    rc.kind = static_cast<Reconnect::Kind>(kind);
    rc.host = host;
    rc.port = port;
    rc.sinceMs = nowMs;
    rc.untilMs = nowMs + forMs;
    rc.forMs = forMs;
    //(the successor needs a moment to open the lobby again; a cut off connection, to come back)
    rc.nextTryMs = nowMs + (rc.kind == Reconnect::Kind::JoinNewHost ? 1500 : 1000);
    rc.joinMatch = joinMatch;
    rc.why = why;
    //What the lobby had
    const int local = m_lobby->localPeer();
    if (local >= 0) {
        rc.name = m_lobby->peer(local).name;
        rc.localPlayers = m_lobby->peer(local).localPlayers;
    }
    for (int s = 0; s < LOBBY_SLOTS; s++) {
        const LobbySlot& slot = m_lobby->slot(s);
        if (slot.kind == SlotKind::Human && slot.peer == local && slot.localIndex < MAX_LOCAL_PLAYERS) {
            rc.team[slot.localIndex] = slot.team;
            rc.color[slot.localIndex] = slot.color;
        }
        rc.cpuCount += slot.kind == SlotKind::Cpu;
    }
    for (int p = 0; p < net::MAX_PEERS; p++)
        rc.members += p != 0 && m_lobby->peer(p).present;
    rc.inputDelay = m_lobby->inputDelayIsAuto() ? -1 : m_lobby->inputDelay();
    rc.everyone = m_lobby->settingsEveryone();
    rc.modeId = m_lobby->modeId();
    rc.goal = m_lobby->goal();
    rc.mapName = m_lobby->mapName();
    m_reconnect = rc;
    static const char* kinds[] = {"", "rejoin the host", "host the lobby again", "join the new host"};
    printf("netplay: %s: trying to %s%s%s\n", why.c_str(), kinds[kind], host.empty() ? "" : (" at " + host + ":" + std::to_string(port)).c_str(),
        joinMatch ? " (and the match being played)" : "");
    m_lobby->setStatus(why + ": getting back in...");
}

// Rejoining from inside a match: it ends here (we're cut off from it), the lobby's join brings us back into it
void NetGame::endMatchToReconnect()
{
    printf("netplay: leaving the match at frame %d to get back in\n", m_session ? m_session->frame() : g_sim.tick);
    if (m_session)
        printStats(true);
    m_session.reset();
    m_inMatch = false;
    m_endAtFrame = -1;
    m_spectating = false;
    m_late = Late::None;
    m_waiting = false;
    FPSLimiter::instance().setTickStretch(1.0f);
    m_lastMatchError = m_reconnect.why;
}

void NetGame::updateReconnect(uint32_t nowMs)
{
    using Kind = Reconnect::Kind;
    Reconnect& rc = m_reconnect;
    if (inMatch()) {
        //(a match that goes on without the host is played to its end first; a rejoin ends ours: advance())
        rc.untilMs = nowMs + rc.forMs;
        rc.nextTryMs = nowMs + (rc.kind == Reconnect::Kind::JoinNewHost ? 1500 : 500);
        return;
    }

    //Back in: our players, teams and colors (and the host's settings), then the match being played
    if (rc.backMs != 0) {
        restoreAfterReconnect(nowMs);
        return;
    }

    const bool attemptUnderWay = rc.nextTryMs == 0 && m_lobby && rc.attempts > 0;
    if (attemptUnderWay) {
        const NetLobby::Phase phase = m_lobby->phase();
        if (phase == NetLobby::Phase::Joining)
            return;
        if (phase != NetLobby::Phase::Closed) {
            rc.backMs = nowMs | 1;
            printf("netplay: back in the lobby (%s, attempt %d, after %u ms)\n", rc.kind == Kind::Rehost ? "its host now" : "joined", rc.attempts,
                nowMs - rc.sinceMs);
            restoreAfterReconnect(nowMs);
            return;
        }
        //(that attempt failed: again in a moment, until the time is up)
        rc.nextTryMs = nowMs + 1000;
    }
    if (static_cast<int32_t>(nowMs - rc.untilMs) >= 0) {
        printf("netplay: couldn't get back into the lobby (%d attempts)\n", rc.attempts);
        const std::string text = rc.why + ": couldn't get back into the lobby";
        m_reconnect = Reconnect();
        if (m_lobby) {
            LobbyEvent old;
            while (m_lobby->pollEvent(old)) {
            }
            m_lobby->setStatus(text);
            m_lobby->addEvent(LobbyEvent::Type::Closed, -1, text);
        }
        return;
    }
    if (static_cast<int32_t>(nowMs - rc.nextTryMs) < 0)
        return;
    //(after a match: the others still get our last inputs first)
    if (m_session && m_session->state() == RollbackSession::State::Ended && !m_session->drained() && nowMs - m_matchEndMs < 3000)
        return;

    rc.attempts++;
    rc.nextTryMs = 0;
    std::string error;
    const std::string why = rc.why;
    const int attempt = rc.attempts;
    bool ok = false;
    if (rc.kind == Kind::Rehost) {
        ok = open(true, rc.port ? rc.port : DEFAULT_LOBBY_PORT, "", 0, LobbyAccess::Internet, error);
    } else {
        ok = open(false, 0, rc.host, rc.port, LobbyAccess::Internet, error);
    }
    if (!ok) {
        printf("netplay: attempt %d to get back in failed: %s\n", attempt, error.c_str());
        rc.nextTryMs = nowMs + 1000;
        return;
    }
    m_lobby->setStatus(why + ": getting back in" + (attempt > 1 ? " (try " + std::to_string(attempt) + ")..." : "..."));
}

void NetGame::restoreAfterReconnect(uint32_t nowMs)
{
    Reconnect& rc = m_reconnect;
    NetLobby* lobby = m_lobby.get();
    if (!lobby || lobby->phase() == NetLobby::Phase::Closed) {
        //(closed on purpose meanwhile: the host ended it, or removed us, or we left: no getting back in)
        using Cause = NetLobby::CloseCause;
        const Cause cause = lobby ? lobby->closeCause() : Cause::None;
        if (cause == Cause::Ended || cause == Cause::Kicked || cause == Cause::Left) {
            printf("netplay: the lobby we got back into was closed (%s): not trying again\n",
                cause == Cause::Ended ? "by its host" : cause == Cause::Kicked ? "removed" : "left");
            m_reconnect = Reconnect();
            return;
        }
        //(lost again: try again from the start, as long as there is time)
        rc.backMs = 0;
        rc.settingsDone = rc.slotsDone = false;
        rc.nextTryMs = nowMs + 1000;
        return;
    }
    if (!rc.settingsDone) {
        rc.settingsDone = true;
        if (!rc.name.empty() && rc.name != lobby->peer(lobby->localPeer()).name)
            lobby->setName(rc.name);
        lobby->setLocalPlayers(rc.localPlayers);
        if (isHost())
            m_migratedMembers = std::max(1, rc.members);
        if (isHost()) {
            //(the lobby's settings, as its host had them; the menus apply the mode, goal and map)
            lobby->setCpuCount(rc.cpuCount);
            lobby->setInputDelay(rc.inputDelay);
            lobby->setSettingsEveryone(rc.everyone);
            if (rc.modeId >= 0 && rc.modeId < 1000) {
                m_settingRequests.push_back({lobby->localPeer(), NetLobby::SETTING_MODE, rc.modeId, {}});
                m_settingRequests.push_back({lobby->localPeer(), NetLobby::SETTING_GOAL, rc.goal, {}});
                if (!rc.mapName.empty() && rc.mapName != "(minigame)")
                    m_settingRequests.push_back({lobby->localPeer(), NetLobby::SETTING_MAP, 0, rc.mapName});
            }
        }
    }
    //Our players' teams and colors, once the host shows our slots
    if (!rc.slotsDone && lobby->phase() == NetLobby::Phase::Lobby) {
        bool any = false;
        for (int s = 0; s < LOBBY_SLOTS; s++) {
            const LobbySlot& slot = lobby->slot(s);
            if (slot.kind != SlotKind::Human || slot.peer != lobby->localPeer() || slot.localIndex >= MAX_LOCAL_PLAYERS)
                continue;
            any = true;
            if (slot.team != rc.team[slot.localIndex])
                lobby->setSlotTeam(s, rc.team[slot.localIndex]);
            if (slot.color != rc.color[slot.localIndex])
                lobby->setSlotColor(s, rc.color[slot.localIndex]);
        }
        rc.slotsDone = any || rc.localPlayers == 0;
    }
    //The match being played (the host says so in its LOBBY_EXTRA): our player back in it
    if (rc.joinMatch && lobby->phase() == NetLobby::Phase::Lobby && lobby->matchBeingPlayed()) {
        printf("netplay: back in the lobby during the match: joining it again\n");
        rc.joinMatch = false;
        joinMatchInProgress();
    }
    //(done once those are; the match's news may take a moment to come)
    if (rc.slotsDone && (!rc.joinMatch || nowMs - rc.backMs > 4000)) {
        printf("netplay: reconnected\n");
        m_reconnect = Reconnect();
    }
}

// Skins are cosmetic: announces ours, and when a skin arrives during a match, the sprites are reloaded
void NetGame::updateSkins(uint32_t nowMs)
{
    if (!skinlist || skinlist->count() == 0)
        return;

    //--net-skin NAME[,NAME2]: the skins of the local players (testing)
    static bool commandLineApplied = false;
    if (!commandLineApplied) {
        commandLineApplied = true;
        size_t start = 0;
        for (int i = 0; i < MAX_LOCAL_PLAYERS && start <= cmd::g_net.skin.size() && !cmd::g_net.skin.empty(); i++) {
            size_t end = cmd::g_net.skin.find(',', start);
            if (end == std::string::npos)
                end = cmd::g_net.skin.size();
            const std::string name = cmd::g_net.skin.substr(start, end - start);
            start = end + 1;
            for (size_t s = 0; s < skinlist->count(); s++) {
                if (skinlist->at(s).name == name)
                    game_values.skinids[i] = static_cast<short>(s);
            }
        }
    }

    m_lobby->setSkinDownloads(cmd::g_net.skinDownloads >= 0 ? cmd::g_net.skinDownloads != 0 : game_values.skindownloads);

    const auto valid = [](short id) { return id >= 0 && id < static_cast<short>(skinlist->count()); };
    //(two at least, as builds with at most two players on a machine announce; more if more play here)
    const int announced = std::max(2, m_lobby->peer(std::max(0, m_lobby->localPeer())).localPlayers);
    uint64_t key = static_cast<uint64_t>(announced);
    for (int i = 0; i < MAX_LOCAL_PLAYERS; i++)
        key = (key << 16) | static_cast<uint16_t>(game_values.skinids[i]);
    //(flipping through the skins: the peers get where it stopped, and while it goes on, the skin now
    //a few times a second, not every skin passed by)
    constexpr uint32_t SKIN_SETTLE_MS = 150;
    constexpr uint32_t SKIN_EVERY_MS = 300;
    if (key != m_skinSeenKey) {
        m_skinSeenKey = key;
        m_skinSeenMs = nowMs;
    }
    const bool due = nowMs - m_skinSeenMs >= SKIN_SETTLE_MS || nowMs - m_skinSentMs >= SKIN_EVERY_MS;
    if (!m_skinsAnnounced || (key != m_skinKey && due)) {
        m_skinsAnnounced = true;
        m_skinSentMs = nowMs;
        m_skinKey = key;
        std::vector<LocalSkinFile> skins;
        for (int i = 0; i < announced; i++) {
            const short id = game_values.skinids[i];
            const SkinListNode& node = skinlist->at(valid(id) ? static_cast<size_t>(id) : 0);
            skins.push_back({node.name, node.path.string()});
        }
        m_lobby->setLocalSkins(skins);
    }

    const uint32_t revision = m_lobby->skinRevision();
    if (revision != m_skinRevision) {
        m_skinRevision = revision;
        if (inMatch()) {
            for (int k = 0; k < INPUT_MAX_PLAYERS; k++) {
                if (game_values.playercontrol[k] != ControlNone)
                    loadMatchSkin(k, game_values.colorids[k]);
            }
        }
    }
}

bool NetGame::popSettingRequest(SettingRequest& request)
{
    if (m_settingRequests.empty())
        return false;
    request = std::move(m_settingRequests.front());
    m_settingRequests.pop_front();
    return true;
}

void NetGame::setEditActivity(int editor, bool running, const std::string& document)
{
    m_editActivity = editor;
    m_editRunning = editor != 0 && running;
    m_editDocument = document;
    m_lastInfoMs = 0;    //(shown at the next pump)
}

void NetGame::updateMatchInfo(uint32_t nowMs)
{
    if (nowMs - m_lastInfoMs < 250)
        return;
    //The CPU players' skins as picked here (random ones too): the others show the same
    {
        std::array<std::string, net::MAX_PEERS> names {};
        for (int slot = 0; slot < net::MAX_PEERS && slot < INPUT_MAX_PLAYERS; slot++) {
            const short skin = cpuSkin(slot);
            if (skin >= 0 && skinlist && static_cast<size_t>(skin) < skinlist->count())
                names[static_cast<size_t>(slot)] = skinlist->at(static_cast<size_t>(skin)).name;
        }
        m_lobby->setCpuSkins(names);
    }
    //(the rules and options the menus have: the others' settings screens show them)
    m_lobby->setMenuSettings(captureLobbySettings());
    //A lobby that edits together: the editor and the document (the game's menus may not be there:
    //the editor runs)
    if (m_editActivity != 0) {
        m_lastInfoMs = nowMs;
        m_lobby->setMatchInfo(m_editActivity == 1 ? "Map editor" : "World editor", m_editDocument);
        m_lobby->setMatchDetail(m_editActivity == 1 ? MODE_ID_MAP_EDITOR : MODE_ID_WORLD_EDITOR, m_editRunning ? 1 : 0, "");
        m_lobby->setMapCheck("", 0);
        return;
    }
    if (!game_values.gamemode)
        return;
    m_lastInfoMs = nowMs;
    if (isSeriesMatchType(game_values.matchtype) && !m_series.active) {
        m_lobby->setMatchInfo(seriesMatchName(), seriesFileName());
        m_lobby->setMatchDetail(-2, 0, "");
        m_lobby->setMapCheck("", 0);
        return;
    }
    const bool minigame = game_values.matchtype == MatchType::MiniGame;
    m_lobby->setMatchInfo(game_values.gamemode->GetModeName(), minigame ? "(minigame)" : maplist->currentShortmapname());
    m_lobby->setMatchDetail(game_values.gamemode->getgamemode(), game_values.gamemode->goal, game_values.gamemode->GetGoalName());
    std::string mapRef;
    uint64_t mapHash = 0;
    lobbyMapCheck(mapRef, mapHash);
    m_lobby->setMapCheck(mapRef, mapHash);
}

// Whether a map we lack is downloaded (the setting, or --net-map-downloads)
bool NetGame::mapDownloadsOn()
{
    return cmd::g_net.mapDownloads >= 0 ? cmd::g_net.mapDownloads != 0 : game_values.mapdownloads;
}

// Joiner: whether we have the lobby's map, when we won't download it (the others see it on our card)
void NetGame::updateMapCheck()
{
    if (isHost())
        return;
    const std::string key = m_lobby->mapRef() + "|" + std::to_string(m_lobby->mapHash()) + (mapDownloadsOn() ? "|1" : "|0");
    if (key == m_mapCheckKey)
        return;
    m_mapCheckKey = key;
    const uint64_t hash = m_lobby->mapHash();
    m_lobby->setLackedMap(!mapDownloadsOn() && !haveMap(m_lobby->mapRef(), hash) ? hash : 0);
}

void NetGame::handle(const LobbyGameEvent& event, uint32_t nowMs)
{
    using Type = LobbyGameEvent::Type;
    switch (event.type) {
        case Type::Message:
            handleMessage(event.peer, event.data, event.size, nowMs);
            break;

        case Type::PeerGone: {
            const int peer = event.peer;
            const bool inThisMatch = (matchPeers() >> peer) & 1;
            //The match goes on without it (also one that ended here: the others may still need us to agree)
            if (m_session && inThisMatch && (inMatch() || m_session->state() == RollbackSession::State::Ended))
                m_session->onPeerDisconnected(peer, nowMs, event.text == "left" ? "left the match" : "lost the connection");
            if (!inMatch() && m_lobby->phase() == NetLobby::Phase::Starting && inThisMatch) {
                if (isHost())
                    abortStart(peer, peerName(peer) + " " + event.text);
                else
                    m_lobby->sendMatchAbort(m_matchId, peer, peerName(localPeer()) + " lost the connection to " + peerName(peer));
            }
            if (m_series.active)
                seriesPeerGone(peer);
            break;
        }

        case Type::SettingsRequest:
            if (isHost() && m_settingRequests.size() < 16)
                m_settingRequests.push_back({event.peer, static_cast<int>(event.size), event.value, event.text});
            break;

        case Type::MapReceived:
            if (!m_waitingForMap || isHost())
                break;
            m_waitingForMap = false;
            if (event.ok) {
                recheckConfig();
            } else {
                m_lobby->sendConfigAck(m_matchId, NetLobby::ACK_REFUSED, "map download failed: " + event.text);
                returnToLobby("Map download failed: " + event.text);
            }
            break;

        case Type::Closed:
            if (inMatch()) {
                //The host closed the lobby after this match; or it is gone, and
                //the match goes on without it. (Removed from the lobby: the
                //others' PEER_DROP report, which comes first, ends our match.)
                if (m_session && !event.ok && event.text.rfind("You were removed", 0) != 0)
                    m_session->onPeerDisconnected(0, nowMs, "left the lobby");
                m_closeAfterMatch = event.text;
            }
            if (m_series.active && m_series.endPending) {
                //The series ended just before: it ends once the world map has run its last ticks (seriesUpdate)
            } else if (m_series.active) {
                //Without the lobby there is no series
                printf("netplay: the series ends: %s\n", event.text.c_str());
                m_series.active = false;
                m_world.end();
                SeriesEvent end;
                end.type = SeriesEvent::Type::End;
                end.text = event.text;
                addSeriesEvent(end);
            }
            break;

        default:
            break;
    }
}

void NetGame::handleMessage(int peer, const uint8_t* data, size_t size, uint32_t nowMs)
{
    net::ByteReader r(data + 1, size - 1);
    switch (static_cast<net::MsgType>(data[0])) {
        case net::MsgType::Config: {
            if (peer != 0 || isHost())
                break;
            const uint8_t matchId = r.u8();
            const uint16_t length = r.u16();
            const uint8_t* bytes = r.bytes(length);
            if (!r.ok())
                break;
            m_pendingConfig = true;
            m_configBytes.assign(bytes, bytes + length);
            m_matchId = matchId;
            m_desyncFrame = -1;
            m_endAtFrame = -1;
            m_configAccepted = false;
            m_waitingForMap = false;
            break;
        }

        case net::MsgType::ConfigAck: {
            const uint8_t matchId = r.u8();
            const uint8_t status = r.u8();
            const std::string reason = r.str();
            if (!r.ok() || !isHost() || m_lobby->phase() != NetLobby::Phase::Starting || matchId != m_matchId)
                break;
            if (status == NetLobby::ACK_OK) {
                m_ackedMask |= static_cast<uint8_t>(1u << peer);
            } else if (status == NetLobby::ACK_NO_MAP) {
                printf("netplay: peer %d lacks the map, its map downloads are off\n", peer);
                abortStart(peer, peerName(peer) + " doesn't have this map and has map downloads turned off");
            } else if (status == NetLobby::ACK_NEED_MAP) {
                if (!m_mapFile) {
                    std::ifstream file(matchMapPath(m_config), std::ios::binary);
                    m_mapFile = std::make_shared<const std::vector<uint8_t>>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
                }
                if (m_mapFile->empty() || m_mapFile->size() > MAP_MAX_BYTES) {
                    abortStart(peer, "the map can't be sent (" + std::to_string(m_mapFile->size()) + " bytes, at most " + std::to_string(MAP_MAX_BYTES) + ")");
                    break;
                }
                const std::string name = !m_config.mapRef.empty() && m_config.mapRef[0] == '@' ? m_config.mapRef.substr(1) : m_config.mapRef;
                m_lobby->sendMap(peer, m_matchId, m_mapFile, m_config.mapHash, name);
                m_startMs = nowMs;    //the download gets its own time
            } else {
                printf("netplay: peer %d refused the match: %s\n", peer, reason.c_str());
                abortStart(peer, peerName(peer) + " can't play this match: " + reason);
            }
            break;
        }

        case net::MsgType::Start: {
            const uint8_t matchId = r.u8();
            if (r.ok() && peer == 0 && !isHost() && m_configAccepted && matchId == m_matchId && m_lobby->phase() == NetLobby::Phase::Starting)
                beginMatch();
            break;
        }

        case net::MsgType::MatchEnd: {
            const uint8_t matchId = r.u8();
            const uint32_t frame = r.u32();
            if (!r.ok() || peer != 0 || isHost() || matchId != m_matchId || !inMatch())
                break;
            //(should it have come late, past that frame here: from the next one)
            m_endAtFrame = std::max(static_cast<int>(frame), m_session ? m_session->frame() : g_sim.tick);
            printf("netplay: the host ends match %d at frame %d\n", m_matchId, m_endAtFrame);
            break;
        }

        case net::MsgType::MatchAbort: {
            const uint8_t matchId = r.u8();
            const int culprit = r.u8();
            const std::string reason = r.str();
            if (!r.ok() || matchId != m_matchId)
                break;
            const std::string& text = reason;    //a whole sentence, e.g. "Player 3 timed out"
            if (inMatch() && m_session) {
                //In a running match: the sender can't go on and leaves it; we go on without it
                m_session->onPeerDisconnected(peer, nowMs, "left the match");
            } else if (m_lobby->phase() == NetLobby::Phase::Starting) {
                if (isHost())
                    abortStart(culprit, text);
                else
                    returnToLobby(text);
            }
            break;
        }

        case net::MsgType::Input:
        case net::MsgType::Checksum:
        case net::MsgType::PeerDrop:
            if (m_session)
                m_session->onMessage(peer, data, size, nowMs);
            break;

        case net::MsgType::PadState: {
            const uint8_t matchId = r.u8();
            const uint8_t mask = r.u8();
            if (r.ok() && peer >= 0 && peer < net::MAX_PEERS) {
                m_peerPads[static_cast<size_t>(peer)] = mask;
                m_peerPadsMatch[static_cast<size_t>(peer)] = matchId;
            }
            break;
        }

        case net::MsgType::Music: {
            const uint8_t matchId = r.u8();
            std::string song = r.str();
            if (r.ok() && peer == 0 && !isHost()) {
                m_hostSongMatch = matchId;
                m_hostSong = std::move(song);
            }
            break;
        }

        // ---- joining a match in progress
        case net::MsgType::LateJoin: {
            //(the host: a joiner asks to join the match being played; it gets the config, then the
            //match's confirmed ticks to catch up on)
            if (!isHost() || peer <= 0 || peer >= net::MAX_PEERS)
                break;
            uint8_t buffer[1024];
            net::ByteWriter w(buffer, sizeof(buffer));
            w.u8(static_cast<uint8_t>(net::MsgType::LateConfig));
            w.u8(m_matchId);
            const std::vector<uint8_t> bytes = m_config.serialize();
            const char* why = !inMatch() ? "the match is over" : m_series.active ? "a tournament, tour or world can't be joined while it's played"
                            : !replay::recordedTicks() ? "the host isn't recording the match" : bytes.size() > 900 ? "the match config is too big" : nullptr;
            if (why) {
                w.u16(0);
                w.str(why);
            } else {
                w.u16(static_cast<uint16_t>(bytes.size()));
                w.bytes(bytes.data(), bytes.size());
                m_lateJoiners[static_cast<size_t>(peer)] = LateJoiner();
            }
            m_lobby->sendGameMessage(peer, w.data(), w.size());
            printf("netplay: peer %d asks to join match %d: %s\n", peer, m_matchId, why ? why : "sending the config");
            break;
        }

        case net::MsgType::LateConfig: {
            const uint8_t matchId = r.u8();
            const uint16_t length = r.u16();
            if (!r.ok() || peer != 0 || isHost() || m_late != Late::Asked)
                break;
            if (length == 0) {
                const std::string why = r.str();
                m_late = Late::None;
                m_lobby->setStatus("Can't join the match now: " + why);
                break;
            }
            const uint8_t* bytes = r.bytes(length);
            if (!r.ok())
                break;
            m_lateConfigBytes.assign(bytes, bytes + length);
            std::string error;
            if (!m_config.deserialize(bytes, length))
                error = "the match config is malformed (another game version?)";
            else if (!checkMatchConfig(m_config, error))
                error = "can't play it: " + error + " (you can join from the next match)";
            for (const MatchSlot& slot : m_config.slots) {
                //(one that left the lobby is lost in the match: the CPU plays it, or someone who came back)
                if (error.empty() && slot.peer > 0 && slot.peer != localPeer() && !m_lobby->mesh().peerConnected(slot.peer) &&
                    m_lobby->peer(slot.peer).present)
                    error = "no connection to " + peerName(slot.peer);
            }
            m_matchId = matchId;
            m_desyncFrame = -1;
            m_endAtFrame = -1;
            uint8_t buffer[256];
            net::ByteWriter w(buffer, sizeof(buffer));
            w.u8(static_cast<uint8_t>(net::MsgType::LateAck));
            w.u8(matchId);
            w.u8(error.empty() ? 1 : 0);
            w.str(error);
            m_lobby->sendGameMessage(0, w.data(), w.size());
            if (!error.empty()) {
                m_late = Late::None;
                m_lobby->setStatus("Can't join the match: " + error);
                break;
            }
            m_late = Late::Accepted;
            m_lateTicks.clear();
            m_lateHostFrame = 0;
            m_lobby->setStatus("Catching up on the match...");
            break;
        }

        case net::MsgType::LateAck: {
            const uint8_t matchId = r.u8();
            const bool ok = r.u8() != 0;
            const std::string why = r.str();
            if (!r.ok() || !isHost() || peer <= 0 || peer >= net::MAX_PEERS || matchId != m_matchId || !inMatch())
                break;
            m_lateJoiners[static_cast<size_t>(peer)].streaming = ok;
            m_lateJoiners[static_cast<size_t>(peer)].sent = 0;
            if (!ok)
                printf("netplay: peer %d can't join match %d: %s\n", peer, m_matchId, why.c_str());
            break;
        }

        case net::MsgType::LateTicks: {
            const uint8_t matchId = r.u8();
            const int first = static_cast<int>(r.u32());
            const int count = r.u16();
            if (!r.ok() || peer != 0 || matchId != m_matchId || (m_late != Late::Accepted && m_late != Late::Watching && m_late != Late::Jumping))
                break;
            //(in order, reliable: anything else is old)
            if (first != static_cast<int>(m_lateTicks.size()))
                break;
            for (int k = 0; k < count && r.ok(); k++) {
                replay::TickRecord tick;
                for (uint8_t& b : tick.input.players)
                    b = r.u8();
                tick.cpuMask = r.u8();
                if (r.ok())
                    m_lateTicks.push_back(tick);
            }
            const int hostFrame = static_cast<int>(r.u32());
            if (r.ok())
                m_lateHostFrame = std::max(m_lateHostFrame, hostFrame);
            if (m_late == Late::Accepted && !m_lateTicks.empty())
                startLateMatch();
            break;
        }

        case net::MsgType::JumpIn: {
            const uint8_t matchId = r.u8();
            const int start = static_cast<int>(r.u32());
            const int rttMs = r.u16();
            if (r.ok() && isHost() && peer > 0 && peer < net::MAX_PEERS && matchId == m_matchId)
                hostJumpIn(peer, start, rttMs, nowMs);
            break;
        }

        case net::MsgType::JumpInReply: {
            const uint8_t matchId = r.u8();
            const int slot = r.i8();
            const int from = static_cast<int>(r.u32());
            const int start = static_cast<int>(r.u32());
            const int count = r.u8();
            std::array<SessionConfig::Handover, INPUT_MAX_PLAYERS> handovers {};
            for (int k = 0; k < count && r.ok(); k++) {
                const int s = r.u8();
                SessionConfig::Handover h;
                h.peer = r.i8();
                h.from = static_cast<int>(r.u32());
                h.start = static_cast<int>(r.u32());
                if (s < INPUT_MAX_PLAYERS)
                    handovers[static_cast<size_t>(s)] = h;
            }
            std::array<int, net::MAX_PEERS> drops {};
            drops.fill(-1);
            const int dropCount = r.u8();
            for (int k = 0; k < dropCount && r.ok(); k++) {
                const int p = r.u8();
                const int frame = static_cast<int>(r.u32());
                if (p < net::MAX_PEERS)
                    drops[static_cast<size_t>(p)] = frame;
            }
            if (!r.ok() || peer != 0 || matchId != m_matchId || m_late != Late::Jumping)
                break;
            if (slot == -2) {
                //(not caught up yet: more of the host's ticks, then ask again)
                m_late = Late::Watching;
                break;
            }
            if (slot < 0) {
                //(no CPU player to take over: watch it, play from the next match)
                m_late = Late::Watching;
                m_lateWantsPlay = false;
                m_dropNotice = "No free player: watching until the next match";
                m_dropNoticeMs = nowMs;
                break;
            }
            beginLateSession(slot, from, start, handovers, drops);
            break;
        }

        case net::MsgType::EditStart:
        case net::MsgType::EditData:
            if (m_editHandler)
                m_editHandler(peer, data, size);
            break;

        case net::MsgType::TheaterStart:
        case net::MsgType::TheaterChunk:
        case net::MsgType::TheaterState:
        case net::MsgType::TheaterStop:
            handleTheaterMessage(peer, data, size, nowMs);
            break;

        default:
            if (data[0] >= static_cast<uint8_t>(net::MsgType::SeriesBegin) && data[0] < net::SERIES_MSG_END)
                handleSeriesMessage(peer, data, size);
            break;
    }
}

} // namespace rollback
