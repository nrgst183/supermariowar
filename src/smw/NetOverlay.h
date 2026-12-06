#pragma once

// Drawing for online matches (rollback/NetGame.h): the "Waiting for ..." box
// and the network info line. Pure drawing from NetGame's data: it never
// touches the simulation. Does nothing outside an online match.
void drawNetOverlay();

// The connection bar beside a player's picture on its score panel (x, y: the picture's top left; the
// bar is to its left): an online match's other players, and an online replay's recorded pings (the
// "Ping Bars" option)
void drawPingMeter(int slot, int x, int y);
