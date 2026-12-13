#include "GSMenu.h"
#include "LoadLog.h"

#include "rollback/NetGame.h"

#include "CmdArgs.h"
#include "Determinism.h"
#include "FileList.h"
#include "GameValues.h"
#include "ui/MenuPad.h"
#include "ui/SmwTheme.h"
#include "ui/MI_MenuPanel.h"
#include "ui/MI_TextField.h"
#include "GSGameplay.h"
#include "joystick.h"
#include "map.h"
#include "MapList.h"
#include "ResourceManager.h"
#include "TilesetManager.h"
#include "Platform.h"
#include "SimulationState.h"
#include "gamemodes/MiniBoss.h"
#include "ui/MI_BonusWheel.h"
#include "ui/MI_MapBrowser.h"
#include "ui/MI_MapField.h"
#include "ui/MI_SelectField.h"
#include "ui/MI_TournamentScoreboard.h"
#include "ui/MI_TourStop.h"
#include "ui/MI_World.h"
#include "world.h"
#include "WorldTourStop.h"

#include "menu/BonusWheelMenu.h"
#include "menu/GameSettingsMenu.h"
#include "menu/MainMenu.h"
#include "menu/MapFilterEditMenu.h"
#include "menu/MatchHistoryMenu.h"
#include "menu/EditorsMenu.h"
#ifdef SMW_HAS_EDITORS
#include "editors/EditorLauncher.h"
#include "editors/CoEdit.h"
#endif
#include "ui/MI_MatchHistory.h"
#include "menu/MatchSelectionMenu.h"
#include "menu/ModeOptionsMenu.h"
#include "menu/OnlineLobbyMenu.h"
#include "menu/OnlineMenu.h"
#include "menu/SystemLinkMenu.h"
#include "menu/OptionsMenu.h"
#include "menu/PlayerControlsMenu.h"
#include "menu/PlayerControlsSelectMenu.h"
#include "menu/TeamSelectMenu.h"
#include "menu/TournamentScoreboardMenu.h"
#include "menu/TourStopMenu.h"
#include "menu/WorldMenu.h"

#include "menu/options/EyeCandyOptionsMenu.h"
#include "menu/options/GameplayOptionsMenu.h"
#include "menu/options/GraphicsOptionsMenu.h"
#include "menu/options/PowerupDropRatesMenu.h"
#include "menu/options/PowerupSettingsMenu.h"
#include "menu/options/ProjectileLimitsMenu.h"
#include "menu/options/ProjectileOptionsMenu.h"
#include "menu/options/SoundOptionsMenu.h"
#include "menu/options/TeamOptionsMenu.h"

#include "MenuLook.h"
#include "DebugProfile.h"

#include <cstring>
#include <typeinfo>
#include <optional>
#include <algorithm>
#include <string>
#include <vector>

// std::unique_ptr requires that the special member function have access
// to the complete types.
MenuState::MenuState() = default;
MenuState::~MenuState() = default;

MenuState& MenuState::instance()
{
    static MenuState menu;
    return menu;
}

bool MenuState::init()
{
    UI_Menu::drawHints = drawMenuHints;
    UI_Menu::drawTitleBar = [] { theme::statusBar(0, 0, 640, 32); };
    UI_Menu::drawFocus = drawMenuFocus;
    //(text fields: the on-screen keyboard with a controller; on the Xbox, always)
    MI_TextField::useOnScreenKeyboard = [] {
#ifdef SMW_XBOX
        return true;
#else
        return prompts::lastDevice() == prompts::Device::Controller;
#endif
    };
    loadlog::mark("menus: before");
    mMainMenu = std::make_unique<UI_MainMenu>();
#ifdef SMW_HAS_EDITORS
    //(a lobby's editing session talks over the lobby)
    editors::coedit::installLobbyHandler();
#endif

    // Options menu
    mOptionsMenu = std::make_unique<UI_OptionsMenu>();
    mGameplayOptionsMenu = std::make_unique<UI_GameplayOptionsMenu>();
    mTeamOptionsMenu = std::make_unique<UI_TeamOptionsMenu>();
    mPowerupDropRatesMenu = std::make_unique<UI_PowerupDropRatesMenu>();
    mPowerupSettingsMenu = std::make_unique<UI_PowerupSettingsMenu>();
    mProjectileLimitsMenu = std::make_unique<UI_ProjectileLimitsMenu>();
    mProjectileOptionsMenu = std::make_unique<UI_ProjectileOptionsMenu>();
    mGraphicsOptionsMenu = std::make_unique<UI_GraphicsOptionsMenu>();
    mEyeCandyOptionsMenu = std::make_unique<UI_EyeCandyOptionsMenu>();
    mSoundOptionsMenu = std::make_unique<UI_SoundOptionsMenu>();
    loadlog::mark("menus: main and options");

    // Controls menu
    mPlayerControlsSelectMenu = std::make_unique<UI_PlayerControlsSelectMenu>();
    mPlayerControlsMenu = std::make_unique<UI_PlayerControlsMenu>();

    // Gameplay menu
    UI_ModeOptionsMenu::addPanel = [](UI_Menu& menu, const std::vector<const UI_Control*>& rules) {
        AddPanelBehind(menu, rules);
    };
    mModeOptionsMenu = std::make_unique<UI_ModeOptionsMenu>();
    mMatchSelectionMenu = std::make_unique<UI_MatchSelectionMenu>();
    loadlog::mark("menus: controls, mode options, match selection");
    mGameSettingsMenu = std::make_unique<UI_GameSettingsMenu>();
    loadlog::mark("menus: game settings (its map preview)");
    mMapFilterEditMenu = std::make_unique<UI_MapFilterEditMenu>();
    mTourStopMenu = std::make_unique<UI_TourStopMenu>();
    mWorldMenu = std::make_unique<UI_WorldMenu>();
    mTeamSelectMenu = std::make_unique<UI_TeamSelectMenu>();
    mTournamentScoreboardMenu = std::make_unique<UI_TournamentScoreboardMenu>();
    mBonusWheelMenu = std::make_unique<UI_BonusWheelMenu>();
    loadlog::mark("menus: map filters, tour, world, teams, scoreboard, bonus wheel");

    // Online menu
    mOnlineMenu = std::make_unique<UI_OnlineMenu>();
    mOnlineLobbyMenu = std::make_unique<UI_OnlineLobbyMenu>();
    mSystemLinkMenu = std::make_unique<UI_SystemLinkMenu>();
    mMatchHistoryMenu = std::make_unique<UI_MatchHistoryMenu>();
    mEditorsMenu = std::make_unique<UI_EditorsMenu>();

    mCurrentMenu = mMainMenu.get();
    szCurrentMapName = mGameSettingsMenu->miMapField->GetMapName();
    loadlog::mark("menus: online, history, editors");

    return true;
}

//---------------------------------------------------------------
// RUN THE MENU
//---------------------------------------------------------------

