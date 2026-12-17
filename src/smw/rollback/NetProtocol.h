#pragma once

#include <cstddef>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

// THE ROLLBACK NETPLAY PROTOCOL
//
// Every message starts with a one byte type. All integers are little-endian,
// written byte by byte (ByteWriter); strings are a u8 length and the bytes.
//
// Channels (see Transport.h):
//  - unreliable, unsequenced: INPUT, the only message sent every tick. Losing
//    or reordering one doesn't matter: each one repeats all the inputs that
//    the receiver hasn't acknowledged yet.
//  - reliable, ordered: everything else (setup, match control, checksums).
//
// Setup (NetMesh.h): HELLO both ways on every new connection (protocol
// version and build check), WELCOME/REJECT from the host, MESH_READY when a
// joiner is connected to every other peer.
// Lobby (NetLobby.h): PEER_INFO, SLOT_REQUEST (joiner -> host), LOBBY_STATE,
// PEER_LEFT (host -> all), PING/PONG and RTT_REPORT (round trip times), BYE.
// Per match (NetLobby.h): CONFIG (host), CONFIG_ACK (each peer), MAP_BEGIN and
// MAP_CHUNK (host -> a peer that lacks the map), START (host), MATCH_ABORT.
// LOBBY_EXTRA (host -> all, with every LOBBY_STATE): the mode id and goal for the lobby screen (NetLobby.h).
// Skins (SkinTransfer.h): SKIN_INFO, SKIN_REQUEST, SKIN_BEGIN, SKIN_CHUNK between any two peers.
// Multi-match modes (NetSeries.h): SERIES_BEGIN, SERIES_SCREEN, SERIES_END,
// WHEEL_PRESS/WHEEL_STOP (bonus wheel), WORLD_INPUT/WORLD_TICK (world map).
//
// INPUT (sender -> one receiver, 19 bytes + the inputs; sent every frame, so
// it is kept small):
//   u8  type
//   u8  match id         (stale packets of an earlier match are ignored)
//   u32 current frame    (sender's simulation frame, for time sync)
//   i16 start frame      (first input frame in this packet, from the current frame)
//   u8  frame count      (bit 7: the inputs are run-length coded, see below)
//   i16 ack              (number of the receiver's input frames the sender has,
//                         from the current frame: all frames below it are known)
//   i16 frame advantage  (sender's frames ahead of the receiver, as it estimates, in 1/64 frames)
//   u16 send time (ms)   (sender's clock, low 16 bits, never 0; echoed back for the ping)
//   u16 echo time (ms)   (latest send time received from the receiver; 0: none yet)
//   u16 echo hold (ms)   (how long ago that echo time was received)
//   the inputs, one byte per player slot the sender drives (by slot order) per
//   frame: frame count x that, or run-length coded (the same input held for
//   several frames, as players do): runs of u8 frames + one byte per slot
//
// CHECKSUM (reliable): u8 type, u8 match id, u32 frame, u64 peerChecksum()
// of the confirmed state at that frame.
//
// PEER_DROP (reliable, sender -> every peer of the match it still counts in;
// the agreement on a lost peer, see "LOST PEERS" in RollbackSession.h):
//   u8  type
//   u8  match id
//   u8  lost mask        (bit p: the sender counts peer p as gone)
//   per peer in the mask, ascending:
//     i32 decided frame  (from this frame on its slots are CPU players; -1: not decided yet)
//     u32 known          (the sender has all of its inputs below this frame)
//     u8  n              (inputs relayed: the frames known - n .. known - 1)
//     n x (one byte per player slot that peer drove, by slot order)
namespace rollback::net {

constexpr uint32_t PROTOCOL_MAGIC = 0x52574d53; // "SMWR"
constexpr uint16_t PROTOCOL_VERSION = 9;    // 4: CPU players play by the host's input; 5: the time sync advantage in 1/64 frames; 6: smaller input packets; 7: the host's pause; 8: rejoining, host migration; 9: no rematch votes (LOBBY_EXTRA without them)

// Peer ids are 0..MAX_PEERS-1 (the host is 0), and at most MAX_MEMBERS machines are in a lobby at
// once. There are more ids than members so that someone who comes back during a match (REJOINING in
// RollbackSession.h) gets an id that wasn't in it: the ids of the match's lost peers stay lost.
constexpr int MAX_PEERS = 8;
constexpr int MAX_MEMBERS = 4;

// A connection per peer id, none of them connected
inline std::array<int, MAX_PEERS> noConnections()
{
    std::array<int, MAX_PEERS> none {};
    none.fill(-1);
    return none;
}

enum class MsgType : uint8_t {
    Hello = 1,
    Welcome = 2,
    Reject = 3,
    MeshReady = 4,
    Bye = 5,

