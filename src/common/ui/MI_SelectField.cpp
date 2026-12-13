#include "MI_SelectField.h"

#include "input.h"
#include <SDL3/SDL.h>
#include "RandomNumberGenerator.h"
#include "ResourceManager.h"
#include "gfx/gfxSprite.h"
#include "ui/MI_Image.h"


template<typename T>
MI_SelectField<T>::MI_SelectField(gfxSprite* nspr, short x, short y, std::string name, short width, short indent)
    : UI_Control(x, y)
    , m_spr(nspr)
    , m_name(std::move(name))
    , m_adjustmentY(width > 256 ? 0 : 128)
    , m_width(width)
    , m_indent(indent)
{
    miModifyImageLeft = std::make_unique<MI_Image>(nspr, m_pos.x + indent - 26, m_pos.y + 4, 32, 64, 26, 24, 4, 1, 8);
    miModifyImageLeft->setVisible(false);

    miModifyImageRight = std::make_unique<MI_Image>(nspr, m_pos.x + width - 16, m_pos.y + 4, 32, 88, 26, 24, 4, 1, 8);
    miModifyImageRight->setVisible(false);
}


template<typename T>
MI_SelectField<T>::MI_SelectField(const MI_SelectField<T>& other)
    : UI_Control(other)
    , m_spr(other.m_spr)
    , m_name(other.m_name)
    , mcItemChangedCode(other.mcItemChangedCode)
    , mcControlSelectedCode(other.mcControlSelectedCode)
    , m_autoAdvance(other.m_autoAdvance)
    , m_wraps(other.m_wraps)
    , m_fastScroll(other.m_fastScroll)
    , m_adjustmentY(other.m_adjustmentY)
    , m_width(other.m_width)
    , m_indent(other.m_indent)
    , m_items(other.m_items)
    , m_goodRandomIndices(other.m_goodRandomIndices)
    , m_outputPtr(other.m_outputPtr)
    , m_onChanged(other.m_onChanged)
{
    setCurrentIndex(other.m_index);

    miModifyImageLeft = std::make_unique<MI_Image>(m_spr, m_pos.x + m_indent - 26, m_pos.y + 4, 32, 64, 26, 24, 4, 1, 8);
    miModifyImageLeft->setVisible(false);

    miModifyImageRight = std::make_unique<MI_Image>(m_spr, m_pos.x + m_width - 16, m_pos.y + 4, 32, 88, 26, 24, 4, 1, 8);
    miModifyImageRight->setVisible(false);
}


template<typename T>
void MI_SelectField<T>::startSlide(int dir)
{
    //(an arrow still out from the change before: back in place first)
    if (m_kickApplied != 0) {
        MI_Image* arrow = m_slideDir < 0 ? miModifyImageLeft.get() : miModifyImageRight.get();
        short ax, ay, aw, ah;
        arrow->GetPositionAndSize(ax, ay, aw, ah);
        arrow->SetPosition(static_cast<short>(ax - m_kickApplied * m_slideDir), ay);
        m_kickApplied = 0;
    }
    m_slideDir = dir;
    m_slideFrames = SLIDE_FRAMES;
}

template<typename T>
void MI_SelectField<T>::Update()
{
    miModifyImageRight->Update();
    miModifyImageLeft->Update();

    if (m_slideFrames > 0)
        --m_slideFrames;
    //(the arrow on the side of the change: out a few pixels, back as the value settles)
    const int kick = m_slideFrames > 0 ? static_cast<int>(4.0f * slideLeft() + 0.5f) : 0;
    if (kick != m_kickApplied) {
        MI_Image* arrow = m_slideDir < 0 ? miModifyImageLeft.get() : miModifyImageRight.get();
        short ax, ay, aw, ah;
        arrow->GetPositionAndSize(ax, ay, aw, ah);
        arrow->SetPosition(static_cast<short>(ax + (kick - m_kickApplied) * m_slideDir), ay);
        m_kickApplied = kick;
    }
}


