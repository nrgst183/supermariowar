#include "NetLobby.h"

#include "NetLobbyInternal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace rollback {

using net::ByteReader;
using net::ByteWriter;
using net::MsgType;

int autoInputDelay(float rttMs, float jitterMs)
{
    const float lateMs = std::max(0.0f, rttMs) * 0.5f + std::max(0.0f, jitterMs);
    const int frames = static_cast<int>(std::ceil(lateMs / TICK_MS - 0.001f));
    return std::clamp(frames - ROLLBACK_FRAMES, MIN_DELAY, MAX_DELAY);
}

void RttEstimate::add(float sampleMs)
{
    m_window[m_next] = std::max(0.0f, sampleMs);
    m_next = (m_next + 1) % WINDOW;
    samples = std::min(samples + 1, 255);

    const int n = std::min(samples, WINDOW);
    float sorted[WINDOW];
    std::copy(m_window, m_window + n, sorted);
    std::sort(sorted, sorted + n);
    const int kept = n - n / 4;
    float sum = 0;
    for (int i = 0; i < kept; i++)
        sum += sorted[i];
    rttMs = sum / static_cast<float>(kept);
    float deviation = 0;
    for (int i = 0; i < kept; i++)
        deviation += std::fabs(sorted[i] - rttMs);
    jitterMs = deviation / static_cast<float>(kept);
}

NetLobby::NetLobby(IMeshTransport& transport, const Options& options, uint32_t nowMs)
    : m_mesh(transport, options.mesh, nowMs)
    , m_options(options)
    , m_skins(SkinExchange::Options {options.skinSearchDirs, options.skinDownloadDirs},
          [this](int peer, const uint8_t* data, size_t size) { m_mesh.send(peer, Channel::Reliable, data, size); }, -1)
    , m_lastPingMs(nowMs)
    , m_lastReportMs(nowMs)
    , m_lastChunkMs(nowMs)
{
    //(the host may have none: CPUs only, a game on this machine; one who joins plays)
    //(none: the host's, a game of CPUs on its machine; a joiner's, it watches the matches)
    m_options.localPlayers = std::clamp(m_options.localPlayers, 0, MAX_LOCAL_PLAYERS);
    m_options.name = cleanName(m_options.name);
    if (m_mesh.isHost()) {
        m_phase = Phase::Lobby;
        addMember(0);
        m_peers[0].localPlayers = m_options.localPlayers;
        m_peers[0].ready = true;
        rebuildSlots();
        updateInputDelay();
    } else if (m_mesh.state() == NetMesh::State::Failed) {
        m_phase = Phase::Closed;
        m_status = m_mesh.error();
        addEvent(LobbyEvent::Type::Closed, -1, m_status);
    } else {
        m_status = "Joining " + options.mesh.joinHost + ":" + std::to_string(options.mesh.joinPort) + "...";
    }
}

std::string NetLobby::defaultName(int peer) const
{
    return "Player " + std::to_string(peer + 1);
}

int NetLobby::memberCount() const
{
    int count = 0;
    for (const LobbyPeer& p : m_peers)
        count += p.present;
    return count;
}

uint8_t NetLobby::memberMask() const
{
    uint8_t mask = 0;
    for (int p = 0; p < net::MAX_PEERS; p++) {
        if (m_peers[static_cast<size_t>(p)].present)
            mask |= static_cast<uint8_t>(1u << p);
    }
    return mask;
}

void NetLobby::addEvent(LobbyEvent::Type type, int peer, const std::string& text)
{
    if (m_eventCount == m_events.size()) {
        m_eventHead = (m_eventHead + 1) % m_events.size();
        m_eventCount--;
    }
    LobbyEvent& e = m_events[(m_eventHead + m_eventCount) % m_events.size()];
    e.type = type;
    e.peer = peer;
    e.text = text;
    m_eventCount++;
}

bool NetLobby::pollEvent(LobbyEvent& event)
{
    if (m_eventCount == 0)
        return false;
    event = m_events[m_eventHead];
    m_eventHead = (m_eventHead + 1) % m_events.size();
    m_eventCount--;
    return true;
}

void NetLobby::setStatus(const std::string& text)
{
    m_status = text;
}

