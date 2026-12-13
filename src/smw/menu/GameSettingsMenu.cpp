#include "GameSettingsMenu.h"

#include "Platform.h"
#include "FileList.h"
#include "GameMode.h"
#include "GameValues.h"
#include "MapFavorites.h"
#include "MapList.h"
#include "ResourceManager.h"
#include "path.h"
#include "ui/MI_MenuPanel.h"
#include "ui/MI_Button.h"
#include "ui/MI_Image.h"
#include "ui/MI_ImageSelectField.h"
#include "ui/MI_LobbyWidgets.h"
#include "ui/MI_MapField.h"
#include "ui/MI_MapFilterScroll.h"
#include "ui/MI_SelectField.h"
#include "ui/MI_Text.h"
#include "ui/SmwTheme.h"
#ifdef SMW_DISCORD
#include "ActivityWidgets.h"
#endif

namespace {
// A star (the game's) while the map shown is a favorite: by its name, and on the Favorite button
class MI_FavoriteStar : public UI_Control {
public:
    MI_FavoriteStar(short x, short y)
        : UI_Control(x, y)
    {}
    void Draw() override
    {
        if (m_visible && maplist && mapfavorites::isFavorite(maplist->currentShortmapname()))
            theme::icon(m_pos.x, m_pos.y, theme::Icon::Star);
    }
};

const char* g_szAutoFilterNames[NUM_AUTO_FILTERS] {
    "Death Tiles",
    "Warps",
    "Ice",
    "Item Boxes",
    "Breakable Blocks",
    "Throwable Blocks",
    "On/Off Blocks",
    "Platforms",
    "Hazards",
    "Item Destroyable Blocks",
    "Hidden Blocks",
    "Map Items",
};
const short g_iAutoFilterIcons[NUM_AUTO_FILTERS] {37, 29, 33, 1, 0, 6, 40, 73, 19, 87, 17, 118};

} // namespace

