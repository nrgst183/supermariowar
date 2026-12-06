// MenuState (GSMenu.h): what the menu codes do (HandleMenuCode), the game setup before a match, the
// team that controls the settings menu

#include "GSMenu.h"

#include "rollback/NetGame.h"

#include "FileList.h"
#include "GameValues.h"
#include "GSGameplay.h"
#include "MapFavorites.h"
#include "MapList.h"
#include "ResourceManager.h"
#include "SimulationState.h"
#include "gamemodes/BonusHouse.h"
#include "gamemodes/MiniBoss.h"
#include "gamemodes/MiniBoxes.h"
#include "gamemodes/MiniPipe.h"
#include "ui/MI_BonusWheel.h"
#include "ui/MI_MapBrowser.h"
#include "ui/MI_MapField.h"
#include "ui/MI_MapFilterScroll.h"
#include "ui/MI_SelectField.h"
#include "ui/MI_TournamentScoreboard.h"
#include "ui/MI_TourStop.h"
#include "ui/MI_World.h"
#include "world.h"
#include "WorldTourStop.h"
#include "world/WorldMapIO.h"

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

#include <algorithm>
#include <format>
#include <string>

namespace {
// A new Map Maker session starts with one CPU player at most (the main menu's last players often
// have three): building is the point, and one CPU is enough to try the map out on. The lobby can
// add more
void capMapMakerCpus()
{
    rollback::NetLobby* lobby = rollback::NetGame::instance().lobby();
    if (!lobby)
        return;
    int cpus = 0;
    for (int k = 0; k < 4; k++)
        cpus += lobby->slot(k).kind == rollback::SlotKind::Cpu;
    if (cpus > 1)
        lobby->setCpuCount(1);
}
} // namespace

