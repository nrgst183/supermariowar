#pragma once

#include "InputFrame.h"
#include "MatchConfig.h"
#include "NetLobby.h"
#include "NetSeries.h"
#include "Replay.h"
#include "RollbackSession.h"
#include "Snapshot.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>

namespace cmd { struct NetArgs; }

namespace rollback {

// The rollback netplay inside the game: owns the connection (the transport
// and the lobby, NetLobby.h) and the session of the running match
// (RollbackSession), and connects them to the game. The menus and overlays
// use it as described by the MENU CONTRACT in NetLobby.h.
//
// SESSION LIFE: host() or join() -> the lobby (NetLobby) -> per match: the
// host captures the match its menus set up (MatchConfig) with the lobby's
// slots and sends it, every peer checks it (and downloads the map if it lacks
// it), the host sends START and every peer starts the match at frame 0 -> the
// match ends at a confirmed frame -> back to the lobby. A peer that leaves or
// times out in the middle of a match doesn't end it: the others agree on the
// frame from which the CPU plays its players and go on (LOST PEERS in
// RollbackSession.h; the overlay shows dropNotice()). It is out of the lobby
// (the host removes it). If the host is the one that is gone, the match goes
// on just the same, and the lobby is closed when it ends: there is no host
// migration (the host is the lobby's authority and the address the others
// joined; handing that over isn't worth its complexity for now).
//
// ONE FRAME ONLINE (GameplayState::update -> advance()):
//   receive everything that arrived -> RollbackSession::advanceFrame(): roll
//   back and re-simulate if a prediction was wrong, then run this frame's tick
//   (or wait), send the inputs -> flush the socket.
// The session calls back here to save/load snapshots (a ring of Snapshot,
// saveState/loadState), to run ticks (GameplayState::advanceTick, inside
// sim::ResimulationScope when re-simulating) and for checksums
// (peerChecksum).
//
// RECONNECTING. A lost connection doesn't throw us out (pump()):
//  - REJOIN: a joiner cut off from the host (or dropped by it, or by its match) tries to get back
//    into the same lobby, at the host's address, for a minute; back in, it gets its name, players,
//    teams and colors again, and joins the match being played (RollbackSession's REJOINING: its
//    own player back from the CPU).
//  - HOST MIGRATION: when the host is gone for every joiner (NetLobby's HOST MIGRATION), the
//    successor opens the lobby again at its own address, with the lobby's settings (mode, goal, map,
//    CPU players, input delay, who may change them), and the others join it there. A running match
//    is played to its end first.
// Meanwhile active() stays true and reconnecting() says so; the lobby being joined shows it.
//
// MATCH END (the irreversible part): after each tick, matchEndRequested()
// tells the session whether the new state asks to leave the match (the
// screen faded out for the end of the game, five seconds after game over,
// the --autotest frame limit). The session never runs past such a frame
// and only reports it once it is confirmed, so every peer leaves at the
// same frame, with the same final state (see RollbackSession.h).
// Who can join a lobby: nobody (a local game: no network at all), the local network (system
// link: found by the others' LAN games lists), or anyone (and the router's port is opened, UPnP)
enum class LobbyAccess : uint8_t { Nobody, Lan, Internet };

class NetGame : public ISessionCallbacks {
public:
    static NetGame& instance();

