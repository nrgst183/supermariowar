#include "OnlineLobbyMenu.h"

#include "ResourceManager.h"
#include "rollback/NetGame.h"
#include "ui/MI_MenuPanel.h"
#include "ui/MI_Button.h"
#include "ui/MI_Image.h"
#include "ui/MI_LobbyWidgets.h"
#include "ui/MI_SelectField.h"
#include "ui/MI_Text.h"
#include "ui/MI_SwitchField.h"

#include <cctype>
#include <format>


namespace {
constexpr int PENDING_FRAMES = 60;    // a change reaches the host and comes back in LOBBY_STATE

rollback::NetLobby* lobbyOrNull()
{
    return rollback::NetGame::instance().lobby();
}

std::string capitalized(std::string text)
{
    if (!text.empty())
        text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
    return text;
}

bool contains(const std::string& text, const char* part)
{
    return text.find(part) != std::string::npos;
}

constexpr short FIELD_X = 70;
constexpr short FIELD_W = 500;
constexpr short FIELD_INDENT = 200;
} // namespace


UI_OnlineLobbyMenu::UI_OnlineLobbyMenu()
    : UI_Menu()
{
    miScene = new MI_LobbyScene();

    // The team and character selection, with the buttons where the original has "Continue"
    miTeam = new MI_OnlineTeamSelect(112, 78);
    miTeam->SetAutoModify(true);
    // Under it: who can join (the lobby is local until it's opened to the others), the options
    // and Continue
    //(a switch: off, a game on this machine; on, others can join over the network)
    miWhoCanJoin = new MI_SwitchField<short>(&rm->spr_selectfield, 40, 298, "Online", 238, 98);
    miWhoCanJoin->add("Off", static_cast<short>(rollback::LobbyAccess::Nobody));
#ifndef NETWORK_DISABLED
#ifdef SMW_XBOX
    miWhoCanJoin->add("On", static_cast<short>(rollback::LobbyAccess::Lan));
#else
    miWhoCanJoin->add("LAN", static_cast<short>(rollback::LobbyAccess::Lan));
    miWhoCanJoin->add("Net", static_cast<short>(rollback::LobbyAccess::Internet));    //(the Internet: "Internet" doesn't fit beside the slider)
#endif
#endif
    miWhoCanJoin->setItemChangedCode(MENU_CODE_ONLINE_LOBBY_CHANGED);
    miOptionsButton = new MI_LobbyButton(&rm->spr_selectfield, 290, 298, "Options", 140, false);
    miOptionsButton->SetCode(MENU_CODE_ONLINE_OPTIONS);
    miContinueButton = new MI_LobbyButton(&rm->spr_selectfield, 442, 298, "Continue", 158, true);
    miContinueButton->SetCode(MENU_CODE_ONLINE_MATCH_SETTINGS);

    // The options page: the players, and the settings that are rarely touched
    miLocalPlayers = new MI_SelectField<short>(&rm->spr_selectfield, FIELD_X, 110, "My players", FIELD_W, FIELD_INDENT);
    //(none: the CPUs play each other, a game on this machine)
    miLocalPlayers->add("0 (CPUs only)", 0);
    for (short n = 1; n <= rollback::MAX_LOCAL_PLAYERS; n++)
        miLocalPlayers->add(std::to_string(n), n);
    miLocalPlayers->setItemChangedCode(MENU_CODE_ONLINE_LOBBY_CHANGED);

    miCpuPlayers = new MI_SelectField<short>(&rm->spr_selectfield, FIELD_X, 146, "CPU players", FIELD_W, FIELD_INDENT);
    for (short n = 0; n <= 4; n++)
        miCpuPlayers->add(std::to_string(n), n);
    miCpuPlayers->setItemChangedCode(MENU_CODE_ONLINE_LOBBY_CHANGED);

    miInputDelay = new MI_SelectField<short>(&rm->spr_selectfield, FIELD_X, 182, "Input delay", FIELD_W, FIELD_INDENT);
    miInputDelay->setItemChangedCode(MENU_CODE_ONLINE_LOBBY_CHANGED);
    RebuildDelayItems(2);

    miEveryone = new MI_SelectField<short>(&rm->spr_selectfield, FIELD_X, 218, "Match settings", FIELD_W, FIELD_INDENT);
    miEveryone->add("Host only", 0);
    miEveryone->add("Everyone can change", 1);
    miEveryone->setItemChangedCode(MENU_CODE_ONLINE_LOBBY_CHANGED);

    miKickWho = new MI_SelectField<short>(&rm->spr_selectfield, FIELD_X, 254, "Kick player", FIELD_W, FIELD_INDENT);
    miKickWho->add("-", -1);

    miKickButton = new MI_LobbyButton(&rm->spr_selectfield, FIELD_X, 292, "Kick", 200, false);
    miKickButton->SetCode(MENU_CODE_ONLINE_KICK);
    //(the host: a replay from the match history, everyone in the lobby watching it too)
    miTheaterButton = new MI_LobbyButton(&rm->spr_selectfield, FIELD_X + 220, 292, "Watch a replay", 260, false);
    miTheaterButton->SetCode(MENU_CODE_ONLINE_THEATER);

    // What only the host can change says so
    const short tagY[4] = {154, 190, 226, 262};
    for (int i = 0; i < 4; i++)
        miHostTag[i] = new MI_LockTag(FIELD_X + FIELD_W - 16, tagY[i], "Host");

    // Confirmation dialog (leave the lobby, kick a player)
    miDialogImage = new MI_DialogBox();
    miDialogLine1 = new MI_HeaderText("Leave the lobby?", 320, 195);
    miDialogLine2 = new MI_HeaderText("", 320, 220);
    miDialogYes = new MI_Button(&rm->spr_selectfield, 235, 250, "Yes", 80, TextAlign::CENTER);
    miDialogYes->SetCode(MENU_CODE_ONLINE_LEAVE_YES);
    miDialogNo = new MI_Button(&rm->spr_selectfield, 325, 250, "No", 80, TextAlign::CENTER);
    miDialogNo->SetCode(MENU_CODE_ONLINE_LEAVE_NO);

    // After a match: "Play again?" (NetLobby's REMATCH VOTE), a panel over the team box
    //(the team box's place, all of it: the choices, then who it waits for or what starts)
    miVotePanel = new MI_MenuPanel(104, 82, 432, 200, "Play again?");
    miVotePanel->SetNoteSource([this]() { return m_voteNote; });
    miVoteRematch = new MI_VoteChoice(128, 124, 384, 136, "Rematch", rollback::NetLobby::VOTE_REMATCH);
    miVoteRematch->SetCode(MENU_CODE_ONLINE_VOTE_REMATCH);
    miVoteNext = new MI_VoteChoice(128, 160, 384, 136, "Next map", rollback::NetLobby::VOTE_NEXT_MAP);
    miVoteNext->SetCode(MENU_CODE_ONLINE_VOTE_NEXT_MAP);
    miVoteNext->SetValue("The next one");
    miVoteLine = new MI_HeaderText("", 320, 210);
    miVoteHint = new MI_Text("Everyone votes - a tie is a rematch", 320, 240, 0, false, TextAlign::CENTER);

    AddNonControl(miScene);

    // Team page: the selection, and below it the buttons (down from the selection once ready)
    AddControl(miTeam, nullptr, miContinueButton, nullptr, nullptr);
    AddControl(miWhoCanJoin, miTeam, nullptr, nullptr, miOptionsButton);
    AddControl(miOptionsButton, miTeam, nullptr, miWhoCanJoin, miContinueButton);
    AddControl(miContinueButton, miTeam, nullptr, miOptionsButton, nullptr);
    miTeam->SetLeaveDown([this]() { Focus(miContinueButton); });

    // Options page
    AddControl(miLocalPlayers, nullptr, miCpuPlayers, nullptr, nullptr);
    AddControl(miCpuPlayers, miLocalPlayers, miInputDelay, nullptr, nullptr);
    AddControl(miInputDelay, miCpuPlayers, miEveryone, nullptr, nullptr);
    AddControl(miEveryone, miInputDelay, miKickWho, nullptr, nullptr);
    AddControl(miKickWho, miEveryone, miKickButton, nullptr, nullptr);
    AddControl(miKickButton, miKickWho, nullptr, nullptr, miTheaterButton);    //(B, or the footer's "back": back to the team)
    AddControl(miTheaterButton, miKickWho, nullptr, miKickButton, nullptr);
    for (MI_LockTag* tag : miHostTag)
        AddNonControl(tag);

    AddNonControl(miDialogImage);
    AddNonControl(miDialogLine1);
    AddNonControl(miDialogLine2);
    AddControl(miDialogYes, nullptr, nullptr, nullptr, miDialogNo);
    AddControl(miDialogNo, nullptr, nullptr, miDialogYes, nullptr);

    miDialogImage->setVisible(false);
    miDialogLine1->setVisible(false);
    miDialogLine2->setVisible(false);
    miDialogYes->setVisible(false);
    miDialogNo->setVisible(false);

    AddNonControl(miVotePanel);
    AddNonControl(miVoteLine);
    AddNonControl(miVoteHint);
    AddControl(miVoteRematch, nullptr, miVoteNext, nullptr, nullptr);
    AddControl(miVoteNext, miVoteRematch, nullptr, nullptr, nullptr);
    ShowVote(false);

    setInitialFocus(miTeam);
    SetCancelCode(MENU_CODE_ONLINE_LEAVE);
    ShowPage(Page::Team);
}

