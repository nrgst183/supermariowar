#include "GraphicsOptionsMenu.h"

#include "FileList.h"
#include "GameValues.h"
#include "ResourceManager.h"

#include "ui/MI_Button.h"
#include "ui/MI_Image.h"
#include "ui/MI_PacksField.h"
#include "ui/MI_SelectField.h"
#include "ui/MI_Text.h"
#include "ui/MI_PictureAdjust.h"
#include "ui/SettingsPage.h"

UI_GraphicsOptionsMenu::UI_GraphicsOptionsMenu()
    : UI_Menu()
{
    //The screen and the style (the online matches' rows are in the Online Options)
    short rows = 11;
#ifdef SMW_XBOX
    rows -= 2;    //(no Display, Window Size or Mouse Pointer; a Resolution)
#endif
    SettingsPage page(rows);

#ifdef SMW_XBOX
    //The Xbox is always full screen: no Display field. Its video mode, up to what the dashboard allows (a
    //4:3 TV: 480 lines whatever this says)
    miFullscreenField = nullptr;
    miResolutionField = new MI_SelectField<short>(&rm->spr_selectfield, page.x(), page.rowY(), "Resolution", SettingsPage::ROW_W, SettingsPage::LABEL_W);
    miResolutionField->add("Best", 0);
    miResolutionField->add("1080i", 1080);
    miResolutionField->add("720p", 720);
    miResolutionField->add("480", 480);
    miResolutionField->setOutputPtr(&game_values.videomode);
    miResolutionField->setCurrentValue(game_values.videomode == 1080 ? 1 : game_values.videomode == 720 ? 2 : game_values.videomode == 480 ? 3 : 0);
    miResolutionField->setItemChangedCode(MENU_CODE_VIDEO_MODE_CHANGED);
    page.add(miResolutionField, "Up to what your dashboard's settings allow");
#else
    miResolutionField = nullptr;
    miFullscreenField = new MI_SelectField<bool>(&rm->spr_selectfield, page.x(), page.rowY(), "Display", SettingsPage::ROW_W, SettingsPage::LABEL_W);
    miFullscreenField->add("Windowed", false);
    miFullscreenField->add("Fullscreen", true);
    miFullscreenField->setOutputPtr(&game_values.fullscreen);
    miFullscreenField->setCurrentValue(game_values.fullscreen ? 1 : 0);
    miFullscreenField->setItemChangedCode(MENU_CODE_TOGGLE_FULLSCREEN);
    page.add(miFullscreenField, "Play in a window or full screen");
#endif

#ifdef SMW_XBOX
    miWindowSizeField = nullptr;
#else
    //The game is drawn at 640x480 and scaled to the window: a bigger window, bigger menus and text
    miWindowSizeField = new MI_SelectField<short>(&rm->spr_selectfield, page.x(), page.rowY(), "Window Size", SettingsPage::ROW_W, SettingsPage::LABEL_W);
    miWindowSizeField->add("Any", 0);
    miWindowSizeField->add("1x", 1);
    miWindowSizeField->add("2x", 2);
    miWindowSizeField->add("3x", 3);
    miWindowSizeField->add("Fit Screen", 4);
    miWindowSizeField->setOutputPtr(&game_values.windowsize);
    miWindowSizeField->setCurrentValue(game_values.windowsize);
    miWindowSizeField->setItemChangedCode(MENU_CODE_WINDOW_SIZE_CHANGED);
    page.add(miWindowSizeField, "The window's size: everything scales with it");
#endif

    //The game always ticks at 62.5 Hz; this only sets how often it is drawn
    game_values.framelimiter = static_cast<short>(GetFrameRateMode(game_values.framelimiter));
    miFrameRateField = new MI_SelectField<short>(&rm->spr_selectfield, page.x(), page.rowY(), "Frame Rate", SettingsPage::ROW_W, SettingsPage::LABEL_W);
    miFrameRateField->add("VSync", static_cast<short>(FrameRateMode::VSync));
    miFrameRateField->add("Uncapped", static_cast<short>(FrameRateMode::Uncapped));
    miFrameRateField->setOutputPtr(&game_values.framelimiter);
    miFrameRateField->setCurrentValue(game_values.framelimiter);
    page.add(miFrameRateField, "VSync: your display's rate. Uncapped: no limit");

    miMenuGraphicsPackField = new MI_PacksField(&rm->spr_selectfield, page.x(), page.rowY(), "Menu Graphics", SettingsPage::ROW_W, SettingsPage::LABEL_W, menugraphicspacklist, MENU_CODE_MENU_GRAPHICS_PACK_CHANGED);
    page.add(miMenuGraphicsPackField, "The look of the menus");
    miWorldGraphicsPackField = new MI_PacksField(&rm->spr_selectfield, page.x(), page.rowY(), "World Graphics", SettingsPage::ROW_W, SettingsPage::LABEL_W, worldgraphicspacklist, MENU_CODE_WORLD_GRAPHICS_PACK_CHANGED);
    page.add(miWorldGraphicsPackField, "The look of the world maps");
    miGameGraphicsPackField = new MI_PacksField(&rm->spr_selectfield, page.x(), page.rowY(), "Game Graphics", SettingsPage::ROW_W, SettingsPage::LABEL_W, gamegraphicspacklist, MENU_CODE_GAME_GRAPHICS_PACK_CHANGED);
    page.add(miGameGraphicsPackField, "The look of the matches");

    miTopLayerField = new MI_SelectField<bool>(&rm->spr_selectfield, page.x(), page.rowY(), "Draw Top Layer", SettingsPage::ROW_W, SettingsPage::LABEL_W);
    miTopLayerField->add("Background", false);
    miTopLayerField->add("Foreground", true);
    miTopLayerField->setOutputPtr(&game_values.toplayer);
    miTopLayerField->setCurrentValue(game_values.toplayer ? 1 : 0);
    page.add(miTopLayerField, "Top layer in front of or behind players");

    //A TV crops the picture's edges (overscan): the picture smaller, so that nothing is lost
    miScreenSizeField = new MI_SelectField<short>(&rm->spr_selectfield, page.x(), page.rowY(), "Picture Size", SettingsPage::ROW_W, SettingsPage::LABEL_W);
    miScreenSizeField->add("Full", 0);
    miScreenSizeField->add("95% (TV)", 1);
    miScreenSizeField->add("90% (TV)", 2);
    miScreenSizeField->add("Custom", 3);
    miScreenSizeField->setOutputPtr(&game_values.screensize);
    miScreenSizeField->setCurrentValue(game_values.screensize);
    miScreenSizeField->setItemChangedCode(MENU_CODE_SCREEN_SIZE_CHANGED);
    page.add(miScreenSizeField, "Smaller if your TV cuts off the edges");

    //(the picture's corners where the TV shows them: Picture Size's Custom)
    miPictureAdjust = new MI_PictureAdjust(&rm->spr_selectfield, page.x(), page.rowY(), SettingsPage::ROW_W);
    miPictureAdjust->SetOnChanged([this]() { miScreenSizeField->setCurrentValue(3); });
    page.add(miPictureAdjust, "Move the picture's corners to fit your TV");

    //The colors of the theater's and the editors' panels
    miOverlayColorsField = new MI_SelectField<short>(&rm->spr_selectfield, page.x(), page.rowY(), "Overlay Colors", SettingsPage::ROW_W, SettingsPage::LABEL_W);
    miOverlayColorsField->add("Night", 0);
    miOverlayColorsField->add("Pipe", 1);
    miOverlayColorsField->add("Castle", 2);
    miOverlayColorsField->add("SMB3", 3);
    miOverlayColorsField->setOutputPtr(&game_values.overlaycolors);
    miOverlayColorsField->setCurrentValue(game_values.overlaycolors);
    page.add(miOverlayColorsField, "Panel colors in the theater and editors");

#ifdef SMW_XBOX
    miCursorStyleField = nullptr;
#else
    //A big, outlined arrow: easy to find on a TV or a big monitor
    miCursorStyleField = new MI_SelectField<short>(&rm->spr_selectfield, page.x(), page.rowY(), "Mouse Pointer", SettingsPage::ROW_W, SettingsPage::LABEL_W);
    miCursorStyleField->add("System", 0);
    miCursorStyleField->add("Contrast", 1);
    miCursorStyleField->add("Contrast Big", 2);
    miCursorStyleField->add("Contrast Huge", 3);
    miCursorStyleField->setOutputPtr(&game_values.cursorstyle);
    miCursorStyleField->setCurrentValue(game_values.cursorstyle);
    miCursorStyleField->setItemChangedCode(MENU_CODE_CURSOR_STYLE_CHANGED);
    page.add(miCursorStyleField, "A high-contrast pointer, in three sizes");
#endif


    page.finish(*this, "Graphics Options", MENU_CODE_BACK_TO_OPTIONS_MENU);
};
