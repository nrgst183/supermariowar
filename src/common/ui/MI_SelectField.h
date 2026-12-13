#pragma once

#include "uicontrol.h"

#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>


class gfxSprite;
class MI_Image;


template<typename T>
struct SF_ListItem {
    SF_ListItem(std::string&& name, T value)
        : name(std::move(name))
        , value(value)
    {
        static_assert(std::is_trivially_copyable<T>::value, "");
    }

    const std::string name;  //!< Display name
    const T value;
    bool hidden = false;
    short iconOverride = -1;
};


template<typename T>
class MI_SelectField : public UI_Control {
    using Item = SF_ListItem<T>;

public:
    MI_SelectField(gfxSprite* nspr, short x, short y, std::string name, short width, short indent);
    MI_SelectField(const MI_SelectField<T>&);

    //! Set the displayed name.
    void setTitle(std::string name) {
        m_name = std::move(name);
    }
    //! When this control is selected, advance the value one instead of modifying the control.
    void setAutoAdvance(bool advance) {
        m_autoAdvance = advance;
    }
    void allowWrap(bool wraps) {
        m_wraps = wraps;
    }
    //When the item is changed, this code will be returned from SendInput()
    void setItemChangedCode(MenuCodeEnum code) {
        mcItemChangedCode = code;
    }
    void setControlSelectedCode(MenuCodeEnum code) {
        mcControlSelectedCode = code;
    }
    void allowFastScroll(bool fastscroll) {
        m_fastScroll = fastscroll;
    }
    //! Set where the data of this control is written to (some member of game_values probably)
    void setOutputPtr(T* ptr) {
        m_outputPtr = ptr;
    }

    void setOnChanged(std::function<void(T)> onChanged) {
        m_onChanged = std::move(onChanged);
    }

    //! Gets the currently selected item
    const Item& currentItem() const {
        return m_items.at(m_index);
    }
    //! Gets the currently selected item's value
    T currentValue() const {
        return currentItem().value;
    }
    //! Gets a random value, but does not set the control to that value
    T randomValue() const;

    //! Set the current selected item based on its value
    bool setCurrentValue(T value);
    //! Sets the currently selected item
    bool setCurrentIndex(size_t index);
    //! Adds an item to the list
    Item& add(std::string name, T value, bool goodRandom = true);
    //! Removes all items
    void clear();
    //! Hides the items containing the specified value
    void hideItem(T value, bool hide);
    //! Hides all items
    void hideAllItems(bool hide);
    //! Updates the value pointed by the output pointer, if it's set
    void updateOutput() const;

public:
    void Update() override;  //! Updates animations or other events every frame
    void Draw() override;  //! Draws every frame
    std::array<MI_Image*, 2> ModifyArrows() const override;
    /// The mouse: a click on the value's left part (its left arrow) the value before; elsewhere the next
    bool PointerPress(short x, short y, MenuCodeEnum& code) override;
    void Refresh() override;
    MenuCodeEnum Modify(bool modify) override;  //! Called when user selects this control to change it's value
    MenuCodeEnum SendInput(CPlayerInput* playerInput) override;  //! Sends player input to control on every frame
    bool CanNudge() const override;
    MenuCodeEnum Nudge(int dir) override;
    MenuCodeEnum MouseClick(short iMouseX, short iMouseY) override;
    Box FocusBox() const override {
        //(the pipe: its sprite has 8 empty pixels at each end)
        return {static_cast<short>(m_pos.x + 8), m_pos.y, static_cast<short>(m_width - 16), 32};
    }
    Box ValueBox() const override {
        //(from the joint after its name, where the left arrow is, to the pipe's end, the right one's)
        const short left = m_indent > 0 ? static_cast<short>(m_indent - 12) : 8;
        return {static_cast<short>(m_pos.x + left), m_pos.y, static_cast<short>(m_width - 8 - left), 32};
    }
    //(its arrows along, by as much)
    void SetPosition(short x, short y) override;

protected:
    gfxSprite* m_spr = nullptr;
    std::string m_name;

    std::unique_ptr<MI_Image> miModifyImageLeft;
    std::unique_ptr<MI_Image> miModifyImageRight;

    MenuCodeEnum mcItemChangedCode = MENU_CODE_NONE;
    MenuCodeEnum mcControlSelectedCode = MENU_CODE_NONE;

    bool m_autoAdvance = false;
    bool m_wraps = true;
    //A value change's animation: the new value slides in from that side, that side's arrow kicks out
    //and springs back (frames left of it, and which way: -1 left, 1 right)
    static constexpr int SLIDE_FRAMES = 8;
    int m_slideFrames = 0;
    int m_slideDir = 0;
    int m_kickApplied = 0;    // how far the arrow is moved out now (SetPosition moves it along)
    void startSlide(int dir);
    //(how far along: 1 at the start, 0 done; eased out)
    float slideLeft() const {
        const float t = static_cast<float>(m_slideFrames) / static_cast<float>(SLIDE_FRAMES);
        return t * t;
    }
    bool m_fastScroll = false;
    short m_adjustmentY = 0;
    short m_width = 0;
    short m_indent = 0;

    std::vector<Item> m_items;
    std::vector<size_t> m_goodRandomIndices;
    size_t m_index = 0;
    T* m_outputPtr = nullptr;
    std::function<void(T)> m_onChanged;

    bool moveNext();
    bool movePrev();
    bool moveRandom();
};
