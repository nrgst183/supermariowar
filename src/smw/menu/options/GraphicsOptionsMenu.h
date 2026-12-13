#pragma once

#include "uimenu.h"

class MI_Button;
class MI_Image;
class MI_PacksField;
class MI_PictureAdjust;
class MI_Text;
template<typename T> class MI_SelectField;

/*
    You can switch between windowed and fullscreen mode,
    as well as change the graphic packs here.
*/
class UI_GraphicsOptionsMenu : public UI_Menu {
public:
    UI_GraphicsOptionsMenu();

private:
    MI_SelectField<short>* miOverlayColorsField;
    MI_SelectField<short>* miScreenSizeField;
    MI_SelectField<short>* miWindowSizeField;     // (null on the Xbox: no window, no mouse)
    MI_SelectField<short>* miCursorStyleField;
    MI_SelectField<bool>* miTopLayerField;
    MI_SelectField<short>* miFrameRateField;
    MI_SelectField<bool>* miFullscreenField;
    MI_SelectField<short>* miResolutionField;     // (the Xbox's only)
    MI_PictureAdjust* miPictureAdjust;

    MI_PacksField* miMenuGraphicsPackField;
    MI_PacksField* miWorldGraphicsPackField;
    MI_PacksField* miGameGraphicsPackField;
};