void NetLobby::sendTo(int peer, const ByteWriter& w, Channel channel)
{
    m_mesh.send(peer, channel, w.data(), w.size());
}

void NetLobby::sendToAll(const ByteWriter& w, Channel channel)
{
    m_mesh.sendToAll(channel, w.data(), w.size());
}

// ---- members and slots

void NetLobby::addMember(int peer)
{
    LobbyPeer& p = m_peers[static_cast<size_t>(peer)];
    p = LobbyPeer();
    p.present = true;
    p.name = peer == localPeer() && !m_options.name.empty() ? m_options.name : defaultName(peer);
    p.localPlayers = 1;
    m_rtt[static_cast<size_t>(peer)] = RttEstimate();
    m_reports[static_cast<size_t>(peer)] = Report();
    m_readyFlag[static_cast<size_t>(peer)] = false;

    //A team (and the same color) that nobody has yet
    for (int i = 0; i < MAX_LOCAL_PLAYERS; i++) {
        bool used[4] = {};
        for (const LobbySlot& s : m_slots) {
            if (s.kind != SlotKind::Empty)
                used[s.team & 3] = true;
        }
        if (i > 0)
            used[m_human[static_cast<size_t>(peer)].team[0] & 3] = true;
        int team = 0;
        while (team < 3 && used[team])
            team++;
        m_human[static_cast<size_t>(peer)].team[i] = static_cast<uint8_t>(team);
        m_human[static_cast<size_t>(peer)].color[i] = static_cast<uint8_t>(team);
    }
}

void NetLobby::rebuildSlots()
{
    //(the default layout: each player in the team, and color, of its place, left to right. Kept so as
    //players come and go: the humans first in the order they joined, the CPUs moved over to the right.
    //A layout someone has changed (teams set up) is left as it is)
    const bool byPlace = isHost() && !m_layoutSet;
    m_slots = {};
    int s = 0;
    for (int p = 0; p < net::MAX_PEERS; p++) {
        const LobbyPeer& peer = m_peers[static_cast<size_t>(p)];
        if (!peer.present)
            continue;
        for (int i = 0; i < peer.localPlayers && s < LOBBY_SLOTS; i++) {
            LobbySlot& slot = m_slots[static_cast<size_t>(s++)];
            slot.kind = SlotKind::Human;
            slot.peer = static_cast<int8_t>(p);
            slot.localIndex = static_cast<uint8_t>(i);
            slot.bot = peer.bots;
            slot.team = m_human[static_cast<size_t>(p)].team[i];
            slot.color = m_human[static_cast<size_t>(p)].color[i];
        }
    }
    m_cpuCount = std::clamp(m_cpuCount, 0, LOBBY_SLOTS - s);
    for (int c = 0; c < m_cpuCount; c++) {
        LobbySlot& slot = m_slots[static_cast<size_t>(s++)];
        slot.kind = SlotKind::Cpu;
        slot.team = m_cpuTeam[c];
        slot.color = m_cpuColor[c];
    }
    if (!byPlace)
        return;
    for (int k = 0; k < LOBBY_SLOTS; k++) {
        LobbySlot& slot = m_slots[static_cast<size_t>(k)];
        const uint8_t place = static_cast<uint8_t>(k);
        if (slot.kind == SlotKind::Human) {
            m_human[static_cast<size_t>(slot.peer)].team[slot.localIndex] = place;
            m_human[static_cast<size_t>(slot.peer)].color[slot.localIndex] = place;
        } else if (slot.kind == SlotKind::Cpu) {
            m_cpuTeam[static_cast<size_t>(k - (s - m_cpuCount))] = place;
            m_cpuColor[static_cast<size_t>(k - (s - m_cpuCount))] = place;
        }
        if (slot.kind != SlotKind::Empty) {
            slot.team = place;
            slot.color = place;
        }
    }
}