    // ---- lobby (menus; see the MENU CONTRACT in NetLobby.h)
    // Opens a lobby on a UDP port (0: DEFAULT_LOBBY_PORT), open to `access`. False with a message
    // on failure. (Nobody: no network is used, in any build: the lobby of a local game.)
    bool host(uint16_t port, std::string& error, LobbyAccess access = LobbyAccess::Internet);
    // Host: who can join now (opens or closes the network). Nobody only while nobody else is in.
    // False and why if it can't (the port is in use, ...).
    bool setAccess(LobbyAccess access, std::string& error);
    LobbyAccess access() const { return m_access; }
    // Whether another machine is in the lobby
    bool hasOthers() const;
    // Joins a lobby: "ip:port", "name:port", or just the address (DEFAULT_LOBBY_PORT)
    bool join(const std::string& address, std::string& error);
    // Leaves the lobby (the host closes it for everyone); in a match, leaves the match too
    void leave();
    // A lobby is open or being joined
    bool active() const;
    // The lobby ended (lobby()->statusText() says why), until the next host()/join()
    bool finished() const;
    bool isHost() const;
    // Getting back into the lobby, or into its new host's (see RECONNECTING)
    bool reconnecting() const { return m_reconnect.kind != Reconnect::Kind::None; }
    // We host the lobby because its host is gone (see RECONNECTING), and how many were in it then
    bool hostedAfterMigration() const { return (m_migratedMembers > 0 || m_reconnect.kind == Reconnect::Kind::Rehost) && isHost(); }
    int migratedMembers() const { return m_reconnect.kind == Reconnect::Kind::Rehost ? std::max(1, m_reconnect.members) : m_migratedMembers; }
    // The lobby (null if none was opened)
    NetLobby* lobby() { return m_lobby.get(); }
    // The host's router (UPnP, PortMapping.h): one line for the lobby screen ("" when nothing to
    // say); `good` tells whether friends can likely reach us
    std::string routerNote(bool& good) const;
    // This computer's address on its network (what the others on it join), e.g. "192.168.1.20";
    // empty without a network (or a network build)
    static std::string lanAddress();
    // The UDP port this computer's lobby is on (0: none)
    uint16_t lobbyPort() const;
    const NetLobby* lobby() const { return m_lobby.get(); }
    // Host: starts a match with the mode, map and settings the menus have
    // selected and the lobby's slots. It starts by itself once every peer
    // accepted it (the game then switches to the gameplay state); false with
    // a message if it can't start.
    bool startMatch(std::string& error);

    // ---- multi-match modes: tournament, tour, world (NetSeries.h; the
    // menus' part is MenuOnlineSeries.cpp)
    struct SeriesEvent {
        enum class Type : uint8_t { None, Begin, Screen, WheelPress, WheelStop, End };
        Type type = Type::None;
        int peer = -1;
        SeriesBeginMsg begin;      // Begin
        SeriesScreenMsg screen;    // Screen
        WheelStopMsg stop;         // WheelStop
        uint16_t step = 0;         // WheelPress
        std::string text;          // End: why ("" if it finished)
    };
    // A series runs (from SERIES_BEGIN until it ended)
    bool seriesActive() const { return m_series.active; }
    const SeriesSlots& seriesSlots() const { return m_series.slots; }
    uint32_t seriesSeed() const { return m_series.seed; }
    // Host: starts a series of game_values.matchtype with the lobby's
    // players; `begin` gets the rest (the file, its hash) from the caller.
    // Fills in the players, the settings and the seed, and sends it.
    bool beginSeries(SeriesBeginMsg& begin, std::string& error);
    // Every peer, once the menus have set the series up from `begin`
    void seriesSetUp(const SeriesBeginMsg& begin);
    // The series is over: the host tells everybody (reason "" if it
    // finished). Prints the final standings.
    void endSeries(const std::string& reason);
    bool pollSeriesEvent(SeriesEvent& event);
    // Host: the screen it shows now
    void sendSeriesScreen(const SeriesScreenMsg& screen);
    // Joiner: asks the host to stop the bonus wheel; host: the stopped wheel
    void sendWheelPress(uint16_t step);
    void sendWheelStop(const WheelStopMsg& stop);
    // The match's music: the host's game picks the songs and tells the others (`song`: its path below
    // the data folder); a joiner plays the host's (hostSong(): "" until the host said, this match)
    void sendMusic(const std::string& song);
    std::string hostSong() const { return m_hostSongMatch == m_matchId ? m_hostSong : std::string(); }
    // The world map lockstep: a new screen (epoch), with these human slots
    void worldBegin(uint16_t epoch, uint8_t humanMask);
    bool worldActive() const { return m_world.active(); }
    // Our players' keys for this frame (by slot); true with the next tick
    // to run, if one is ready (the host sends it to the others)
    bool worldStep(const std::array<uint8_t, SERIES_SLOTS>& localKeys, WorldTickMsg& tick);
    size_t worldPending() const { return m_world.pending(); }
    uint32_t worldTicksRun() const { return m_world.ticksRun(); }
    // After a series match: its results are in game_values (prints modesum)
    void seriesResultsApplied();
    // Host: the players of peers that left the lobby become CPU players
    void seriesSyncPeers();
    // The series ended and its last screen is done: prints the final state (modesum)
    void printSeriesFinal();

    // Host: a joiner's request to change the match settings (only while the host allows it, see
    // NetLobby::settingsEveryone()); the menus apply it to their widgets, last one wins
    struct SettingRequest {
        int peer = -1;
        int what = 0;     // NetLobby::SETTING_*
        int value = 0;
        std::string text;
    };
    bool popSettingRequest(SettingRequest& request);

