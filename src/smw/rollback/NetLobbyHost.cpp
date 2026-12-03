// NetLobby (NetLobby.h): host migration, the lobby's update, the skins' and map files' places

#include "NetLobby.h"

#include <filesystem>
#include <fstream>
#include <cstdio>
#include <system_error>

#include "NetLobbyInternal.h"

namespace rollback {

using net::ByteReader;
using net::ByteWriter;
using net::MsgType;

// ---- host migration (see HOST MIGRATION)

void NetLobby::onHostGone(uint32_t nowMs)
{
    if (m_hostGoneMs != 0 || isHost())
        return;
    m_hostGoneMs = nowMs | 1;
    m_status = "Lost the host: checking who is still here...";
    const uint8_t message = static_cast<uint8_t>(MsgType::HostGone);
    for (int p = 1; p < net::MAX_PEERS; p++) {
        if (p != localPeer() && m_mesh.peerConnected(p))
            m_mesh.send(p, Channel::Reliable, &message, 1);
    }
    printf("netplay: lost the host: waiting for the others to say so too\n");
}

int NetLobby::pickSuccessor(uint8_t stillHere) const
{
    //(the lowest id: every one of them picks the same)
    for (int p = 1; p < net::MAX_PEERS; p++) {
        if ((stillHere >> p) & 1)
            return p;
    }
    return -1;
}

bool NetLobby::updateHostGone(LobbyGameEvent& event, uint32_t nowMs)
{
    //The joiners we still reach, and whether each of them lost the host too
    uint8_t reached = 0;
    for (int p = 1; p < net::MAX_PEERS; p++) {
        if (p != localPeer() && m_mesh.peerConnected(p) && m_peers[static_cast<size_t>(p)].present)
            reached |= static_cast<uint8_t>(1u << p);
    }
    const uint8_t agreed = reached & m_hostGoneFrom;
    if (agreed != reached && static_cast<int32_t>(nowMs - m_hostGoneMs) < static_cast<int32_t>(HOST_GONE_WAIT_MS))
        return false;
    if (agreed == 0) {
        //Nobody else lost it: we were cut off (or were alone with it); the host may still be there
        m_successor = -1;
        printf("netplay: lost the host, and no one else did: trying to get back in\n");
        close("Lost the connection to the host", event, false, CloseCause::HostLost);
        return true;
    }
    m_successor = pickSuccessor(static_cast<uint8_t>(agreed | (1u << localPeer())));
    printf("netplay: the host is gone for everyone here (mask %02x): peer %d hosts the lobby next\n", agreed, m_successor);
    close("The host is gone: " + hostsNow(m_successor), event, false, CloseCause::HostLost);
    return true;
}

std::string NetLobby::hostsNow(int peer) const
{
    if (peer == localPeer())
        return "you host the lobby now";
    const std::string name = peer >= 0 && peer < net::MAX_PEERS && !m_peers[static_cast<size_t>(peer)].name.empty() ? m_peers[static_cast<size_t>(peer)].name
                                                                                                                 : defaultName(peer);
    return name + " hosts the lobby now";
}

bool NetLobby::peerAddress(int peer, std::string& host, uint16_t& port) const
{
    const int connection = m_mesh.connectionOf(peer);
    uint32_t ip = 0;
    if (connection < 0 || !const_cast<NetMesh&>(m_mesh).transport().address(connection, ip, port))
        return false;
    //(enet keeps it in network byte order)
    const auto* b = reinterpret_cast<const uint8_t*>(&ip);
    host = std::to_string(b[0]) + "." + std::to_string(b[1]) + "." + std::to_string(b[2]) + "." + std::to_string(b[3]);
    return true;
}

void NetLobby::update(uint32_t nowMs)
{
    if (m_phase == Phase::Closed)
        return;

    if (localPeer() >= 0) {
        uint8_t connected = 0;
        for (int p = 0; p < net::MAX_PEERS; p++) {
            if (p != localPeer() && m_mesh.peerConnected(p))
                connected |= static_cast<uint8_t>(1u << p);
        }
        m_skins.setLocalPeer(localPeer());
        m_skins.update(nowMs, connected);
    }

    //Round trips, measured outside matches (the session measures its own)
    if (m_phase != Phase::InMatch && nowMs - m_lastPingMs >= PING_INTERVAL_MS) {
        m_lastPingMs = nowMs;
        uint8_t msg[5];
        ByteWriter w(msg, sizeof(msg));
        w.u8(static_cast<uint8_t>(MsgType::Ping));
        w.u32(nowMs);
        for (int p = 0; p < net::MAX_PEERS; p++) {
            if (p != localPeer() && m_mesh.peerConnected(p))
                sendTo(p, w, Channel::Unreliable);
        }
    }

    if (!isHost()) {
        if (m_phase == Phase::Joining)
            return;
        if (m_peerInfoDirty)
            sendPeerInfo();
        if (m_phase != Phase::InMatch && nowMs - m_lastReportMs >= REPORT_INTERVAL_MS) {
            m_lastReportMs = nowMs;
            ByteWriter w(m_buffer.data(), m_buffer.size());
            w.u8(static_cast<uint8_t>(MsgType::RttReport));
            uint8_t mask = 0;
            int n = 0;
            for (int p = 0; p < net::MAX_PEERS; p++) {
                if (p != localPeer() && m_mesh.peerConnected(p)) {
                    mask |= static_cast<uint8_t>(1u << p);
                    n++;
                }
            }
            w.u8(mask);
            w.u8(static_cast<uint8_t>(n));
            for (int p = 0; p < net::MAX_PEERS; p++) {
                if (!(mask & (1u << p)))
                    continue;
                const RttEstimate& e = m_rtt[static_cast<size_t>(p)];
                w.u8(static_cast<uint8_t>(p));
                w.u16(clampMs(e.rttMs));
                w.u16(clampMs(e.jitterMs));
                w.u8(static_cast<uint8_t>(e.samples));
            }
            sendTo(0, w);
        }
        return;
    }

    if (m_phase != Phase::InMatch)
        updateInputDelay();
    if (m_dirty && nowMs - m_lastStateMs >= STATE_INTERVAL_MS) {
        m_lastStateMs = nowMs;
        sendLobbyState();
    }
    sendMapChunks(nowMs);
}

std::string NetLobby::peerSkinPath(int peer, int localIndex) const
{
    return peer >= 0 && peer < net::MAX_PEERS ? m_skins.pathOf(peer, localIndex) : std::string();
}

std::string NetLobby::slotSkinPath(int slot) const
{
    const LobbySlot& s = m_slots[static_cast<size_t>(slot & 3)];
    if (s.kind != SlotKind::Human || s.peer < 0)
        return {};
    return m_skins.pathOf(s.peer, s.localIndex);
}

bool NetLobby::slotSkinDownloading(int slot) const
{
    const LobbySlot& s = m_slots[static_cast<size_t>(slot & 3)];
    return s.kind == SlotKind::Human && s.peer >= 0 && m_skins.downloading(s.peer, s.localIndex);
}

// ---- map files

std::string safeMapFileName(const std::string& hint)
{
    //Only the last path component, without its extension
    std::string base = hint;
    const size_t slash = base.find_last_of("/\\:");
    if (slash != std::string::npos)
        base = base.substr(slash + 1);
    const size_t dot = base.rfind('.');
    if (dot != std::string::npos)
        base = base.substr(0, dot);

    std::string out;
    for (char c : base) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_';
        if (ok && out.size() < 40)
            out += c;
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    while (!out.empty() && (out.front() == ' ' || out.front() == '-'))
        out.erase(out.begin());
    return out.empty() ? "map" : out;
}

uint64_t hashFile(const std::string& path, uint64_t maxBytes)
{
    std::error_code ec;
    const uintmax_t size = std::filesystem::file_size(path, ec);
    if (ec || size > maxBytes)
        return 0;
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return 0;
    std::vector<char> bytes(static_cast<size_t>(size));
    if (size > 0 && !file.read(bytes.data(), static_cast<std::streamsize>(size)))
        return 0;
    return net::fnv1a64(bytes.data(), bytes.size());
}

std::string findMapByHash(const std::string& dir, uint64_t hash)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    if (hash == 0 || !fs::is_directory(dir, ec))
        return {};
    for (const fs::directory_entry& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".map")
            continue;
        const std::string path = entry.path().string();
        if (hashFile(path, MAP_MAX_BYTES) == hash)
            return path;
    }
    return {};
}