    Config = 16,
    ConfigAck = 17,
    Start = 18,
    MatchAbort = 19,
    MatchEnd = 20,      // host -> all, in a match: u8 match id, u32 frame: the match ends at that frame (the host
                        // ended it), everyone back to the lobby

    Input = 32,
    Checksum = 33,
    PeerDrop = 34,

    PeerInfo = 48,
    LobbyState = 49,
    SlotRequest = 50,
    PeerLeft = 51,
    Ping = 52,
    Pong = 53,
    RttReport = 54,
    HostGone = 55,      // joiner -> joiners: we lost the host (HOST MIGRATION in NetLobby.h)
    //(56: the rematch vote's, retired)
    PadState = 57,      // any -> all, in a match: u8 match id, u8 the sender's slots whose controller is
                        // unplugged (shown on the score panels; older versions ignore it)

    MapBegin = 64,
    MapChunk = 65,

    // Multi-match modes (NetSeries.h): host -> all unless noted
    SeriesBegin = 80,
    SeriesScreen = 81,
    SeriesEnd = 82,
    WheelPress = 83,     // joiner -> host
    WheelStop = 84,
    WorldInput = 85,     // joiner -> host
    WorldTick = 86,
    Music = 87,          // host -> all, in a match: u8 match id, str the song playing (below the data folder)
    // Editing together in a lobby (a map or world editor session instead of a match: CoEdit.h).
    // In this range so that the lobby hands them to NetGame, in any phase
    EditStart = 88,    // host -> joiner: u8 editor (0 map, 1 world): the session is on, join it
    EditData = 89,     // either way: a co-edit message (CoEdit.cpp), reliable or not
    // Joining a match in progress (NetGame, RollbackSession's JOINING); in this range too
    LateJoin = 90,     // joiner -> host: let me into the match being played
    LateConfig = 91,   // host -> joiner: u8 match id, u16 + config bytes (none: not now, then str why)
    LateAck = 92,      // joiner -> host: u8 match id, u8 ok, str why not
    LateTicks = 93,    // host -> joiner: u8 match id, u32 first tick, u16 count, count x (4 input bytes, u8 takeover mask),
                       // u32 the ticks the host has confirmed (the joiner has caught up once it has them all)
    JumpIn = 94,       // joiner -> host: u8 match id, u32 the frame it caught up to (S), u16 its round trip (ms)
    JumpInReply = 95,  // host -> joiner: u8 match id, i8 slot (-1: none free, it watches; -2: not yet, catch up more), u32 J, u32 S,
                       // u8 handovers + (u8 slot, u8 peer, u32 J, u32 S) each
    // Watching a replay together (the theater, NetGame's THEATER); in this range too
    TheaterStart = 96, // host -> joiner: str name, u32 size, u64 hash: the replay the host watches (its bytes follow)
    TheaterChunk = 97, // host -> joiner: u32 offset, u16 n, n bytes of it
    TheaterState = 98, // host -> all: u32 tick, u8 paused, u8 speed (an index of the theater's speeds)
    TheaterStop = 99,  // host -> all: the host left the replay: back to the lobby

    SkinInfo = 100,
    SkinRequest = 101,
    SkinBegin = 102,
    SkinChunk = 103,

    LobbyExtra = 104,
    SettingsRequest = 105,    // joiner -> host (only honored when everyone may change the settings)
    MenuSettings = 106,       // host -> all, in the lobby: u16 n, n bytes: the rules and options its menus have
                              // (MatchConfig.h's captureLobbySettings), shown on the others' settings screens
};

// The series messages are the range [SeriesBegin, SERIES_MSG_END)
constexpr uint8_t SERIES_MSG_END = 100;

constexpr size_t INPUT_HEADER_SIZE = 22;
constexpr uint8_t INPUT_RUNS = 0x80;    // in the frame count: the inputs are run-length coded
constexpr int MAX_INPUT_FRAMES_PER_PACKET = 120;

class ByteWriter {
public:
    ByteWriter(uint8_t* buffer, size_t capacity)
        : m_data(buffer), m_capacity(capacity) {}