    // ---- in a match (overlays)
    struct WaitInfo {
        bool waiting = false;    // the match waits for late inputs
        uint8_t peers = 0;       // bit p: from peer p (name: lobby()->peer(p).name)
        uint32_t waitingMs = 0;  // since when
    };
    WaitInfo waitInfo() const;
    // Round trip to a peer (the session's measure during a match), -1 if unknown
    int peerPingMs(int peer) const;
    // The running match's statistics (rollbacks, stalls...), null outside a match
    // This match's first desync (the frame, -1: none): the machines' games went different ways
    // (shown in the match: a console's log can't be read)
    int desyncFrame() const { return m_inMatch && m_desyncMatch == m_matchId ? m_desyncFrame : -1; }
    int desyncPeer() const { return m_desyncPeer; }
    const RollbackSession::Stats* matchStats() const { return (m_inMatch && m_session) ? &m_session->stats() : nullptr; }
    // The input delay of the running (or next) match
    int inputDelay() const;
    // Why the last match was aborted ("" if it ended normally)
    const std::string& lastMatchError() const { return m_lastMatchError; }
    // The latest "X disconnected" (or "X joined") of the running match
    // (empty if none), and how long ago it happened
    struct DropNotice {
        std::string text;
        uint32_t ageMs = 0;
    };
    DropNotice dropNotice() const;

    // ---- main loop
    // From main: hosts or joins if the command line asks for it (once).
    // False on failure (the message is printed).
    bool init(const cmd::NetArgs& args);
    void shutdown();
    // Handles network events; call once per main loop iteration
    void pump();

    // ---- editing together in the lobby (CoEdit.h)
    // Host: what the lobby does instead of matches: 0 matches, 1 the map editor, 2 the world editor;
    // `running` while the host is in it, and the document's name (the lobby and the games list show them)
    void setEditActivity(int editor, bool running, const std::string& document);
    int editActivity() const { return m_editActivity; }
    // EditStart and EditData messages go to `handler` (their bytes are only valid during the call)
    using EditHandler = std::function<void(int peer, const uint8_t* data, size_t size)>;
    void setEditHandler(EditHandler handler) { m_editHandler = std::move(handler); }

    // ---- --autotest
    // Host: every peer the command line waits for is in the lobby and ready,
    // and the round trips are measured
    bool readyForMatch() const;
    // Host: closes the lobby (after matchDrained(), so that every peer can finish the last match)
    void endSession(const std::string& reason);
    // Every peer has every input it needs to finish the last match
    bool matchDrained();
    // Everything is sent: the process may exit
    bool canQuit();

    // ---- gameplay
    bool inMatch() const { return m_inMatch; }
    // A peer the running match has lost (left, or its connection is gone): no ping to show for it
    bool peerLost(int peer) const;
    // The host's pause: every peer stops at the same frame (RollbackSession's PAUSE). The host
    // pauses and resumes; held() is true on every peer while the match stands still there
    void setPaused(bool paused);
    // Host: ends the running match for everyone (at a frame a little ahead, the same on every machine);
    // all go back to the lobby, as after a match
    void endMatchForEveryone();