void NetLobby::removePeer(int peer, const std::string& reason, bool tellIt)
{
    if (!isHost() || peer <= 0 || peer >= net::MAX_PEERS)
        return;
    LobbyPeer& p = m_peers[static_cast<size_t>(peer)];
    const bool wasMember = p.present;
    const std::string name = p.name.empty() ? defaultName(peer) : p.name;

    if (tellIt) {
        ByteWriter w(m_buffer.data(), m_buffer.size());
        w.u8(static_cast<uint8_t>(MsgType::Bye));
        w.u8(static_cast<uint8_t>(ByeKind::Kick));
        w.str(reason);
        sendTo(peer, w);
    }
    m_mesh.dropPeer(peer);
    m_skins.dropPeer(peer);
    p = LobbyPeer();
    m_rtt[static_cast<size_t>(peer)] = RttEstimate();
    m_reports[static_cast<size_t>(peer)] = Report();
    m_mapSend[static_cast<size_t>(peer)] = MapSend();
    if (!wasMember)
        return;

    printf("netplay: peer %d (%s) left the lobby: %s\n", peer, name.c_str(), reason.c_str());
    rebuildSlots();
    ByteWriter w(m_buffer.data(), m_buffer.size());
    w.u8(static_cast<uint8_t>(MsgType::PeerLeft));
    w.u8(static_cast<uint8_t>(peer));
    w.str(reason);
    sendToAll(w);
    addEvent(LobbyEvent::Type::PeerLeft, peer, name + " " + reason);
    markDirty();
}

void NetLobby::clearReady()
{
    //The host doesn't clear the others' flags: a ready flag counts for the
    //round it was given in (setRound), so a peer that finished its match
    //earlier and is ready again isn't cleared by mistake
    if (!isHost() && localPeer() >= 0) {
        m_peers[static_cast<size_t>(localPeer())].ready = false;
        m_peerInfoDirty = true;
    }
}

void NetLobby::setVote(uint8_t vote)
{
    if (localPeer() < 0 || vote > VOTE_NEXT_MAP || m_phase != Phase::Lobby)
        return;
    m_votes[static_cast<size_t>(localPeer())] = vote;
    m_voteRound = m_round;
    if (isHost()) {
        markDirty();
        return;
    }
    if (vote != VOTE_NONE)
        setReady(true);
    ByteWriter w(m_buffer.data(), m_buffer.size());
    w.u8(static_cast<uint8_t>(MsgType::Vote));
    w.u8(m_round);
    w.u8(vote);
    sendTo(0, w);
}

void NetLobby::voteCount(int& rematch, int& nextMap, int& waiting) const
{
    rematch = nextMap = waiting = 0;
    for (int p = 0; p < net::MAX_PEERS; p++) {
        if (!m_peers[static_cast<size_t>(p)].present)
            continue;
        const uint8_t v = m_votes[static_cast<size_t>(p)];
        rematch += v == VOTE_REMATCH;
        nextMap += v == VOTE_NEXT_MAP;
        waiting += v == VOTE_NONE;
    }
}

void NetLobby::setRound(uint8_t round)
{
    if (round == m_round)
        return;
    m_round = round;
    //(a new match: the votes were for this one)
    m_votes.fill(VOTE_NONE);
    m_voteRound = round;
    if (isHost()) {
        for (int p = 1; p < net::MAX_PEERS; p++)
            m_peers[static_cast<size_t>(p)].ready = m_readyFlag[static_cast<size_t>(p)] && m_readyRound[static_cast<size_t>(p)] == m_round;
        markDirty();
    } else {
        m_peerInfoDirty = true;
    }
}

// ---- actions

void NetLobby::setName(const std::string& name)
{
    const std::string clean = cleanName(name);
    m_options.name = clean;
    if (localPeer() < 0)
        return;
    m_peers[static_cast<size_t>(localPeer())].name = clean.empty() ? defaultName(localPeer()) : clean;
    if (isHost())
        markDirty();
    else
        m_peerInfoDirty = true;
}

void NetLobby::setLocalPlayers(int count)
{
    //(the host may have none: CPUs only, a game on this machine; one who joins plays)
    m_options.localPlayers = std::clamp(count, 0, MAX_LOCAL_PLAYERS);
    if (localPeer() < 0)
        return;
    LobbyPeer& self = m_peers[static_cast<size_t>(localPeer())];
    self.localPlayers = m_options.localPlayers;
    if (isHost()) {
        rebuildSlots();
        markDirty();
    } else {
        m_peerInfoDirty = true;
    }
}

