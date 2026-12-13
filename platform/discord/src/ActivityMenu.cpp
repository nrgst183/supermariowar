// The Discord Activity's part of MenuState: its lobby is its home. The first game in the Activity's
// room (the relay's: WebSocketTransport.h) hosts it, the others join; CPUs fill the empty places.
#include "GSMenu.h"

#include "CmdArgs.h"
#include "WebSocketTransport.h"
#include "menu/MainMenu.h"
#include "menu/MatchSelectionMenu.h"
#include "menu/SystemLinkMenu.h"
#include "rollback/NetGame.h"

#include <cstdio>
#include <string>

void MenuState::UpdateActivity()
{
    //(the lobby is the Activity's home: the main menu or the match types, wherever they'd show (the
    //start, Back from the map and rules, a match's end), are the lobby instead)
    if ((mCurrentMenu == mMainMenu.get() || mCurrentMenu == mMatchSelectionMenu.get()) &&
            !rollback::NetGame::instance().active())
        OpenActivityLobby();
    //(CPUs in the empty places; those who join take theirs, those who leave are CPUs again)
    if (rollback::NetGame::instance().isHost()) {
        rollback::NetLobby* lobby = rollback::NetGame::instance().lobby();
        if (lobby && lobby->phase() == rollback::NetLobby::Phase::Lobby) {
            int cpus = 0, empty = 0;
            for (int k = 0; k < 4; k++) {
                cpus += lobby->slot(k).kind == rollback::SlotKind::Cpu;
                empty += lobby->slot(k).kind == rollback::SlotKind::Empty;
            }
            if (empty > 0)
                lobby->setCpuCount(cpus + empty);
        }
        //(two of us opened the room's lobby at once: the relay took the other's; ours closes, and we join)
        const uint32_t roomHost = rollback::relay::hostId();
        if (lobby && lobby->phase() == rollback::NetLobby::Phase::Lobby && roomHost != 0 && roomHost != rollback::relay::selfId() &&
                !rollback::NetGame::instance().hasOthers() && rollback::NetGame::instance().access() != rollback::LobbyAccess::Nobody)
            LeaveLobbyQuietly();
    }
}

void MenuState::OpenActivityLobby()
{
    using namespace rollback;
    NetGame& net = NetGame::instance();
    if (!cmd::g_relayUrl.empty()) {
        relay::start(cmd::g_relayUrl, cmd::g_relayRoom.empty() ? std::string("default") : cmd::g_relayRoom);
        //(still connecting, or the room's host about to come back: next frame)
        if (relay::state() == relay::State::Connecting || relay::hostExpected())
            return;
        if (relay::state() == relay::State::Ready) {
            std::string error;
            const uint32_t host = relay::hostId();
            if (host == 0 || host == relay::selfId()) {
                //(the first one in: everyone else joins this lobby)
                if (OpenLobby(LobbyAccess::Internet, LobbyOrigin::Activity, error))
                    return;
            } else if (net.join("host", error)) {
                net.lobby()->setName(systemLinkPlayerName());
                mLobbyOrigin = LobbyOrigin::Activity;
                EnterOnlineLobby();
                return;
            }
            printf("activity: %s\n", error.c_str());
            return;    //(tried again next frame)
        }
        //(no relay: this computer's own lobby, then)
        static bool said = false;
        if (!said) {
            said = true;
            printf("activity: %s; playing on this computer only\n", relay::error().c_str());
        }
    }
    OpenLocalLobby(LobbyOrigin::Activity);
}