void UI_OnlineLobbyMenu::RebuildDelayItems(int autoDelay)
{
    m_delayAuto = autoDelay;
    miInputDelay->clear();
    miInputDelay->add(std::format("Auto ({})", autoDelay), -1);
    for (short delay = 0; delay <= 6; delay++)
        miInputDelay->add(std::to_string(delay), delay);
    miInputDelay->setCurrentIndex(0);
}

// The kick field lists the players of the other computers
void UI_OnlineLobbyMenu::RebuildKickItems()
{
    const rollback::NetLobby* lobby = lobbyOrNull();
    std::string signature;
    if (lobby)
        for (int p = 1; p < rollback::net::MAX_PEERS; p++)
            if (lobby->peer(p).present)
                signature += std::format("{}:{};", p, lobby->peer(p).name);
    if (signature == m_kickSignature)
        return;
    m_kickSignature = signature;

    miKickWho->clear();
    miKickWho->add("-", -1);
    if (lobby)
        for (int p = 1; p < rollback::net::MAX_PEERS; p++)
            if (lobby->peer(p).present)
                miKickWho->add(std::string(lobby->peer(p).name), static_cast<short>(p));
    miKickWho->setCurrentIndex(0);
}

void UI_OnlineLobbyMenu::Focus(UI_Control* control)
{
    if (m_currentFocus == control)
        return;
    if (m_currentFocus) {
        m_currentFocus->Modify(false);
        m_currentFocus->Select(false);
    }
    m_currentFocus = control;
    fModifyingItem = m_currentFocus ? m_currentFocus->Select(true) : false;
}