void MenuState::onEnterState()
{
    platform::setCrashContext("The menus");
    //(low memory: the matches' sprites go; the few the menus draw are loaded again when drawn. A test
    //run without drawing keeps them: its next match would only decode them all again, about 170 images,
    //half a second a match, and its menus aren't drawn (their sprites aren't loaded again either))
    if (platform::lowMemory()) {
        mapPreviewWaitForLoads();
        if (!(cmd::g_autotest.enabled && cmd::g_autotest.norender))
            gfxSprite::unloadGroup(SpriteGroup::Game);
    }
    iUnlockMinigameOptionIndex = 0;

    iTournamentAIStep = 0;
    iTournamentAITimer = 0;

    //Reset the keys each time we switch from menu to game and back
    game_values.playerInput.ResetKeys();
    menupad::resync();

    fNeedMenuMusicReset = false;

    //Back from a replay: the match history again (the replay changed nothing:
    //its match's result doesn't go to a tournament, tour or world)
    if (replay::takeReturnedFromReplay()) {
        //(watched together in a lobby: back to it, the host's leaving taking everyone back)
        rollback::NetGame& net = rollback::NetGame::instance();
        if (net.lobby() && (mOnlineTheaterPick || net.watchingTheater() || net.hostingTheater())) {
            net.stopTheater();
            net.setWatchingTheater(false);
            mOnlineTheaterPick = false;
            mCurrentMenu = mOnlineLobbyMenu.get();
            mOnlineLobbyMenu->Open(false);
            if (game_values.music)
                rm->backgroundmusic[2].play(false, false);
            return;
        }
        mMatchHistoryMenu->miHistory->Refresh();
        mCurrentMenu = mMatchHistoryMenu.get();
        if (game_values.music) {
            if (game_values.matchtype == MatchType::World)
                rm->backgroundmusic[5].play(false, false);
            else if (game_values.matchtype == MatchType::Tour || game_values.matchtype == MatchType::Tournament)
                rm->backgroundmusic[3].play(false, false);
            else
                rm->backgroundmusic[2].play(false, false);
        }
        return;
    }

#ifdef SMW_HAS_EDITORS
    //Back from playing the map being edited: the editor again (its match changed nothing)
    if (!mTestPlay.map.empty()) {
        EndTestPlay();
        return;
    }
#endif

    rollback::NetGame& onlineNet = rollback::NetGame::instance();
    if (onlineNet.active() && onlineNet.lobby() && !cmd::g_net.enabled() && !onlineNet.seriesActive()) {
        //Back from an online match: the lobby again (a tournament, tour or world goes on below)
        mOnlineSetup = false;
        mOnlineView = false;
        mGameSettingsMenu->SetOnlineView(UI_GameSettingsMenu::OnlineView::Off);
        mCurrentMenu = mOnlineLobbyMenu.get();
        if (onlineNet.isHost())
            ApplyOnlineMatchSelection();
        mOnlineLobbyMenu->Open();
    } else if (game_values.gamemode->winningteam > -1 && game_values.tournamentwinner == -1 &&
            (((game_values.matchtype == MatchType::SingleGame || game_values.matchtype == MatchType::QuickGame || game_values.matchtype == MatchType::MiniGame || game_values.matchtype == MatchType::Tournament) && game_values.bonuswheel == BonusWheelStyle::EveryGame) || (game_values.matchtype == MatchType::Tour && game_values.tourstops[game_values.tourstopcurrent - 1]->iBonusType))) {
        mBonusWheelMenu->miBonusWheel->Reset(false);
        mCurrentMenu = mBonusWheelMenu.get();
    } else if (game_values.matchtype != MatchType::SingleGame && game_values.matchtype != MatchType::QuickGame && game_values.matchtype != MatchType::MiniGame) {
        mCurrentMenu = mTournamentScoreboardMenu.get();
    } else if (game_values.matchtype == MatchType::QuickGame) {
        //Reset back to main menu after quick game
        mCurrentMenu = mMainMenu.get();
        mCurrentMenu->ResetMenu();
    }

    if (game_values.matchtype == MatchType::World) {
        if (game_values.gamemode->winningteam > -1 && game_values.tournamentwinner == -1) { //Stage is completed
            mWorldMenu->miWorld->SetControllingTeam(game_values.gamemode->winningteam);
            mWorldMenu->miWorld->SetCurrentStageToCompleted(game_values.gamemode->winningteam);

            mWorldMenu->CloseStageStart();

            //Clear out the stored powerups after a game that had a winner
            if (!game_values.worldskipscoreboard) {
                //Only clear out the stored powerup if we were allowed to use it in the game
                if (game_values.gamemode->HasStoredPowerups()) {
                    for (short iPlayer = 0; iPlayer < MAX_PLAYERS; iPlayer++)
                        game_values.storedpowerups[iPlayer] = -1;
                }
            }
        }

        UpdateScoreBoard();

        //If we're suposed to skip the scoreboard, then reset back to the world map
        if (game_values.worldskipscoreboard) {
            mCurrentMenu = mWorldMenu.get();
            mCurrentMenu->ResetMenu();

            game_values.worldskipscoreboard = false;
        } else {
            mTournamentScoreboardMenu->miTournamentScoreboard->RefreshWorldScores(game_values.gamemode->winningteam);
        }
    } else if (game_values.matchtype == MatchType::Tour) {
        mTournamentScoreboardMenu->miTournamentScoreboard->RefreshTourScores();

        if (game_values.tourstopcurrent < game_values.tourstops.size())
            mTourStopMenu->miTourStop->Refresh(game_values.tourstopcurrent);
    } else if (game_values.matchtype == MatchType::Tournament) {
        mTournamentScoreboardMenu->miTournamentScoreboard->StopSwirl();
        if (game_values.gamemode->winningteam > -1) {
            mTournamentScoreboardMenu->miTournamentScoreboard->RefreshTournamentScores(game_values.gamemode->winningteam);

            //Set the next controlling team
            switch (game_values.tournamentcontrolstyle) {
            case TournamentControlStyle::GameWinner: { //Winning Team
                game_values.tournamentcontrolteam = game_values.gamemode->winningteam;
                break;
            }

            case TournamentControlStyle::GameLoser: { //Losing Team
                short iNumInPlace = 0;
                short iInPlace[4];
                short iLowestPlace = 0;
                for (short iScore = 0; iScore < g_sim.score_cnt; iScore++) {
                    if (g_sim.score[iScore].place == iLowestPlace) {
                        iInPlace[iNumInPlace++] = iScore;
                    } else if (g_sim.score[iScore].place > iLowestPlace) {
                        iNumInPlace = 1;
                        iInPlace[0] = iScore;
                        iLowestPlace = g_sim.score[iScore].place;
                    }
                }

                game_values.tournamentcontrolteam = iInPlace[RANDOM_INT(iNumInPlace)];
                break;
            }

            case TournamentControlStyle::LeadingTeams: { //Tournament Ahead Teams
                short iNumInPlace = 0;
                short iInPlace[4];
                short iMostWins = 0;
                for (short iTeam = 0; iTeam < g_sim.score_cnt; iTeam++) {
                    if (game_values.tournament_scores[iTeam].wins == iMostWins) {
                        iInPlace[iNumInPlace++] = iTeam;
                    } else if (game_values.tournament_scores[iTeam].wins > iMostWins) {
                        iNumInPlace = 1;
                        iInPlace[0] = iTeam;
                        iMostWins = game_values.tournament_scores[iTeam].wins;
                    }
                }

                game_values.tournamentcontrolteam = iInPlace[RANDOM_INT(iNumInPlace)];
                break;
            }

            case TournamentControlStyle::TrailingTeams: { //Tournament Behind Teams
                short iNumInPlace = 0;
                short iInPlace[4] = {0,0,0,0};
                short iLeastWins = 20; //Most possible wins are 10

                for (short iTeam = 0; iTeam < g_sim.score_cnt; iTeam++) {
                    if (game_values.tournament_scores[iTeam].wins == iLeastWins) {
                        iInPlace[iNumInPlace++] = iTeam;
                    } else if (game_values.tournament_scores[iTeam].wins < iLeastWins) {
                        iNumInPlace = 1;
                        iInPlace[0] = iTeam;
                        iLeastWins = game_values.tournament_scores[iTeam].wins;
                    }
                }

                game_values.tournamentcontrolteam = iInPlace[RANDOM_INT(iNumInPlace)];
                break;
            }

            case TournamentControlStyle::Random: { //Random
                game_values.tournamentcontrolteam = RANDOM_INT( g_sim.score_cnt);
                break;
            }

            case TournamentControlStyle::RandomLoser: { //Random Losing Team
                short iNumInPlace = 0;
                short iInPlace[4] = {0, 0, 0, 0};
                short iWinner = 0;

                for (short iTeam = 0; iTeam < g_sim.score_cnt; iTeam++) {
                    if (g_sim.score[iTeam].place == 0) {
                        iWinner = iTeam;
                        break;
                    }
                }

                for (short iTeam = 0; iTeam < g_sim.score_cnt; iTeam++) {
                    if (iTeam == iWinner)
                        continue;

                    iInPlace[iNumInPlace++] = iTeam;
                }

                game_values.tournamentcontrolteam = iInPlace[RANDOM_INT(iNumInPlace)];
                break;
            }

            case TournamentControlStyle::RoundRobin: { //Round Robin
                game_values.tournamentcontrolteam = game_values.tournamentnextcontrol;

                if (++game_values.tournamentnextcontrol >= g_sim.score_cnt)
                    game_values.tournamentnextcontrol = 0;

                break;
            }

            default: {
                game_values.tournamentcontrolteam = -1;
                break;
            }
            }
        }
    }

    //Reset game mode back to the current game mode in case we came from boss mode
    game_values.gamemode = gamemodes[currentgamemode];

    //Keep track if we entered the menu loop as part of a tournament, if we exit the tournament
    //we need to reset the menu music back to normal
    if (game_values.matchtype != MatchType::SingleGame && game_values.matchtype != MatchType::QuickGame && game_values.matchtype != MatchType::MiniGame)
        fNeedMenuMusicReset = true;

    if (game_values.music) {
        if (game_values.tournamentwinner < 0) {
            if (game_values.matchtype == MatchType::SingleGame || game_values.matchtype == MatchType::QuickGame || game_values.matchtype == MatchType::MiniGame)
                rm->backgroundmusic[2].play(false, false);
            else if (game_values.matchtype == MatchType::World)
                rm->backgroundmusic[5].play(false, false);
            else
                rm->backgroundmusic[3].play(false, false);
        }
    }

    if (game_values.matchtype != MatchType::World && game_values.matchtype != MatchType::QuickGame) {
        if (mCurrentMenu == mGameSettingsMenu.get() || mCurrentMenu == mTournamentScoreboardMenu.get())
            mGameSettingsMenu->miMapField->LoadCurrentMap();
    }

    //(the Discord Activity: after a match, the lobby, where the ones who joined during it get their places)
    if (platform::discordActivity && mCurrentMenu == mGameSettingsMenu.get())
        mCurrentMenu = mMatchSelectionMenu.get();

    OnlineSeriesAfterMatch();
}