    void u8(uint8_t v) { put(&v, 1); }
    void i8(int8_t v) { u8(static_cast<uint8_t>(v)); }
    void u16(uint16_t v) { uint8_t b[2] = {uint8_t(v), uint8_t(v >> 8)}; put(b, 2); }
    void i16(int16_t v) { u16(static_cast<uint16_t>(v)); }
    void u32(uint32_t v) { uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)}; put(b, 4); }
    void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
    void u64(uint64_t v) { u32(static_cast<uint32_t>(v)); u32(static_cast<uint32_t>(v >> 32)); }
    void f32(float v) { uint32_t bits; std::memcpy(&bits, &v, 4); u32(bits); }
    void str(std::string_view s) {
        const size_t n = s.size() > 255 ? 255 : s.size();
        u8(static_cast<uint8_t>(n));
        put(s.data(), n);
    }
    void bytes(const void* data, size_t size) { put(data, size); }

    size_t size() const { return m_size; }
    // False if anything didn't fit (the message is then incomplete)
    bool ok() const { return !m_overflow; }
    const uint8_t* data() const { return m_data; }

private:
    void put(const void* src, size_t n) {
        if (m_size + n > m_capacity) {
            m_overflow = true;
            return;
        }
        std::memcpy(m_data + m_size, src, n);
        m_size += n;
    }

    uint8_t* m_data;
    size_t m_capacity;
    size_t m_size = 0;
    bool m_overflow = false;
};

// Reads what ByteWriter wrote. Reading past the end yields zeros and makes
// ok() false, so a parser can read everything and check once.
class ByteReader {
public:
    ByteReader(const uint8_t* data, size_t size)
        : m_data(data), m_size(size) {}

    uint8_t u8() { uint8_t b = 0; get(&b, 1); return b; }
    int8_t i8() { return static_cast<int8_t>(u8()); }
    uint16_t u16() { uint8_t b[2] = {}; get(b, 2); return uint16_t(b[0] | (b[1] << 8)); }
    int16_t i16() { return static_cast<int16_t>(u16()); }
    uint32_t u32() { uint8_t b[4] = {}; get(b, 4); return uint32_t(b[0]) | (uint32_t(b[1]) << 8) | (uint32_t(b[2]) << 16) | (uint32_t(b[3]) << 24); }
    int32_t i32() { return static_cast<int32_t>(u32()); }
    uint64_t u64() { const uint64_t lo = u32(); return lo | (uint64_t(u32()) << 32); }
    float f32() { const uint32_t bits = u32(); float v; std::memcpy(&v, &bits, 4); return v; }
    std::string str() {
        const size_t n = u8();
        if (m_pos + n > m_size) {
            m_overflow = true;
            m_pos = m_size;
            return {};
        }
        std::string s(reinterpret_cast<const char*>(m_data + m_pos), n);
        m_pos += n;
        return s;
    }
    const uint8_t* bytes(size_t n) {
        if (m_pos + n > m_size) {
            m_overflow = true;
            m_pos = m_size;
            return nullptr;
        }
        const uint8_t* p = m_data + m_pos;
        m_pos += n;
        return p;
    }

    size_t remaining() const { return m_size - m_pos; }
    bool ok() const { return !m_overflow; }

private:
    void get(void* dst, size_t n) {
        if (m_pos + n > m_size) {
            m_overflow = true;
            std::memset(dst, 0, n);
            m_pos = m_size;
            return;
        }
        std::memcpy(dst, m_data + m_pos, n);
        m_pos += n;
    }

    const uint8_t* m_data;
    size_t m_size;
    size_t m_pos = 0;
    bool m_overflow = false;
};

// 64-bit FNV-1a, for file and data hashes (not cryptographic)
inline uint64_t fnv1a64(const void* data, size_t size, uint64_t hash = 0xcbf29ce484222325ull)
{
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; i++)
        hash = (hash ^ bytes[i]) * 0x100000001b3ull;
    return hash;
}

} // namespace rollback::net