void NetLobby::setReady(bool ready)
{
    if (isHost() || localPeer() < 0)
        return;
    LobbyPeer& self = m_peers[static_cast<size_t>(localPeer())];
    if (self.ready != ready) {
        self.ready = ready;
        m_peerInfoDirty = true;
    }
}

void NetLobby::setSlotTeam(int slot, int team)
{
    if (slot < 0 || slot >= LOBBY_SLOTS || team < 0 || team > 3)
        return;
    const LobbySlot& s = m_slots[static_cast<size_t>(slot)];
    if (s.kind == SlotKind::Empty)
        return;
    //A team has at most three players
    int members = 0;
    for (int k = 0; k < LOBBY_SLOTS; k++)
        members += k != slot && m_slots[static_cast<size_t>(k)].kind != SlotKind::Empty && m_slots[static_cast<size_t>(k)].team == team;
    if (members >= 3)
        return;

    if (!isHost()) {
        if (s.kind != SlotKind::Human || s.peer != localPeer())
            return;
        ByteWriter w(m_buffer.data(), m_buffer.size());
        w.u8(static_cast<uint8_t>(MsgType::SlotRequest));
        w.u8(static_cast<uint8_t>(slot));
        w.u8(static_cast<uint8_t>(team));
        w.u8(0xff);
        sendTo(0, w);
        m_slots[static_cast<size_t>(slot)].team = static_cast<uint8_t>(team);    //shown until the host's answer
        return;
    }
    if (team != slot)
        m_layoutSet = true;    //(teams set up: the places don't decide them any more)
    if (s.kind == SlotKind::Human) {
        m_human[static_cast<size_t>(s.peer)].team[s.localIndex] = static_cast<uint8_t>(team);
    } else {
        int humans = 0;
        for (const LobbySlot& k : m_slots)
            humans += k.kind == SlotKind::Human;
        m_cpuTeam[slot - humans] = static_cast<uint8_t>(team);
    }
    rebuildSlots();
    markDirty();
}

void NetLobby::setSlotColor(int slot, int color)
{
    if (slot < 0 || slot >= LOBBY_SLOTS || color < 0 || color > 3)
        return;
    const LobbySlot& s = m_slots[static_cast<size_t>(slot)];
    if (s.kind == SlotKind::Empty)
        return;
    if (!isHost()) {
        if (s.kind != SlotKind::Human || s.peer != localPeer())
            return;
        ByteWriter w(m_buffer.data(), m_buffer.size());
        w.u8(static_cast<uint8_t>(MsgType::SlotRequest));
        w.u8(static_cast<uint8_t>(slot));
        w.u8(0xff);
        w.u8(static_cast<uint8_t>(color));
        sendTo(0, w);
        m_slots[static_cast<size_t>(slot)].color = static_cast<uint8_t>(color);
        return;
    }
    if (color != slot)
        m_layoutSet = true;
    if (s.kind == SlotKind::Human) {
        m_human[static_cast<size_t>(s.peer)].color[s.localIndex] = static_cast<uint8_t>(color);
    } else {
        int humans = 0;
        for (const LobbySlot& k : m_slots)
            humans += k.kind == SlotKind::Human;
        m_cpuColor[slot - humans] = static_cast<uint8_t>(color);
    }
    rebuildSlots();
    markDirty();
}

void NetLobby::addCpu()
{
    if (!isHost())
        return;
    int used = 0;
    bool teams[4] = {};
    for (const LobbySlot& s : m_slots) {
        if (s.kind != SlotKind::Empty) {
            used++;
            teams[s.team & 3] = true;
        }
    }
    if (used >= LOBBY_SLOTS)
        return;
    int team = 0;
    while (team < 3 && teams[team])
        team++;
    m_cpuTeam[m_cpuCount] = static_cast<uint8_t>(team);
    m_cpuColor[m_cpuCount] = static_cast<uint8_t>(team);
    m_cpuCount++;
    rebuildSlots();
    markDirty();
}