// As many players on this machine as controllers are plugged in: when the game starts (once they've
// been found) and each time one is plugged in or pulled out. Chosen otherwise in the menus, that
// stays until the next change. No controller (a PC's keyboard): the players as they were
void MenuState::FollowControllers()
{
    if (cmd::g_autotest.enabled)
        return;
    static int s_followed = -1;
    int count = 0;
#ifdef SMW_XBOX
    count = SDL_XboxConnectedControllers();
#else
    SDL_free(SDL_GetGamepads(&count));
#endif
    static const void* s_followedLobby = nullptr;
    rollback::NetLobby* lobby = rollback::NetGame::instance().lobby();
    //(in a lobby: once we're in it (a joiner starts with one player), and again on a change)
    const bool inLobby = lobby && lobby->localPeer() >= 0 && lobby->phase() == rollback::NetLobby::Phase::Lobby;
    if (lobby && !inLobby)
        return;
    if (count <= 0 || (count == s_followed && lobby == s_followedLobby))
        return;
    s_followed = count;
    s_followedLobby = lobby;
    const int players = std::min(count, rollback::MAX_LOCAL_PLAYERS);

    if (inLobby) {
        lobby->setLocalPlayers(players);
        return;
    }
    if (mLocalSetup.valid)
        mLocalSetup.localPlayers = players;
    //(the main menu's players: humans first, the CPUs kept; two at least, as the main menu has)
    int cpus = 0;
    for (int k = 0; k < 4; k++)
        cpus += game_values.playercontrol[k] == ControlCpu;
    cpus = std::min(cpus, 4 - players);
    if (players + cpus < 2)
        cpus = 2 - players;
    for (int k = 0; k < 4; k++)
        game_values.playercontrol[k] = k < players ? 1 : k < players + cpus ? 2 : 0;
}

