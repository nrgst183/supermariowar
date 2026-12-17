#include "NetGame.h"
#include "PortMapping.h"

#include "CmdArgs.h"
#include "FPSLimiter.h"
#include "MapList.h"

#ifndef NETWORK_DISABLED
#include "EnetTransport.h"
#include "LanDiscovery.h"
#endif
#ifdef SMW_DISCORD
#include "WebSocketTransport.h"
#endif

#ifdef SMW_XBOX
#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#endif

#include "NetGameInternal.h"

namespace rollback {

NetGame& NetGame::instance()
{
    static NetGame game;
    return game;
}

// ---- opening and closing

bool NetGame::active() const
{
    return reconnecting() || (m_lobby && m_lobby->phase() != NetLobby::Phase::Closed);
}

bool NetGame::finished() const
{
    return !reconnecting() && m_lobby && m_lobby->phase() == NetLobby::Phase::Closed;
}

bool NetGame::isHost() const
{
    return m_lobby && m_lobby->isHost();
}

int NetGame::localPeer() const
{
    return m_lobby ? m_lobby->localPeer() : -1;
}

bool NetGame::isLocalSlot(int slot) const
{
    return m_session && m_session->slotOwner(slot) == m_session->config().localPeer;
}

void NetGame::setLocalPadsMissing(uint8_t slotMask, uint32_t nowMs)
{
    if (!m_lobby || !inMatch())
        return;
    const bool changed = slotMask != m_localPads || m_localPadsMatch != m_matchId;
    m_localPads = slotMask;
    m_localPadsMatch = m_matchId;
    //(on a change; while one is out, again every 2 seconds: someone who joined since learns it too)
    if (!changed && !(slotMask && nowMs - m_padsSentMs >= 2000))
        return;
    m_padsSentMs = nowMs;
    uint8_t buffer[3];
    net::ByteWriter w(buffer, sizeof(buffer));
    w.u8(static_cast<uint8_t>(net::MsgType::PadState));
    w.u8(m_matchId);
    w.u8(slotMask);
    m_lobby->sendGameMessage(-1, w.data(), w.size());
}

uint8_t NetGame::padsMissing() const
{
    if (!m_session)
        return 0;
    uint8_t mask = 0;
    for (int slot = 0; slot < INPUT_MAX_PLAYERS; slot++) {
        const int peer = slotPeer(slot);
        if (peer < 0 || peer >= net::MAX_PEERS)
            continue;
        const auto at = static_cast<size_t>(peer);
        //(each machine says only for its own slots: the slot's present driver's word counts)
        const bool out = peer == m_session->config().localPeer
            ? m_localPadsMatch == m_matchId && (m_localPads & (1u << slot))
            : m_peerPadsMatch[at] == m_matchId && (m_peerPads[at] & (1u << slot));
        if (out)
            mask |= static_cast<uint8_t>(1u << slot);
    }
    return mask;
}

int NetGame::slotPeer(int slot) const
{
    return m_session ? m_session->slotOwner(slot) : -1;
}

std::string NetGame::slotPlayerName(int slot) const
{
    if (slot < 0 || slot >= INPUT_MAX_PLAYERS)
        return {};
    //(a CPU's player that someone who joined plays: theirs)
    const int peer = m_session && m_session->handoverFrame(slot) >= 0 ? m_session->slotOwner(slot) : m_config.slots[static_cast<size_t>(slot)].peer;
    if (peer < 0 || peer >= net::MAX_PEERS)
        return {};
    return m_matchNames[static_cast<size_t>(peer)];
}

std::string NetGame::peerName(int peer) const
{
    if (m_lobby && peer >= 0 && peer < net::MAX_PEERS && !m_lobby->peer(peer).name.empty())
        return m_lobby->peer(peer).name;
    return "Player " + std::to_string(peer + 1);
}

// The network of a lobby: ENet's UDP socket on the port (0: any free one), with the simulated
// conditions of the tests; on the web, the WebSockets of the Activity's relay
std::unique_ptr<IMeshTransport> NetGame::createNetwork(bool asHost, uint16_t port, std::string& error) const
{
#ifdef SMW_DISCORD
    (void)port;
    return WebSocketTransport::create(asHost, error);
#elif defined(NETWORK_DISABLED)
    (void)port;
    (void)asHost;
    error = "this build has no network support";
    return nullptr;
#else
    (void)asHost;
    const cmd::NetArgs& args = cmd::g_net;
    NetConditions conditions;
    conditions.latencyMs = std::max(0, args.simLatencyMs);
    conditions.jitterMs = std::max(0, args.simJitterMs);
    conditions.lossPercent = std::clamp(args.simLossPercent, 0.0f, 100.0f);
    conditions.seed = 0x5eed0000u ^ static_cast<uint32_t>(args.hostPort * 31 + args.port + static_cast<int>(monotonicMs()));

    std::unique_ptr<EnetTransport> transport = EnetTransport::create(port, conditions, error);
    if (transport && conditions.active())
        printf("netplay: simulating %d ms latency, +-%d ms jitter, %.1f%% loss on packets sent\n", conditions.latencyMs, conditions.jitterMs, conditions.lossPercent);
    return transport;
#endif
}

// Friends join without a port forwarded by hand where the router lets us open it (UPnP)
void NetGame::openRouterPort(uint16_t port)
{
#ifndef NETWORK_DISABLED
    const cmd::NetArgs& args = cmd::g_net;
    if (args.upnp > 0 || (args.upnp < 0 && !cmd::g_autotest.enabled))
        upnp::openPort(port);
#else
    (void)port;
#endif
}

bool NetGame::open(bool asHost, uint16_t port, const std::string& joinHost, uint16_t joinPort, LobbyAccess access, std::string& error)
{
    if (inMatch()) {
        error = "a match is running";
        return false;
    }
    shutdown();
    setEditActivity(0, false, {});    //(a new lobby plays matches, unless told otherwise)
    if (!reconnecting())
        m_migratedMembers = 0;

    //A host's lobby nobody can join has no network at all (no socket: no firewall prompt, and the
    //builds without the network have it too); the network comes when the host opens it
    const cmd::NetArgs& args = cmd::g_net;
    auto transport = std::make_unique<SwitchableTransport>();
    if (!asHost || access != LobbyAccess::Nobody) {
        std::unique_ptr<IMeshTransport> network = createNetwork(asHost, asHost ? port : static_cast<uint16_t>(std::max(0, args.port)), error);
        if (!network)
            return false;
        transport->setInner(std::move(network));
    }

    NetLobby::Options options;
    options.mesh.host = asHost;
    options.mesh.joinHost = joinHost;
    options.mesh.joinPort = joinPort;
    if (reconnecting())
        options.mesh.joinTimeoutMs = 5000;    //(another attempt soon after: see RECONNECTING)
    options.mesh.buildId = GIT_REVISION;
    options.mesh.dataHash = simulationDataHash();
    options.name = args.name;
    options.localPlayers = cmd::g_net.watch && !asHost ? 0 : 1;    //(--net-watch: a joiner that watches)
    options.bots = args.bot;
    options.downloadDirs = mapDownloadDirs();
    options.mapSlowdown = args.slowMap;
    options.skinSearchDirs = skinSearchDirs();
    options.skinDownloadDirs = skinDownloadDirs();
    m_skinsAnnounced = false;
    m_mapCheckKey.clear();
    m_skinRevision = 0;
    m_lobby = std::make_unique<NetLobby>(*transport, options, monotonicMs());
    m_transport = std::move(transport);
    if (m_lobby->phase() == NetLobby::Phase::Closed) {
        error = m_lobby->statusText();
        return false;
    }
    m_access = asHost ? access : LobbyAccess::Internet;
    m_hostPort = asHost ? port : 0;
    if (!asHost) {
        m_joinedHost = joinHost;
        m_joinedPort = joinPort;
    }
    if (asHost && args.delay >= 0)
        m_lobby->setInputDelay(args.delay);
#ifndef NETWORK_DISABLED
    if (asHost && access == LobbyAccess::Internet)
        openRouterPort(port);
    //System link: the games on the local network find this one
    if (asHost && access != LobbyAccess::Nobody)
        lanResponder().open();
#endif
    m_wasClosed = false;
    m_lastMatchError.clear();
    return true;
}

bool NetGame::hasOthers() const
{
    if (!m_lobby)
        return false;
    for (int p = 0; p < net::MAX_PEERS; p++) {
        if (p != m_lobby->localPeer() && m_lobby->peer(p).present)
            return true;
    }
    return false;
}

bool NetGame::setAccess(LobbyAccess access, std::string& error)
{
    if (!m_lobby || !isHost()) {
        error = "only the host changes who can join";
        return false;
    }
    if (access == m_access)
        return true;
    if (inMatch()) {
        error = "a match is running";
        return false;
    }

    //Nobody: the network goes (only with nobody else in: they'd be cut off)
    if (access == LobbyAccess::Nobody) {
        if (hasOthers()) {
            error = "The others are in: kick them first";
            return false;
        }
#ifndef NETWORK_DISABLED
        upnp::closePort();
        lanResponder().close();
#endif
        m_transport->setInner(nullptr);
        m_access = access;
        return true;
    }

    //The network comes (from Nobody), or only the router's port changes
    if (!m_transport->hasInner()) {
        std::unique_ptr<IMeshTransport> network = createNetwork(true, m_hostPort, error);
        if (!network)
            return false;
        m_transport->setInner(std::move(network));
#ifndef NETWORK_DISABLED
        lanResponder().open();
#endif
    }
#ifndef NETWORK_DISABLED
    if (access == LobbyAccess::Internet)
        openRouterPort(m_hostPort);
    else
        upnp::closePort();
#endif
    m_access = access;
    return true;
}

std::string NetGame::routerNote(bool& good) const
{
    good = false;
#ifdef NETWORK_DISABLED
    return {};
#else
    if (!m_lobby || !isHost() || m_access == LobbyAccess::Nobody)
        return {};
#ifdef SMW_XBOX
    //No router to open on the Xbox: system link, on the local network
    char address[32];
    switch (SDL_XboxGetNetworkStatus(address, sizeof(address))) {
        case SDL_XBOX_NETWORK_READY:
            good = true;
            return "System link: others join at " + std::string(address) + ":" + std::to_string(m_transport ? m_transport->localPort() : DEFAULT_LOBBY_PORT);
        case SDL_XBOX_NETWORK_NO_CABLE:
            return "No network cable: plug one in for system link";
        case SDL_XBOX_NETWORK_PENDING:
            return "Getting a network address...";
        default:
            return "The network has no address (check the dashboard's network settings)";
    }
#endif
    const upnp::Status st = upnp::status();
    const std::string port = std::to_string(st.port);
    switch (st.state) {
        case upnp::State::Working:
            return "Opening port " + port + " on your router...";
        case upnp::State::Open:
            if (st.behindAnotherNat)
                return "Port " + port + " opened; your ISP's NAT may block it";
            good = true;
            return st.publicAddress.empty() ? "Router port " + port + " opened" : "Friends join at " + st.publicAddress + ":" + port;
        case upnp::State::Failed:
            //(why: in the log)
            return "Couldn't open port " + port + ": forward UDP " + port;
        default:
            return {};
    }
#endif
}

std::string NetGame::lanAddress()
{
#ifdef NETWORK_DISABLED
    return {};
#else
    //Asked every frame by the menus: looked up again every few seconds (the network may change)
    static std::string address;
    static auto askedAt = std::chrono::steady_clock::time_point();
    const auto now = std::chrono::steady_clock::now();
    if (askedAt == std::chrono::steady_clock::time_point() || now - askedAt > std::chrono::seconds(5)) {
#ifdef SMW_XBOX
        //(the Xbox: the address its network has, as the dashboard's settings give it (a static one set
        //for XLink Kai, say), the one the System Link screen shows; not a socket's guess at the route)
        char text[32] = {};
        address = SDL_XboxGetNetworkStatus(text, sizeof(text)) == SDL_XBOX_NETWORK_READY ? std::string(text) : std::string();
#else
        address = EnetTransport::localAddress();
#endif
        askedAt = now;
    }
    return address;
#endif
}

uint16_t NetGame::lobbyPort() const
{
    return m_transport ? m_transport->localPort() : 0;
}

bool NetGame::host(uint16_t port, std::string& error, LobbyAccess access)
{
    return open(true, port ? port : DEFAULT_LOBBY_PORT, "", 0, access, error);
}

bool NetGame::join(const std::string& address, std::string& error)
{
    std::string hostName = address;
    int port = DEFAULT_LOBBY_PORT;
    const size_t colon = address.rfind(':');
    if (colon != std::string::npos) {
        hostName = address.substr(0, colon);
        port = atoi(address.c_str() + colon + 1);
    }
    if (hostName.empty()) {
        error = "expected an address like 192.168.1.20:" + std::to_string(DEFAULT_LOBBY_PORT);
        return false;
    }
    if (port <= 0 || port > 65535) {
        error = "the port (after the ':') must be a number from 1 to 65535";
        return false;
    }
    return open(false, 0, hostName, static_cast<uint16_t>(port), LobbyAccess::Internet, error);
}

bool NetGame::init(const cmd::NetArgs& args)
{
    if (m_cliDone || !args.enabled())
        return true;
    m_cliDone = true;

    std::string error;
    //(a lobby hosted from the command line: --at-map picks its map)
    if (args.hostPort > 0 && !cmd::g_autotest.map.empty() && maplist)
        maplist->findexact(cmd::g_autotest.map.c_str(), false);
    const bool ok = args.hostPort > 0 ? open(true, static_cast<uint16_t>(args.hostPort), "", 0, LobbyAccess::Internet, error)
                                      : open(false, 0, args.joinHost, static_cast<uint16_t>(args.joinPort), LobbyAccess::Internet, error);
    if (!ok)
        printf("netplay: ERROR: %s\n", error.c_str());
    return ok;
}

void NetGame::leave()
{
    if (reconnecting())
        printf("netplay: no more trying to get back in (we leave)\n");
    m_reconnect = Reconnect();
    if (!m_lobby)
        return;
    if (inMatch()) {
        leaveMatch("left");
        return;
    }
    m_lobby->leave("left", false);
    if (m_transport)
        m_transport->flush();
}

void NetGame::shutdown()
{
#ifndef NETWORK_DISABLED
    upnp::closePort();
    lanResponder().close();
#endif
    if (m_transport)
        m_transport->close(500);
    m_inMatch = false;
    m_endAtFrame = -1;
    FPSLimiter::instance().setTickStretch(1.0f);
    m_session.reset();
    m_lobby.reset();
    m_transport.reset();    //disconnects and flushes
    m_pendingConfig = false;
    m_configAccepted = false;
    m_waitingForMap = false;
    m_mapFile.reset();
    m_closeAfterMatch.clear();
    m_abortText.clear();
    m_series = Series();
    m_world.end();
    m_seriesEvents.clear();
}

} // namespace rollback