void UI_OnlineLobbyMenu::ShowPage(Page page)
{
    m_page = page;
    const bool team = page == Page::Team;
    const rollback::NetLobby* lobby = lobbyOrNull();
    const bool joining = !lobby || lobby->phase() == rollback::NetLobby::Phase::Joining;

    miTeam->setVisible(team && !joining);
    miWhoCanJoin->setVisible(team && !joining);
    miOptionsButton->setVisible(team && !joining);
    miContinueButton->setVisible(team && !joining);
    for (UI_Control* control : std::initializer_list<UI_Control*> {miLocalPlayers, miCpuPlayers, miInputDelay, miEveryone, miKickWho, miKickButton, miTheaterButton})
        control->setVisible(!team && !joining);
    for (MI_LockTag* tag : miHostTag)
        tag->setVisible(!team && !joining);
    miScene->SetTitle(joining ? "Online" : team ? "Team and Character Selection" : "Lobby Options");
    miScene->SetOptionsPage(!team && !joining);

    SetCancelCode(team ? MENU_CODE_ONLINE_LEAVE : MENU_CODE_ONLINE_OPTIONS_BACK);
    if (m_dialog == Dialog::None)
        Focus(team ? static_cast<UI_Control*>(miTeam) : FirstOption());
    m_layoutHost = m_layoutJoining = -1;
}

void UI_OnlineLobbyMenu::Open(bool fresh)
{
    m_notice.clear();
    m_layoutHost = -1;
    m_layoutJoining = -1;
    m_pendingPlayers = m_pendingCpus = m_pendingDelay = m_pendingEveryone = 0;
    m_kickSignature = "?";

    if (m_dialog != Dialog::None)
        CloseDialog();

    if (fresh)
        miTeam->Reset();
    ShowPage(Page::Team);
    Sync();
}

void UI_OnlineLobbyMenu::SetNotice(std::string text)
{
    m_notice = std::move(text);
}

// What there is on screen: joining shows only the status; the host's button goes to the match type and
// game settings, the others' to a look at them; the options only the host can change look disabled
void UI_OnlineLobbyMenu::ApplyLayout(bool host, bool joining)
{
    if (m_layoutHost == static_cast<int>(host) && m_layoutJoining == static_cast<int>(joining))
        return;
    m_layoutHost = host;
    m_layoutJoining = joining;

    miScene->SetJoining(joining);
    const bool team = m_page == Page::Team;
    miScene->SetTitle(joining ? "Online" : team ? "Team and Character Selection" : "Lobby Options");
    miScene->SetOptionsPage(!team && !joining);
    miTeam->setVisible(team && !joining);
    miWhoCanJoin->setVisible(team && !joining);
    miOptionsButton->setVisible(team && !joining);
    miContinueButton->setVisible(team && !joining);
    for (UI_Control* control : std::initializer_list<UI_Control*> {miLocalPlayers, miCpuPlayers, miInputDelay, miEveryone, miKickWho, miKickButton, miTheaterButton})
        control->setVisible(!team && !joining);
    for (MI_LockTag* tag : miHostTag)
        tag->setVisible(!team && !joining && !host);

    miContinueButton->SetName(host ? "Continue" : "Settings");
    miContinueButton->SetCode(host ? MENU_CODE_ONLINE_MATCH_SETTINGS : MENU_CODE_ONLINE_VIEW_SETTINGS);

    for (UI_Control* control : std::initializer_list<UI_Control*> {miWhoCanJoin, miCpuPlayers, miInputDelay, miEveryone, miKickWho, miKickButton})
        control->SetLocked(!host);

    // While joining the leave dialog is the only thing to do: the cancel button leaves right away
    if (joining) {
        Focus(nullptr);
        SetCancelCode(MENU_CODE_ONLINE_LEAVE);
    }
}

// What Sync's parts look at: the lobby's state this frame
struct UI_OnlineLobbyMenu::LobbyView {
    rollback::NetLobby& lobby;
    rollback::NetGame& net;
    rollback::NetLobby::Phase phase;
    int local = -1;       // this machine's peer (-1: none yet)
    bool host = false;
    bool joining = false;
    bool inLobby = false;
    bool localGame = false;    // the host's lobby that nobody can join (a game on this machine)
    bool editing = false;      // a lobby that edits together: its button opens the editor, or goes into the host's
    std::string why {};   // the host: why the match can't start yet
    bool canStart = false;
};

