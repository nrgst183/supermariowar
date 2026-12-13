#include "DetMath.h"

// No fused multiply-adds: the same roundings everywhere (MSVC doesn't contract under /fp:precise)
#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#endif

namespace detmath {
namespace {

constexpr float PI = 3.14159265358979f;
constexpr float HALF_PI = 1.57079632679490f;
constexpr float QUARTER_PI = 0.785398163397448f;
constexpr float TWO_OVER_PI = 0.636619772367581f;

// pi/2 in three parts (Cody and Waite): k * the first two is exact for the k the game has
constexpr float PIO2_1 = 1.5703125f;
constexpr float PIO2_2 = 4.837512969970703125e-4f;
constexpr float PIO2_3 = 7.54978995489188e-8f;

// The angles past which a float's own spacing is coarser than the reduction (2^20 / (2/pi)):
// beyond them the result is still the same everywhere, only not accurate
constexpr float MAX_REDUCED = 1.6e6f;

// x - k * pi/2 for the nearest whole k, in -pi/4..pi/4; `quadrant`: k mod 4
float reduce(float x, int& quadrant)
{
    if (!(x > -MAX_REDUCED && x < MAX_REDUCED)) {
        //(NaN or huge: as the C library, a NaN for a NaN or an infinity)
        if (x != x || x - x != 0.0f) {
            quadrant = 0;
            return x - x;
        }
        x = x < 0.0f ? -MAX_REDUCED : MAX_REDUCED;
    }
    const float t = x * TWO_OVER_PI;
    const int k = static_cast<int>(t < 0.0f ? t - 0.5f : t + 0.5f);    //(truncation: cvttss2si, no rounding mode)
    const float kf = static_cast<float>(k);
    float r = x - kf * PIO2_1;
    r = r - kf * PIO2_2;
    r = r - kf * PIO2_3;
    quadrant = k & 3;
    return r;
}

// On -pi/4..pi/4 (Cephes' minimax polynomials)
float sinPoly(float r)
{
    const float z = r * r;
    return ((-1.9515295891e-4f * z + 8.3321608736e-3f) * z - 1.6666654611e-1f) * z * r + r;
}

float cosPoly(float r)
{
    const float z = r * r;
    return ((2.443315711809948e-5f * z - 1.388731625493765e-3f) * z + 4.166664568298827e-2f) * z * z - 0.5f * z + 1.0f;
}

// atan on 0..inf (Cephes)
float atanPositive(float x)
{
    float base = 0.0f;
    if (x > 2.414213562373095f) {
        base = HALF_PI;
        x = -1.0f / x;
    } else if (x > 0.4142135623730950f) {
        base = QUARTER_PI;
        x = (x - 1.0f) / (x + 1.0f);
    }
    const float z = x * x;
    return base + ((((8.05374449538e-2f * z - 1.38776856032e-1f) * z + 1.99777106478e-1f) * z - 3.33329491539e-1f) * z * x + x);
}

bool negative(float v)
{
    //(-0.0 too, as std::atan2)
    return v < 0.0f || (v == 0.0f && 1.0f / v < 0.0f);
}

} // namespace

float sin(float x)
{
    int quadrant = 0;
    const float r = reduce(x, quadrant);
    switch (quadrant) {
    case 0:
        return sinPoly(r);
    case 1:
        return cosPoly(r);
    case 2:
        return -sinPoly(r);
    default:
        return -cosPoly(r);
    }
}

float cos(float x)
{
    int quadrant = 0;
    const float r = reduce(x, quadrant);
    switch (quadrant) {
    case 0:
        return cosPoly(r);
    case 1:
        return -sinPoly(r);
    case 2:
        return -cosPoly(r);
    default:
        return sinPoly(r);
    }
}

float atan2(float y, float x)
{
    if (x != x || y != y)
        return x + y;
    const float ay = y < 0.0f ? -y : y;
    const float ax = x < 0.0f ? -x : x;
    float angle;
    if (ax == 0.0f && ay == 0.0f) {
        angle = negative(x) ? PI : 0.0f;
    } else if (ax == 0.0f) {
        angle = HALF_PI;
    } else if (ax - ax != 0.0f || ay - ay != 0.0f) {
        //(infinities)
        if (ax - ax != 0.0f && ay - ay != 0.0f)
            angle = x < 0.0f ? 3.0f * QUARTER_PI : QUARTER_PI;
        else if (ax - ax != 0.0f)
            angle = x < 0.0f ? PI : 0.0f;
        else
            angle = HALF_PI;
    } else {
        angle = atanPositive(ay / ax);
        if (x < 0.0f)
            angle = PI - angle;
    }
    return negative(y) ? -angle : angle;
}

} // namespace detmath