template<typename T>
void MI_SelectField<T>::Draw()
{
    if (!m_visible)
        return;

    gfxSprite* body = fLocked ? &rm->spr_selectfielddisabled : m_spr;
    //(focused, a gray field lights up green as the others do, as the buttons: MI_Button)
    const short row = fSelected ? (fLocked ? m_adjustmentY + 32 : 32) : m_adjustmentY;

    if (m_indent == 0) {
        short iHalfWidth = m_width / 2;
        body->draw(m_pos.x, m_pos.y, {0, row, iHalfWidth, 32});
        body->draw(m_pos.x + iHalfWidth, m_pos.y, {512 - iHalfWidth, row, m_width - iHalfWidth, 32});
    } else {
        body->draw(m_pos.x, m_pos.y, {0, row, m_indent - 16, 32});
        body->draw(m_pos.x + m_indent - 16, m_pos.y, {0, (fSelected ? 96 : 64), 32, 32});
        body->draw(m_pos.x + m_indent + 16, m_pos.y, {528 - m_width + m_indent, row, m_width - m_indent - 16, 32});
    }

    if (m_indent> 0)
        rm->menu_font_large.drawScrolling(m_pos.x + 16, m_pos.y + 5, fModifying ? m_indent - 42 : m_indent - 8, m_name.c_str(), fSelected);    //(while changed: up to the left arrow)

    if (!m_items.empty()) {
        const short indent = (m_indent > 0) ? m_indent : 8;
        const int vx = m_pos.x + indent + 8, room = m_width - indent - 24;
        if (m_slideFrames > 0) {
            //(just changed: it slides in from the side it came from, within its place)
            const int off = static_cast<int>(16.0f * slideLeft() + 0.5f) * m_slideDir;
            rm->menu_font_large.draw(vx + off, m_pos.y + 5, currentItem().name, vx, vx + room);
        } else {
            rm->menu_font_large.drawScrolling(vx, m_pos.y + 5, room, currentItem().name.c_str(), fSelected);
        }
    }

    const bool drawLeft = m_index > 0;
    const bool drawRight = (m_index + 1) < m_items.size();
    //(the mouse's field: its arrows show, to be clicked, as while it's changed)
    const bool pointed = fSelected && !fModifying && CanNudge() && SDL_CursorVisible();
    for (MI_Image* arrow : {drawLeft || m_wraps ? miModifyImageLeft.get() : nullptr, drawRight || m_wraps ? miModifyImageRight.get() : nullptr}) {
        if (!arrow)
            continue;
        if (pointed && !arrow->IsVisible()) {
            arrow->setVisible(true);
            arrow->Draw();
            arrow->setVisible(false);
        } else {
            arrow->Draw();
        }
    }
}

template<typename T>
bool MI_SelectField<T>::PointerPress(short x, short, MenuCodeEnum& code)
{
    if (!CanNudge())
        return false;
    //(the left arrow, and the value's first few letters: back; the rest: the menu's click, the next)
    const short indent = (m_indent > 0) ? m_indent : 8;
    if (x >= m_pos.x + indent + 40)
        return false;
    if (m_indent > 0 && x < m_pos.x + indent - 30)
        return false;    //(the name: the next, as before)
    code = Nudge(-1);
    return true;
}


template<typename T>
std::array<MI_Image*, 2> MI_SelectField<T>::ModifyArrows() const
{
    if (!fModifying)
        return {nullptr, nullptr};
    return {m_wraps || m_index > 0 ? miModifyImageLeft.get() : nullptr,
        m_wraps || (m_index + 1) < m_items.size() ? miModifyImageRight.get() : nullptr};
}

template<typename T>
MenuCodeEnum MI_SelectField<T>::Modify(bool modify)
{
    if (fDisable) {
        //(locked while being changed: out of it, its arrows gone)
        miModifyImageLeft->setVisible(false);
        miModifyImageRight->setVisible(false);
        fModifying = false;
        return MENU_CODE_UNSELECT_ITEM;
    }

    if (m_autoAdvance && modify) {
        moveNext();
        return mcItemChangedCode;
    }

    if (MENU_CODE_NONE != mcControlSelectedCode)
        return mcControlSelectedCode;

    miModifyImageLeft->setVisible(modify);
    miModifyImageRight->setVisible(modify);
    fModifying = modify;
    return MENU_CODE_MODIFY_ACCEPTED;
}


template<typename T>
void MI_SelectField<T>::SetPosition(short x, short y)
{
    const short dx = static_cast<short>(x - m_pos.x);
    const short dy = static_cast<short>(y - m_pos.y);
    UI_Control::SetPosition(x, y);
    for (MI_Image* arrow : {miModifyImageLeft.get(), miModifyImageRight.get()}) {
        if (!arrow)
            continue;
        short ax, ay, aw, ah;
        arrow->GetPositionAndSize(ax, ay, aw, ah);
        arrow->SetPosition(static_cast<short>(ax + dx), static_cast<short>(ay + dy));
    }
}

