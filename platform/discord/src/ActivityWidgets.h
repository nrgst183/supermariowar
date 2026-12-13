#pragma once

// The Discord Activity's match settings (UI_GameSettingsMenu, laid out for it): the modes as a grid of
// their icons with the one pointed at described below them, and a big Start

#include <string>

class MI_Button;
class MI_ImageSelectField;
class UI_Control;

namespace discord {

/// The modes' icons (a click picks one; the keys: A, the arrows, A), changing `field` (the mode
/// field, hidden: it keeps the value); the mode pointed at, else the one chosen, named and described
/// below them
UI_Control* newModeGrid(short x, short y, MI_ImageSelectField* field);
/// A tall button, the pipe's middle stretched
MI_Button* newBigButton(short x, short y, std::string name, short width, short height);

} // namespace discord