void MenuState::update()
{
#ifdef SMW_DISCORD
    UpdateActivity();    //(the Activity's lobby: platform/discord)
#endif
#ifdef SMW_HAS_EDITORS
    //(back from playing the map: the editor opens on it again)
    if (mTestPlay.reopenEditor) {
        mTestPlay.reopenEditor = false;
        RunEditor(editors::Editor::Level);
        return;
    }
#endif

    //Reset the keys that were down the last frame
    game_values.playerInput.ClearPressedKeys(1);

    //(the test's report: which menu a slow frame was in; the crash screen's too)
    if (cmd::g_autotest.enabled) {
        static const UI_Menu* named = nullptr;
        if (mCurrentMenu != named) {
            named = mCurrentMenu;
            const char* type = mCurrentMenu ? typeid(*mCurrentMenu).name() : "none";
            while (*type >= '0' && *type <= '9')
                type++;    //(clang's: the name's length first)
            if (strncmp(type, "class ", 6) == 0)
                type += 6;    //(MSVC's)
            platform::setCrashContext(std::string("The menus: ") + type);
        }
    }
    std::optional<prof::Scope> eventsProfile(std::in_place, prof::Section::MenuEvents);
    if (!PollMenuEvents())
        return;
    //(every controller, whether or not it's a player's: see MenuPad.h)
    menupad::update(game_values.playerInput);
    eventsProfile.reset();

    //If AI is controlling the tournament menu, select the options
    if (game_values.matchtype == MatchType::Tournament && iTournamentAITimer > 0 && mCurrentMenu == mGameSettingsMenu.get() && mGameSettingsMenu->IsOnStartBtn()) {
        if (--iTournamentAITimer == 0) {
            iTournamentAIStep++;

            if (iTournamentAIStep == 1) {
                mGameSettingsMenu->miMapField->ChooseRandomMap();

                iTournamentAITimer = 60;
            } else if (iTournamentAIStep == 2) {
                currentgamemode = RANDOM_INT(game_mode_mapmaker);    //(not the Map Maker: it never ends)
                game_values.gamemode = gamemodes[currentgamemode];
                mGameSettingsMenu->GameModeChanged(currentgamemode);
                game_values.gamemode = gamemodes[mGameSettingsMenu->GetCurrentGameModeID()];

                iTournamentAITimer = 60;
            } else if (iTournamentAIStep == 3) {
                SModeOption * options = game_values.gamemode->GetOptions();

                //Choose a goal from the lower values for a quicker game
                short iRandOption = (RANDOM_INT(6)) + 1;
                game_values.gamemode->goal  = options[iRandOption].iValue;

                mGameSettingsMenu->miGoalField[currentgamemode]->setCurrentValue(gamemodes[currentgamemode]->goal);

                mModeOptionsMenu->SetRandomGameModeSettings(game_values.gamemode->gamemode);

                iTournamentAITimer = 60;
            } else if (iTournamentAIStep == 4) {
                iTournamentAIStep = 0;
                StartGame();
            }
        }
    }

    //Watch for the konami code to unlock the minigames match type

#ifdef _DEBUG
    if (g_fAutoTest)
        GetNextScriptOperation();

    if (g_fRecordTest)
        SetNextScriptOperation();
#endif

    bool fGenerateMapThumbs = false;
    std::optional<prof::Scope> onlineProfile(std::in_place, prof::Section::MenuOnline);
    HandleOnlineSeries();
    if (AppState::Menu == game_values.appstate) {
        if (!cmd::g_net.enabled())
            HandleOnlineEvents();
        if (mCurrentMenu == mOnlineLobbyMenu.get())
            mOnlineLobbyMenu->Sync();
        SyncOnlineSettings();
        FollowControllers();
        //(--net-theater: the host watches a replay with the first who joins)
        {
            static bool theaterTested = false;
            rollback::NetGame& net = rollback::NetGame::instance();
            if (!cmd::g_net.theater.empty() && !theaterTested && net.lobby() && net.isHost() && net.hasOthers()
                && net.lobby()->phase() == rollback::NetLobby::Phase::Lobby) {
                theaterTested = true;
                std::string error;
                if (replay::startPlayback(cmd::g_net.theater, error)) {
                    net.startTheater(cmd::g_net.theater);
                    mOnlineTheaterPick = true;
                    return;
                }
                printf("netplay: --net-theater: %s\n", error.c_str());
            }
        }
        if (StartWatchingTheater())
            return;

        //--replay: plays it once, at startup
        static bool replayFromArgsStarted = false;
        if (!cmd::g_replay.empty() && !replayFromArgsStarted) {
            replayFromArgsStarted = true;
            std::string error;
            if (replay::startPlayback(cmd::g_replay, error))
                return;
            printf("replay: can't play %s: %s\n", cmd::g_replay.c_str(), error.c_str());
            if (cmd::g_autotest.enabled) {
                Exit();
                return;
            }
        }

#ifdef SMW_HAS_EDITORS
        //A lobby's host asked us into its editor (as it started, or as we arrived)
        editors::Editor invited;
        if (editors::coedit::takeLobbyInvite(invited) && InEditorLobby() && editors::coedit::state() == editors::coedit::State::Off)
            JoinLobbyEditing();

        //Joining an editing session: the editor opens once the host answers
        if (editors::coedit::state() != editors::coedit::State::Off) {
            editors::coedit::pump();
            const editors::coedit::State coeditState = editors::coedit::state();
            if (coeditState == editors::coedit::State::Joined) {
                const bool lobbySession = editors::coedit::overLobby();
                if (!RunEditor(editors::coedit::editor()))
                    return;
                if (lobbySession)
                    BackToLobbyFromEditor();
            } else if (coeditState == editors::coedit::State::Ended && editors::coedit::overLobby()) {
                //(the host ended it before we were in)
                mOnlineLobbyMenu->SetNotice(editors::coedit::statusText());
                editors::coedit::leave("");
            } else if (coeditState == editors::coedit::State::Ended) {
                mEditorsMenu->SetStatus(editors::coedit::statusText());
                editors::coedit::leave("");
            } else if (coeditState == editors::coedit::State::Connecting) {
                mEditorsMenu->SetStatus(editors::coedit::statusText());
            }
        }
#endif

        onlineProfile.reset();
        std::optional<prof::Scope> inputProfile(std::in_place, prof::Section::MenuInput);
        MenuCodeEnum code = MENU_CODE_NONE;
        //(online, the world map runs only on the frames its lockstep has a tick for: OnlineSeriesWorldTick)
        mSeriesSkipUpdate = rollback::NetGame::instance().seriesActive();
        if (cmd::g_autotest.enabled)
            code = AutoTestMenuUpdate();
        //Online tournaments, tours and worlds: the host leads the menus (MenuOnlineSeries.cpp)
        //(LB and RB: the options screens' pages)
        if (MENU_CODE_NONE == code && menupad::shoulder() != 0)
            code = OptionsPageCode(menupad::shoulder());
        if (MENU_CODE_NONE == code && !OnlineSeriesInput(code)) {
            code = mCurrentMenu->SendInput(&game_values.playerInput);
            //(nothing from the buttons: what the mouse did)
            if (MENU_CODE_NONE == code)
                code = ApplyPointer();
        }
        //(the editors menu's own buttons: what they lead to)
        if (MENU_CODE_EDITORS_ACTION == code)
            code = mEditorsMenu->Act();
        inputProfile.reset();
        //(--at-world-map-only: a stage reached is won at once by the team in control, no match: the
        //world map's turns go on)
        if (cmd::g_autotest.worldMapOnly && mCurrentMenu == mWorldMenu.get() &&
                (code == MENU_CODE_TOUR_STOP_CONTINUE_FORCED || code == MENU_CODE_WORLD_STAGE_START)) {
            game_values.singleplayermode = -1;
            mWorldMenu->miWorld->SetCurrentStageToCompleted(mWorldMenu->miWorld->ControllingTeam());
            code = MENU_CODE_NONE;
        }

        if (!HandleMenuCode(code, fGenerateMapThumbs))
            return;
    }

    onlineProfile.reset();

    //--------------- draw everything ----------------------

    //(a frame behind runs ticks to catch up: only its last draws, the others only update)
    const bool draw = drawsThisTick();

    //Don't draw backdrop for world
    if (!draw)
        ;
    else if (mCurrentMenu != mWorldMenu.get()) {
        rm->ensureMenuBackdrop();    //(low memory: freed in a match)
        rm->menu_backdrop.draw(0, 0);
    }
    else
        SDL_FillSurfaceRect(screen, nullptr, SDL_MapSurfaceRGB(screen, 0, 0, 0));

    //(online, the world map only runs with the ticks of its lockstep)
    const bool worldWaits = mCurrentMenu == mWorldMenu.get() && rollback::NetGame::instance().seriesActive() &&
        (mSeriesSkipUpdate || game_values.appstate != AppState::Menu);
    if (!worldWaits) {
        prof::Scope profile(prof::Section::MenuUpdate);
        mCurrentMenu->Update();
    }
    menupanel::beginFrame();
    //(every menu has the footer of prompts: the ones that don't draw their own, the usual one; not
    //the screens the whole of which is their picture: the world map, the map thumbnails, the
    //tournament's scoreboard and bonus wheel, a tour's stop)
    const bool wholeScreen = mCurrentMenu == mWorldMenu.get() || mCurrentMenu == mMapFilterEditMenu.get() ||
        mCurrentMenu == mTournamentScoreboardMenu.get() || mCurrentMenu == mBonusWheelMenu.get() || mCurrentMenu == mTourStopMenu.get();
    setMenuHintsInTitle(wholeScreen);
    std::optional<prof::Scope> drawProfile;
    if (draw)
        drawProfile.emplace(prof::Section::MenuDraw);
    if (draw) {
        mCurrentMenu->Draw();
        //(--at-world-map-only with --at-shot-dir: the world map's picture every 100 frames)
        if (cmd::g_autotest.worldMapOnly && !cmd::g_autotest.shotDir.empty() && mCurrentMenu == mWorldMenu.get()) {
            static int worldShots = 0;
            if (++worldShots % 100 == 0)
                gfx_save_screenshot(cmd::g_autotest.shotDir + "/world_" + std::to_string(worldShots / 100) + ".png");
        }
        if (!menupanel::footerDrawn() && !wholeScreen) {
            prof::Scope hintsProfile(prof::Section::MenuHints);
            if (mCurrentMenu == mMainMenu.get())
                menupanel::footer(menupanel::standardPrompts(false, nullptr), mMainMenu->focusHint());
            else
                menupanel::footer(menupanel::standardPrompts(mCurrentMenu->ChangingValue(), "back"));
        }
        DrawOnlineSeriesNotice();
        //(who joined or left the lobby)
        if (mOnlineToastFrames > 0) {
            --mOnlineToastFrames;
            const rollback::NetLobby* toastLobby = rollback::NetGame::instance().lobby();
            if (toastLobby && mOnlineToastPeer >= 0 && toastLobby->peer(mOnlineToastPeer).present && !toastLobby->peer(mOnlineToastPeer).name.empty())
                mOnlineToast = toastLobby->peer(mOnlineToastPeer).name + " joined";
            if (toastLobby && !mOnlineToast.empty()) {
                const bool good = mOnlineToastGood;
                //(the lobby: over the middle of the team box, not on the player cards and buttons
                //under it; other menus: near the bottom)
                const int toastY = mCurrentMenu == mOnlineLobbyMenu.get() ? 158 : 384;
                theme::announce(App::screenWidth / 2, toastY, mOnlineToast, [good](int ix, int iy) {
                    theme::statusIcon(ix + 8, iy + 8, good ? theme::Status::Good : theme::Status::Warn);
                });
            }
        }
        DrawDeterminismReport();
    }
    //(the determinism test's result, on the Xbox: a button quits)
    if (determinism::finished()) {
        for (const COutputControl& keys : game_values.playerInput.outputControls)
            if (keys.menu_select.fPressed || keys.menu_cancel.fPressed)
                Exit();
    }

    if (iDisplayError > DISPLAY_ERROR_NONE) {
        if (draw) {
            rm->spr_selectfield.draw(70, 400, {0, 0, 484, 32});
            rm->spr_selectfield.draw(554, 400, {496, 0, 16, 32});

            if (iDisplayError == DISPLAY_ERROR_READ_TOUR_FILE)
                rm->menu_font_large.drawCentered(320, 405, "Error Reading Tour File!");
            if (iDisplayError == DISPLAY_ERROR_READ_WORLD_FILE)
                rm->menu_font_large.drawCentered(320, 405, "Error Reading World File!");
            else if (iDisplayError == DISPLAY_ERROR_MAP_FILTER)
                rm->menu_font_large.drawCentered(320, 405, "No Maps Meet All Filter Conditions!");
        }

        if (--iDisplayErrorTimer == 0)
            iDisplayError = DISPLAY_ERROR_NONE;
    }

    if (game_values.screenfadespeed != 0) {
        game_values.screenfade += game_values.screenfadespeed;

        if (game_values.screenfade <= 0) {
            game_values.screenfadespeed = 0;
            game_values.screenfade = 0;
        } else if (game_values.screenfade >= 255) {
            game_values.screenfadespeed = 0;
            game_values.screenfade = 255;
        }
    }

    if (draw && game_values.screenfade > 0) {
        prof::Scope shadeProfile(prof::Section::MenuShade);
        rm->drawShade(static_cast<Uint8>(game_values.screenfade));
    }

    if (draw && cmd::g_autotest.enabled && cmd::g_autotest.kind == cmd::AutoTestArgs::Kind::Shots)
        AutoTestAfterDraw();

    if (game_values.screenfade == 255) {
        rollback::NetGame& net = rollback::NetGame::instance();
        if (AppState::StartGame == game_values.appstate && net.active() && net.seriesActive() && !net.isHost()) {
            //A stage of the world map: the host's config starts it
            return;
        }
        if (AppState::StartGame == game_values.appstate && net.active()) {
            //Online: the host sends the match it set up to the peers; the game
            //switches to it by itself once they accept (see rollback/NetLobby.h)
            std::string error;
            if (!net.startMatch(error)) {
                printf("netplay: can't start this match online: %s\n", error.c_str());
                mOnlineLobbyMenu->SetNotice("Can't start the match: " + error);
                if (net.seriesActive()) {
                    net.endSeries("the match couldn't start: " + error);
                    OnlineSeriesEnded("Can't start the match: " + error);
                }
            }
            game_values.appstate = AppState::Menu;
            game_values.screenfadespeed = -8;
            return;
        }

        if (AppState::StartGame == game_values.appstate) {
            LaunchMatch();
            return;
        } else if (AppState::StartWorld == game_values.appstate) { //Fade to world match type
            game_values.screenfadespeed = -8;

            mCurrentMenu = mWorldMenu.get();
            mCurrentMenu->ResetMenu();

            rm->backgroundmusic[2].stop();
            rm->backgroundmusic[5] = sfxMusic(worldmusiclist->currentMusic(g_worldmap.GetMusicCategory(), g_worldmap.GetWorldName()));
            rm->backgroundmusic[5].play(false, false);
            fNeedMenuMusicReset = true;

            mWorldMenu->miWorld->DisplayTeamControlAnnouncement();

            game_values.appstate = AppState::Menu;
        }
    }

    if (fGenerateMapThumbs) {
        rm->menu_dialog.draw(160, 176, {0, 0, 160, 64});
        rm->menu_dialog.draw(App::screenWidth/2, 176, {352, 0, 160, 64});
        rm->menu_dialog.draw(160, 240, {0, 416, 160, 64});
        rm->menu_dialog.draw(App::screenWidth/2, App::screenHeight/2, {352, 416, 160, 64});
        rm->menu_font_large.drawCentered(App::screenWidth/2, 215, "Refreshing Map Thumbnails");
        rm->menu_font_large.drawCentered(App::screenWidth/2, 245, "Please Wait...");
    }

#ifdef _DEBUG
    if (g_fAutoTest)
        rm->menu_font_small.drawRightJustified(635, 5, "Auto");

    if (g_fRecordTest)
        rm->menu_font_small.drawRightJustified(635, 5, "Recording...");
#endif

    if (fGenerateMapThumbs) {
        fGenerateMapThumbs = false;
        rm->backgroundmusic[2].togglePause();

        //Reload map auto filters from live map files (don't use the cache)
        maplist->ReloadMapAutoFilters();

        //Write out all the map thumbnails for the map browser and filter editor
        std::map<std::string, MapListNode>::iterator itr = maplist->GetIteratorAt(0, false);

        short iMapCount = maplist->count();
        for (short iMap = 0; iMap < iMapCount; iMap++) {
            g_map->loadMap((*itr).second.filename, read_type_preview);
            g_map->saveThumbnail(mapThumbnailPath(itr->second.filename), false);

            itr++;
        }

        rm->backgroundmusic[2].togglePause();
    }
}