UI_GameSettingsMenu::UI_GameSettingsMenu()
    : UI_Menu()
{
    //The Discord Activity (platform/discord): the map and its preview on the left; the modes, as a grid of icons
    //with the one pointed at described below it, on the right, the goal and the mode's rules below them;
    //the map list's buttons under the map; Start, big, at the bottom. Otherwise the rows as they were:
    //Start, the mode, its goal and the map, the map's preview with the other buttons beside it
    constexpr bool act = platform::discordActivity;
#ifdef SMW_DISCORD
    miSettingsStartButton = discord::newBigButton(24, 400, "Start", 592, 46);
#else
    miSettingsStartButton = new MI_Button(&rm->spr_selectfield, 70, 38, "Start", 500);    //(the rows 36 apart: the map's preview clear of the footer)
#endif
    miSettingsStartButton->SetCode(MENU_CODE_START_GAME);

    //(the Discord Activity: the mode's value, the grid shows it and changes it)
    miModeField = new MI_ImageSelectField(&rm->spr_selectfield, &rm->menu_mode_small, 70, 74, "Mode", 500, 120, 16, 16);

    for (short iGameMode = 0; iGameMode < GAMEMODE_LAST; iGameMode++) {
        auto& item = miModeField->add(gamemodes[iGameMode]->GetModeName(), iGameMode);
        if (iGameMode == game_mode_mapmaker)
            item.iconOverride = 23;    //(the hammer: GetModeIconIndexFromMode)
    }
    miModeField->setOutputPtr(&currentgamemode);
    miModeField->setCurrentValue(0);
    miModeField->hideItem(game_mode_mapmaker, true);    //(only from the Editors: SetMapMakerSession)
    miModeField->setItemChangedCode(MENU_CODE_MODE_CHANGED);
#ifdef SMW_DISCORD
    miModeGrid = discord::newModeGrid(396, 40, miModeField);
#endif

    for (short iGameMode = 0; iGameMode < GAMEMODE_LAST; iGameMode++) {
        miGoalField[iGameMode] = act ? new MI_SelectField<short>(&rm->spr_selectfield, 392, 296, gamemodes[iGameMode]->GetGoalName().c_str(), 224, 112)
                                  : new MI_SelectField<short>(&rm->spr_selectfield, 70, 110, gamemodes[iGameMode]->GetGoalName().c_str(), 500, 120);
        miGoalField[iGameMode]->setVisible(iGameMode == 0);

        for (short iGameModeOption = 0; iGameModeOption < GAMEMODE_NUM_OPTIONS; iGameModeOption++) {
            SModeOption* option = &gamemodes[iGameMode]->GetOptions()[iGameModeOption];
            //(the Map Maker never ends: only "Unlimited")
            if (iGameMode == game_mode_mapmaker && option->iValue != -1)
                continue;
            miGoalField[iGameMode]->add(option->szName, option->iValue);
        }

        miGoalField[iGameMode]->setOutputPtr(&gamemodes[iGameMode]->goal);
        miGoalField[iGameMode]->setCurrentValue(gamemodes[iGameMode]->goal);
    }

    miModeSettingsButton = act ? new MI_Button(&rm->spr_selectfield, 392, 332, "Rules", 224) : new MI_Button(&rm->spr_selectfield, 430, 186, "Rules", 140);
    miModeSettingsButton->SetCode(MENU_CODE_TO_MODE_SETTINGS_MENU);

    miMapField = act ? new MI_MapField(&rm->spr_selectfield, 24, 38, "Map", 352, 80, true) : new MI_MapField(&rm->spr_selectfield, 70, 146, "Map", 500, 120, true);

    miMapFiltersButton = act ? new MI_Button(&rm->spr_selectfield, 200, 330, "Filters", 176) : new MI_Button(&rm->spr_selectfield, 430, 226, "Filters", 140);
    miMapFiltersButton->SetCode(MENU_CODE_TO_MAP_FILTERS);

    miMapFiltersOnImage = new MI_Image(&rm->menu_map_filter, act ? 340 : 530, act ? 338 : 234, 0, 48, 16, 16, 1, 1, 0);
    miMapFiltersOnImage->setVisible(false);

    miMapThumbnailsButton = act ? new MI_Button(&rm->spr_selectfield, 24, 330, "Thumbs", 176) : new MI_Button(&rm->spr_selectfield, 430, 266, "Thumbs", 140);
    miMapThumbnailsButton->SetCode(MENU_CODE_TO_MAP_BROWSER_THUMBNAILS);

    //(favorites: the map shown starred or not, a star by its name while it is; then only those, as
    //thumbnails)
    miMapFavoriteButton = act ? new MI_Button(&rm->spr_selectfield, 24, 364, "Favorite", 176) : new MI_Button(&rm->spr_selectfield, 430, 306, "Favorite", 140);
    miMapFavoriteButton->SetCode(MENU_CODE_TOGGLE_MAP_FAVORITE);
    miMapFavoritesButton = act ? new MI_Button(&rm->spr_selectfield, 200, 364, "Favorites", 176) : new MI_Button(&rm->spr_selectfield, 430, 346, "Favorites", 140);
    miMapFavoritesButton->SetCode(MENU_CODE_TO_MAP_BROWSER_FAVORITES);

    miMapFilterScroll = new MI_MapFilterScroll(&rm->menu_plain_field, 120, 72, 400, 9);
    miMapFilterScroll->SetAutoModify(true);
    miMapFilterScroll->setVisible(false);

    // Add auto map filters
    for (short iFilter = 0; iFilter < NUM_AUTO_FILTERS; iFilter++) {
        miMapFilterScroll->Add(g_szAutoFilterNames[iFilter], g_iAutoFilterIcons[iFilter]);
    }

    // Add user defined filters
    for (size_t iFilter = 0; iFilter < filterslist->count(); iFilter++) {
        std::string szTemp = GetNameFromFileName(filterslist->at(iFilter).string(), true);
        miMapFilterScroll->Add(std::move(szTemp), game_values.piFilterIcons[NUM_AUTO_FILTERS + iFilter]);
    }

    miGameSettingsLeftHeaderBar = newTitleBarBack();
    miGameSettingsMenuHeaderText = new MI_HeaderText("Single Game", 320, 5);

    // Exit tournament dialog box
    miGameSettingsExitDialogImage = new MI_DialogBox();
    miGameSettingsExitDialogExitText = new MI_HeaderText("Quit the tournament?", 320, 195);
    miGameSettingsExitDialogTournamentText = new MI_HeaderText("Its wins so far are lost", 320, 220);
    miGameSettingsExitDialogYesButton = new MI_Button(&rm->spr_selectfield, 235, 250, "Yes", 80, TextAlign::CENTER);
    miGameSettingsExitDialogNoButton = new MI_Button(&rm->spr_selectfield, 325, 250, "No", 80, TextAlign::CENTER);

    miGameSettingsExitDialogYesButton->SetCode(MENU_CODE_EXIT_TOURNAMENT_YES);
    miGameSettingsExitDialogNoButton->SetCode(MENU_CODE_EXIT_TOURNAMENT_NO);

    miGameSettingsExitDialogImage->setVisible(false);
    miGameSettingsExitDialogTournamentText->setVisible(false);
    miGameSettingsExitDialogExitText->setVisible(false);
    miGameSettingsExitDialogYesButton->setVisible(false);
    miGameSettingsExitDialogNoButton->setVisible(false);

    if (act) {
        AddControl(miSettingsStartButton, miMapFavoriteButton, miMapField, nullptr, nullptr);
        AddControl(miMapField, miSettingsStartButton, miMapThumbnailsButton, nullptr, miModeGrid);
        AddControl(miModeGrid, miSettingsStartButton, miGoalField[0], miMapField, nullptr);

        //(one goal field shows, the mode's: up and down go along them to the one shown)
        AddControl(miGoalField[0], miModeGrid, miGoalField[1], miMapField, nullptr);
        for (short iGoalField = 1; iGoalField < GAMEMODE_LAST - 1; iGoalField++)
            AddControl(miGoalField[iGoalField], miGoalField[iGoalField - 1], miGoalField[iGoalField + 1], miMapField, nullptr);
        AddControl(miGoalField[GAMEMODE_LAST - 1], miGoalField[GAMEMODE_LAST - 2], miModeSettingsButton, miMapField, nullptr);

        AddControl(miModeSettingsButton, miGoalField[GAMEMODE_LAST - 1], miSettingsStartButton, miMapFiltersButton, nullptr);
        AddControl(miMapThumbnailsButton, miMapField, miMapFavoriteButton, nullptr, miMapFiltersButton);
        AddControl(miMapFiltersButton, miMapField, miMapFavoritesButton, miMapThumbnailsButton, miModeSettingsButton);
        AddControl(miMapFavoriteButton, miMapThumbnailsButton, miSettingsStartButton, nullptr, miMapFavoritesButton);
        AddControl(miMapFavoritesButton, miMapFiltersButton, miSettingsStartButton, miMapFavoriteButton, miModeSettingsButton);
    } else {
        AddControl(miSettingsStartButton, miMapFavoritesButton, miModeField, nullptr, nullptr);
        AddControl(miModeField, miSettingsStartButton, miGoalField[0], nullptr, nullptr);

        //(one goal field shows, the mode's: up and down go along them to the one shown)
        AddControl(miGoalField[0], miModeField, miGoalField[1], nullptr, nullptr);
        for (short iGoalField = 1; iGoalField < GAMEMODE_LAST - 1; iGoalField++)
            AddControl(miGoalField[iGoalField], miGoalField[iGoalField - 1], miGoalField[iGoalField + 1], nullptr, nullptr);
        AddControl(miGoalField[GAMEMODE_LAST - 1], miGoalField[GAMEMODE_LAST - 2], miMapField, nullptr, nullptr);

        AddControl(miMapField, miGoalField[GAMEMODE_LAST - 1], miModeSettingsButton, nullptr, nullptr);
        AddControl(miModeSettingsButton, miMapField, miMapFiltersButton, nullptr, nullptr);
        AddControl(miMapFiltersButton, miModeSettingsButton, miMapThumbnailsButton, nullptr, nullptr);
        AddControl(miMapThumbnailsButton, miMapFiltersButton, miMapFavoriteButton, nullptr, nullptr);
        AddControl(miMapFavoriteButton, miMapThumbnailsButton, miMapFavoritesButton, nullptr, nullptr);
        AddControl(miMapFavoritesButton, miMapFavoriteButton, miSettingsStartButton, nullptr, nullptr);
    }

    AddControl(miMapFilterScroll, nullptr, nullptr, nullptr, nullptr);

    AddNonControl(miGameSettingsLeftHeaderBar);
    AddNonControl(miGameSettingsMenuHeaderText);

    AddNonControl(miGameSettingsExitDialogImage);
    AddNonControl(miGameSettingsExitDialogExitText);
    AddNonControl(miGameSettingsExitDialogTournamentText);

    AddNonControl(miMapFiltersOnImage);
    AddNonControl(act ? new MI_FavoriteStar(336, 46) : new MI_FavoriteStar(530, 154));    //(by the map's name)
    AddNonControl(act ? new MI_FavoriteStar(164, 372) : new MI_FavoriteStar(530, 314));    //(on the Favorite button)

    AddControl(miGameSettingsExitDialogYesButton, nullptr, nullptr, nullptr, miGameSettingsExitDialogNoButton);
    AddControl(miGameSettingsExitDialogNoButton, nullptr, nullptr, miGameSettingsExitDialogYesButton, nullptr);

    // What only the host can change, in the online lobby (hidden until SetOnlineView())
    miHostNote = new MI_LockTag(622, 10, "");
    miHostTag[0] = new MI_LockTag(562, 82, "Host");
    miHostTag[1] = new MI_LockTag(562, 118, "Host");
    miHostTag[2] = new MI_LockTag(562, 154, "Host");
    miMapOverlay = act ? new MI_LobbyMap({24, 68, 352, 270}, {40, 84, 320, 240}) : new MI_LobbyMap({70, 176, 352, 270}, {86, 192, 320, 240});
    miMapOverlay->setVisible(false);
    miMapOverlay->SetAvailable(false);
    AddNonControl(miMapOverlay);
    AddNonControl(miHostNote);
    for (MI_LockTag* tag : miHostTag) {
        tag->setVisible(false);
        AddNonControl(tag);
    }

    setInitialFocus(miSettingsStartButton);

    SetCancelCode(MENU_CODE_BACK_TEAM_SELECT_MENU);
}