void UI_OnlineLobbyMenu::Sync()
{
    rollback::NetLobby* lobby = lobbyOrNull();
    if (!lobby)
        return;
    if (m_dialog == Dialog::Vote)
        SyncVote();

    using Phase = rollback::NetLobby::Phase;

    rollback::NetGame& net = rollback::NetGame::instance();
    LobbyView v {*lobby, net, lobby->phase(), lobby->localPeer()};
    v.host = lobby->isHost();
    v.joining = v.phase == Phase::Joining;
    v.inLobby = v.phase == Phase::Lobby;
    v.localGame = v.host && net.access() == rollback::LobbyAccess::Nobody;
    v.editing = v.host ? net.editActivity() != 0 : rollback::isEditorModeId(lobby->modeId());
    v.canStart = v.host && v.inLobby && lobby->canStart(v.why);

    ApplyLayout(v.host, v.joining);
    if (!v.joining && !m_currentFocus && m_dialog == Dialog::None)
        Focus(m_page == Page::Team ? static_cast<UI_Control*>(miTeam) : FirstOption());
    //(no players of ours to pick a character for, and no CPUs whose skins we set: nothing to do in
    //the team box, it's ready; the buttons have the focus)
    if (v.inLobby && m_page == Page::Team && m_dialog == Dialog::None && m_currentFocus == miTeam && !miTeam->hasPicks()) {
        miTeam->Lock(true);
        Focus(miContinueButton);
    }

    SyncOptionsPage(v);
    SyncHeader(v);
    SyncConnection(v);
    SyncStatus(v);
    SyncPrompts(v);
}

// The options page's fields: the lobby's values (unless one was just edited here), and how many
// players and CPUs there's room for
void UI_OnlineLobbyMenu::SyncOptionsPage(const LobbyView& v)
{
    rollback::NetLobby* lobby = &v.lobby;
    rollback::NetGame& net = v.net;
    const int local = v.local;
    const bool host = v.host;
    const bool inLobby = v.inLobby;
    const bool localGame = v.localGame;

    if (local >= 0) {
        if (m_pendingPlayers > 0)
            --m_pendingPlayers;
        //(none: the host's, a game of CPUs here; a joiner's, it watches the matches)
        if (m_playersItemsFor != (host ? 1 : 0)) {
            m_playersItemsFor = host ? 1 : 0;
            miLocalPlayers->clear();
            miLocalPlayers->add(host ? "0 (CPUs only)" : "0 (watch)", 0);
            for (short n = 1; n <= rollback::MAX_LOCAL_PLAYERS; n++)
                miLocalPlayers->add(std::to_string(n), n);
            miLocalPlayers->setCurrentValue(static_cast<short>(lobby->peer(local).localPlayers));
        }
        if (m_pendingPlayers == 0 && !miLocalPlayers->IsModifying())
            miLocalPlayers->setCurrentValue(static_cast<short>(lobby->peer(local).localPlayers));
        miLocalPlayers->Disable(!inLobby);
    }

    int cpus = 0;
    for (int s = 0; s < 4; s++)
        cpus += lobby->slot(s).kind == rollback::SlotKind::Cpu;
    if (m_pendingCpus > 0)
        --m_pendingCpus;
    if (m_pendingCpus == 0 && !miCpuPlayers->IsModifying())
        miCpuPlayers->setCurrentValue(static_cast<short>(cpus));

    //The four places: my players and the CPUs only offered as many as there's room for beside the
    //others (the fields' own values, so the limits follow at once)
    {
        int others = 0;
        for (int s = 0; s < 4; s++) {
            const rollback::LobbySlot& slot = lobby->slot(s);
            others += slot.kind == rollback::SlotKind::Human && slot.peer != local;
        }
        const int mine = miLocalPlayers->currentValue();
        const int wantedCpus = miCpuPlayers->currentValue();
        for (short n = 0; n <= 4; n++)
            miCpuPlayers->hideItem(n, n > 0 && n > 4 - others - mine);
        for (short n = 1; n <= rollback::MAX_LOCAL_PLAYERS; n++)
            miLocalPlayers->hideItem(n, n > 4 - others - wantedCpus);
    }

    const int delay = lobby->inputDelay();
    const bool automatic = lobby->inputDelayIsAuto();
    if (m_pendingDelay > 0)
        --m_pendingDelay;
    if (m_pendingDelay == 0 && !miInputDelay->IsModifying()) {
        if (automatic && delay != m_delayAuto)
            RebuildDelayItems(delay);
        miInputDelay->setCurrentValue(static_cast<short>(automatic ? -1 : delay));
    }

    if (m_pendingEveryone > 0)
        --m_pendingEveryone;
    if (m_pendingEveryone == 0 && !miEveryone->IsModifying())
        miEveryone->setCurrentValue(lobby->settingsEveryone() ? 1 : 0);

    if (m_pendingAccess > 0)
        --m_pendingAccess;
    if (m_pendingAccess == 0 && !miWhoCanJoin->IsModifying())
        miWhoCanJoin->setCurrentValue(static_cast<short>(net.access()));
    //(a local game: the online settings mean nothing)
    for (UI_Control* control : std::initializer_list<UI_Control*> {miInputDelay, miEveryone, miKickWho})
        control->SetLocked(!host || localGame);

    RebuildKickItems();
    miKickButton->Disable(!host || localGame || miKickWho->currentValue() < 0);
    miTheaterButton->Disable(!host || localGame);
}

