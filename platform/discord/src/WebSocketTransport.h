#pragma once

#include "Transport.h"

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

// The web build's network (a Discord Activity's): browsers have no UDP, and Discord lets an Activity
// reach only its own server, over HTTPS and WebSockets. So every game keeps one WebSocket to a relay
// (platform/discord/server), in a room (the Activity's instance: everyone playing together), and the
// relay passes messages between the games of the room. The rollback netplay runs on top as it does
// over ENet: the transport's connections are to other games of the room, and a game's "address" is
// its number in the room (its id, as the IPv4 address; the port is always 1).
//
// The relay's protocol (binary WebSocket messages, numbers little-endian):
//   relay to game: 'W' id:u32 host:u32 others:u32 (welcome: our id; the room's host, 0: none; how
//                  many others are in the room)
//                  'F' from:u32 payload (another game's message)
//                  'L' id:u32 (that game left the room, or there is no such game)
//                  'H' host:u32 (the room's host changed; 0: none)
//   game to relay: 'T' to:u32 payload (to another game of the room)
//                  'H' (we host the room's lobby now)
// The payloads, between games: 'c' (connect), 'a' (accepted), 'd' (disconnect), 'm' channel:u8 data.
namespace rollback {

namespace relay {

enum class State : uint8_t { Off, Connecting, Ready, Failed };

// Connects to the relay at `url` (ws:// or wss://), into `room`; once (later calls are ignored)
void start(const std::string& url, const std::string& room);
State state();
// Why it failed (State::Failed)
const std::string& error();
// Our id in the room (0: not yet), and the room's host (0: none)
uint32_t selfId();
uint32_t hostId();
// The room has others but no host (theirs just left: one of them hosts again soon), for at most a few
// seconds after we came in: wait before hosting a lobby of our own
bool hostExpected();
// We host the room's lobby: the next ones in join it
void claimHost();

} // namespace relay

class WebSocketTransport : public IMeshTransport {
public:
    static constexpr int MAX_CONNECTIONS = 8;

    // Over the relay (null, and why, if it isn't connected). A host claims the room.
    static std::unique_ptr<WebSocketTransport> create(bool asHost, std::string& error);
    ~WebSocketTransport() override;

    // "host": the room's host; otherwise a game's id written as an address (a.b.c.d)
    int connect(const std::string& host, uint16_t port) override;
    int connect(uint32_t ipv4, uint16_t port) override;
    bool address(int connection, uint32_t& ipv4, uint16_t& port) const override;
    uint16_t localPort() const override { return 1; }

    void send(int connection, Channel channel, const uint8_t* data, size_t size) override;
    bool poll(TransportEvent& event) override;
    void flush() override {}
    void disconnect(int connection) override;
    void close(uint32_t timeoutMs) override;

private:
    WebSocketTransport() = default;

    enum class Link : uint8_t { Free, Connecting, Open, Closing };
    struct Connection {
        Link link = Link::Free;
        uint32_t remote = 0;
    };

    int find(uint32_t remote) const;
    int allocate(uint32_t remote, Link link);
    void sendControl(uint32_t remote, uint8_t type);
    void queue(TransportEvent::Type type, int connection);
    // A message of the relay's, turned into events
    void handle(const std::vector<uint8_t>& message);

    std::array<Connection, MAX_CONNECTIONS> m_connections {};
    struct Pending {
        TransportEvent::Type type;
        int connection;
        Channel channel;
        std::vector<uint8_t> data;
    };
    std::deque<Pending> m_events;
    std::vector<uint8_t> m_received;    // the data of the last Received event
    bool m_relayLost = false;
};

} // namespace rollback