MenuCodeEnum UI_GameSettingsMenu::CancelCodeNow() const
{
    return m_onlineView != OnlineView::Off ? MENU_CODE_ONLINE_SETTINGS_BACK : MENU_CODE_BACK_TEAM_SELECT_MENU;
}

void UI_GameSettingsMenu::SetOnlineView(OnlineView view)
{
    m_onlineView = view;
    const bool on = view != OnlineView::Off;
    const bool locked = view == OnlineView::Locked;

    miModeField->SetLocked(locked || m_mapMaker);
    if (miModeGrid)
        miModeGrid->SetLocked(locked || m_mapMaker);
    for (MI_SelectField<short>* goal : miGoalField)
        goal->SetLocked(locked);
    miMapField->SetLocked(locked);
    //(the rules: the others see the host's, SyncOnlineSettings keeps them so)
    miModeSettingsButton->SetLocked(false);
    miMapFiltersButton->SetLocked(on);
    miMapThumbnailsButton->SetLocked(on);
    miMapFavoritesButton->SetLocked(on);    //(choosing from them; starring one is still ours)

    miSettingsStartButton->SetName(on ? "Back" : "Start");
    miSettingsStartButton->SetCode(on ? MENU_CODE_ONLINE_SETTINGS_BACK : MENU_CODE_START_GAME);
    SetCancelCode(CancelCodeNow());

    miHostNote->SetText(locked ? "Set by host" : on ? "Everyone can change" : "");
    // (the header says it: "Set by host"; the fields have only their disabled look)
    for (MI_LockTag* tag : miHostTag)
        tag->setVisible(false);
    if (!on)
        SetMapOverlay(false);
}