// What a menu code the current menu (or the autotest, or the online series) returned does.
// Returns false when update() should stop here (a match, a replay or an editor starts, or the game quits).
bool MenuState::HandleMenuCode(MenuCodeEnum code, bool& fGenerateMapThumbs)
{
    if (MENU_CODE_EXIT_APPLICATION == code) {
        Exit();
        return false;
    } else if (MENU_CODE_MAIN_MENU_BACK == code) {
        //B on the main menu: to its Exit; there, B again quits
        if (!mMainMenu->focusExit()) {
            Exit();
            return false;
        }
    } else if (MENU_CODE_TO_LOCAL_LOBBY == code) {
        //The main menu's Start: the lobby (of a local game, until others are let in)
        mLocalSetup.valid = false;
        OpenLocalLobby();
    } else if (MENU_CODE_TO_MAIN_MENU == code) {
        if (mOnlineSetup) {
            ReturnToOnlineLobby();
        } else if (mLocalFromLobby && mCurrentMenu == mMatchSelectionMenu.get()) {
            //(a local game's match type: back to its lobby, as it was)
            OpenLocalLobby();
        } else {
            mGameSettingsMenu->SetMapMakerSession(false);
            mLocalFromLobby = false;
            iDisplayError = DISPLAY_ERROR_NONE;
            iDisplayErrorTimer = 0;
            mSystemLinkMenu->Close();    //(the Xbox's System Link menu goes back here: its search stops)
            mCurrentMenu = mMainMenu.get();
        }
    } else if (MENU_CODE_TO_HISTORY_MENU == code) {
        mMatchHistoryMenu->miHistory->Refresh();
        mCurrentMenu = mMatchHistoryMenu.get();
    } else if (MENU_CODE_HISTORY_EXIT == code) {
        if (mOnlineTheaterPick && rollback::NetGame::instance().lobby()) {
            //(picking one to watch together: back to the lobby)
            mOnlineTheaterPick = false;
            mCurrentMenu = mOnlineLobbyMenu.get();
            mOnlineLobbyMenu->Open(false);
        } else {
            mCurrentMenu = mMainMenu.get();
        }
    } else if (MENU_CODE_ONLINE_THEATER == code) {
        //The host: a replay from the match history, the lobby watching it too
        mOnlineTheaterPick = true;
        mMatchHistoryMenu->miHistory->Refresh();
        mCurrentMenu = mMatchHistoryMenu.get();
    } else if (MENU_CODE_HISTORY_PLAY_REPLAY == code) {
        std::string error;
        const std::string replayFile = mMatchHistoryMenu->miHistory->selectedReplay();
        if (!replay::startPlayback(replayFile, error)) {
            mMatchHistoryMenu->miHistory->setMessage("Can't play it: " + error);
        } else {
            //(picked from the lobby: the others watch it too)
            rollback::NetGame& net = rollback::NetGame::instance();
            if (mOnlineTheaterPick && net.lobby() && net.isHost())
                net.startTheater(replayFile);
            rm->backgroundmusic[2].stop();
            return false;
        }
    } else if (MENU_CODE_TO_EDITORS_MENU == code) {
        mGameSettingsMenu->SetMapMakerSession(false);
        mEditorsMenu->Open();
        mCurrentMenu = mEditorsMenu.get();
    } else if (MENU_CODE_EDITORS_EXIT == code) {
        mCurrentMenu = mMainMenu.get();
    } else if (MENU_CODE_RUN_LEVEL_EDITOR == code || MENU_CODE_RUN_WORLD_EDITOR == code || MENU_CODE_HOST_LEVEL_EDITOR == code ||
            MENU_CODE_HOST_WORLD_EDITOR == code) {
#ifdef SMW_HAS_EDITORS
        const bool level = MENU_CODE_RUN_LEVEL_EDITOR == code || MENU_CODE_HOST_LEVEL_EDITOR == code;
        const editors::Editor editor = level ? editors::Editor::Level : editors::Editor::World;
        if (MENU_CODE_HOST_LEVEL_EDITOR == code || MENU_CODE_HOST_WORLD_EDITOR == code) {
            //Editing together: a lobby, as a match's (the others find it in Join a Game); its Start opens
            //the editor for everyone
            OpenEditorLobby(editor == editors::Editor::World);
            return true;
        }
        if (!RunEditor(editor))
            return false;
#endif
    } else if (MENU_CODE_MAPMAKER_LOCAL == code) {
        //Editors > Map Maker, here: a local game's lobby (its players, CPUs and skins), then its map and
        //rules; Back from there, the Editors
        mGameSettingsMenu->SetMapMakerSession(true);
        mLocalSetup.valid = false;
        OpenLocalLobby(LobbyOrigin::Editors);
        capMapMakerCpus();
    } else if (MENU_CODE_MAPMAKER_HOST == code) {
        //(online: a match's lobby, found in Join a Game)
        mGameSettingsMenu->SetMapMakerSession(true);
        std::string error;
        if (!OpenLobby(rollback::LobbyAccess::Lan, LobbyOrigin::Editors, error)) {
            mGameSettingsMenu->SetMapMakerSession(false);
            mEditorsMenu->SetStatus("Can't host: " + error);
        } else {
            capMapMakerCpus();
        }
    } else if (MENU_CODE_JOIN_EDITOR == code) {
        //(a lobby that edits together is joined as any: from the games list)
        mSystemLinkMenu->Open();
        mCurrentMenu = mSystemLinkMenu.get();
    } else if (MENU_CODE_TO_ONLINE_MENU == code) {
        //"Join by address", from the games list
        mSystemLinkMenu->Close();
        mOnlineMenu->ClearMessage();
        mOnlineMenu->Open(UI_OnlineMenu::Mode::Join);
        mCurrentMenu = mOnlineMenu.get();
    } else if (MENU_CODE_TO_ONLINE_OPTIONS_MENU == code) {
        mOnlineMenu->ClearMessage();
        mOnlineMenu->Open(UI_OnlineMenu::Mode::Settings);
        mCurrentMenu = mOnlineMenu.get();
    } else if (MENU_CODE_ONLINE_HOST == code) {
        HostOnlineGame();
    } else if (MENU_CODE_ONLINE_JOIN == code) {
        JoinOnlineGame();
    } else if (MENU_CODE_TO_SYSTEM_LINK_MENU == code) {
        mSystemLinkMenu->Open();
        mCurrentMenu = mSystemLinkMenu.get();
    } else if (MENU_CODE_SYSTEM_LINK_JOIN == code) {
        JoinSystemLinkGame();
    } else if (MENU_CODE_SYSTEM_LINK_HOST == code) {
        HostSystemLinkGame();
    } else if (MENU_CODE_ONLINE_LOBBY_CHANGED == code) {
        mOnlineLobbyMenu->ApplyChanges();
    } else if (MENU_CODE_ONLINE_OPTIONS == code) {
        mOnlineLobbyMenu->ShowPage(UI_OnlineLobbyMenu::Page::Options);
    } else if (MENU_CODE_ONLINE_OPTIONS_BACK == code) {
        mOnlineLobbyMenu->ShowPage(UI_OnlineLobbyMenu::Page::Team);
    } else if (MENU_CODE_ONLINE_KICK == code) {
        mOnlineLobbyMenu->KickSelected();
    } else if (MENU_CODE_ONLINE_JOIN_MATCH == code) {
        rollback::NetGame::instance().joinMatchInProgress();
    } else if (MENU_CODE_ONLINE_VIEW_SETTINGS == code && InEditorLobby()) {
        JoinLobbyEditing();
    } else if (MENU_CODE_ONLINE_MATCH_SETTINGS == code && InEditorLobby()) {
        StartLobbyEditing();
        if (game_values.appstate == AppState::Quit)
            return false;
    } else if (MENU_CODE_ONLINE_VIEW_SETTINGS == code) {
        OpenOnlineSettingsView();
    } else if (MENU_CODE_ONLINE_SETTINGS_BACK == code) {
        //(the player's own Back: the lobby, though the host is on its settings, until it moves)
        mOnlineStayInLobby = true;
        CloseOnlineSettingsView();
    } else if (MENU_CODE_ONLINE_MATCH_SETTINGS == code) {
        OpenOnlineMatchSettings();
    } else if (MENU_CODE_ONLINE_LEAVE == code) {
        const rollback::NetLobby* lobby = rollback::NetGame::instance().lobby();
        const bool alone = rollback::NetGame::instance().access() == rollback::LobbyAccess::Nobody && !rollback::NetGame::instance().hasOthers();
        if (!lobby || alone || lobby->phase() == rollback::NetLobby::Phase::Joining || lobby->phase() == rollback::NetLobby::Phase::Closed)
            LeaveOnlineLobbyNow();
        else
            mOnlineLobbyMenu->OpenDialog(UI_OnlineLobbyMenu::Dialog::Leave);
    } else if (MENU_CODE_ONLINE_LEAVE_YES == code) {
        rollback::NetLobby* lobby = rollback::NetGame::instance().lobby();
        if (mOnlineLobbyMenu->dialog() == UI_OnlineLobbyMenu::Dialog::Kick) {
            const int peer = mOnlineLobbyMenu->kickPeer();
            mOnlineLobbyMenu->CloseDialog();
            if (lobby && peer > 0)
                lobby->kick(peer);
        } else {
            mOnlineLobbyMenu->CloseDialog();
            LeaveOnlineLobbyNow();
        }
    } else if (MENU_CODE_ONLINE_LEAVE_NO == code) {
        mOnlineLobbyMenu->CloseDialog();
    } else if (MENU_CODE_ONLINE_VOTE_REMATCH == code || MENU_CODE_ONLINE_VOTE_NEXT_MAP == code || MENU_CODE_ONLINE_VOTE_CLOSE == code) {
        if (rollback::NetLobby* lobby = rollback::NetGame::instance().lobby())
            lobby->setVote(MENU_CODE_ONLINE_VOTE_REMATCH == code ? rollback::NetLobby::VOTE_REMATCH
                : MENU_CODE_ONLINE_VOTE_NEXT_MAP == code    ? rollback::NetLobby::VOTE_NEXT_MAP
                                                            : rollback::NetLobby::VOTE_NONE);
        if (MENU_CODE_ONLINE_VOTE_CLOSE == code)
            mOnlineLobbyMenu->CloseDialog();
    } else if (MENU_CODE_BACK_TO_MATCH_SELECTION_MENU == code) {
        mCurrentMenu = mMatchSelectionMenu.get();
        iUnlockMinigameOptionIndex = 0;
    } else if (MENU_CODE_TO_MATCH_SELECTION_MENU == code) {
        mMatchSelectionMenu->WorldMapChanged();

        mCurrentMenu = mMatchSelectionMenu.get();
        mCurrentMenu->ResetMenu();
        iUnlockMinigameOptionIndex = 0;
    } else if (mOnlineSetup && MENU_CODE_MATCH_SELECTION_START == code) {
        //The host chose the match type for the lobby
        const MatchType selected = mMatchSelectionMenu->GetSelectedMatchType();
        mOnlineMinigame = selected == MatchType::MiniGame;
        mOnlineSeriesType = rollback::isSeriesMatchType(selected) ? selected : MatchType::SingleGame;
        if (mOnlineMinigame || mOnlineSeriesType != MatchType::SingleGame)
            StartOnlineFromSettings();
        else
            OpenOnlineGameSettings();
    } else if (MENU_CODE_MATCH_SELECTION_START == code || MENU_CODE_QUICK_GAME_START == code) {
    
        if (MENU_CODE_QUICK_GAME_START == code)
            game_values.matchtype = MatchType::QuickGame;
        else
            game_values.matchtype = mMatchSelectionMenu->GetSelectedMatchType();
        if (MENU_CODE_QUICK_GAME_START == code)
            mLocalFromLobby = false;

        if (game_values.matchtype != MatchType::Tournament) {
            game_values.tournamentcontrolteam = -1;
            SetControllingTeamForSettingsMenu(game_values.tournamentcontrolteam, false);
        }

        if (MENU_CODE_QUICK_GAME_START == code) {
            //The main menu's Go!: a random game right away, with the main menu's players on the
            //teams and characters they last had (the team select's, not shown)
            mTeamSelectMenu->ResetTeamSelect();
            EnterGameSetup();
        } else if (mLocalFromLobby) {
            //A local game from the lobby: its players and teams are set, straight to the game setup
            EnterGameSetup();
        } else {
            mTeamSelectMenu->ResetTeamSelect();
            mCurrentMenu = mTeamSelectMenu.get();
            mCurrentMenu->ResetMenu();
        }
    } else if (MENU_CODE_MATCH_SELECTION_MATCH_CHANGED == code) {
        mMatchSelectionMenu->SelectionChanged();
    } else if (MENU_CODE_WORLD_MAP_CHANGED == code) {
        mMatchSelectionMenu->WorldMapChanged();
    } else if (MENU_CODE_TO_OPTIONS_MENU == code) {
        mCurrentMenu = mOptionsMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_BACK_TO_OPTIONS_MENU == code) {
        mCurrentMenu = mOptionsMenu.get();
    } else if (MENU_CODE_BACK_TO_GRAPHIC_OPTIONS_MENU == code) {
        mCurrentMenu = mGraphicsOptionsMenu.get();
    } else if (MENU_CODE_TO_CONTROLS_MENU == code) {
        mCurrentMenu = mPlayerControlsSelectMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_BACK_TO_CONTROLS_MENU == code) {
        mCurrentMenu = mPlayerControlsSelectMenu.get();
    } else if (MENU_CODE_TO_PLAYER_1_CONTROLS == code) {
        mPlayerControlsMenu->SetPlayer(0);
        mCurrentMenu = mPlayerControlsMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_TO_PLAYER_2_CONTROLS == code) {
        mPlayerControlsMenu->SetPlayer(1);
        mCurrentMenu = mPlayerControlsMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_TO_PLAYER_3_CONTROLS == code) {
        mPlayerControlsMenu->SetPlayer(2);
        mCurrentMenu = mPlayerControlsMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_TO_PLAYER_4_CONTROLS == code) {
        mPlayerControlsMenu->SetPlayer(3);
        mCurrentMenu = mPlayerControlsMenu.get();
        mCurrentMenu->ResetMenu();
    }
    else if (MENU_CODE_TOGGLE_FULLSCREEN == code) {
            gfx_changefullscreen(game_values.fullscreen);
        blitdest = screen;
    }
    else if (MENU_CODE_TO_GAME_SETUP_MENU == code && rollback::isSeriesMatchType(game_values.matchtype) && rollback::NetGame::instance().active() &&
            rollback::NetGame::instance().isHost()) {
        //Online (--autotest): the host starts a tournament, tour or world for everybody
        StartOnlineSeries();
    }
    else if (MENU_CODE_TO_GAME_SETUP_MENU == code) {
        EnterGameSetup();
    } else if (MENU_CODE_BACK_TO_GAME_SETUP_MENU == code) {
        bool fNeedTeamAnnouncement = false;
        if (game_values.matchtype == MatchType::World) {
            if (game_values.tournamentwinner == -2 || (game_values.tournamentwinner >= 0 && game_values.bonuswheel == BonusWheelStyle::Off)) {
                ResetTournamentBackToMainMenu();
            } else if (game_values.tournamentwinner >= 0) {
                mBonusWheelMenu->miBonusWheel->Reset(true);
                mCurrentMenu = mBonusWheelMenu.get();
            } else {
                mCurrentMenu = mWorldMenu.get();
                mWorldMenu->miWorldStop->Refresh(game_values.tourstopcurrent);

                fNeedTeamAnnouncement = true;
            }
        } else {
            if (game_values.tournamentwinner == -2) { //Tied Tour Result
                ResetTournamentBackToMainMenu();
            } else if (game_values.tournamentwinner >= 0) { //Tournament/Tour Won and Bonus Wheel will be spun
                if (game_values.bonuswheel == BonusWheelStyle::Off || (game_values.matchtype == MatchType::Tour && !game_values.tourstops[game_values.tourstopcurrent - 1]->iBonusType)) {
                    ResetTournamentBackToMainMenu();
                } else {
                    mBonusWheelMenu->miBonusWheel->Reset(true);
                    mCurrentMenu = mBonusWheelMenu.get();
                }
            } else { //Next Tour/Tourament Game
                if (game_values.matchtype == MatchType::Tour) {
                    mCurrentMenu = mTourStopMenu.get();
                } else {
                    mCurrentMenu = mGameSettingsMenu.get();
                }
            }
        }

        mCurrentMenu->ResetMenu();

        //Set the controlling team for tournament mode
        if (MatchType::Tournament == game_values.matchtype && game_values.tournamentwinner == -1)
            SetControllingTeamForSettingsMenu(game_values.tournamentcontrolteam, true);

        if (fNeedTeamAnnouncement)
            mWorldMenu->miWorld->DisplayTeamControlAnnouncement();
    } else if (MENU_CODE_BACK_TO_GAME_SETUP_MENU_FROM_MODE_SETTINGS == code) {
        mCurrentMenu = mGameSettingsMenu.get();
    } else if (MENU_CODE_MODE_CHANGED == code) {
        game_values.gamemode = gamemodes[mGameSettingsMenu->GetCurrentGameModeID()];
        mGameSettingsMenu->RefreshGameModeButtons();
    } else if (MENU_CODE_BACK_TEAM_SELECT_MENU == code) {
        if (mOnlineSetup) {
            ReturnToOnlineLobby();
        } else if (game_values.matchtype == MatchType::World) {
            mWorldMenu->OpenExitDialog();
        } else if (game_values.matchtype == MatchType::Tour) {
            mTourStopMenu->OpenExitDialog();
        } else if (game_values.matchtype == MatchType::Tournament) {
            mGameSettingsMenu->OpenExitDialog();

            if (iTournamentAITimer > 0)
                SetControllingTeamForSettingsMenu(-1, false);
        } else if (mLocalFromLobby && mGameSettingsMenu->MapMakerSession()) {
            //(the Map Maker's: back to its lobby, as it was)
            OpenLocalLobby(LobbyOrigin::Editors);
        } else if (mLocalFromLobby) {
            //(a local game from the lobby has no team select: its teams are the lobby's)
            mCurrentMenu = mMatchSelectionMenu.get();
        } else {
            mCurrentMenu = mTeamSelectMenu.get();
            mCurrentMenu->ResetMenu();
        }
    } else if (MENU_CODE_WINDOW_SIZE_CHANGED == code) {
        gfx_setwindowsize(game_values.windowsize);
    } else if (MENU_CODE_CURSOR_STYLE_CHANGED == code) {
        gfx_setcursorstyle(game_values.cursorstyle);
    } else if (MENU_CODE_SCREEN_SIZE_CHANGED == code) {
        gfx_setscreenscale(game_values.screensize == 2 ? 0.90f : game_values.screensize == 1 ? 0.95f : 1.0f);
    } else if (MENU_CODE_SOUND_VOLUME_CHANGED == code) {
        game_values.sound = game_values.soundvolume > 0;
        sfx_setsoundvolume(game_values.soundvolume);
        ifSoundOnPlay(rm->sfx_coin);
    } else if (MENU_CODE_MUSIC_VOLUME_CHANGED == code) {
        sfx_setmusicvolume(game_values.musicvolume);

        if (game_values.musicvolume == 0)
            rm->backgroundmusic[2].stop();
        else if (game_values.musicvolume > 0 && !game_values.music)
            rm->backgroundmusic[2].play(false, false);

        game_values.music = game_values.musicvolume > 0;
    } else if (MENU_CODE_START_GAME == code) {
        if (mOnlineSetup)
            StartOnlineFromSettings();
        else
            StartGame();
    } else if (MENU_CODE_EXIT_TOURNAMENT_YES == code || MENU_CODE_EXIT_TOURNAMENT_NO == code) {
        mGameSettingsMenu->CloseExitDialog();

        if (MENU_CODE_EXIT_TOURNAMENT_YES == code)
            ResetTournamentBackToMainMenu();
        else
            SetControllingTeamForSettingsMenu(game_values.tournamentcontrolteam, false);
    } else if (MENU_CODE_EXIT_TOUR_YES == code || MENU_CODE_EXIT_TOUR_NO == code) {
        mTourStopMenu->CloseExitDialog();

        if (MENU_CODE_EXIT_TOUR_YES == code)
            ResetTournamentBackToMainMenu();
    } else if (MENU_CODE_EXIT_WORLD_YES == code || MENU_CODE_EXIT_WORLD_NO == code) {
        mWorldMenu->CloseExitDialog();

        if (MENU_CODE_EXIT_WORLD_YES == code) {
            //Clear out any stored items a player might have
            for (short iPlayer = 0; iPlayer < 4; iPlayer++)
                game_values.storedpowerups[iPlayer] = -1;

            ResetTournamentBackToMainMenu();
            mWorldMenu->miWorldStop->setVisible(false);
        }
    } else if (MENU_CODE_BONUS_DONE == code) {
        if (mBonusWheelMenu->miBonusWheel->GetPowerupSelectionDone()) {
            if (game_values.matchtype == MatchType::World) {
                if (game_values.tournamentwinner == -1)
                    mCurrentMenu = mTournamentScoreboardMenu.get();
                else
                    ResetTournamentBackToMainMenu();
            } else {
                if ((game_values.matchtype == MatchType::Tour || game_values.matchtype == MatchType::Tournament) && game_values.tournamentwinner == -1 &&
                        ((game_values.matchtype != MatchType::Tour && game_values.bonuswheel == BonusWheelStyle::EveryGame) || (game_values.matchtype == MatchType::Tour && game_values.tourstops[game_values.tourstopcurrent - 1]->iBonusType))) {
                    mCurrentMenu = mTournamentScoreboardMenu.get();
                } else if (game_values.matchtype == MatchType::SingleGame) {
                    mCurrentMenu = mGameSettingsMenu.get();
                    mCurrentMenu->ResetMenu();
                    mGameSettingsMenu->miMapField->LoadCurrentMap();
                } else {
                    ResetTournamentBackToMainMenu();
                }
            }
        }
    } else if (MENU_CODE_TO_POWERUP_SELECTION_MENU == code) {
        mCurrentMenu = mPowerupDropRatesMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_TO_POWERUP_SETTINGS_MENU == code) {
        mCurrentMenu = mPowerupSettingsMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_TO_GRAPHICS_OPTIONS_MENU == code) {
        mCurrentMenu = mGraphicsOptionsMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_TO_EYECANDY_OPTIONS_MENU == code) {
        mCurrentMenu = mEyeCandyOptionsMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_TO_SOUND_OPTIONS_MENU == code) {
        mCurrentMenu = mSoundOptionsMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_TO_GAMEPLAY_OPTIONS_MENU == code) {
        mCurrentMenu = mGameplayOptionsMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_TO_TEAM_OPTIONS_MENU == code) {
        mCurrentMenu = mTeamOptionsMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_TO_PROJECTILES_OPTIONS_MENU == code) {
        mCurrentMenu = mProjectileOptionsMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_TO_PROJECTILES_LIMITS_MENU == code) {
        mCurrentMenu = mProjectileLimitsMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_TO_MODE_SETTINGS_MENU == code) {
        for (short iGameMode = 0; iGameMode < GAMEMODE_LAST; iGameMode++) {
            if (mGameSettingsMenu->miGoalField[iGameMode]->IsVisible()) {
                mCurrentMenu = mModeOptionsMenu->GetOptionsMenu(iGameMode);
                mCurrentMenu->ResetMenu();
                break;
            }
        }
    } else if (MENU_CODE_MENU_GRAPHICS_PACK_CHANGED == code) {
        rm->loadMenuGraphics();

        blitdest = rm->menu_backdrop.getSurface();
        rm->drawShade(App::menuTransparency);
        blitdest = screen;
    } else if (MENU_CODE_WORLD_GRAPHICS_PACK_CHANGED == code) {
        rm->loadWorldGraphics();
    } else if (MENU_CODE_GAME_GRAPHICS_PACK_CHANGED == code) {
        try {
            gfx_loadpalette(convertPath("gfx/packs/palette.png", gamegraphicspacklist->currentPath()));
        } catch (const std::string& err) {
            printf("\nwarning: %s -> falling back to BMP\n", err.c_str());
            gfx_loadpalette(convertPath("gfx/packs/palette.bmp", gamegraphicspacklist->currentPath()));
        }
        rm->loadGameGraphics();
    } else if (MENU_CODE_SOUND_PACK_CHANGED == code) {
        rm->LoadGameSounds();

        if (!game_values.soundcapable) {
            game_values.sound = false;
            game_values.music = false;
            game_values.soundvolume = 0;
            game_values.musicvolume = 0;
        }
    } else if (MENU_CODE_WORLD_STAGE_START == code) {
        mWorldMenu->OpenStageStart();
    } else if (MENU_CODE_WORLD_STAGE_NO_START == code) {
        mWorldMenu->CloseStageStart();
    } else if (MENU_CODE_WORLD_MUSIC_CHANGED == code) {
        worldmusiclist->setCurrent(mSoundOptionsMenu->GetCurrentWorldMusicID());
    } else if (MENU_CODE_TOUR_STOP_CONTINUE == code || MENU_CODE_TOUR_STOP_CONTINUE_FORCED == code) {
        //If this tour stop is forced, we need to load the map first
        if (MENU_CODE_TOUR_STOP_CONTINUE_FORCED == code)
            mWorldMenu->miWorldStop->Refresh(game_values.tourstopcurrent);

        mWorldMenu->miWorld->ClearCloud();

        //Tour bonus house
        if (game_values.matchtype == MatchType::World && game_values.tourstops[game_values.tourstopcurrent]->iStageType == 1) {
            bonushousemode->goal = 0;
            game_values.gamemode = bonushousemode;
        } else {
            short iGameMode = game_values.tourstops[game_values.tourstopcurrent]->iMode;

            if (iGameMode == game_mode_pipe_minigame)
                game_values.gamemode = pipegamemode;
            else if (iGameMode == game_mode_boss_minigame)
                game_values.gamemode = bossgamemode;
            else if (iGameMode == game_mode_boxes_minigame)
                game_values.gamemode = boxesgamemode;
            else
                game_values.gamemode = gamemodes[iGameMode];

            game_values.gamemode->goal = game_values.tourstops[game_values.tourstopcurrent]->iGoal;
        }

        StartGame();
    } else if (MENU_CODE_RESET_STORED_POWERUPS == code) {
        for (short iPlayer = 0; iPlayer < 4; iPlayer++)
            game_values.storedpowerups[iPlayer] = -1;
    } else if (MENU_CODE_MAP_CHANGED == code) {
        if (game_values.matchtype != MatchType::Tour)
            szCurrentMapName = mGameSettingsMenu->miMapField->GetMapName();
    } else if (MENU_CODE_MAP_FILTER_EXIT == code) {
        maplist->ApplyFilters(game_values.pfFilters);

        //If the filtered map list has at least 1 map in it, then allow exiting the filter menu
        if (maplist->MapInFilteredSet()) {
            mGameSettingsMenu->miMapField->LoadCurrentMap();
            szCurrentMapName = mGameSettingsMenu->miMapField->GetMapName();

            mGameSettingsMenu->CloseMapFilters();

            iDisplayError = DISPLAY_ERROR_NONE;
        } else { //otherwise display a message
            iDisplayError = DISPLAY_ERROR_MAP_FILTER;
            iDisplayErrorTimer = 120;
        }
    } else if (MENU_CODE_TO_MAP_FILTERS == code) {
        mGameSettingsMenu->OpenMapFilters();
    } else if (MENU_CODE_TO_MAP_FILTER_EDIT == code) {
        mMapFilterEditMenu->miMapBrowser->Reset(MI_MapBrowser::FILTER);

        mCurrentMenu = mMapFilterEditMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_MAP_BROWSER_EXIT == code) {
        mGameSettingsMenu->miMapField->LoadCurrentMap();
        szCurrentMapName = mGameSettingsMenu->miMapField->GetMapName();

        mCurrentMenu = mGameSettingsMenu.get();
    } else if (MENU_CODE_TO_MAP_BROWSER_THUMBNAILS == code) {
        mMapFilterEditMenu->miMapBrowser->Reset(MI_MapBrowser::THUMBNAILS);

        mCurrentMenu = mMapFilterEditMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_TOGGLE_MAP_FAVORITE == code) {
        mapfavorites::toggle(maplist->currentShortmapname());
    } else if (MENU_CODE_TO_MAP_BROWSER_FAVORITES == code) {
        mMapFilterEditMenu->miMapBrowser->Reset(MI_MapBrowser::FAVORITES);

        mCurrentMenu = mMapFilterEditMenu.get();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_SAVE_ALL_MAP_THUMBNAILS == code) {
        (static_cast<UI_OptionsMenu*>(mCurrentMenu))->showThumbnailsPopup();
        mCurrentMenu->ResetMenu();
    } else if (MENU_CODE_GENERATE_THUMBS_RESET_YES == code || MENU_CODE_GENERATE_THUMBS_RESET_NO == code) {
        (static_cast<UI_OptionsMenu*>(mCurrentMenu))->hideThumbnailsPopup();

        if (MENU_CODE_GENERATE_THUMBS_RESET_YES == code) {
            fGenerateMapThumbs = true;
        }
    } else if (MENU_CODE_HEALTH_MODE_START_LIFE_CHANGED == code) {
        mModeOptionsMenu->HealthModeStartLifeChanged();
    } else if (MENU_CODE_HEALTH_MODE_MAX_LIFE_CHANGED == code) {
        mModeOptionsMenu->HealthModeMaxLifeChanged();
    }
    return true;
}