void NetLobby::removeCpu(int slot)
{
    if (!isHost() || slot < 0 || slot >= LOBBY_SLOTS || m_slots[static_cast<size_t>(slot)].kind != SlotKind::Cpu)
        return;
    int humans = 0;
    for (const LobbySlot& k : m_slots)
        humans += k.kind == SlotKind::Human;
    for (int c = slot - humans; c + 1 < m_cpuCount; c++) {
        m_cpuTeam[c] = m_cpuTeam[c + 1];
        m_cpuColor[c] = m_cpuColor[c + 1];
    }
    m_cpuCount--;
    rebuildSlots();
    markDirty();
}

void NetLobby::setCpuCount(int count)
{
    if (!isHost())
        return;
    count = std::clamp(count, 0, LOBBY_SLOTS);
    while (m_cpuCount > count) {
        int last = -1;
        for (int s = 0; s < LOBBY_SLOTS; s++) {
            if (m_slots[static_cast<size_t>(s)].kind == SlotKind::Cpu)
                last = s;
        }
        if (last < 0)
            break;
        removeCpu(last);
    }
    for (int guard = 0; m_cpuCount < count && guard < LOBBY_SLOTS; guard++) {
        const int before = m_cpuCount;
        addCpu();
        if (m_cpuCount == before)
            break;
    }
}

void NetLobby::kick(int peer)
{
    if (!isHost() || peer <= 0 || peer >= net::MAX_PEERS || m_phase == Phase::InMatch)
        return;
    removePeer(peer, "was removed by the host", true);
}

void NetLobby::setInputDelay(int delay)
{
    if (!isHost())
        return;
    m_delayOverride = delay < 0 ? -1 : std::clamp(delay, 0, 8);
    updateInputDelay();
    markDirty();
}

void NetLobby::setSettingsEveryone(bool everyone)
{
    if (!isHost() || everyone == m_settingsEveryone)
        return;
    m_settingsEveryone = everyone;
    markDirty();
}

void NetLobby::requestSetting(uint8_t what, int value, const std::string& text)
{
    if (isHost() || localPeer() < 0 || !m_settingsEveryone || m_phase != Phase::Lobby)
        return;
    ByteWriter w(m_buffer.data(), m_buffer.size());
    w.u8(static_cast<uint8_t>(MsgType::SettingsRequest));
    w.u8(what);
    w.i16(static_cast<int16_t>(value));
    w.str(text);
    sendTo(0, w);
}

void NetLobby::setMatchInfo(const std::string& mode, const std::string& map)
{
    if (mode != m_modeName || map != m_mapName) {
        m_modeName = mode;
        m_mapName = map;
        markDirty();
    }
}

void NetLobby::setMapCheck(const std::string& ref, uint64_t hash)
{
    if (ref != m_mapRef || hash != m_mapHash) {
        m_mapRef = ref;
        m_mapHash = hash;
        markDirty();    //(the peers' lacking it is about this map now: LOBBY_STATE says)
    }
}

void NetLobby::setLackedMap(uint64_t hash)
{
    if (hash == m_lackedMap)
        return;
    m_lackedMap = hash;
    m_peerInfoDirty = true;
}

bool NetLobby::peerLacksMap(int peer) const
{
    if (peer < 0 || peer >= net::MAX_PEERS || !m_peers[static_cast<size_t>(peer)].present)
        return false;
    if (peer == localPeer())
        return m_lackedMap != 0 && m_lackedMap == m_mapHash;
    //(the host: what it said it lacks is still the lobby's map; the others: what the host says)
    const LobbyPeer& p = m_peers[static_cast<size_t>(peer)];
    return isHost() ? p.lackedMap != 0 && p.lackedMap == m_mapHash : p.lacksMap;
}

void NetLobby::setMatchDetail(int modeId, int goal, const std::string& goalName)
{
    if (modeId != m_modeId || goal != m_goal || goalName != m_goalName) {
        m_modeId = modeId;
        m_goal = goal;
        m_goalName = goalName;
        markDirty();
    }
}

void NetLobby::setCpuSkins(const std::array<std::string, net::MAX_PEERS>& names)
{
    if (names != m_cpuSkins) {
        m_cpuSkins = names;
        markDirty();
    }
}