void UI_GameSettingsMenu::SetMapOverlay(bool show, std::string text, float fraction, std::string label)
{
    miMapOverlay->setVisible(show);
    if (show) {
        miMapOverlay->SetText(std::move(text));
        miMapOverlay->SetProgress(fraction, std::move(label));
    }
}

void UI_GameSettingsMenu::RefreshGameModeButtons()
{
    // Unhide/hide the settings button
    miModeSettingsButton->setVisible(miModeField->currentValue() != game_mode_owned);

    // Show the approprate goal field
    for (short iMode = 0; iMode < GAMEMODE_LAST; iMode++) {
        miGoalField[iMode]->setVisible(miModeField->currentValue() == iMode);
    }
}

void UI_GameSettingsMenu::OpenMapFilters()
{
    miMapFilterScroll->setVisible(true);
    RememberCurrent();

    setInitialFocus(miMapFilterScroll);
    SetCancelCode(MENU_CODE_NONE);
    ResetMenu();
}

void UI_GameSettingsMenu::CloseMapFilters()
{
    miMapFilterScroll->setVisible(false);

    setInitialFocus(miSettingsStartButton);
    SetCancelCode(CancelCodeNow());

    RestoreCurrent();

    miMapFiltersOnImage->setVisible(game_values.fFiltersOn);
}