bool saveDownloadedMap(const std::string& dir, const std::string& nameHint, const std::vector<uint8_t>& bytes, uint64_t hash, std::string& path,
    std::string& error)
{
    namespace fs = std::filesystem;
    if (bytes.empty() || bytes.size() > MAP_MAX_BYTES || net::fnv1a64(bytes.data(), bytes.size()) != hash) {
        error = "the map data doesn't match its hash";
        return false;
    }
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (!fs::is_directory(dir, ec)) {
        error = "can't create the folder " + dir;
        return false;
    }

    const std::string base = safeMapFileName(nameHint);
    fs::path target;
    for (int n = 1; n < 100 && target.empty(); n++) {
        const fs::path candidate = fs::path(dir) / (n == 1 ? base + ".map" : base + " (" + std::to_string(n) + ").map");
        if (!fs::exists(candidate, ec)) {
            target = candidate;
        } else if (hashFile(candidate.string(), MAP_MAX_BYTES) == hash) {
            path = candidate.string();    //we have it already
            return true;
        }
    }
    if (target.empty()) {
        error = "too many maps named " + base;
        return false;
    }

    //Written next to it, then renamed: never a half-written .map
    const fs::path part = fs::path(target.string() + ".part");
    {
        std::ofstream file(part, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!file) {
            error = "can't write " + part.string();
            file.close();
            fs::remove(part, ec);
            return false;
        }
    }
    fs::rename(part, target, ec);
    if (ec) {
        error = "can't rename " + part.string();
        fs::remove(part, ec);
        return false;
    }
    path = target.string();
    return true;
}

} // namespace rollback