void NetLobby::setMenuSettings(const std::vector<uint8_t>& bytes)
{
    if (bytes != m_menuSettings) {
        m_menuSettings = bytes;
        m_menuSettingsRevision++;
        markDirty();
    }
}

const std::string& NetLobby::cpuSkinName(int slot) const
{
    static const std::string none;
    return slot >= 0 && slot < net::MAX_PEERS ? m_cpuSkins[static_cast<size_t>(slot)] : none;
}

void NetLobby::setPhase(Phase phase)
{
    if (m_phase == Phase::Closed || phase == m_phase)
        return;
    m_phase = phase;
    if (isHost())
        markDirty();    //(the joiners see whether a match is being played)
    //(a match being played: they join it, NetGame's joining a match in progress; not while one starts)
    if (isHost())
        m_mesh.setRefuseJoins((phase == Phase::Lobby || phase == Phase::InMatch) && !m_seriesLocked ? "" : "a match is in progress, try again in a moment");
    if (phase != Phase::Starting)
        cancelMapTransfers();
}

void NetLobby::setSeriesLocked(bool locked)
{
    m_seriesLocked = locked;
    if (isHost() && m_phase != Phase::Closed)
        m_mesh.setRefuseJoins((m_phase == Phase::Lobby || m_phase == Phase::InMatch) && !locked ? "" : "a match is in progress, try again in a moment");
}

void NetLobby::sendGameMessage(int peer, const uint8_t* data, size_t size)
{
    if (peer < 0)
        m_mesh.sendToAll(Channel::Reliable, data, size);
    else
        m_mesh.send(peer, Channel::Reliable, data, size);
}

void NetLobby::leave(const std::string& reason, bool abortMatch, bool endForEveryone)
{
    if (m_phase == Phase::Closed)
        return;
    ByteWriter w(m_buffer.data(), m_buffer.size());
    w.u8(static_cast<uint8_t>(MsgType::Bye));
    //(the host: the others go on without it, unless it ends the lobby: HOST MIGRATION)
    (void)abortMatch;
    w.u8(static_cast<uint8_t>(isHost() ? (endForEveryone ? ByeKind::Close : ByeKind::HostLeave) : ByeKind::Leave));
    w.str(reason);
    sendToAll(w);
    for (int p = 0; p < net::MAX_PEERS; p++)
        m_mesh.dropPeer(p);
    printf("netplay: leaving the lobby (%s)\n", reason.c_str());
    m_phase = Phase::Closed;
    m_closeCause = CloseCause::Left;
    m_status = isHost() ? "You closed the lobby" : "You left the lobby";
    cancelMapTransfers();
    addEvent(LobbyEvent::Type::Closed, -1, m_status);
}

void NetLobby::close(const std::string& reason, LobbyGameEvent& event, bool finishMatch, CloseCause cause)
{
    printf("netplay: the lobby closed: %s\n", reason.c_str());
    m_phase = Phase::Closed;
    m_closeCause = cause;
    m_hostGoneMs = 0;
    m_status = reason;
    cancelMapTransfers();
    addEvent(LobbyEvent::Type::Closed, -1, reason);
    event = LobbyGameEvent();
    event.type = LobbyGameEvent::Type::Closed;
    event.text = reason;
    event.ok = finishMatch;
}

// ---- checks

bool NetLobby::everyoneReady(std::string& why) const
{
    if (!isHost()) {
        why = "only the host starts matches";
        return false;
    }
    if (m_phase != Phase::Lobby) {
        why = "a match is already starting";
        return false;
    }
    if (m_mesh.joiningPeer() >= 0) {
        why = "a player is joining";
        return false;
    }
    for (int p = 1; p < net::MAX_PEERS; p++) {
        const LobbyPeer& peer = m_peers[static_cast<size_t>(p)];
        //(no players of its own: it watches, nothing to wait for)
        if (!peer.present || peer.localPlayers == 0)
            continue;
        if (!peer.ready) {
            why = "waiting for " + peer.name + " to be ready";
            return false;
        }
        const Report& report = m_reports[static_cast<size_t>(p)];
        if (!report.valid) {
            why = "checking the connection of " + peer.name;
            return false;
        }
        for (int q = 1; q < net::MAX_PEERS; q++) {
            if (q != p && m_peers[static_cast<size_t>(q)].present && !(report.connectedMask & (1u << q))) {
                why = peer.name + " can't reach " + m_peers[static_cast<size_t>(q)].name;
                return false;
            }
        }
    }
    why.clear();
    return true;
}

