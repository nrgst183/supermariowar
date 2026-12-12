#pragma once

// The menus' look (MenuLook.cpp), drawn for UI_Menu: set as its drawHints and drawFocus
class UI_Menu;
class UI_Control;

// What the buttons do, in the title bar of the menus (with a controller)
void drawMenuHints(const UI_Menu& menu);
// The menu drawn has no footer (a screen the whole of which is its picture): its prompts in its title
// bar then
void setMenuHintsInTitle(bool inTitle);
// The focus frame round the control the cursor is on (`modifying`: its value being changed)
void drawMenuFocus(const UI_Control& control, bool modifying);
// A match starts (low memory): the focus's screen-sized drawing surface freed (made again when needed)
void releaseMenuLookSurfaces();