template<typename T>
bool MI_SelectField<T>::CanNudge() const
{
    //(not the fields that act as buttons: a press does something else, or steps through the values)
    return !fDisable && !m_autoAdvance && mcControlSelectedCode == MENU_CODE_NONE && m_items.size() > 1;
}

template<typename T>
MenuCodeEnum MI_SelectField<T>::Nudge(int dir)
{
    if (!CanNudge())
        return MENU_CODE_NONE;
    const bool moved = dir > 0 ? moveNext() : movePrev();
    return moved ? mcItemChangedCode : MENU_CODE_NONE;
}

template<typename T>
MenuCodeEnum MI_SelectField<T>::SendInput(CPlayerInput * playerInput)
{
    //(locked while being changed, e.g. the host locked it: it stops being changed)
    if (fDisable)
        return Modify(false);

    for (int iPlayer = 0; iPlayer < 4; iPlayer++) {
        short iNumMoves = 1;
        if (m_fastScroll && playerInput->outputControls[iPlayer].menu_scrollfast.fDown)
            iNumMoves = 10;

        if (playerInput->outputControls[iPlayer].menu_right.fPressed) {
            bool fMoved = false;

            for (short iMove = 0; iMove < iNumMoves; iMove++)
                fMoved |= moveNext();

            if (fMoved)
                return mcItemChangedCode;
        }

        if (playerInput->outputControls[iPlayer].menu_left.fPressed) {
            bool fMoved = false;

            for (short iMove = 0; iMove < iNumMoves; iMove++)
                fMoved |= movePrev();

            if (fMoved)
                return mcItemChangedCode;
        }

        if (playerInput->outputControls[iPlayer].menu_random.fPressed) {
            if (moveRandom())
                return mcItemChangedCode;
        }

        if (playerInput->outputControls[iPlayer].menu_select.fPressed || playerInput->outputControls[iPlayer].menu_cancel.fPressed) {
            miModifyImageLeft->setVisible(false);
            miModifyImageRight->setVisible(false);

            fModifying = false;

            updateOutput();

            return MENU_CODE_UNSELECT_ITEM;
        }
    }

    return MENU_CODE_NONE;
}


template<typename T>
MenuCodeEnum MI_SelectField<T>::MouseClick(short iMouseX, short iMouseY) {
    if (fDisable)
        return MENU_CODE_NONE;

    //If we are modifying this control, see if we clicked on a next/prev button
    if (fModifying) {
        short x, y, w, h;

        miModifyImageLeft->GetPositionAndSize(x, y, w, h);
        if (x <= iMouseX && iMouseX < x + w && y <= iMouseY && iMouseY < y + h) {
            if (movePrev()) {
                return mcItemChangedCode == MENU_CODE_NONE
                    ? MENU_CODE_CLICKED
                    : mcItemChangedCode;
            }
        }

        miModifyImageRight->GetPositionAndSize(x, y, w, h);
        if (x <= iMouseX && iMouseX < x + w && y <= iMouseY && iMouseY < y + h) {
            if (moveNext()) {
                return mcItemChangedCode == MENU_CODE_NONE
                    ? MENU_CODE_CLICKED
                    : mcItemChangedCode;
            }
        }
    }

    //Otherwise just check to see if we clicked on the whole control
    if (m_pos.x <= iMouseX && iMouseX < m_pos.x + m_width && m_pos.y <= iMouseY && iMouseY < m_pos.y + 32)
        return MENU_CODE_CLICKED;

    //Otherwise this control wasn't clicked at all
    return MENU_CODE_NONE;
}


template<typename T>
void MI_SelectField<T>::Refresh()
{
    if (m_outputPtr)
        setCurrentValue(*m_outputPtr);
}


template<typename T>
T MI_SelectField<T>::randomValue() const
{
    const size_t idx = m_goodRandomIndices.at(RANDOM_INT(m_goodRandomIndices.size()));
    return m_items.at(idx).value;
}