// The header (who may change the settings, or how to let others in), the title, the Continue button
void UI_OnlineLobbyMenu::SyncHeader(const LobbyView& v)
{
    rollback::NetLobby* lobby = &v.lobby;
    const bool host = v.host;
    const bool joining = v.joining;
    const bool localGame = v.localGame;
    const bool editing = v.editing;

    std::string settingsNote = lobby->settingsEveryone() ? "Everyone can change match settings" : "Host-only match settings";
    if (localGame)
#if defined(NETWORK_DISABLED)
        settingsNote = "Local game";
#elif defined(SMW_XBOX)
        settingsNote = "Turn Online on so friends can join by system link";
#else
        settingsNote = "Turn Online on (LAN or Internet) so friends can join";
#endif
    miScene->SetSettingsNote(m_page == Page::Team && !joining ? settingsNote : std::string());
    if (editing && !joining) {
        const bool world = lobby->modeId() == rollback::MODE_ID_WORLD_EDITOR || rollback::NetGame::instance().editActivity() == 2;
        settingsNote = std::string(world ? "World editor" : "Map editor") + (lobby->goal() == 1 && !lobby->isHost() ? ": the host is editing" : "");
        miScene->SetSettingsNote(m_page == Page::Team ? settingsNote : std::string());
        miContinueButton->SetName(lobby->isHost() ? "Start editing" : "Join editing");
    } else if (!joining && !host && lobby->matchBeingPlayed()) {
        //(a match is being played: pick a character, then join it)
        miContinueButton->SetName("Join the match");
        miContinueButton->SetCode(MENU_CODE_ONLINE_JOIN_MATCH);
    } else if (!joining) {
        miContinueButton->SetName(host ? "Continue" : "Settings");
        miContinueButton->SetCode(host ? MENU_CODE_ONLINE_MATCH_SETTINGS : MENU_CODE_ONLINE_VIEW_SETTINGS);
    }
    //(the title follows who can join: a local game's options aren't online ones)
    miScene->SetTitle(joining ? "Online" : m_page == Page::Team ? (editing ? "Edit Together" : "Team and Character Selection") : "Lobby Options");
    miScene->SetOptionsPage(m_page != Page::Team && !joining);
}

// The connection at a glance (the worst of everyone's round trips, and how much it wavers): Good, OK,
// Laggy, at the right of the title bar; nobody else here, or a game on this machine: nothing
void UI_OnlineLobbyMenu::SyncConnection(const LobbyView& v)
{
    rollback::NetLobby* lobby = &v.lobby;
    const int local = v.local;
    const bool joining = v.joining;
    const bool localGame = v.localGame;

    bool others = false;
    for (int p = 0; p < rollback::net::MAX_PEERS; p++)
        others |= p != local && lobby->peer(p).present;
    float rtt = 0.0f, jitter = 0.0f;
    lobby->worstRtt(rtt, jitter);
    if (!others || localGame || joining || rtt <= 0.0f) {
        miScene->SetConnection({}, -1);
    } else if (rtt <= 80.0f && jitter <= 12.0f) {
        miScene->SetConnection("Good", 30);
    } else if (rtt <= 160.0f && jitter <= 30.0f) {
        miScene->SetConnection("OK", 100);
    } else {
        miScene->SetConnection("Laggy", 250);
    }
}

// The status line: what the lobby says, else what is going on with the players; the hint under it
void UI_OnlineLobbyMenu::SyncStatus(const LobbyView& v)
{
    rollback::NetLobby* lobby = &v.lobby;
    using Phase = rollback::NetLobby::Phase;
    const Phase phase = v.phase;
    const int local = v.local;
    const bool host = v.host;
    const bool joining = v.joining;
    const bool inLobby = v.inLobby;
    const bool localGame = v.localGame;
    const bool editing = v.editing;
    const bool canStart = v.canStart;
    const std::string& why = v.why;

    using Tone = MI_LobbyScene::Tone;
    std::string status = lobby->statusText();
    Tone tone = Tone::Info;
    if (m_dialog == Dialog::Vote && !m_voteStatus.empty()) {
        status = m_voteStatus;
        tone = Tone::Good;
    }
    if (status.empty()) {
        status = m_notice;
        tone = Tone::Warn;
    }
    if (contains(status, "abort") || contains(status, "ailed") || contains(status, "lost") || contains(status, "losed") || contains(status, "an't")
        || contains(status, "removed") || contains(status, "efused"))
        tone = Tone::Error;
    if (status.empty() && joining)
        status = "Connecting to the host...";
    if (status.empty() && phase == Phase::Starting)
        status = "Starting the match...";
    if (status.empty() && lobby->matchBeingPlayed() && !host && local >= 0) {
        status = rollback::NetGame::instance().joiningMatch() ? "Joining the match..." : "A match is being played: pick your character, then Join the match";
        tone = Tone::Good;
    }
    if (status.empty() && inLobby && local >= 0 && editing) {
        //(editing together: no teams or ready to wait for)
        const bool on = lobby->goal() == 1;
        status = host ? "Select Start editing when everyone is here" : on ? "The host is editing: select Join editing" : "Waiting for the host to start editing";
        tone = host || on ? Tone::Good : Tone::Info;
    } else if (status.empty() && inLobby && local >= 0) {
        if (host) {
            //(the host's own ready is only on its own screen: the lobby counts the others; its players
            //not set yet: say so, not "everyone")
            const bool meReady = !miTeam->hasPicks() || miTeam->locked();
            if (canStart && !meReady) {
                status = "Everyone else is ready. Press A when you're set";
                tone = Tone::Info;
            } else {
                status = canStart ? "Everyone is ready. Select Continue" : capitalized(why);
                tone = canStart ? Tone::Good : Tone::Warn;
            }
        } else if (lobby->peer(local).localPlayers == 0) {
            //(watching: no character to pick, nothing to get ready for)
            status = lobby->matchBeingPlayed() ? "Watching the match..." : "You're watching: set My players in Options to play";
            tone = Tone::Info;
        } else {
            const bool ready = lobby->peer(local).ready;
            status = ready ? "Waiting for the host to start the match" : "Pick your character and team, then get ready";
            tone = ready ? Tone::Good : Tone::Info;
            //(the host's map isn't here and won't come: say so, the match can't start on it)
            if (lobby->peerLacksMap(local)) {
                status = "You don't have this map, and your map downloads are turned off";
                tone = Tone::Warn;
            }
        }
    }
    //The host alone in the lobby: whether friends can reach it (the router's port, UPnP)
    if (host && inLobby && !localGame && (status.empty() || tone != Tone::Error)) {
        bool anyone = false;
        for (int p = 1; p < rollback::net::MAX_PEERS; p++)
            anyone |= lobby->peer(p).present;
        bool good = false;
        const std::string router = rollback::NetGame::instance().routerNote(good);
        const std::string lan = rollback::NetGame::lanAddress();
        if (!anyone && !router.empty()) {
            status = router;
            tone = good ? Tone::Good : Tone::Warn;
        } else if (!anyone && !lan.empty()) {
            status = "Waiting for players at " + lan + ":" + std::to_string(rollback::NetGame::instance().lobbyPort());
            tone = Tone::Info;
        }
    }
    m_statusLine = status;
    miScene->SetStatus(status, tone, StatusHint(v));
}