// The window's and the keyboard's events (the input devices get them too). False: the game quits.
bool MenuState::PollMenuEvents()
{
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        gfx_eventtoscreen(&event);    //(the mouse in the screen's pixels at any window size)
        prompts::note(event);         //(the button prompts: a controller's buttons or the keys)
        switch (event.type) {
        case SDL_EVENT_QUIT:
            Exit();
            return false;

        case SDL_EVENT_JOYSTICK_ADDED:
        case SDL_EVENT_JOYSTICK_REMOVED:
            JoystickManager::instance().handleEvent(event);
            menupad::devicesChanged();
            break;

        //The mouse: the pointer shows while it's used (and hides with a key or a button)
        case SDL_EVENT_MOUSE_MOTION:
            SDL_ShowCursor();
            mPointer.moved = true;
            mPointer.x = static_cast<short>(event.motion.x);
            mPointer.y = static_cast<short>(event.motion.y);
            break;

        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            SDL_ShowCursor();
            if (event.button.button == SDL_BUTTON_LEFT || event.button.button == SDL_BUTTON_RIGHT) {
                mPointer.click = event.button.button == SDL_BUTTON_LEFT ? 1 : 2;
                mPointer.clickX = static_cast<short>(event.button.x);
                mPointer.clickY = static_cast<short>(event.button.y);
            }
            break;

        case SDL_EVENT_MOUSE_WHEEL:
            mPointer.wheel += event.wheel.y > 0 ? 1 : event.wheel.y < 0 ? -1 : 0;
            break;

        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
            SDL_HideCursor();
            break;

        case SDL_EVENT_KEY_DOWN: {
            SDL_HideCursor();
            menupad::noteKey(event.key.key);
            if (event.key.key == SDLK_F1) {
                game_values.showfps = !game_values.showfps;
            }

#ifdef _DEBUG
            if (event.key.key == SDLK_F2) {
                game_values.frameadvance = !game_values.frameadvance;
            }
#endif
            if (event.key.mod & (SDL_KMOD_LALT | SDL_KMOD_RALT)) {
                //ALT + F4 = close window
                if (event.key.key == SDLK_F4) {
                    Exit();
                    return false;
                } //ALT + Enter = fullscreen/windowed toggle
                else if (event.key.key == SDLK_RETURN) {
                    game_values.fullscreen = !game_values.fullscreen;
                    gfx_changefullscreen(game_values.fullscreen);
                    blitdest = screen;

                    continue;
                }
            }

            if (event.key.key == SDLK_INSERT || event.key.key == SDLK_F12) {
                gfx_take_screenshot();
            }
#ifdef _DEBUG
            //Pressing insert in debug mode turns on automated testing
            if (event.key.key == SDLK_F8) {
                g_fAutoTest = !g_fAutoTest;

                if (g_fAutoTest) {
                    mCurrentMenu = mMainMenu.get();
                    mCurrentMenu->ResetMenu();

                    LoadScript("Scripts/StartMenuAutomation.txt");
                }
            }

            if (event.key.key == SDLK_HOME) {
                g_fRecordTest = !g_fRecordTest;

                if (g_fRecordTest) {
                    StartRecordScript();
                } else {
                    SaveScript("Scripts/SavedScript.txt");
                }
            }

            if (event.key.key == SDLK_END) {
                AddEmtpyLineToScript();
            }

#endif
            break;
        }

        default:
            break;
        }

        game_values.playerInput.Update(event, 1);
    }
    return true;
}