    // THEATER: watching a replay together. The host plays a replay in the theater; it is sent to
    // everyone in the lobby (and whoever joins meanwhile), each plays it on its own machine (a
    // replay plays the same everywhere) and follows the host's place in it, pause and speed. The
    // host leaving it: everyone back to the lobby.
    // Host: the replay (its file) is watched together now; its place in it (each frame); left it
    bool startTheater(const std::string& replayFile);
    void theaterPlace(int tick, bool paused, int speed);
    void stopTheater();
    bool hostingTheater() const { return m_theater.hosting; }
    // Joiner: the host's replay is here (its file), to be watched (once: taken); watching it, the host's
    // place in it (false: nothing heard yet), and whether the host left it (once: taken)
    bool takeTheaterReplay(std::string& file);
    bool watchingTheater() const { return m_theater.watching; }
    void setWatchingTheater(bool on) { m_theater.watching = on; }
    bool theaterHostPlace(int& tick, bool& paused, int& speed) const;
    bool takeTheaterStopped();
    bool endingMatch() const { return m_inMatch && m_endAtFrame >= 0; }
    bool held() const;
    // The frame the host's pause holds at (-1: none): run-ahead stops there
    int holdFrame() const;
    uint8_t matchId() const { return m_matchId; }
    struct Outcome {
        int ticks = 0;
        bool ended = false;     // the match is over (confirmed)
        bool failed = false;    // aborted: a peer left or timed out
    };
    Outcome advance(const InputFrame& localInput);
    // The local player leaves (exit dialog): leaves the lobby too
    void leaveMatch(const char* reason);
    // GameplayState left the match (back to the menus)
    void onMatchLeft();
    bool isLocalSlot(int slot) const;
    // Controllers unplugged during the match, by slot (the score panels show it): ours, told to the
    // others when it changes (and again every few seconds while one is out, for anyone who joined since);
    // theirs as their machines said. Not part of the simulation: only shown.
    void setLocalPadsMissing(uint8_t slotMask, uint32_t nowMs);
    uint8_t padsMissing() const;
    // ---- joining a match in progress (RollbackSession's JOINING)
    // A joiner in the lobby while a match is played: catch up on it, then play a CPU's player (or
    // watch, if there's none)
    void joinMatchInProgress();
    // Asked to join the match being played, and not in it yet (catching up, or waiting)
    bool joiningMatch() const { return m_late != Late::None && !m_inMatch; }
    // Watching the match (caught up on its confirmed inputs; no player of ours)
    bool spectating() const { return m_inMatch && m_spectating; }
    // A CPU player's slot that someone who joined the match plays
    bool slotHandedOver(int slot) const;
    // The skin file of a slot's player in the match ("": a CPU's, or not here)
    std::string matchSkinPath(int slot) const;
    // The peer whose inputs drive the slot in the running match (-1: none, a CPU's, or no match)
    int slotPeer(int slot) const;
    // The name of the player of a slot in the current (or last) match: its
    // peer's name at the start, "" for CPU and empty slots
    std::string slotPlayerName(int slot) const;
    int localPeer() const;

    // ISessionCallbacks
    void saveState(int frame) override;
    void loadState(int frame) override;
    bool advance(const InputFrame& input, bool resimulating) override;
    uint64_t checksum() override;
    void takeOverSlots(uint8_t slotMask) override;
    void handOverSlots(uint8_t slotMask) override;
    int connectionOf(int peer) override;
    void onConfirmedChecksum(int frame, uint64_t sum) override;
    void onDesync(int frame, int peer, uint64_t local, uint64_t remote) override;

private:
    NetGame() = default;

    bool open(bool asHost, uint16_t port, const std::string& joinHost, uint16_t joinPort, LobbyAccess access, std::string& error);
    std::unique_ptr<IMeshTransport> createNetwork(bool asHost, uint16_t port, std::string& error) const;
    void openRouterPort(uint16_t port);
    void handle(const LobbyGameEvent& event, uint32_t nowMs);
    void handleMessage(int peer, const uint8_t* data, size_t size, uint32_t nowMs);
    void processConfig();
    void recheckConfig();
    void hostUpdateStart(uint32_t nowMs);
    void abortStart(int culprit, const std::string& reason);
    void returnToLobby(const std::string& abortReason);
    void beginMatch();
    // Reconnecting (see RECONNECTING)
    void planReconnect(uint32_t nowMs);
    void beginReconnect(int kind, const std::string& host, uint16_t port, uint32_t forMs, bool joinMatch, const std::string& why, uint32_t nowMs);
    void updateReconnect(uint32_t nowMs);
    void restoreAfterReconnect(uint32_t nowMs);
    void endMatchToReconnect();
    // Joining a match in progress
    void hostLateUpdate(uint32_t nowMs);
    void hostJumpIn(int peer, int start, int rttMs, uint32_t nowMs);
    void startLateMatch();
    void spectate(Outcome& outcome);
    void beginLateSession(int slot, int from, int start, const std::array<SessionConfig::Handover, INPUT_MAX_PLAYERS>& handovers,
        const std::array<int, net::MAX_PEERS>& drops);
    void applyHandovers(uint32_t nowMs);
    void endMatchHere(Outcome& outcome);
    void applyLobbySlots(std::array<int8_t, INPUT_MAX_PLAYERS>& peerOfSlot);
    void updateMatchInfo(uint32_t nowMs);
    void updateSkins(uint32_t nowMs);
    void updateMapCheck();
public:
    static bool mapDownloadsOn();
private:
    std::string peerName(int peer) const;
    void printStats(bool final);
    bool matchEndRequested() const;
    uint8_t matchPeers() const;
    void updateLostPeers(uint32_t nowMs);
    void onSessionFailed();
    void handleSeriesMessage(int peer, const uint8_t* data, size_t size);
    void seriesPeerGone(int peer);
    void seriesUpdate();
    void addSeriesEvent(const SeriesEvent& event);
    void applySeriesSlots(std::array<int8_t, INPUT_MAX_PLAYERS>& peerOfSlot);
    void sendSeries(int peer, const net::ByteWriter& w);