template<typename T>
bool MI_SelectField<T>::setCurrentValue(T value)
{
    const size_t prev_idx = m_index;

    for (m_index = 0; m_index < m_items.size(); m_index++) {
        if (m_items[m_index].value == value) {
            updateOutput();
            return true;
        }
    }

    m_index = prev_idx;
    return false;
}


template<typename T>
bool MI_SelectField<T>::setCurrentIndex(size_t index)
{
    if (index < m_items.size()) {
        m_index = index;
        updateOutput();
        return true;
    }
    return false;
}


template<typename T>
void MI_SelectField<T>::updateOutput() const
{
    if (m_outputPtr)
        *m_outputPtr = currentValue();

    if (m_onChanged)
        m_onChanged(currentValue());
}


template<typename T>
SF_ListItem<T>& MI_SelectField<T>::add(std::string name, T value, bool goodRandom)
{
    size_t new_idx = m_items.size();
    m_items.emplace_back(std::move(name), std::move(value));
    m_index = 0;

    if (goodRandom)
        m_goodRandomIndices.push_back(new_idx);

    return m_items.back();
}


template<typename T>
void MI_SelectField<T>::clear()
{
    m_items.clear();
    m_goodRandomIndices.clear();
}


template<typename T>
void MI_SelectField<T>::hideItem(T value, bool hide)
{
    for (Item& item : m_items) {
        if (item.value == value)
            item.hidden = hide;
    }
    if (currentItem().hidden)
        moveNext() || movePrev();
}


template<typename T>
void MI_SelectField<T>::hideAllItems(bool hide)
{
    for (Item& item : m_items) {
        item.hidden = hide;
    }
}


template<typename T>
bool MI_SelectField<T>::moveNext()
{
    if (m_items.empty())
        return false;

    // stop when detecting a restart or a loop
    const size_t start = m_index;
    const size_t stop_idx = m_wraps ? m_index : 0;

    while (true) {
        m_index = (m_index + 1) % m_items.size();
        if (m_index == stop_idx)
            break;
        if (!currentItem().hidden) {
            updateOutput();
            startSlide(1);
            return true;
        }
    }

    m_index = start;    //(nowhere to go: it stays, not at the other end)
    return false;
}


template<typename T>
bool MI_SelectField<T>::movePrev()
{
    if (m_items.empty())
        return false;

    // stop when detecting a restart or a loop
    const size_t start = m_index;
    const size_t stop_idx = m_wraps ? m_index : (m_items.size() - 1);

    while (true) {
        m_index = (m_index + m_items.size() - 1) % m_items.size();
        if (m_index == stop_idx)
            break;
        if (!currentItem().hidden) {
            updateOutput();
            startSlide(-1);
            return true;
        }
    }

    m_index = start;    //(nowhere to go: it stays, not at the other end)
    return false;
}


template<typename T>
bool MI_SelectField<T>::moveRandom()
{
    std::vector<size_t> valid_indices;
    valid_indices.reserve(m_items.size());

    for (size_t idx = 0; idx < m_items.size(); idx++) {
        if (!m_items[idx].hidden && idx != m_index)
            valid_indices.push_back(idx);
    }
    if (valid_indices.size() <= 1)
        return false;

    m_index = valid_indices[RANDOM_INT(valid_indices.size())];
    updateOutput();
    return true;
}


// Actual typed classes

template class MI_SelectField<bool>;
template class MI_SelectField<short>;
template class MI_SelectField<SDL_JoystickID>;

#include "MatchTypes.h"
template class MI_SelectField<Boss>;
template class MI_SelectField<MatchType>;
template class MI_SelectField<Minigame>;

#include "EyecandyStyles.h"
template class MI_SelectField<AwardStyle>;
template class MI_SelectField<ScoreboardStyle>;
template class MI_SelectField<SpawnStyle>;

#include "GameplayStyles.h"
template class MI_SelectField<BoomerangStyle>;
template class MI_SelectField<DeathStyle>;
template class MI_SelectField<JailStyle>;
template class MI_SelectField<ScoringStyle>;
template class MI_SelectField<ShieldStyle>;
template class MI_SelectField<StarStyle>;
template class MI_SelectField<TeamCollisionStyle>;
template class MI_SelectField<TournamentControlStyle>;
template class MI_SelectField<WarpLockStyle>;
template class MI_SelectField<BonusWheelStyle>;
template class MI_SelectField<MysteryMushroomSwapStyle>;
template class MI_SelectField<PowerupDropRateStyle>;