// What the mouse did since the last frame, done to the current menu: the code to handle
MenuCodeEnum MenuState::ApplyPointer()
{
    const PendingPointer pointer = mPointer;
    mPointer = {};
    MenuCodeEnum code = MENU_CODE_NONE;
    if (pointer.moved)
        code = mCurrentMenu->PointerMove(pointer.x, pointer.y);
    //(a click on the footer's "back": as B, as a right click)
    if (pointer.click == 1 && menupanel::footerBackAt(pointer.clickX, pointer.clickY))
        code = mCurrentMenu->PointerClick(pointer.clickX, pointer.clickY, true);
    else if (pointer.click)
        code = mCurrentMenu->PointerClick(pointer.clickX, pointer.clickY, pointer.click == 2);
    else if (pointer.wheel)
        code = mCurrentMenu->PointerWheel(pointer.wheel > 0 ? 1 : -1);
    return code;
}

MenuCodeEnum MenuState::OptionsPageCode(int dir) const
{
    struct Page {
        const UI_Menu* menu;
        MenuCodeEnum code;
    };
    //(in the order of the Options menu's buttons)
    const Page pages[] = {{mGameplayOptionsMenu.get(), MENU_CODE_TO_GAMEPLAY_OPTIONS_MENU},
        {mTeamOptionsMenu.get(), MENU_CODE_TO_TEAM_OPTIONS_MENU},
        {mPowerupDropRatesMenu.get(), MENU_CODE_TO_POWERUP_SELECTION_MENU},
        {mPowerupSettingsMenu.get(), MENU_CODE_TO_POWERUP_SETTINGS_MENU},
        {mProjectileOptionsMenu.get(), MENU_CODE_TO_PROJECTILES_OPTIONS_MENU},
        {mProjectileLimitsMenu.get(), MENU_CODE_TO_PROJECTILES_LIMITS_MENU},
        {mGraphicsOptionsMenu.get(), MENU_CODE_TO_GRAPHICS_OPTIONS_MENU},
        {mEyeCandyOptionsMenu.get(), MENU_CODE_TO_EYECANDY_OPTIONS_MENU},
        {mSoundOptionsMenu.get(), MENU_CODE_TO_SOUND_OPTIONS_MENU}};
    constexpr int COUNT = static_cast<int>(sizeof(pages) / sizeof(pages[0]));
    for (int k = 0; k < COUNT; k++) {
        if (pages[k].menu == mCurrentMenu)
            return pages[(k + dir + COUNT) % COUNT].code;
    }
    return MENU_CODE_NONE;
}