void UI_GameSettingsMenu::OpenExitDialog()
{
    miGameSettingsExitDialogImage->setVisible(true);
    miGameSettingsExitDialogTournamentText->setVisible(true);
    miGameSettingsExitDialogExitText->setVisible(true);
    miGameSettingsExitDialogYesButton->setVisible(true);
    miGameSettingsExitDialogNoButton->setVisible(true);

    RememberCurrent();

    setInitialFocus(miGameSettingsExitDialogNoButton);
    SetCancelCode(MENU_CODE_NONE);
    ResetMenu();
}

void UI_GameSettingsMenu::CloseExitDialog()
{
    miGameSettingsExitDialogImage->setVisible(false);
    miGameSettingsExitDialogTournamentText->setVisible(false);
    miGameSettingsExitDialogExitText->setVisible(false);
    miGameSettingsExitDialogYesButton->setVisible(false);
    miGameSettingsExitDialogNoButton->setVisible(false);

    setInitialFocus(miSettingsStartButton);
    SetCancelCode(CancelCodeNow());

    RestoreCurrent();
}

void UI_GameSettingsMenu::SetHeaderText(const char* string)
{
    //(the Map Maker's session: its name, a single game's or an online one's)
    m_header = string;
    miGameSettingsMenuHeaderText->SetText(m_mapMaker ? "Map Maker" : string);
}

void UI_GameSettingsMenu::SetStartButtonText(const char* string)
{
    miSettingsStartButton->SetName(string);
}

void UI_GameSettingsMenu::GameModeChanged(short gmID)
{
    miModeField->setCurrentValue(gmID);

    RefreshGameModeButtons();
}

void UI_GameSettingsMenu::SetMapMakerSession(bool on)
{
    //The Map Maker starts on the level editor's map (ZZleveleditor); the map chosen before comes back
    //after its session
    if (on && !m_mapMaker) {
        m_mapBeforeMapMaker = maplist ? maplist->currentShortmapname() : std::string();
        miMapField->SetMap("ZZleveleditor", false);
    } else if (!on && m_mapMaker && !m_mapBeforeMapMaker.empty()) {
        miMapField->SetMap(m_mapBeforeMapMaker.c_str(), false);
        m_mapBeforeMapMaker.clear();
    }
    m_mapMaker = on;
    miModeField->hideItem(game_mode_mapmaker, !on);
    if (on) {
        miModeField->setCurrentValue(game_mode_mapmaker);
    } else if (miModeField->currentValue() == game_mode_mapmaker) {
        miModeField->setCurrentValue(0);
    }
    game_values.gamemode = gamemodes[miModeField->currentValue()];
    miModeField->SetLocked(on || m_onlineView == OnlineView::Locked);
    if (miModeGrid)
        miModeGrid->SetLocked(on || m_onlineView == OnlineView::Locked);
    miGameSettingsMenuHeaderText->SetText(on ? "Map Maker" : m_header.c_str());
    RefreshGameModeButtons();
}

void UI_GameSettingsMenu::HideGMSettingsBtn()
{
    miModeSettingsButton->setVisible(false);
}

short UI_GameSettingsMenu::GetCurrentGameModeID()
{
    return miModeField->currentValue();
}

const char* UI_GameSettingsMenu::GetCurrentMapName()
{
    return miMapField->GetMapName();
}

bool UI_GameSettingsMenu::IsOnStartBtn()
{
    return initialFocus() == miSettingsStartButton;
}