    struct Reconnect {
        enum class Kind : uint8_t { None, Rejoin, Rehost, JoinNewHost };
        Kind kind = Kind::None;
        std::string host;          // Rejoin, JoinNewHost: where
        uint16_t port = 0;         // ... its port; Rehost: our own
        uint32_t sinceMs = 0;
        uint32_t untilMs = 0;      // gives up then
        uint32_t forMs = 0;        // ... that long after our match ended (or after it began, without one)
        int members = 0;           // how many were in the lobby (Rehost: the ones we wait for)
        uint32_t nextTryMs = 0;    // the next attempt (0: one is under way)
        int attempts = 0;
        bool joinMatch = false;    // back in: join the match being played (our player back)
        uint32_t backMs = 0;       // when we got back in (0: not yet)
        bool settingsDone = false;
        bool slotsDone = false;
        std::string why;           // what happened (the lobby's line meanwhile)
        // What the lobby had
        std::string name;
        int localPlayers = 1;
        std::array<uint8_t, MAX_LOCAL_PLAYERS> team {};
        std::array<uint8_t, MAX_LOCAL_PLAYERS> color {};
        int cpuCount = 0;
        int inputDelay = -1;       // -1: automatic
        bool everyone = false;
        int modeId = -1;
        int goal = 0;
        std::string mapName;
    };
    Reconnect m_reconnect;
    int m_migratedMembers = 0;      // (hostedAfterMigration)
    std::string m_joinedHost;       // the host's address we joined (REJOIN), and its port
    uint16_t m_joinedPort = 0;

    std::unique_ptr<SwitchableTransport> m_transport;
    LobbyAccess m_access = LobbyAccess::Internet;
    uint16_t m_hostPort = 0;   // the port a host's lobby opens (or opened) the network on
    std::unique_ptr<NetLobby> m_lobby;
    std::unique_ptr<RollbackSession> m_session;
    bool m_cliDone = false;
    bool m_inMatch = false;    // from START until the match ended or was aborted

    MatchConfig m_config;
    uint8_t m_matchId = 0;
    int m_endAtFrame = -1;     // the host ended the match: it ends at this frame (-1: it doesn't)

    struct Theater {
        //(host)
        bool hosting = false;
        std::string name;
        std::vector<uint8_t> bytes;
        uint64_t hash = 0;
        uint8_t started = 0;                         // the peers told (TheaterStart sent)
        std::array<uint32_t, net::MAX_PEERS> sent {};    // the bytes sent to each
        int lastTick = -1;
        bool lastPaused = false;
        int lastSpeed = -1;
        uint32_t lastStateMs = 0;
        //(joiner)
        std::vector<uint8_t> incoming;
        uint32_t size = 0;
        uint64_t incomingHash = 0;
        bool receiving = false;
        std::string file;            // the replay, saved, to be watched (taken)
        bool watching = false;
        bool haveState = false;
        int hostTick = 0;
        bool hostPaused = false;
        int hostSpeed = 2;
        uint32_t stateMs = 0;
        bool stopped = false;
    } m_theater;
    void updateTheater(uint32_t nowMs);
    void handleTheaterMessage(int peer, const uint8_t* data, size_t size, uint32_t nowMs);
    int m_desyncFrame = -1;
    int m_desyncPeer = -1;
    uint8_t m_desyncMatch = 0;
    std::string m_hostSong;          // joiner: the song the host's match plays, and that match
    uint8_t m_hostSongMatch = 0xFF;
    uint8_t m_localPads = 0;            // our slots' controllers unplugged (setLocalPadsMissing), that match
    uint8_t m_localPadsMatch = 0xFF;
    uint32_t m_padsSentMs = 0;
    std::array<uint8_t, net::MAX_PEERS> m_peerPads {};    // each peer's said slots, and its match
    std::array<uint8_t, net::MAX_PEERS> m_peerPadsMatch {};
    int m_matchesStarted = 0;
    // Host: the match being started
    uint8_t m_ackedMask = 0;
    uint32_t m_startMs = 0;
    bool m_startSent = false;      // the host: Start sent, its own match begins at m_beginAtMs (as the farthest
    uint32_t m_beginAtMs = 0;      // peer gets it: half the worst round trip on)
    std::shared_ptr<const std::vector<uint8_t>> m_mapFile;
    // Joiner: the config of the next match
    bool m_pendingConfig = false;    // arrived, not checked yet (e.g. during the end of the last match)
    std::vector<uint8_t> m_configBytes;
    bool m_configAccepted = false;   // acknowledged, waiting for START
    bool m_waitingForMap = false;    // downloading its map