// The screen has faded out to start a match: its settings, its map and music, then the gameplay
// The match's pictures of the map's layers (the back ones, the front ones, the animated tiles'
// second copies) and its animated tiles: a match's start, and the editor in the match after an edit
void BuildMatchMapLayers()
{
    //(a test run without drawing: the layers are pictures only (nothing the simulation reads), and
    //never shown; drawing them, the tilesets loaded for it, was a third of a second of each match)
    if (cmd::g_autotest.enabled && cmd::g_autotest.norender) {
        g_map->SetupAnimatedTiles();
        return;
    }
    //(low memory, not the Map Maker: the tiles the map draws gathered onto small pages one tileset at a
    //time, so only one tileset's whole image is ever loaded; the layers below draw from the pages)
    g_map->prepareMatchTiles(platform::lowMemory() &&
        !(game_values.gamemode && game_values.gamemode->gamemode == game_mode_mapmaker));
    g_map->predrawbackground(rm->spr_background, rm->spr_backmap[0]);
    g_map->predrawforeground(rm->spr_frontmap[0]);

    //(the second copy, the animated tiles' other buffer: the same pixels, copied, not drawn again;
    //set up as the drawing sets it: the back layer opaque, the front one blended)
    if (rm->useSecondMapLayers(g_map->hasAnimatedTiles())) {
        if (gfx_copypixels(rm->spr_backmap[0].getSurface(), rm->spr_backmap[1].getSurface()))
            SDL_SetSurfaceBlendMode(rm->spr_backmap[1].getSurface(), SDL_BLENDMODE_NONE);
        else
            g_map->predrawbackground(rm->spr_background, rm->spr_backmap[1]);
        if (gfx_copypixels(rm->spr_frontmap[0].getSurface(), rm->spr_frontmap[1].getSurface())) {
            SDL_SetSurfaceColorKey(rm->spr_frontmap[1].getSurface(), false, 0);
            SDL_SetSurfaceBlendMode(rm->spr_frontmap[1].getSurface(), SDL_BLENDMODE_BLEND);
        } else {
            g_map->predrawforeground(rm->spr_frontmap[1]);
        }
    }
    g_map->fitDrawAreas(rm->spr_frontmap[0]);    //(only where it shows)
    g_map->SetupAnimatedTiles();
}

void MenuState::LaunchMatch()
{
    loadlog::mark("match: the fade out ended");
    g_autoTestLoadStartNs = SDL_GetTicksNS();
    SDL_HideCursor();    //(the menus' pointer: not in the match)
#ifdef SMW_HAS_EDITORS
    editors::freeKeptGraphics();    //(an editor's graphics, kept in the menus: the match's memory)
#endif
    //(64 MB on the Xbox: the menus' memory goes before the match's map, music and sprites load)
    rm->freeMenuGraphicsForMatch(game_values.matchtype == MatchType::World);
    if (platform::lowMemory()) {
        MI_MapPreview::ReleaseAllForMatch();    //(the menus' map previews: 2.3 MB, made again in the menus)
        MI_MapBrowser::ReleaseAllForMatch();    //(the map browser's thumbnails: 0.7 MB, loaded again when it opens)
        releaseMenuLookSurfaces();    //(the menus' focus drawing: nothing kept now)
    }
    if (game_values.matchtype != MatchType::World)
        mWorldMenu->miWorld->releaseSurfaces();
    if (game_values.matchtype == MatchType::QuickGame)
        mModeOptionsMenu->SetRandomGameModeSettings(game_values.gamemode->gamemode);
    else
        SetGameModeSettingsFromMenu();

    if (game_values.matchtype == MatchType::World && game_values.tourstops[game_values.tourstopcurrent]->iStageType == 1) {
        g_map->loadMap(convertPath("maps/special/two52_special_bonushouse.map"), read_type_full);
        LoadCurrentMapBackground();

        if (game_values.music) {
            rm->backgroundmusic[0] = sfxMusic(worldmusiclist->currentMusic(WorldMusicCategory::Bonus, ""));
            rm->backgroundmusic[0].play(false, false);
        }
    } else {
        std::string sShortMapName = "";

        bool fMiniGameMapFound = false;

        if (game_values.matchtype == MatchType::World) {
            if (game_values.gamemode->gamemode == game_mode_pipe_minigame ||
                    game_values.gamemode->gamemode == game_mode_boss_minigame ||
                    game_values.gamemode->gamemode == game_mode_boxes_minigame) {
                fMiniGameMapFound = maplist->findexact(game_values.tourstops[game_values.tourstopcurrent]->pszMapFile.c_str(), true);

                if (fMiniGameMapFound) {
                    g_map->loadMap(maplist->currentFilename(), read_type_full);
                    sShortMapName = maplist->currentShortmapname();
                }
            }
        }

        if (game_values.gamemode->gamemode == game_mode_pipe_minigame) {
            if (!fMiniGameMapFound) {
                g_map->loadMap(convertPath("maps/special/two52_special_pipe_minigame.map"), read_type_full);
                sShortMapName = "minigamepipe";
            }
        } else if (game_values.gamemode->gamemode == game_mode_boss_minigame) {
            if (!fMiniGameMapFound) {
                Boss bossType = game_values.gamemodesettings.boss.bosstype;
                bossgamemode->SetBossType(bossType);
                switch (bossType) {
                    case Boss::Hammer:
                        g_map->loadMap(convertPath("maps/special/two52_special_hammerboss_minigame.map"), read_type_full);
                        break;
                    case Boss::Bomb:
                        g_map->loadMap(convertPath("maps/special/two52_special_bombboss_minigame.map"), read_type_full);
                        break;
                    case Boss::Fire:
                        g_map->loadMap(convertPath("maps/special/two52_special_fireboss_minigame.map"), read_type_full);
                        break;
                }
                sShortMapName = "minigameboss";
            }
        } else if (game_values.gamemode->gamemode == game_mode_boxes_minigame) {
            if (!fMiniGameMapFound) {
                g_map->loadMap(convertPath("maps/special/two52_special_boxes_minigame.map"), read_type_full);
                sShortMapName = "minigameboxes";
            }
        } else if (game_values.matchtype == MatchType::QuickGame) {
            //Load a random map for the quick game
            std::string szMapName = maplist->randomFilename();
            g_map->loadMap(szMapName, read_type_full);
            sShortMapName = stripPathAndExtension(szMapName);

            printf("  State: GS_START_GAME, Match type: MatchType::QuickGame\n");
#ifdef SMW_HAS_EDITORS
        } else if (!mTestPlay.map.empty()) {
            //The map the editor closed to play (its scratch file)
            g_map->loadMap(mTestPlay.map, read_type_full);
            sShortMapName = stripPathAndExtension(mTestPlay.map);
            printf("testplay: playing %08x (tiles %08x types %08x blocks %08x)\n", g_map->tilesHash(), g_map->tilesHash(1), g_map->tilesHash(2), g_map->tilesHash(3));
#endif
        } else {
            g_map->loadMap(maplist->currentFilename(), read_type_full);
            sShortMapName = maplist->currentShortmapname();
            matchedit::prepareMap();
        }

        loadlog::mark("match: map");
        LoadCurrentMapBackground();
        loadlog::mark("match: background");

        //Allows all players to start the game
        game_values.singleplayermode = -1;

        //(a replay: the song it recorded first, from the start; not one of the map's first, then that)
        if (game_values.music && !replay::startMusic()) {
            musiclist->setRandomMusic(static_cast<MusicCategory>(g_map->musicCategoryID), sShortMapName.c_str(), g_map->szBackgroundFile);
            rm->backgroundmusic[0] = sfxMusic(musiclist->currentMusic());
            rm->backgroundmusic[0].play(game_values.playnextmusic, false);
        }
        loadlog::mark("match: music");
    }

    game_values.appstate = AppState::Game;
    printf("  GS_GAME\n");

    //The replay of this match (match history): from here on, the
    //match plays from the seed that the replay keeps
    replay::beginLocal(g_map->loadedFile());
    loadlog::mark("match: replay started");

    rm->prepareModeSkins(game_values.gamemode ? game_values.gamemode->gamemode : -1);    //(low memory: Shy Guy's, the chicken's: their mode's only)
    BuildMatchMapLayers();
    loadlog::mark("match: the map's layers drawn");
    LoadMapObjects(false);
    loadlog::mark("match: animated tiles, map objects");

    GameStateManager::instance().changeStateTo(&GameplayState::instance());
    loadlog::mark("match: gameplay state entered");
}

