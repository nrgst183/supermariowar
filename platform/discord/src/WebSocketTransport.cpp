#include "WebSocketTransport.h"

#include <emscripten/emscripten.h>
#include <emscripten/websocket.h>

#include <cstdio>
#include <cstring>

namespace rollback {

namespace {

void putU32(std::vector<uint8_t>& out, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

uint32_t getU32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}

// The one WebSocket to the relay, for as long as the page is open
struct RelayLink {
    EMSCRIPTEN_WEBSOCKET_T socket = 0;
    relay::State state = relay::State::Off;
    std::string error;
    uint32_t self = 0;
    uint32_t host = 0;
    uint32_t others = 0;
    double welcomedAt = 0;
    // The relay's 'F' and 'L' messages, until the transport takes them (none in use: dropped)
    std::deque<std::vector<uint8_t>> inbox;
    bool transportAlive = false;
    bool lost = false;    // the socket closed: every connection is gone
};

RelayLink& link()
{
    static RelayLink l;
    return l;
}

bool sendRaw(const std::vector<uint8_t>& message)
{
    RelayLink& l = link();
    if (l.state != relay::State::Ready)
        return false;
    return emscripten_websocket_send_binary(l.socket, const_cast<uint8_t*>(message.data()), static_cast<uint32_t>(message.size())) ==
           EMSCRIPTEN_RESULT_SUCCESS;
}

EM_BOOL onOpen(int, const EmscriptenWebSocketOpenEvent*, void*)
{
    printf("relay: connected, waiting for the welcome\n");
    return EM_TRUE;
}

EM_BOOL onMessage(int, const EmscriptenWebSocketMessageEvent* e, void*)
{
    RelayLink& l = link();
    if (e->isText || e->numBytes < 1)
        return EM_TRUE;
    const uint8_t* d = e->data;
    switch (d[0]) {
        case 'W':
            if (e->numBytes >= 9) {
                l.self = getU32(d + 1);
                l.host = getU32(d + 5);
                l.others = e->numBytes >= 13 ? getU32(d + 9) : 0;
                l.welcomedAt = emscripten_get_now();
                l.state = relay::State::Ready;
                printf("relay: in the room as %u (the host: %u)\n", l.self, l.host);
            }
            break;
        case 'H':
            if (e->numBytes >= 5) {
                l.host = getU32(d + 1);
                printf("relay: the room's host is %u\n", l.host);
            }
            break;
        case 'F':
        case 'L':
            if (l.transportAlive && l.inbox.size() < 4096)
                l.inbox.emplace_back(d, d + e->numBytes);
            break;
        default:
            break;
    }
    return EM_TRUE;
}

EM_BOOL onError(int, const EmscriptenWebSocketErrorEvent*, void*)
{
    RelayLink& l = link();
    if (l.error.empty())
        l.error = "can't reach the game's server";
    return EM_TRUE;
}

EM_BOOL onClose(int, const EmscriptenWebSocketCloseEvent* e, void*)
{
    RelayLink& l = link();
    printf("relay: closed (%d %s)\n", e->code, e->reason);
    if (l.error.empty())
        l.error = l.state == relay::State::Ready ? "lost the connection to the game's server" : "can't reach the game's server";
    l.state = relay::State::Failed;
    l.host = 0;
    l.lost = true;
    return EM_TRUE;
}

} // namespace

namespace relay {

void start(const std::string& url, const std::string& room)
{
    RelayLink& l = link();
    if (l.state != State::Off)
        return;
    if (!emscripten_websocket_is_supported()) {
        l.state = State::Failed;
        l.error = "this browser has no WebSockets";
        return;
    }
    const std::string full = url + (url.find('?') == std::string::npos ? "?room=" : "&room=") + room;
    EmscriptenWebSocketCreateAttributes attributes;
    emscripten_websocket_init_create_attributes(&attributes);
    attributes.url = full.c_str();
    attributes.createOnMainThread = EM_TRUE;
    l.socket = emscripten_websocket_new(&attributes);
    if (l.socket <= 0) {
        l.state = State::Failed;
        l.error = "can't open a WebSocket to " + url;
        return;
    }
    l.state = State::Connecting;
    emscripten_websocket_set_onopen_callback(l.socket, nullptr, onOpen);
    emscripten_websocket_set_onmessage_callback(l.socket, nullptr, onMessage);
    emscripten_websocket_set_onerror_callback(l.socket, nullptr, onError);
    emscripten_websocket_set_onclose_callback(l.socket, nullptr, onClose);
    printf("relay: connecting to %s\n", full.c_str());
}

State state()
{
    return link().state;
}

const std::string& error()
{
    return link().error;
}

uint32_t selfId()
{
    return link().self;
}

uint32_t hostId()
{
    return link().host;
}

bool hostExpected()
{
    const RelayLink& l = link();
    return l.state == State::Ready && l.host == 0 && l.others > 0 && emscripten_get_now() - l.welcomedAt < 5000;
}

void claimHost()
{
    if (sendRaw({'H'}))
        link().host = link().self;    //(the relay says otherwise if another got there first)
}

} // namespace relay

std::unique_ptr<WebSocketTransport> WebSocketTransport::create(bool asHost, std::string& error)
{
    RelayLink& l = link();
    if (l.state != relay::State::Ready) {
        error = l.error.empty() ? "not connected to the game's server yet" : l.error;
        return nullptr;
    }
    l.inbox.clear();
    l.transportAlive = true;
    l.lost = false;
    if (asHost)
        relay::claimHost();
    return std::unique_ptr<WebSocketTransport>(new WebSocketTransport());
}

WebSocketTransport::~WebSocketTransport()
{
    close(0);
    link().transportAlive = false;
    link().inbox.clear();
}

int WebSocketTransport::find(uint32_t remote) const
{
    for (int c = 0; c < MAX_CONNECTIONS; c++) {
        if (m_connections[c].link != Link::Free && m_connections[c].remote == remote)
            return c;
    }
    return -1;
}

int WebSocketTransport::allocate(uint32_t remote, Link state)
{
    for (int c = 0; c < MAX_CONNECTIONS; c++) {
        if (m_connections[c].link == Link::Free) {
            m_connections[c].link = state;
            m_connections[c].remote = remote;
            return c;
        }
    }
    return -1;
}

void WebSocketTransport::sendControl(uint32_t remote, uint8_t type)
{
    std::vector<uint8_t> message {'T'};
    putU32(message, remote);
    message.push_back(type);
    sendRaw(message);
}

void WebSocketTransport::queue(TransportEvent::Type type, int connection)
{
    m_events.push_back({type, connection, Channel::Reliable, {}});
}

int WebSocketTransport::connect(const std::string& host, uint16_t port)
{
    if (host == "host")
        return connect(relay::hostId() ? relay::hostId() : 0xFFFFFFFFu, port);
    //(an id written as an address: its bytes as they're kept)
    unsigned b[4] = {};
    if (sscanf(host.c_str(), "%u.%u.%u.%u", &b[0], &b[1], &b[2], &b[3]) != 4)
        return -1;
    uint8_t bytes[4] = {static_cast<uint8_t>(b[0]), static_cast<uint8_t>(b[1]), static_cast<uint8_t>(b[2]), static_cast<uint8_t>(b[3])};
    uint32_t id = 0;
    memcpy(&id, bytes, 4);
    return connect(id, port);
}

int WebSocketTransport::connect(uint32_t ipv4, uint16_t)
{
    if (relay::state() != relay::State::Ready || ipv4 == 0 || ipv4 == relay::selfId())
        return -1;
    int c = find(ipv4);
    if (c >= 0)
        return c;
    c = allocate(ipv4, Link::Connecting);
    if (c < 0)
        return -1;
    sendControl(ipv4, 'c');
    return c;
}

bool WebSocketTransport::address(int connection, uint32_t& ipv4, uint16_t& port) const
{
    if (connection < 0 || connection >= MAX_CONNECTIONS || m_connections[connection].link == Link::Free)
        return false;
    ipv4 = m_connections[connection].remote;
    port = 1;
    return true;
}

void WebSocketTransport::send(int connection, Channel channel, const uint8_t* data, size_t size)
{
    if (connection < 0 || connection >= MAX_CONNECTIONS || m_connections[connection].link != Link::Open)
        return;
    std::vector<uint8_t> message {'T'};
    message.reserve(7 + size);
    putU32(message, m_connections[connection].remote);
    message.push_back('m');
    message.push_back(static_cast<uint8_t>(channel));
    message.insert(message.end(), data, data + size);
    sendRaw(message);
}

void WebSocketTransport::disconnect(int connection)
{
    if (connection < 0 || connection >= MAX_CONNECTIONS)
        return;
    Connection& c = m_connections[connection];
    if (c.link != Link::Open && c.link != Link::Connecting)
        return;
    sendControl(c.remote, 'd');
    //(as ENet: the Disconnected event follows, and the connection is free after it)
    c.link = Link::Closing;
    queue(TransportEvent::Type::Disconnected, connection);
}

void WebSocketTransport::close(uint32_t)
{
    for (int c = 0; c < MAX_CONNECTIONS; c++) {
        if (m_connections[c].link == Link::Open || m_connections[c].link == Link::Connecting)
            sendControl(m_connections[c].remote, 'd');
        m_connections[c] = Connection();
    }
    m_events.clear();
}

void WebSocketTransport::handle(const std::vector<uint8_t>& message)
{
    if (message.size() < 5)
        return;
    const uint32_t from = getU32(message.data() + 1);
    int c = find(from);
    if (message[0] == 'L') {
        //(gone from the room, or never there: whatever we had with it ends)
        if (c >= 0 && m_connections[c].link != Link::Closing) {
            m_connections[c].link = Link::Closing;
            queue(TransportEvent::Type::Disconnected, c);
        }
        return;
    }
    if (message.size() < 6)
        return;
    const uint8_t type = message[5];
    switch (type) {
        case 'c':
            //(one that connects to us; or both of us at once: one connection)
            if (c < 0)
                c = allocate(from, Link::Open);
            else if (m_connections[c].link == Link::Connecting)
                m_connections[c].link = Link::Open;
            else if (m_connections[c].link == Link::Open) {
                sendControl(from, 'a');
                return;
            } else
                return;
            if (c < 0) {
                sendControl(from, 'd');
                return;
            }
            sendControl(from, 'a');
            queue(TransportEvent::Type::Connected, c);
            break;
        case 'a':
            if (c >= 0 && m_connections[c].link == Link::Connecting) {
                m_connections[c].link = Link::Open;
                queue(TransportEvent::Type::Connected, c);
            }
            break;
        case 'd':
            if (c >= 0 && m_connections[c].link != Link::Closing) {
                m_connections[c].link = Link::Closing;
                queue(TransportEvent::Type::Disconnected, c);
            }
            break;
        case 'm':
            if (c >= 0 && m_connections[c].link == Link::Open && message.size() >= 7)
                m_events.push_back({TransportEvent::Type::Received, c, static_cast<Channel>(message[6] & 1),
                                    std::vector<uint8_t>(message.begin() + 7, message.end())});
            break;
        default:
            break;
    }
}

bool WebSocketTransport::poll(TransportEvent& event)
{
    RelayLink& l = link();
    //(the relay gone: every connection with it)
    if (l.lost && !m_relayLost) {
        m_relayLost = true;
        for (int c = 0; c < MAX_CONNECTIONS; c++) {
            if (m_connections[c].link == Link::Open || m_connections[c].link == Link::Connecting) {
                m_connections[c].link = Link::Closing;
                queue(TransportEvent::Type::Disconnected, c);
            }
        }
    }
    while (m_events.empty() && !l.inbox.empty()) {
        std::vector<uint8_t> message = std::move(l.inbox.front());
        l.inbox.pop_front();
        handle(message);
    }
    if (m_events.empty())
        return false;

    Pending pending = std::move(m_events.front());
    m_events.pop_front();
    event = TransportEvent();
    event.type = pending.type;
    event.connection = pending.connection;
    event.channel = pending.channel;
    if (pending.type == TransportEvent::Type::Received) {
        m_received = std::move(pending.data);
        event.data = m_received.data();
        event.size = m_received.size();
    } else if (pending.type == TransportEvent::Type::Disconnected) {
        m_connections[pending.connection] = Connection();
    }
    return true;
}

} // namespace rollback