// The game settings menu, entered from team selection: the match type's setup (tour, tournament, world, ...)
void MenuState::EnterGameSetup()
{
    printf("MENU_CODE_TO_GAME_SETUP_MENU\n");
    //Moves teams to the first arrays in the list and counts the number of teams (a local game from
    //the lobby: they're there already)
    g_sim.score_cnt = mLocalFromLobby ? mLocalTeams : mTeamSelectMenu->GetTeamCount();
    iDisplayError = DISPLAY_ERROR_NONE;
    iDisplayErrorTimer = 0;
    bool fErrorReadingTourFile = false;

    if (MatchType::MiniGame == game_values.matchtype) {
        printf(" Match type: Minigame\n");
        const Minigame minigame = mMatchSelectionMenu->GetMinigame();
        switch (minigame) {
            case Minigame::PipeCoin:
                pipegamemode->goal = 50;
                game_values.gamemode = pipegamemode;
                break;
            case Minigame::HammerBoss:
            case Minigame::BombBoss:
            case Minigame::FireBoss:
                game_values.gamemodemenusettings.boss.difficulty = 2;
                game_values.gamemodemenusettings.boss.hitpoints = 5;

                bossgamemode->goal = 5;
                game_values.gamemode = bossgamemode;
                break;
            case Minigame::Boxes:
                boxesgamemode->goal = 10;
                game_values.gamemode = boxesgamemode;
                break;
        }
        switch (minigame) {
            case Minigame::HammerBoss:
                game_values.gamemodemenusettings.boss.bosstype = Boss::Hammer;
                break;
            case Minigame::BombBoss:
                game_values.gamemodemenusettings.boss.bosstype = Boss::Bomb;
                break;
            case Minigame::FireBoss:
                game_values.gamemodemenusettings.boss.bosstype = Boss::Fire;
                break;
            default:
                break;
        }
        StartGame();
    } else if (MatchType::QuickGame == game_values.matchtype) {
        printf(" Match type: Quick game\n");
        short iRandomMode = RANDOM_INT(game_mode_mapmaker);    //(not the Map Maker: it never ends)
        game_values.gamemode = gamemodes[iRandomMode];

        SModeOption * options = game_values.gamemode->GetOptions();

        //Choose a goal from the lower values for a quicker game
        short iRandOption = (RANDOM_INT(6)) + 1;
        game_values.gamemode->goal  = options[iRandOption].iValue;

        game_values.tournamentwinner = -1;

        StartGame();
    } else {
        //Load the tour here if one was selected
        if (game_values.matchtype == MatchType::Tour) {
            printf("  Match type: Tour\n");
            if (!ReadTourFile()) {
                iDisplayError = DISPLAY_ERROR_READ_TOUR_FILE;
                iDisplayErrorTimer = 120;
                fErrorReadingTourFile = true;
            } else {
                mTournamentScoreboardMenu->miTournamentScoreboard->CreateScoreboard(g_sim.score_cnt, game_values.tourstops.size(), &rm->spr_tour_markers);
            }
        } else if (game_values.matchtype == MatchType::Tournament) {
            printf("  Match type: Tournament\n");
            //Set who is controlling the tournament menu
            if (game_values.tournamentcontrolstyle == TournamentControlStyle::Random || game_values.tournamentcontrolstyle == TournamentControlStyle::RandomLoser) //Random
                game_values.tournamentcontrolteam = RANDOM_INT( g_sim.score_cnt);
            else if (game_values.tournamentcontrolstyle == TournamentControlStyle::RoundRobin) //Round robin
                game_values.tournamentcontrolteam = 0;
            else //The first game of the tournament is controlled by all players
                game_values.tournamentcontrolteam = -1;

            game_values.tournamentnextcontrol = 1;  //if round robin is selected, choose the next team next

            mTournamentScoreboardMenu->miTournamentScoreboard->CreateScoreboard(g_sim.score_cnt, game_values.tournamentgames, &rm->menu_mode_large);
        } else if (game_values.matchtype == MatchType::World) {
            printf("  Match type: World\n");
            try {
                g_worldmap = loadWorldMap(worldlist->at(game_values.worldindex).string(), TILESIZE);

                mTournamentScoreboardMenu->miTournamentScoreboard->CreateScoreboard(g_sim.score_cnt, 0, &rm->spr_tour_markers);

                g_worldmap.SetInitialPowerups();

                //If a player had a stored powerup from another game, add it to their inventory
                for (short iPlayer = 0; iPlayer < 4; iPlayer++) {
                    if (game_values.storedpowerups[iPlayer] != -1) {
                        short iTeamId = LookupTeamID(iPlayer);
                        if (game_values.worldpowerupcount[iTeamId] < 32)
                            game_values.worldpowerups[iTeamId][game_values.worldpowerupcount[iTeamId]++] = game_values.storedpowerups[iPlayer];

                        game_values.storedpowerups[iPlayer] = -1;
                    }
                }

                mWorldMenu->miWorld->Init();
                mWorldMenu->miWorld->SetControllingTeam(RANDOM_INT( g_sim.score_cnt));
            }
            catch (const std::runtime_error& err) {
                iDisplayError = DISPLAY_ERROR_READ_WORLD_FILE;
                iDisplayErrorTimer = 120;
                fErrorReadingTourFile = true;
            }
        }

        if (!fErrorReadingTourFile) {
            printf("  !fErrorReadingTourFile\n");
            mTournamentScoreboardMenu->ClearEyeCandy();

            //Initialize tournament values
            game_values.tournamentwinner = -1;

            //Setup wins counters for tournament/tour
            for (int k = 0; k < 4; k++) {
                game_values.tournament_scores[k].wins = 0;
                game_values.tournament_scores[k].total = 0;
            }

            if (MatchType::SingleGame == game_values.matchtype || MatchType::Tournament == game_values.matchtype) {
                printf("  MatchType::SingleGame || MatchType::Tournament\n");
                printf("current map: %s\n", szCurrentMapName);
                maplist->findexact(szCurrentMapName, false);
                mGameSettingsMenu->miMapField->LoadCurrentMap();

                game_values.gamemode = gamemodes[mGameSettingsMenu->GetCurrentGameModeID()];

                for (short iMode = 0; iMode < GAMEMODE_LAST; iMode++) {
                    gamemodes[iMode]->goal = mGameSettingsMenu->miGoalField[iMode]->currentValue();
                }

                if (mGameSettingsMenu->GetCurrentGameModeID() == game_mode_owned)
                    mGameSettingsMenu->HideGMSettingsBtn();

                mCurrentMenu = mGameSettingsMenu.get();
                mCurrentMenu->ResetMenu();

                //If it is a tournament, then set the controlling team
                if (MatchType::Tournament == game_values.matchtype)
                    SetControllingTeamForSettingsMenu(game_values.tournamentcontrolteam, true);
                } else if (MatchType::Tour == game_values.matchtype) {
                    mCurrentMenu = mTourStopMenu.get();
                    mCurrentMenu->ResetMenu();
                } else if (MatchType::World == game_values.matchtype) {
                    game_values.screenfadespeed = 8;
                    game_values.screenfade = 8;
                    game_values.appstate = AppState::StartWorld;

                    //Play enter world sound
                    rm->sfx_enterstage.play();
                }

            //Setup items on next menu
            for (short iGameMode = 0; iGameMode < GAMEMODE_LAST; iGameMode++) {
                mGameSettingsMenu->miGoalField[iGameMode]->hideItem(-1, game_values.matchtype == MatchType::Tournament);
            }

            if (game_values.matchtype == MatchType::World)
                mGameSettingsMenu->SetHeaderText("World Game");
            else if (game_values.matchtype == MatchType::Tour)
                mGameSettingsMenu->SetHeaderText("Tour Game");
            else if (game_values.matchtype == MatchType::Tournament)
                mGameSettingsMenu->SetHeaderText("Tournament Game");
            else
                mGameSettingsMenu->SetHeaderText("Single Game");
        }
    }
}

