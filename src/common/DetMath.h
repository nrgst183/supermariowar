#pragma once

// Sine, cosine and atan2 for the simulation, the same to the bit on every platform.
//
// The C library's sinf, cosf and atan2f aren't: the PC's (MSVC) and the Xbox's (picolibc) are
// different implementations, and a last-bit difference in a race goal's or a flag's angle grows
// into another position a few seconds later (replays, rollback, the determinism test). These
// are done in float only (SSE on the Xbox too, -mfpmath=sse): additions, multiplications,
// divisions and float->int truncation (cvttss2si), each exactly rounded, in a fixed order. No
// doubles, which on the Xbox go to the x87, and no double->int conversions, which switch its
// rounding mode (see GameplayCorrection.cpp).
//
// Accurate to about 2 units in the last place for angles up to a few thousand radians; use them
// for anything that moves things in the game, not only for drawing.

namespace detmath {

float sin(float x);
float cos(float x);
// The angle of (x, y) from the x axis, in -pi..pi, as std::atan2(y, x)
float atan2(float y, float x);

} // namespace detmath