// The hint under the buttons: what the focused control does
std::string UI_OnlineLobbyMenu::StatusHint(const LobbyView& v) const
{
    rollback::NetLobby* lobby = &v.lobby;
    rollback::NetGame& net = v.net;
    const bool host = v.host;
    const bool joining = v.joining;
    const bool inLobby = v.inLobby;
    const bool editing = v.editing;
    const bool canStart = v.canStart;
    const std::string& why = v.why;

    std::string hint;
    if (m_dialog == Dialog::None && m_page == Page::Team && !joining) {
        //(the team box: its keys are in the buttons row, the line says who may change the settings)
        if (m_currentFocus == miTeam)
            hint.clear();
        else if (m_currentFocus == miContinueButton && !host && lobby->matchBeingPlayed())
            hint = "Take over a CPU player now (or watch, if there's none)";
        else if (m_currentFocus == miContinueButton && editing)
            hint = host ? "Opens the editor; everyone here is asked in" : "Into the host's editor";
        else if (m_currentFocus == miContinueButton && host && inLobby && !canStart)
            hint = "Not yet: " + why;
        else if (m_currentFocus == miContinueButton)
            hint = host ? "Choose the match type, game mode and map" : "See what the host has chosen";
        else if (m_currentFocus == miOptionsButton)
            hint = host ? "Players, CPUs, input delay, who changes the settings" : "Your players on this computer";
        else if (m_currentFocus == miWhoCanJoin && !host)
            hint = "The host chooses who can join";
        else if (m_currentFocus == miWhoCanJoin)
            hint = net.access() == rollback::LobbyAccess::Nobody ? "Off: a game on this console only. Select it to turn it on"
                 : net.access() == rollback::LobbyAccess::Internet ? "Net: anyone over the Internet can join this lobby now"
                                                                   : "On: others on the network can join this lobby now";
    } else if (m_dialog == Dialog::None && !joining) {
        if (!host && (m_currentFocus == miCpuPlayers || m_currentFocus == miInputDelay || m_currentFocus == miEveryone || m_currentFocus == miKickWho))
            hint = "Only the host can change this";
        else if (m_currentFocus == miLocalPlayers)
            hint = "Players on this computer, each with their own controls";
        else if (m_currentFocus == miInputDelay)
            hint = "Delays inputs by a few frames to hide lag";
        else if (m_currentFocus == miEveryone)
            hint = "Whether other players can change the mode, goal and map";
    }
    return hint;
}

// The buttons row: what the controller's buttons (or the keys) do here
void UI_OnlineLobbyMenu::SyncPrompts(const LobbyView& v)
{
    const bool joining = v.joining;

    using prompts::Pad;
    using prompts::menuKey;
    const prompts::Prompt choose {{Pad::Up, Pad::Down}, {menuKey(prompts::MENU_UP), menuKey(prompts::MENU_DOWN)}, "choose"};
    const prompts::Prompt across {{Pad::Left, Pad::Right}, {menuKey(prompts::MENU_LEFT), menuKey(prompts::MENU_RIGHT)}, "choose"};
    const prompts::Prompt change {{Pad::Left, Pad::Right}, {menuKey(prompts::MENU_LEFT), menuKey(prompts::MENU_RIGHT)}, "change"};
    const prompts::Prompt select {{Pad::A}, {menuKey(prompts::MENU_SELECT)}, "select"};
    auto cancel = [](const char* what) { return prompts::Prompt {{Pad::B}, {menuKey(prompts::MENU_CANCEL)}, what}; };
    std::vector<prompts::Prompt> row;
    if (joining)
        row = {};
    else if (m_dialog == Dialog::Vote)
        row = {choose, {{Pad::A}, {menuKey(prompts::MENU_SELECT)}, "vote"}, cancel("lobby")};
    else if (m_dialog != Dialog::None)
        row = {across, select, cancel("no")};
    else if (m_page == Page::Team && m_currentFocus == miTeam)
        row = miTeam->prompts();
    else if (m_page == Page::Team && miTeam->hasCpuPicks())
        row = {across, {{Pad::Up}, {menuKey(prompts::MENU_UP)}, "CPU skins"}, select, cancel("leave")};
    else if (m_page == Page::Team)
        row = {across, select, cancel("leave")};
    else if (ChangingValue())
        row = {change, {{Pad::A}, {menuKey(prompts::MENU_SELECT)}, "done"}};
    else
        row = {choose, select, cancel("back")};
    miScene->SetPrompts(std::move(row));
}