bool NetLobby::canStart(std::string& why) const
{
    //(first: the host chooses another map, nobody needs to get ready for it)
    for (int p = 0; p < net::MAX_PEERS; p++) {
        if (peerLacksMap(p)) {
            const std::string& name = m_peers[static_cast<size_t>(p)].name;
            why = (name.empty() ? defaultName(p) : name) + " doesn't have this map and has map downloads turned off";
            return false;
        }
    }
    if (!everyoneReady(why))
        return false;
    int players = 0;
    int firstTeam = -1;
    bool twoTeams = false;
    for (const LobbySlot& s : m_slots) {
        if (s.kind == SlotKind::Empty)
            continue;
        players++;
        if (firstTeam < 0)
            firstTeam = s.team;
        else if (s.team != firstTeam)
            twoTeams = true;
    }
    if (players < (m_soloAllowed ? 1 : 2)) {
        why = m_soloAllowed ? "nobody to play" : "at least two players are needed (add a CPU player?)";
        return false;
    }
    //(CPUs only: a game on this machine; a match with others needs the host's players in it too)
    if (localPeer() >= 0 && m_peers[static_cast<size_t>(localPeer())].localPlayers == 0) {
        for (int p = 0; p < net::MAX_PEERS; p++) {
            //(those watching don't count: they play no part)
            if (p != localPeer() && m_peers[static_cast<size_t>(p)].present && m_peers[static_cast<size_t>(p)].localPlayers > 0) {
                why = "set My players to 1 or more to play with the others (CPUs only is for a game here)";
                return false;
            }
        }
    }
    if (!twoTeams && !m_soloAllowed) {
        why = "all players are on the same team";
        return false;
    }
    why.clear();
    return true;
}

bool NetLobby::pingsMeasured() const
{
    for (int p = 1; p < net::MAX_PEERS; p++) {
        if (!m_peers[static_cast<size_t>(p)].present)
            continue;
        if (m_rtt[static_cast<size_t>(p)].samples < MIN_PING_SAMPLES)
            return false;
        const Report& report = m_reports[static_cast<size_t>(p)];
        for (int q = 1; q < net::MAX_PEERS; q++) {
            if (q != p && m_peers[static_cast<size_t>(q)].present && (!report.valid || report.rtt[q].samples < MIN_PING_SAMPLES))
                return false;
        }
    }
    return true;
}

void NetLobby::worstRtt(float& rttMs, float& jitterMs) const
{
    rttMs = 0;
    jitterMs = 0;
    auto take = [&](const RttEstimate& e) {
        if (e.samples > 0) {
            rttMs = std::max(rttMs, e.rttMs);
            jitterMs = std::max(jitterMs, e.jitterMs);
        }
    };
    for (int p = 1; p < net::MAX_PEERS; p++) {
        if (!m_peers[static_cast<size_t>(p)].present)
            continue;
        take(m_rtt[static_cast<size_t>(p)]);
        const Report& report = m_reports[static_cast<size_t>(p)];
        if (!report.valid)
            continue;
        for (int q = 1; q < net::MAX_PEERS; q++) {
            if (q != p && m_peers[static_cast<size_t>(q)].present)
                take(report.rtt[q]);
        }
    }
}

void NetLobby::updateInputDelay()
{
    if (!isHost())
        return;
    int delay;
    if (m_delayOverride >= 0) {
        delay = m_delayOverride;
    } else {
        float rtt = 0;
        float jitter = 0;
        worstRtt(rtt, jitter);
        delay = autoInputDelay(rtt, jitter);
    }
    const bool isAuto = m_delayOverride < 0;
    if (delay != m_inputDelay || isAuto != m_delayIsAuto) {
        m_inputDelay = delay;
        m_delayIsAuto = isAuto;
        markDirty();
    }
}

} // namespace rollback
