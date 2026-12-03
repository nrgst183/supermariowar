// NetLobby (NetLobby.h): its messages, out (the lobby's state, configs, map files) and in

#include "NetLobby.h"

#include "NetLobbyInternal.h"

#include <algorithm>
#include <cstdio>

namespace rollback {

using net::ByteReader;
using net::ByteWriter;
using net::MsgType;

// ---- messages out

void NetLobby::sendPeerInfo()
{
    if (localPeer() < 0)
        return;
    const LobbyPeer& self = m_peers[static_cast<size_t>(localPeer())];
    ByteWriter w(m_buffer.data(), m_buffer.size());
    w.u8(static_cast<uint8_t>(MsgType::PeerInfo));
    w.str(self.name);
    //(the top bit: its players are bots, --net-bot)
    w.u8(static_cast<uint8_t>(m_options.localPlayers | (m_options.bots ? 0x80 : 0)));
    w.u8(self.ready ? 1 : 0);
    w.u8(m_round);
    w.u64(m_lackedMap);
    sendTo(0, w);
    m_peerInfoDirty = false;
}

void NetLobby::sendLobbyState()
{
    ByteWriter w(m_buffer.data(), m_buffer.size());
    w.u8(static_cast<uint8_t>(MsgType::LobbyState));
    w.u8(m_round);
    w.u8(static_cast<uint8_t>(m_inputDelay));
    w.u8(m_delayIsAuto ? 1 : 0);
    w.str(m_modeName);
    w.str(m_mapName);
    w.u8(memberMask());
    for (const LobbyPeer& p : m_peers) {
        if (!p.present)
            continue;
        w.str(p.name);
        w.u8(static_cast<uint8_t>(p.localPlayers));
        w.u8(p.ready ? 1 : 0);
    }
    for (const LobbySlot& s : m_slots) {
        w.u8(static_cast<uint8_t>(s.kind));
        w.i8(s.peer);
        w.u8(s.localIndex);
        w.u8(s.team);
        w.u8(s.color);
    }
    uint8_t lacking = 0;
    for (int p = 0; p < net::MAX_PEERS; p++)
        lacking |= static_cast<uint8_t>((peerLacksMap(p) ? 1u : 0u) << p);
    w.u8(lacking);
    sendToAll(w);

    ByteWriter extra(m_buffer.data(), m_buffer.size());
    extra.u8(static_cast<uint8_t>(MsgType::LobbyExtra));
    extra.i16(static_cast<int16_t>(m_modeId));
    extra.i16(static_cast<int16_t>(m_goal));
    extra.str(m_goalName);
    extra.u8(m_settingsEveryone ? 1 : 0);
    extra.str(m_mapRef);
    extra.u64(m_mapHash);
    extra.u8(m_phase == Phase::InMatch ? 1 : 0);    //(a match is being played: it can be joined)
    extra.u8(m_round);
    uint8_t voters = 0;
    for (int p = 0; p < net::MAX_PEERS; p++)
        voters += m_votes[static_cast<size_t>(p)] != VOTE_NONE;
    extra.u8(voters);
    for (int p = 0; p < net::MAX_PEERS; p++) {
        if (m_votes[static_cast<size_t>(p)] == VOTE_NONE)
            continue;
        extra.u8(static_cast<uint8_t>(p));
        extra.u8(m_votes[static_cast<size_t>(p)]);
    }
    //(after the votes: the CPU players' skins; older builds stop reading before them)
    extra.u8(static_cast<uint8_t>(m_cpuSkins.size()));
    for (const std::string& name : m_cpuSkins)
        extra.str(name);
    extra.u8(m_hostOnSettings ? 1 : 0);
    sendToAll(extra);

    //(the rules and options: the host's menus, for the others' settings screens)
    if (!m_menuSettings.empty() && m_menuSettings.size() < 60000) {
        std::vector<uint8_t> buffer(m_menuSettings.size() + 3);
        ByteWriter menus(buffer.data(), buffer.size());
        menus.u8(static_cast<uint8_t>(MsgType::MenuSettings));
        menus.u16(static_cast<uint16_t>(m_menuSettings.size()));
        menus.bytes(m_menuSettings.data(), m_menuSettings.size());
        sendToAll(menus);
    }
    m_dirty = false;
}

void NetLobby::sendConfig(uint8_t matchId, const std::vector<uint8_t>& config)
{
    std::vector<uint8_t> buffer(config.size() + 4);
    ByteWriter w(buffer.data(), buffer.size());
    w.u8(static_cast<uint8_t>(MsgType::Config));
    w.u8(matchId);
    w.u16(static_cast<uint16_t>(config.size()));
    w.bytes(config.data(), config.size());
    sendToAll(w);
}

void NetLobby::sendConfigAck(uint8_t matchId, uint8_t status, const std::string& reason)
{
    ByteWriter w(m_buffer.data(), m_buffer.size());
    w.u8(static_cast<uint8_t>(MsgType::ConfigAck));
    w.u8(matchId);
    w.u8(status);
    w.str(reason);
    sendTo(0, w);
}

void NetLobby::sendStart(uint8_t matchId)
{
    ByteWriter w(m_buffer.data(), m_buffer.size());
    w.u8(static_cast<uint8_t>(MsgType::Start));
    w.u8(matchId);
    sendToAll(w);
}

void NetLobby::sendMatchAbort(uint8_t matchId, int culprit, const std::string& reason)
{
    ByteWriter w(m_buffer.data(), m_buffer.size());
    w.u8(static_cast<uint8_t>(MsgType::MatchAbort));
    w.u8(matchId);
    w.u8(static_cast<uint8_t>(culprit));
    w.str(reason);
    sendToAll(w);
}

void NetLobby::sendMap(int peer, uint8_t matchId, std::shared_ptr<const std::vector<uint8_t>> file, uint64_t hash, const std::string& name)
{
    if (!isHost() || peer <= 0 || peer >= net::MAX_PEERS || !file || file->empty() || file->size() > MAP_MAX_BYTES)
        return;
    ByteWriter w(m_buffer.data(), m_buffer.size());
    w.u8(static_cast<uint8_t>(MsgType::MapBegin));
    w.u8(matchId);
    w.u32(static_cast<uint32_t>(file->size()));
    w.u64(hash);
    w.str(name);
    sendTo(peer, w);

    MapSend& send = m_mapSend[static_cast<size_t>(peer)];
    send.active = true;
    send.matchId = matchId;
    send.file = std::move(file);
    send.offset = 0;
    printf("netplay: sending the map %s (%zu bytes) to peer %d\n", name.c_str(), send.file->size(), peer);
    updateTransferInfo();
    m_transferInfo.mapName = name;
}

void NetLobby::cancelMapTransfers()
{
    for (MapSend& send : m_mapSend)
        send = MapSend();
    if (m_mapReceive.active) {
        m_mapReceive = MapReceive();
    }
    m_transferInfo = MapTransferInfo();
}

void NetLobby::sendMapChunks(uint32_t nowMs)
{
    const uint32_t slowdown = static_cast<uint32_t>(std::max(1, m_options.mapSlowdown));
    const uint32_t frames = (nowMs - m_lastChunkMs) / 16;
    if (frames < slowdown)
        return;
    m_lastChunkMs = nowMs;
    const int budget = slowdown > 1 ? 1 : MAP_CHUNKS_PER_FRAME * static_cast<int>(std::min<uint32_t>(frames, 4));

    bool any = false;
    for (int p = 1; p < net::MAX_PEERS; p++) {
        MapSend& send = m_mapSend[static_cast<size_t>(p)];
        if (!send.active)
            continue;
        any = true;
        uint8_t chunk[MAP_CHUNK_BYTES + 16];
        for (int i = 0; i < budget && send.offset < send.file->size(); i++) {
            const size_t len = std::min(MAP_CHUNK_BYTES, send.file->size() - send.offset);
            ByteWriter w(chunk, sizeof(chunk));
            w.u8(static_cast<uint8_t>(MsgType::MapChunk));
            w.u8(send.matchId);
            w.u32(send.offset);
            w.u16(static_cast<uint16_t>(len));
            w.bytes(send.file->data() + send.offset, len);
            sendTo(p, w);
            send.offset += static_cast<uint32_t>(len);
        }
        if (send.offset >= send.file->size())
            send.active = false;
    }
    if (any)
        updateTransferInfo();
}

void NetLobby::updateTransferInfo()
{
    if (isHost()) {
        uint32_t done = 0;
        uint32_t total = 0;
        bool active = false;
        for (const MapSend& send : m_mapSend) {
            if (!send.active)
                continue;
            active = true;
            done += send.offset;
            total += static_cast<uint32_t>(send.file->size());
        }
        m_transferInfo.active = active;
        m_transferInfo.sending = true;
        m_transferInfo.bytesDone = done;
        m_transferInfo.bytesTotal = total;
    } else {
        m_transferInfo.active = m_mapReceive.active;
        m_transferInfo.sending = false;
        m_transferInfo.bytesDone = static_cast<uint32_t>(m_mapReceive.bytes.size());
        m_transferInfo.bytesTotal = m_mapReceive.size;
    }
}

// ---- messages in

void NetLobby::onPeerInfo(int peer, ByteReader& r)
{
    const std::string name = cleanName(r.str());
    const int playersByte = r.u8();
    const bool bots = (playersByte & 0x80) != 0;
    int localPlayers = playersByte & 0x7F;
    const bool ready = r.u8() != 0;
    const uint8_t round = r.u8();
    LobbyPeer& p = m_peers[static_cast<size_t>(peer)];
    if (!r.ok() || !p.present)
        return;
    const uint64_t lacked = r.u64();    //(last: a build without it doesn't send it)
    p.lackedMap = r.ok() ? lacked : 0;
    m_readyFlag[static_cast<size_t>(peer)] = ready;
    m_readyRound[static_cast<size_t>(peer)] = round;

    //Only as many players as there are free slots
    int others = 0;
    for (int q = 0; q < net::MAX_PEERS; q++) {
        if (q != peer && m_peers[static_cast<size_t>(q)].present)
            others += m_peers[static_cast<size_t>(q)].localPlayers;
    }
    //(0: it watches)
    localPlayers = std::clamp(localPlayers, 0, std::max(0, std::min(MAX_LOCAL_PLAYERS, LOBBY_SLOTS - others)));

    p.name = name.empty() ? defaultName(peer) : name;
    p.localPlayers = localPlayers;
    p.bots = bots;
    p.ready = ready && round == m_round;
    rebuildSlots();
    markDirty();
}

void NetLobby::onSlotRequest(int peer, ByteReader& r)
{
    const int slot = r.u8();
    const int team = r.u8();
    const int color = r.u8();
    if (!r.ok() || slot >= LOBBY_SLOTS)
        return;
    const LobbySlot& s = m_slots[static_cast<size_t>(slot)];
    if (s.kind != SlotKind::Human || s.peer != peer)
        return;
    if (team != 0xff)
        setSlotTeam(slot, team);
    if (color != 0xff)
        setSlotColor(slot, color);
}

void NetLobby::onLobbyState(ByteReader& r)
{
    const uint8_t round = r.u8();
    const int delay = r.u8();
    const bool isAuto = r.u8() != 0;
    std::string mode = r.str();
    std::string map = r.str();
    const uint8_t mask = r.u8();

    std::array<LobbyPeer, net::MAX_PEERS> peers {};
    for (int p = 0; p < net::MAX_PEERS; p++) {
        if (!(mask & (1u << p)))
            continue;
        LobbyPeer& peer = peers[static_cast<size_t>(p)];
        peer.present = true;
        peer.name = r.str();
        peer.localPlayers = r.u8();
        peer.ready = r.u8() != 0;
    }
    std::array<LobbySlot, LOBBY_SLOTS> slots {};
    for (LobbySlot& s : slots) {
        s.kind = static_cast<SlotKind>(std::min<uint8_t>(r.u8(), 2));
        s.peer = r.i8();
        s.localIndex = r.u8();
        s.team = static_cast<uint8_t>(r.u8() & 3);
        s.color = static_cast<uint8_t>(r.u8() & 3);
    }
    if (!r.ok())
        return;
    const uint8_t lackingByte = r.u8();
    const uint8_t lacking = r.ok() ? lackingByte : 0;

    //A new joiner learns which round it is (at a match start, NetGame sets it)
    if (m_phase == Phase::Lobby && static_cast<int8_t>(round - m_round) > 0) {
        m_round = round;
        m_peerInfoDirty = true;
    }
    m_inputDelay = delay;
    m_delayIsAuto = isAuto;
    m_modeName = std::move(mode);
    m_mapName = std::move(map);
    for (int p = 0; p < net::MAX_PEERS; p++) {
        LobbyPeer& mine = m_peers[static_cast<size_t>(p)];
        LobbyPeer& theirs = peers[static_cast<size_t>(p)];
        if (theirs.present && !mine.present && p != localPeer() && m_gotLobbyState)
            addEvent(LobbyEvent::Type::PeerJoined, p, theirs.name);
        if (p == localPeer()) {
            //Our own name and ready flag are what we last sent
            theirs.name = mine.name;
            theirs.ready = mine.ready;
            theirs.present = true;
        }
        theirs.lacksMap = ((lacking >> p) & 1) != 0;
        theirs.pingMs = mine.pingMs;
        mine = std::move(theirs);
    }
    m_slots = slots;
    m_gotLobbyState = true;
}

bool NetLobby::onMapBegin(ByteReader& r, LobbyGameEvent& event)
{
    const uint8_t matchId = r.u8();
    const uint32_t size = r.u32();
    const uint64_t hash = r.u64();
    const std::string name = r.str();
    if (!r.ok())
        return false;
    if (size == 0 || size > MAP_MAX_BYTES) {
        event = LobbyGameEvent();
        event.type = LobbyGameEvent::Type::MapReceived;
        event.ok = false;
        event.text = "the map is too large (" + std::to_string(size) + " bytes, at most " + std::to_string(MAP_MAX_BYTES) + ")";
        return true;
    }
    m_mapReceive = MapReceive();
    m_mapReceive.active = true;
    m_mapReceive.matchId = matchId;
    m_mapReceive.size = size;
    m_mapReceive.hash = hash;
    m_mapReceive.name = name;
    m_mapReceive.bytes.reserve(size);
    m_transferInfo.mapName = name;
    m_status = "Downloading the map " + safeMapFileName(name);
    printf("netplay: downloading the map %s (%u bytes)\n", name.c_str(), size);
    updateTransferInfo();
    return false;
}

bool NetLobby::onMapChunk(ByteReader& r, LobbyGameEvent& event)
{
    const uint8_t matchId = r.u8();
    const uint32_t offset = r.u32();
    const uint16_t len = r.u16();
    const uint8_t* data = r.bytes(len);
    if (!r.ok() || !m_mapReceive.active || matchId != m_mapReceive.matchId)
        return false;

    MapReceive& rx = m_mapReceive;
    event = LobbyGameEvent();
    event.type = LobbyGameEvent::Type::MapReceived;
    if (offset != rx.bytes.size() || len == 0 || rx.bytes.size() + len > rx.size) {
        event.text = "the map transfer went wrong";
        rx = MapReceive();
        updateTransferInfo();
        return true;
    }
    rx.bytes.insert(rx.bytes.end(), data, data + len);
    updateTransferInfo();
    if (rx.bytes.size() < rx.size)
        return false;

    //Complete
    std::string error = "nowhere to save it";
    std::string path;
    if (net::fnv1a64(rx.bytes.data(), rx.bytes.size()) != rx.hash) {
        error = "the received map is damaged (wrong hash)";
    } else {
        for (const std::string& dir : m_options.downloadDirs) {
            if (saveDownloadedMap(dir, rx.name, rx.bytes, rx.hash, path, error))
                break;
            path.clear();
        }
    }
    event.ok = !path.empty();
    event.text = event.ok ? path : error;
    if (event.ok)
        printf("netplay: saved the map as %s\n", path.c_str());
    else
        printf("netplay: ERROR: map download: %s\n", error.c_str());
    m_status = event.ok ? "" : "Map download failed: " + error;
    rx = MapReceive();
    updateTransferInfo();
    return true;
}

bool NetLobby::handleMessage(int peer, Channel channel, const uint8_t* data, size_t size, LobbyGameEvent& event, uint32_t nowMs)
{
    if (size == 0)
        return false;
    ByteReader r(data + 1, size - 1);
    const auto type = static_cast<MsgType>(data[0]);
    const bool fromHost = peer == 0;

    switch (type) {
        case MsgType::Ping: {
            const uint32_t time = r.u32();
            if (!r.ok())
                break;
            uint8_t msg[5];
            ByteWriter w(msg, sizeof(msg));
            w.u8(static_cast<uint8_t>(MsgType::Pong));
            w.u32(time);
            sendTo(peer, w, Channel::Unreliable);
            break;
        }
        case MsgType::Pong: {
            const uint32_t time = r.u32();
            if (!r.ok() || static_cast<int32_t>(nowMs - time) < 0 || nowMs - time > 10000)
                break;
            RttEstimate& rtt = m_rtt[static_cast<size_t>(peer)];
            rtt.add(static_cast<float>(nowMs - time));
            m_peers[static_cast<size_t>(peer)].pingMs = static_cast<int>(rtt.rttMs + 0.5f);
            break;
        }
        case MsgType::RttReport: {
            if (!isHost())
                break;
            Report report;
            report.connectedMask = r.u8();
            const int n = r.u8();
            for (int i = 0; i < n; i++) {
                const int q = r.u8();
                RttEstimate e;
                e.rttMs = r.u16();
                e.jitterMs = r.u16();
                e.samples = r.u8();
                if (q < net::MAX_PEERS)
                    report.rtt[q] = e;
            }
            if (!r.ok())
                break;
            report.valid = true;
            report.receivedMs = nowMs;
            m_reports[static_cast<size_t>(peer)] = report;
            break;
        }
        case MsgType::PeerInfo:
            if (isHost())
                onPeerInfo(peer, r);
            break;
        case MsgType::SlotRequest:
            if (isHost() && m_phase == Phase::Lobby)
                onSlotRequest(peer, r);
            break;
        case MsgType::LobbyState:
            if (fromHost && !isHost())
                onLobbyState(r);
            break;
        case MsgType::PeerLeft: {
            if (!fromHost || isHost())
                break;
            const int gone = r.u8();
            const std::string reason = r.str();
            if (!r.ok() || gone <= 0 || gone >= net::MAX_PEERS || gone == localPeer())
                break;
            const std::string name = m_peers[static_cast<size_t>(gone)].name;
            m_mesh.dropPeer(gone);
            m_skins.dropPeer(gone);
            m_peers[static_cast<size_t>(gone)] = LobbyPeer();
            m_rtt[static_cast<size_t>(gone)] = RttEstimate();
            addEvent(LobbyEvent::Type::PeerLeft, gone, (name.empty() ? defaultName(gone) : name) + " " + reason);
            event = LobbyGameEvent();
            event.type = LobbyGameEvent::Type::PeerGone;
            event.peer = gone;
            event.text = reason;
            return true;
        }
        case MsgType::Bye: {
            const auto kind = static_cast<ByeKind>(r.u8());
            const std::string reason = r.str();
            if (kind == ByeKind::Leave || kind == ByeKind::HostLeave) {
                if (isHost()) {
                    removePeer(peer, "left", false);
                } else if (fromHost) {
                    //(everyone got it: no need to agree on who is still here, see HOST MIGRATION)
                    uint8_t here = 0;
                    for (int p = 1; p < net::MAX_PEERS; p++)
                        if (m_peers[static_cast<size_t>(p)].present && (p == localPeer() || m_mesh.peerConnected(p)))
                            here |= static_cast<uint8_t>(1u << p);
                    //(someone else must be here too: alone, there's no lobby to go on with)
                    m_successor = (here & ~(1u << localPeer())) != 0 ? pickSuccessor(here) : -1;
                    close(m_successor >= 0 ? "The host left: " + hostsNow(m_successor) : "The host left the lobby",
                        event, false, m_successor >= 0 ? CloseCause::HostLeft : CloseCause::Ended);
                    return true;
                }
                event = LobbyGameEvent();
                event.type = LobbyGameEvent::Type::PeerGone;
                event.peer = peer;
                event.text = "left";
                return true;
            }
            if (!fromHost || isHost())
                break;
            if (kind == ByeKind::Kick && reason == "was removed by the host")
                close("You were removed from the lobby (" + reason + ")", event, false, CloseCause::Kicked);
            else if (kind == ByeKind::Kick)
                close("You were dropped (" + reason + ")", event, false, CloseCause::Dropped);
            else
                close("The host closed the lobby", event, true, CloseCause::Ended);
            return true;
        }
        case MsgType::Vote: {
            const uint8_t round = r.u8();
            const uint8_t vote = r.u8();
            if (!r.ok() || !isHost() || peer <= 0 || peer >= net::MAX_PEERS || round != m_round || vote > VOTE_NEXT_MAP)
                break;
            m_votes[static_cast<size_t>(peer)] = vote;
            markDirty();
            break;
        }
        case MsgType::HostGone: {
            //(a joiner lost the host; maybe before we do)
            if (!isHost() && peer > 0 && peer < net::MAX_PEERS)
                m_hostGoneFrom |= static_cast<uint8_t>(1u << peer);
            break;
        }
        case MsgType::MapBegin:
            if (fromHost && !isHost())
                return onMapBegin(r, event);
            break;
        case MsgType::MapChunk:
            if (fromHost && !isHost())
                return onMapChunk(r, event);
            break;

        case MsgType::LobbyExtra:
            if (fromHost && !isHost()) {
                const int modeId = r.i16();
                const int goal = r.i16();
                std::string goalName = r.str();
                const bool everyone = r.u8() != 0;
                if (r.ok()) {
                    m_settingsEveryone = everyone;
                    m_modeId = modeId;
                    m_goal = goal;
                    m_goalName = std::move(goalName);
                    std::string mapRef = r.str();
                    const uint64_t mapHash = r.u64();
                    if (r.ok()) {
                        m_mapRef = std::move(mapRef);
                        m_mapHash = mapHash;
                    }
                    const uint8_t playing = r.u8();
                    m_matchBeingPlayed = r.ok() && playing != 0;
                    //(the votes, ours as the host knows it: our own counts until it arrived there)
                    const uint8_t round = r.u8();
                    const int voters = r.u8();
                    std::array<uint8_t, net::MAX_PEERS> votes {};
                    for (int k = 0; k < voters && r.ok(); k++) {
                        const int p = r.u8();
                        const uint8_t v = r.u8();
                        if (p < net::MAX_PEERS)
                            votes[static_cast<size_t>(p)] = v;
                    }
                    if (r.ok() && round == m_round) {
                        const uint8_t mine = localPeer() >= 0 ? m_votes[static_cast<size_t>(localPeer())] : static_cast<uint8_t>(VOTE_NONE);
                        m_votes = votes;
                        if (localPeer() >= 0)
                            m_votes[static_cast<size_t>(localPeer())] = mine;
                    }
                    //(the CPU players' skins: an older host's message ends before them)
                    if (r.ok()) {
                        const int skins = r.u8();
                        std::array<std::string, net::MAX_PEERS> names {};
                        for (int k = 0; k < skins && r.ok(); k++) {
                            std::string name = r.str();
                            if (k < net::MAX_PEERS)
                                names[static_cast<size_t>(k)] = std::move(name);
                        }
                        if (r.ok()) {
                            m_cpuSkins = std::move(names);
                            m_cpuSkinsKnown = true;
                        }
                        //(then: whether the host is on its settings screens)
                        const uint8_t onSettings = r.u8();
                        if (r.ok())
                            m_hostOnSettings = onSettings != 0;
                    }
                }
            }
            break;

        case MsgType::MenuSettings:
            if (fromHost && !isHost()) {
                const size_t n = r.u16();
                if (r.ok() && r.remaining() >= n) {
                    std::vector<uint8_t> bytes(data + (size - r.remaining()), data + (size - r.remaining()) + n);
                    if (bytes != m_menuSettings) {
                        m_menuSettings = std::move(bytes);
                        m_menuSettingsRevision++;
                    }
                }
            }
            break;

        case MsgType::SettingsRequest: {
            const uint8_t what = r.u8();
            const int number = r.i16();
            const std::string text = r.str();
            if (!r.ok() || !isHost() || !m_settingsEveryone || m_phase != Phase::Lobby || peer < 0 || peer >= net::MAX_PEERS || !m_peers[static_cast<size_t>(peer)].present)
                break;
            if (what < SETTING_MODE || what > SETTING_MAP)
                break;
            event = LobbyGameEvent();
            event.type = LobbyGameEvent::Type::SettingsRequest;
            event.peer = peer;
            event.size = what;
            event.value = number;
            event.text = text.substr(0, 120);
            return true;
        }

        case MsgType::SkinInfo:
        case MsgType::SkinRequest:
        case MsgType::SkinBegin:
        case MsgType::SkinChunk:
            //Cosmetic and best effort, in the lobby and during matches
            m_skins.handle(peer, type, r);
            break;

        case MsgType::Config:
        case MsgType::ConfigAck:
        case MsgType::Start:
        case MsgType::MatchAbort:
        case MsgType::MatchEnd:
        case MsgType::Input:
        case MsgType::Checksum:
        case MsgType::PeerDrop:
            event = LobbyGameEvent();
            event.type = LobbyGameEvent::Type::Message;
            event.peer = peer;
            event.data = data;
            event.size = size;
            (void)channel;
            return true;

        default:
            //The multi-match modes (NetSeries.h): NetGame's
            if (data[0] >= static_cast<uint8_t>(MsgType::SeriesBegin) && data[0] < net::SERIES_MSG_END) {
                event = LobbyGameEvent();
                event.type = LobbyGameEvent::Type::Message;
                event.peer = peer;
                event.data = data;
                event.size = size;
                return true;
            }
            break;
    }
    return false;
}

bool NetLobby::handleMesh(const NetMesh::Event& me, LobbyGameEvent& event, uint32_t nowMs)
{
    using Type = NetMesh::Event::Type;
    switch (me.type) {
        case Type::Joined: {
            m_phase = Phase::Lobby;
            addMember(localPeer());
            m_peers[static_cast<size_t>(localPeer())].localPlayers = m_options.localPlayers;
            m_status.clear();
            sendPeerInfo();
            m_lastReportMs = nowMs - REPORT_INTERVAL_MS / 2;
            addEvent(LobbyEvent::Type::Joined, localPeer(), "");
            return false;
        }
        case Type::PeerJoined:
            addMember(me.peer);
            rebuildSlots();
            markDirty();
            addEvent(LobbyEvent::Type::PeerJoined, me.peer, m_peers[static_cast<size_t>(me.peer)].name);
            return false;

        case Type::PeerLost:
            if (!isHost() && me.peer == 0) {
                if (m_phase == Phase::Joining) {
                    close("Lost the connection to the host", event, false, CloseCause::CouldNotJoin);
                    return true;
                }
                onHostGone(nowMs);
                //(a running match goes on without it at once; the lobby moves on once the others agree)
                event = LobbyGameEvent();
                event.type = LobbyGameEvent::Type::PeerGone;
                event.peer = 0;
                event.text = "lost the connection";
                return true;
            }
            m_rtt[static_cast<size_t>(me.peer)] = RttEstimate();
            m_peers[static_cast<size_t>(me.peer)].pingMs = -1;
            m_skins.dropPeer(me.peer);
            if (isHost()) {
                if (!m_peers[static_cast<size_t>(me.peer)].present)
                    return false;
                removePeer(me.peer, "lost the connection", false);
            }
            event = LobbyGameEvent();
            event.type = LobbyGameEvent::Type::PeerGone;
            event.peer = me.peer;
            event.text = "lost the connection";
            return true;

        case Type::Message:
            return handleMessage(me.peer, me.channel, me.data, me.size, event, nowMs);

        default:
            return false;
    }
}

// The lobby is closed, a match may still run: its messages, and the peers that leave it
bool NetLobby::pollClosed(const NetMesh::Event& me, LobbyGameEvent& event)
{
    if (me.type == NetMesh::Event::Type::PeerLost) {
        event = LobbyGameEvent();
        event.type = LobbyGameEvent::Type::PeerGone;
        event.peer = me.peer;
        event.text = "lost the connection";
        return true;
    }
    if (me.type != NetMesh::Event::Type::Message || me.size == 0)
        return false;
    const auto type = static_cast<MsgType>(me.data[0]);
    if (type == MsgType::Bye) {
        ByteReader r(me.data + 1, me.size - 1);
        if (static_cast<ByeKind>(r.u8()) != ByeKind::Leave || !r.ok())
            return false;
        event = LobbyGameEvent();
        event.type = LobbyGameEvent::Type::PeerGone;
        event.peer = me.peer;
        event.text = "left";
        return true;
    }
    if (type != MsgType::Input && type != MsgType::Checksum && type != MsgType::PeerDrop && type != MsgType::MatchAbort)
        return false;
    event = LobbyGameEvent();
    event.type = LobbyGameEvent::Type::Message;
    event.peer = me.peer;
    event.data = me.data;
    event.size = me.size;
    return true;
}

bool NetLobby::poll(LobbyGameEvent& event, uint32_t nowMs)
{
    NetMesh::Event me;
    if (m_phase == Phase::Closed) {
        //Keep the transport serviced (what is queued still goes out). A match
        //that goes on (the host let it finish, or is gone) still gets its
        //messages, and hears of the peers that leave it.
        while (m_mesh.poll(me, nowMs)) {
            if (pollClosed(me, event))
                return true;
        }
        return false;
    }
    while (m_mesh.poll(me, nowMs)) {
        if (handleMesh(me, event, nowMs))
            return true;
        if (m_phase == Phase::Closed)
            return false;
    }
    if (m_hostGoneMs != 0)
        return updateHostGone(event, nowMs);
    if (m_mesh.state() == NetMesh::State::Failed) {
        const bool joining = m_phase == Phase::Joining;
        close(m_mesh.error().empty() ? "Lost the connection" : (joining ? "Could not join: " : "") + m_mesh.error(), event, false,
            joining ? CloseCause::CouldNotJoin : CloseCause::HostLost);
        return true;
    }
    return false;
}

} // namespace rollback