UI_Control* UI_OnlineLobbyMenu::FirstOption()
{
    return miLocalPlayers;
}

void UI_OnlineLobbyMenu::ApplyChanges()
{
    rollback::NetLobby* lobby = lobbyOrNull();
    if (!lobby || lobby->phase() != rollback::NetLobby::Phase::Lobby)
        return;

    const bool host = lobby->isHost();
    const int local = lobby->localPeer();

    if (local >= 0 && miLocalPlayers->currentValue() != lobby->peer(local).localPlayers) {
        lobby->setLocalPlayers(miLocalPlayers->currentValue());
        m_pendingPlayers = PENDING_FRAMES;
    }

    if (host) {
        //Who can join: opens (or closes) the network; if it can't, why, and the setting goes back
        rollback::NetGame& net = rollback::NetGame::instance();
        const auto access = static_cast<rollback::LobbyAccess>(miWhoCanJoin->currentValue());
        if (access != net.access()) {
            std::string error;
            if (!net.setAccess(access, error)) {
                SetNotice(error.empty() ? "Can't open the lobby to others" : error);
                miWhoCanJoin->setCurrentValue(static_cast<short>(net.access()));
            } else {
                SetNotice({});
            }
            m_pendingAccess = PENDING_FRAMES;
        }

        int cpus = 0;
        for (int s = 0; s < 4; s++)
            cpus += lobby->slot(s).kind == rollback::SlotKind::Cpu;
        if (miCpuPlayers->currentValue() != cpus) {
            lobby->setCpuCount(miCpuPlayers->currentValue());
            m_pendingCpus = PENDING_FRAMES;
        }

        const short wanted = miInputDelay->currentValue();
        const short current = static_cast<short>(lobby->inputDelayIsAuto() ? -1 : lobby->inputDelay());
        if (wanted != current) {
            lobby->setInputDelay(wanted);
            m_pendingDelay = PENDING_FRAMES;
        }

        const bool everyone = miEveryone->currentValue() != 0;
        if (everyone != lobby->settingsEveryone()) {
            lobby->setSettingsEveryone(everyone);
            m_pendingEveryone = PENDING_FRAMES;
        }
    }
}

void UI_OnlineLobbyMenu::KickSelected()
{
    const rollback::NetLobby* lobby = lobbyOrNull();
    if (!lobby || !lobby->isHost() || miKickWho->currentValue() <= 0)
        return;
    m_kickPeer = miKickWho->currentValue();
    OpenDialog(Dialog::Kick);
}

void UI_OnlineLobbyMenu::OpenDialog(Dialog dialog)
{
    const rollback::NetLobby* lobby = lobbyOrNull();
    if (m_dialog != Dialog::None)
        CloseDialog();
    m_dialog = dialog;

    if (dialog == Dialog::Vote) {
        //(its own panel: the choices as the options pages' fields, who voted for each on it)
        m_voteCountdown = -1;
        ShowVote(true);
        RememberCurrent();
        setInitialFocus(miVoteRematch);
        SetCancelCode(MENU_CODE_ONLINE_VOTE_CLOSE);
        ResetMenu();
        SyncVote();
        return;
    }
    if (dialog == Dialog::Kick) {
        miDialogLine1->SetText("Kick this player?");
        miDialogLine2->SetText("They can join again");
    } else {
        //(the host leaving: the others go on, one of them hosts it then; see NetLobby's HOST MIGRATION)
        const bool host = lobby && lobby->isHost();
        bool others = false;
        for (int p = 1; lobby && p < rollback::net::MAX_PEERS; p++)
            others |= lobby->peer(p).present;
        miDialogLine1->SetText("Leave the lobby?");
        miDialogLine2->SetText(host && others ? "Another player hosts it then" : "");
    }

    miDialogImage->setVisible(true);
    miDialogLine1->setVisible(true);
    miDialogLine2->setVisible(true);
    miDialogYes->setVisible(true);
    miDialogNo->setVisible(true);

    RememberCurrent();

    setInitialFocus(miDialogNo);
    SetCancelCode(MENU_CODE_ONLINE_LEAVE_NO);
    ResetMenu();
}

void UI_OnlineLobbyMenu::ShowVote(bool show)
{
    miVotePanel->setVisible(show);
    miVoteRematch->setVisible(show);
    miVoteNext->setVisible(show);
    miVoteLine->setVisible(show);
    miVoteHint->setVisible(show);
}

