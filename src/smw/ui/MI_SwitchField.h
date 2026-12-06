#pragma once

#include "ui/MI_SelectField.h"

#include <array>
#include <string>

class gfxSprite;

namespace switchfield {
// Where the knob stops for a value (0 left .. 1 right)
float knobStop(size_t index, size_t count);
// Draws a switch: the field's pipe and name, the groove with the knob at `knob`, the value's name
void draw(gfxSprite* spr, short x, short y, short width, short indent, short adjustmentY, bool selected, bool locked,
    const std::string& name, float knob, const std::string& value);
} // namespace switchfield

/// A select field shown as a slider switch: its name on the select fields' pipe, then a groove cut into
/// the pipe with a knob riding on it that slides to the value (one stop per value: the first at the
/// left), the value's name after it. Left/right changes it, as the select fields.
///
/// The menus use it for the on/off toggles (Off / On, No / Yes); a setting that picks between named
/// values or numbers stays a plain MI_SelectField, with its arrows. (The online lobby's Online switch,
/// Off / On / LAN / Net, is the one exception: it was made for it.)
template<typename T>
class MI_SwitchField : public MI_SelectField<T> {
public:
    using MI_SelectField<T>::MI_SelectField;

    void Update() override
    {
        MI_SelectField<T>::Update();
        const float target = switchfield::knobStop(this->m_index, this->m_items.size());
        if (m_knob < 0.0f || (target - m_knob < 0.02f && m_knob - target < 0.02f))
            m_knob = target;
        else
            m_knob += (target - m_knob) * 0.35f;    //(a few frames: it slides)
    }

    void Draw() override
    {
        if (!this->m_visible)
            return;
        const float knob = m_knob < 0.0f ? switchfield::knobStop(this->m_index, this->m_items.size()) : m_knob;
        static const std::string none;
        switchfield::draw(this->m_spr, this->m_pos.x, this->m_pos.y, this->m_width, this->m_indent, this->m_adjustmentY,
            this->fSelected, this->fLocked, this->m_name, knob, this->m_items.empty() ? none : this->currentItem().name);
    }

    std::array<MI_Image*, 2> ModifyArrows() const override { return {}; }    //(its knob shows the way)

private:
    float m_knob = -1.0f;    // where the knob is drawn, 0 (left) to 1 (right): it slides to the value
};