#ifdef SMW_HAS_EDITORS
// Runs an editor (alone, or in the editing session that is open); false if
// the game quits
bool MenuState::RunEditor(editors::Editor editor)
{
    //The editor runs in the window until it is closed (EditorLauncher.h)
    rm->backgroundmusic[2].stop();
    const bool keepRunning = editors::run(editor);
    const bool together = editors::coedit::state() != editors::coedit::State::Off;
    if (together) {
        editors::coedit::leave(editors::coedit::isHost() ? "the host left" : "left");
        mEditorsMenu->SetStatus("The editing session ended");
    } else {
        mEditorsMenu->SetStatus("");
    }
    if (!keepRunning) {
        Exit();
        return false;
    }
    if (game_values.music)
        rm->backgroundmusic[2].play(false, false);
    //Maps saved in the editor: the map field shows the list again
    mGameSettingsMenu->miMapField->LoadCurrentMap();
    game_values.playerInput.ResetKeys();
    //(a controller's buttons held as the editor closed aren't presses in the menus)
    menupad::resync();
    //"Play this map": its match now, the editor again after it
    if (const std::string play = editors::takeTestPlayRequest(); !play.empty() && editor == editors::Editor::Level)
        StartTestPlay(play);
    return true;
}

// Player 1 alone on the map, in frag mode without a goal: the match lasts until they leave it. What
// that changes of the settings is kept here and put back after it (EndTestPlay), and nothing of it
// is written to the settings file (StartGame)
void MenuState::StartTestPlay(const std::string& file)
{
    TestPlay& t = mTestPlay;
    for (int k = 0; k < 4; k++) {
        t.playercontrol[k] = game_values.playercontrol[k];
        t.teamcounts[k] = game_values.teamcounts[k];
        for (int s = 0; s < 3; s++)
            t.teamids[k][s] = game_values.teamids[k][s];
    }
    t.scoreCount = g_sim.score_cnt;
    t.matchtype = game_values.matchtype;
    t.gamemode = game_values.gamemode;
    CGameMode* frag = gamemodes[game_mode_frag];
    t.fragGoal = frag->goal;

    for (int k = 0; k < 4; k++) {
        game_values.playercontrol[k] = k == 0 ? 1 : 0;
        game_values.teamcounts[k] = k == 0 ? 1 : 0;
        for (int s = 0; s < 3; s++)
            game_values.teamids[k][s] = 0;
    }
    g_sim.score_cnt = 1;
    game_values.matchtype = MatchType::SingleGame;
    game_values.gamemode = frag;
    frag->goal = -1;    //(unlimited)

    t.map = file;
    editors::setTestPlaying(true);
    mCurrentMenu = mEditorsMenu.get();
    printf("editors: playing %s\n", file.c_str());
    StartGame();
}

// Back from the test play: the settings as they were, and the editor opens on the map again
void MenuState::EndTestPlay()
{
    TestPlay& t = mTestPlay;
    for (int k = 0; k < 4; k++) {
        game_values.playercontrol[k] = t.playercontrol[k];
        game_values.teamcounts[k] = t.teamcounts[k];
        for (int s = 0; s < 3; s++)
            game_values.teamids[k][s] = t.teamids[k][s];
    }
    g_sim.score_cnt = t.scoreCount;
    game_values.matchtype = t.matchtype;
    gamemodes[game_mode_frag]->goal = t.fragGoal;
    if (t.gamemode)
        game_values.gamemode = t.gamemode;

    editors::setTestPlaying(false);
    editors::setTestPlayReturn(t.map);
    t.map.clear();
    t.reopenEditor = true;
    mCurrentMenu = mEditorsMenu.get();
}
#endif

// The determinism test's result (Determinism.h), over the menu: the Xbox has no console to print it to
void MenuState::DrawDeterminismReport()
{
    if (!determinism::finished())
        return;
    const std::vector<std::string>& lines = determinism::report();
    const int h = 70 + static_cast<int>(lines.size()) * 22;
    const int y = (App::screenHeight - h) / 2;
    menupanel::box(30, y, 580, h);
    int ly = y + 16;
    for (size_t k = 0; k < lines.size(); k++) {
        const bool verdict = k + 1 == lines.size();
        (verdict || k == 0 ? rm->menu_font_large : rm->menu_font_small).drawCentered(320, ly, lines[k].c_str());
        ly += 22;
    }
    rm->menu_font_small.drawCentered(320, y + h - 26, "Press A or B to quit");
}

void MenuState::Exit()
{
#ifdef __EMSCRIPTEN__
    return;
#endif
    //Online: tell the others that this machine is gone
    rollback::NetGame& net = rollback::NetGame::instance();
    if (net.active() && !cmd::g_net.enabled())
        net.leave();

    game_values.appstate = AppState::Quit;
    game_values.WriteConfig();
}

void MenuState::ResetTournamentBackToMainMenu()
{
    mCurrentMenu = mMainMenu.get();
    mCurrentMenu->ResetMenu();

    if (game_values.matchtype != MatchType::SingleGame && game_values.matchtype != MatchType::QuickGame && game_values.matchtype != MatchType::MiniGame) {
        if (fNeedMenuMusicReset) {
            rm->backgroundmusic[3].stop();
            rm->backgroundmusic[2].play(false, false);
            fNeedMenuMusicReset = false;
        }
    }
}