void UI_OnlineLobbyMenu::OpenVote()
{
    rollback::NetLobby* lobby = lobbyOrNull();
    rollback::NetGame& net = rollback::NetGame::instance();
    //(a single game, not a tournament or a minigame, nor editing together)
    if (!lobby || !lobby->canVote() || net.editActivity() != 0 || rollback::isEditorModeId(lobby->modeId()) || lobby->modeId() < 0 ||
        lobby->modeId() >= 1000 || lobby->mapName() == "(minigame)" || net.seriesActive())
        return;
    OpenDialog(Dialog::Vote);
}

// The vote box: who voted for what (and the host's countdown once everyone did)
void UI_OnlineLobbyMenu::SyncVote()
{
    rollback::NetLobby* lobby = lobbyOrNull();
    if (!lobby || !lobby->canVote()) {
        CloseDialog();
        return;
    }
    std::string rematch, next, waiting;
    auto add = [](std::string& list, const std::string& name) { list += (list.empty() ? "" : ", ") + name; };
    for (int p = 0; p < rollback::net::MAX_PEERS; p++) {
        if (!lobby->peer(p).present)
            continue;
        const std::string name = p == lobby->localPeer() ? std::string("you") : lobby->peer(p).name;
        const uint8_t v = lobby->vote(p);
        add(v == rollback::NetLobby::VOTE_REMATCH ? rematch : v == rollback::NetLobby::VOTE_NEXT_MAP ? next : waiting, name);
    }
    //(the panel: who voted for each choice, by their players' numbers; its note: who it waits for, or
    //what starts; the status line, wider: everyone's names)
    int nRematch = 0, nNext = 0, nWaiting = 0;
    lobby->voteCount(nRematch, nNext, nWaiting);
    const bool decided = nWaiting == 0 && nRematch + nNext > 0;
    const bool nextWins = nNext > nRematch;    //(a tie: the rematch, as VoteDecision has it)
    miVoteRematch->SetValue(lobby->mapName().empty() ? std::string("The same map") : lobby->mapName());
    miVoteRematch->SetWinner(decided && !nextWins);
    miVoteNext->SetWinner(decided && nextWins);
    m_voteNote = std::to_string(nRematch + nNext) + " of " + std::to_string(nRematch + nNext + nWaiting) + " voted";
    std::string line;
    if (m_voteCountdown >= 0)
        line = std::string(nextWins ? "Next map" : "Rematch") + " in " + std::to_string(m_voteCountdown / 60 + 1) + "...";
    else if (decided)
        line = std::string(nextWins ? "Next map" : "Rematch") + " it is!";
    else
        line = "Waiting for " + waiting;
    miVoteLine->SetText(line);
    std::string who;
    if (!rematch.empty())
        who += "Rematch: " + rematch;
    if (!next.empty())
        who += std::string(who.empty() ? "" : "  -  ") + "Next map: " + next;
    //(who it waits for: the panel says so)
    m_voteStatus = who.empty() ? std::string("The match is over: what next?") : who;
}

uint8_t UI_OnlineLobbyMenu::VoteDecision()
{
    rollback::NetLobby* lobby = lobbyOrNull();
    if (m_dialog != Dialog::Vote || !lobby || !lobby->isHost() || !lobby->canVote())
        return rollback::NetLobby::VOTE_NONE;
    int rematch = 0, next = 0, waiting = 0;
    lobby->voteCount(rematch, next, waiting);
    if (waiting > 0 || rematch + next == 0) {
        m_voteCountdown = -1;
        return rollback::NetLobby::VOTE_NONE;
    }
    //(everyone voted: a moment to see it, then the winner; a tie is a rematch)
    if (m_voteCountdown < 0)
        m_voteCountdown = 120;
    if (m_voteCountdown > 0) {
        --m_voteCountdown;
        return rollback::NetLobby::VOTE_NONE;
    }
    m_voteCountdown = -1;
    return next > rematch ? rollback::NetLobby::VOTE_NEXT_MAP : rollback::NetLobby::VOTE_REMATCH;
}

void UI_OnlineLobbyMenu::CloseDialog()
{
    if (m_dialog == Dialog::None)
        return;
    m_dialog = Dialog::None;
    m_kickPeer = -1;
    m_voteCountdown = -1;
    ShowVote(false);

    miDialogImage->setVisible(false);
    miDialogLine1->setVisible(false);
    miDialogLine2->setVisible(false);
    miDialogYes->setVisible(false);
    miDialogNo->setVisible(false);

    setInitialFocus(m_page == Page::Team ? static_cast<UI_Control*>(miTeam) : FirstOption());
    SetCancelCode(m_page == Page::Team ? MENU_CODE_ONLINE_LEAVE : MENU_CODE_ONLINE_OPTIONS_BACK);

    RestoreCurrent();
}

MenuCodeEnum UI_OnlineLobbyMenu::SendInput(CPlayerInput* playerInput)
{
    const UI_Control* before = m_currentFocus;
    const MenuCodeEnum code = UI_Menu::SendInput(playerInput);
    //(A on player 1's own skin made it ready and went down; back up: the CPUs' skins, one after another)
    if (m_page == Page::Team && m_dialog == Dialog::None && m_currentFocus == miTeam && before && before != miTeam)
        miTeam->EditCpuSkins();
    return code;
}