    bool m_wasClosed = false;
    uint32_t m_closeMs = 0;
    uint32_t m_matchEndMs = 0;
    uint32_t m_lastInfoMs = 0;
    int m_editActivity = 0;
    bool m_editRunning = false;
    std::string m_editDocument;
    EditHandler m_editHandler;
    std::deque<SettingRequest> m_settingRequests;
    bool m_skinsAnnounced = false;   // our skins were handed to the lobby
    uint64_t m_skinKey = 0;          // the skin ids they were made from (and how many)
    uint64_t m_skinSeenKey = 0;      // the skin ids now (sent once they settle: flipping through them)
    uint32_t m_skinSeenMs = 0;       // when they last changed
    uint32_t m_skinSentMs = 0;       // when ours were last sent
    std::string m_mapCheckKey;       // the lobby's map and our map downloads setting, when last checked
    uint32_t m_skinRevision = 0;     // of the lobby: when it changes, a running match reloads the sprites
    std::string m_closeAfterMatch;   // the host closed the lobby during the match
    std::string m_abortText;         // why the running match is being aborted
    std::string m_lastMatchError;

    struct Series {
        bool active = false;
        uint8_t matchType = 0;
        uint32_t seed = 0;
        SeriesSlots slots;
        int matches = 0;                 // matches of the series that ended
        uint64_t localStateHash = 0;     // joiner: its series state when the next config arrived
        bool startRetried = false;
        bool endPending = false;         // joiner: SERIES_END arrived, the world map has ticks to run first
        std::string endReason;
    };
    Series m_series;
    WorldLockstep m_world;
    std::deque<SeriesEvent> m_seriesEvents;

    bool m_waiting = false;
    uint8_t m_waitPeers = 0;
    uint32_t m_waitStartMs = 0;

    // Lost peers of the running match (see updateLostPeers)
    std::array<std::string, net::MAX_PEERS> m_matchNames;    // the names at the start
    uint8_t m_lostSeen = 0;       // the lost peers already handled
    uint8_t m_dropsSeen = 0;      // the lost peers whose drop frame was already announced
    std::string m_dropNotice;
    uint32_t m_dropNoticeMs = 0;

    // Joining a match in progress (the host's view of each joiner; ours)
    struct LateJoiner {
        bool streaming = false;    // it has the config: the confirmed ticks go to it
        int sent = 0;              // ticks sent so far
    };
    std::array<LateJoiner, net::MAX_PEERS> m_lateJoiners {};
    enum class Late : uint8_t { None, Asked, Accepted, Watching, Jumping, Playing };
    Late m_late = Late::None;
    std::vector<uint8_t> m_lateConfigBytes;
    std::vector<replay::TickRecord> m_lateTicks;    // the match's confirmed ticks, from the host
    int m_lateHostFrame = 0;                          // ... how many it had confirmed when it sent the last ones
    bool m_spectating = false;
    bool m_lateWantsPlay = true;
    // WATCHING: a joiner with no players of its own isn't in the matches; it watches each, as one joined
    // late watches (the host's confirmed ticks), from its start
    void watchMatchInProgress();
    uint8_t m_handApplied = 0;    // handovers whose player's name and skin are shown

    static constexpr int MAX_PREDICTION = 10;   // frames the match may run ahead of the confirmed inputs
    static constexpr int SNAPSHOT_RING = MAX_PREDICTION + 2;
    std::array<Snapshot, SNAPSHOT_RING> m_snapshots;

    struct Timing {
        double updateSeconds = 0;
        double maxUpdateSeconds = 0;
        int64_t updates = 0;
        double simSeconds = 0;
        int64_t simTicks = 0;
        double saveSeconds = 0;
        int64_t saves = 0;
        double loadSeconds = 0;
        int64_t loads = 0;
        uint32_t startMs = 0;
        int64_t lastBytes = 0;
        uint32_t lastStatsMs = 0;
        int64_t lastRollbacks = 0;
    };
    Timing m_timing;
};

} // namespace rollback