void MenuState::SetControllingTeamForSettingsMenu(short iControlTeam, bool fDisplayMessage)
{
    mGameSettingsMenu->SetControllingTeam(iControlTeam);

    mModeOptionsMenu->SetControllingTeam(iControlTeam);

    mGameSettingsMenu->miMapFilterScroll->SetControllingTeam(iControlTeam);
    mMapFilterEditMenu->miMapBrowser->SetControllingTeam(iControlTeam);

    if (fDisplayMessage)
        DisplayControllingTeamMessage(iControlTeam);

    //Scan controlling team members and if they are only bots, then let the cpu control the selection
    iTournamentAITimer = 0;
    iTournamentAIStep = 0;
    mGameSettingsMenu->SetAllowExit(false);

    if (iControlTeam >= 0) {
        bool fNeedAI = true;
        for (short iPlayer = 0; iPlayer < game_values.teamcounts[iControlTeam]; iPlayer++) {
            if (game_values.playercontrol[game_values.teamids[iControlTeam][iPlayer]] == 1) {
                fNeedAI = false;
                break;
            }
        }

        if (fNeedAI) {
            iTournamentAITimer = 60;
            mGameSettingsMenu->SetAllowExit(true);
        }
    }
}

void MenuState::DisplayControllingTeamMessage(short iControlTeam)
{
    //Display the team that is in control of selecting the next game
    std::string szMessage;
    if (iControlTeam < 0)
        szMessage = "All Teams Are In Control";
    else if (game_values.teamcounts[iControlTeam] <= 1)
        szMessage = std::format("Player {} Is In Control", game_values.teamids[iControlTeam][0] + 1);
    else
        szMessage = std::format("Team {} Is In Control", iControlTeam + 1);

    mCurrentMenu->AddEyeCandy<EC_Announcement>(&rm->menu_font_large, &rm->spr_announcementicons, szMessage, iControlTeam < 0 ? 4 : game_values.colorids[game_values.teamids[iControlTeam][0]], 120, 100);
}
