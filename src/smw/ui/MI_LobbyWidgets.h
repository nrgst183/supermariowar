#pragma once

#include "uicontrol.h"
#include "ResourceManager.h"
#include "ui/MI_Button.h"
#include "ui/MI_MapPreview.h"
#include "ui/InputPrompts.h"
#include "ui/MI_SelectField.h"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class gfxSprite;
class MI_Image;


// The controls of the online lobby screens that show the state of the lobby
// (rollback::NetGame::instance().lobby()); they read it every frame. They are drawn only from the
// art of the original menus: the Team and Character Selection screen (its team box, the orange player
// cards and Ready mushrooms), the pipe fields and buttons, the cream map frame and the menu fonts.

struct LobbyRect {
    short x = 0;
    short y = 0;
    short w = 0;
    short h = 0;
};

/// A button of the lobby: the pipes of the original menus, green for the main action (ready, start),
/// gray for the others, whatever their width
class MI_LobbyButton : public MI_Button {
public:
    MI_LobbyButton(gfxSprite* sprite, short x, short y, std::string name, short width, bool primary)
        : MI_Button(sprite, x, y, std::move(name), width, TextAlign::CENTER)
    {
        iAdjustmentY = primary ? 0 : 128;
    }
};


/// The Team and Character Selection screen of the online lobby, like MI_TeamSelect: the four teams as
/// columns of the players in them, and a card for each player at the bottom (number, name, Ready mushroom,
/// and the role and ping in the small font). Each player controls only its own character on this
/// computer: up/down choose the skin, left/right the team and select is ready (the original's keys); the
/// others (remote players, CPU players) are shown, locked. While a player is ready (locked), "down" moves
/// to the buttons under the box and "cancel" takes the ready back; cancel when not ready leaves the lobby.
/// A select field shown as a slider switch: its name on the select fields' pipe, then a groove cut into
/// the pipe with a knob riding on it that slides to the value (one stop per value: the first is off,
/// at the left), the value's name after it. Left/right changes it, as
/// the select fields.
class MI_SwitchField : public MI_SelectField<short> {
public:
    using MI_SelectField<short>::MI_SelectField;
    void Update() override;
    void Draw() override;
    std::array<MI_Image*, 2> ModifyArrows() const override { return {}; }    //(its knob shows the way)

private:
    float m_knob = -1.0f;    // where the knob is drawn, 0 (left) to 1 (right): it slides to the value
};

class MI_OnlineTeamSelect : public UI_Control {
public:
    MI_OnlineTeamSelect(short x, short y);

    void Update() override;
    void Draw() override;
    MenuCodeEnum SendInput(CPlayerInput* playerInput) override;
    MenuCodeEnum Modify(bool modify) override;
    /// The mouse (player 1's): a team's column clicked, your player goes there; your player clicked, its
    /// next skin (the wheel too); your card clicked, ready (again: not ready). Setting a CPU's skin: the
    /// CPU's
    Box FocusBox() const override;
    //(its own cursor and the players' cards show what's chosen; a frame round all of it, as wide as the
    //screen, would show only as a line across it)
    bool DrawsFocusFrame() const override { return false; }
    bool PointerHoverInside(short x, short y) override;
    bool PointerClickInside(short x, short y, MenuCodeEnum& code) override;
    bool PointerWheelInside(int dir, MenuCodeEnum& code) override;

    /// The screen was opened: nobody is locked
    void Reset();
    /// Whether this computer's players are ready (the host's lock is only a feature of the screen)
    bool locked() const;
    void Lock(bool lock);
    /// Whether this computer has players in the lobby to pick a character and team for (none: only CPUs)
    bool hasOwnPlayers() const;
    /// Whether there is anything to pick in the box: its own players, or CPUs whose skins it sets (a local
    /// game's host with only CPUs sets theirs; none: the box is ready by itself)
    bool hasPicks() const { return hasOwnPlayers() || !pickableCpus().empty(); }
    /// Whether player 1 sets the CPUs' skins here (the host of a game on this machine, with CPUs)
    bool hasCpuPicks() const { return !pickableCpus().empty(); }
    /// Back up into the box from the buttons: player 1 sets the CPUs' skins (not ready while it does)
    void EditCpuSkins();
    /// Called when the focus should go to the buttons under the box
    void SetLeaveDown(std::function<void()> leave) { m_leaveDown = std::move(leave); }
    /// What the local players can do now, for the hint line
    std::string hint() const;
    /// And the buttons that do it, for the prompts row
    std::vector<prompts::Prompt> prompts() const;

private:
    struct Info;
    bool gather(int slot, Info& info) const;
    int mySlot(int localIndex) const;
    int teamOf(int slot) const;
    void changeTeam(int slot, int direction);
    void changeSkin(int localIndex, int direction, bool random);
    const gfxSprite* skinFrame(int slot, const Info& info, int frame);
    bool skinUnknown(int slot, const Info& info) const;
    // The CPUs the host's player 1 sets the skins (and teams) of, after its own (A goes on to them, as
    // in the original game): a local game's, in slot order (none online: each machine shows its own)
    std::vector<int> pickableCpus() const;
    void changeCpuSkin(int slot, int direction, bool random);

    int m_cpuEdit = -1;    // the CPU's slot player 1 is setting now (-1: its own)

    std::unique_ptr<MI_Image> m_background;
    std::function<void()> m_leaveDown;
    bool m_hostLocked = false;
    int m_tick = 0;

    int m_overrideTeam[4] {};
    int m_overrideFrames[4] {};
    int m_holdFrames[4] {};     // how long up/down are held, for the fast scroll of the skins

    struct Skin {
        SpriteStrip strip;
        std::string path;
        short color = -1;
    };
    Skin m_skins[4];
};


/// A choice of the "Play again?" panel (NetLobby's REMATCH VOTE): a select field's pipe, its name
/// before the divider and a value after it, and at its right end the numbers of the players whose
/// machine voted for it (the player cards' boxed numbers). Select votes for it.
class MI_VoteChoice : public MI_Button {
public:
    MI_VoteChoice(short x, short y, short width, short indent, std::string name, uint8_t vote);

    void SetValue(std::string value) { m_value = std::move(value); }
    void SetWinner(bool winner) { m_winner = winner; }
    void Draw() override;

private:
    short m_indent;
    uint8_t m_vote;
    std::string m_value;
    bool m_winner = false;    // everyone voted and this one won: it is about to start
};

/// A small marker for something only the host can change ("Host", "Set by host")
class MI_LockTag : public UI_Control {
public:
    MI_LockTag(short x, short y, std::string text, bool rightJustified = true)
        : UI_Control(x, y)
        , m_text(std::move(text))
        , m_right(rightJustified)
    {}

    void SetText(std::string text) { m_text = std::move(text); }
    void Draw() override;

private:
    std::string m_text;
    bool m_right = true;
};


/// The map picture of the lobby: the map's preview in the cream frame of the match menus. While the
/// map is not here, a text covers it, and a transfer shows its progress with the slider bar.
class MI_LobbyMap : public MI_MapPreview {
public:
    MI_LobbyMap(const LobbyRect& frame, const LobbyRect& map);

    void Draw() override;
    void SetText(std::string text);
    void SetProgress(float fraction, std::string label);
    void SetAvailable(bool available) { m_available = available; }

private:
    LobbyRect m_frame;
    LobbyRect m_map;
    bool m_available = false;
    std::string m_text;
    std::string m_label;
    float m_fraction = -1.0f;
};


/// The header and the status bar (the blue bar of the headers) of the lobby screens, the hint line,
/// and the "connecting" screen
class MI_LobbyScene : public UI_Control {
public:
    enum class Tone { Info, Good, Warn, Error };

    MI_LobbyScene();

    void Draw() override;

    /// The header, the status line, and the hint under the buttons
    void SetTitle(std::string title) { m_title = std::move(title); }
    void SetStatus(std::string text, Tone tone, std::string hint);
    void SetJoining(bool joining)
    {
        if (joining && !m_joining)
            m_joinTicks = 0;
        m_joining = joining;
    }
    /// The line "Settings: host only" at the bottom right of the header bar
    void SetSettingsNote(std::string note) { m_note = std::move(note); }
    // The connection at a glance, at the right of the title bar: a word ("Good", "OK", "Laggy") and
    // signal bars for that ping (ms); "": not shown (nobody else, a game on this machine)
    void SetConnection(std::string word, int pingForBars)
    {
        m_connection = std::move(word);
        m_connectionPing = pingForBars;
    }
    /// The buttons row (y 352): the controller's buttons or the keys of what can be done
    void SetPrompts(std::vector<prompts::Prompt> row) { m_prompts = std::move(row); }
    /// The options page: a panel under its fields
    void SetOptionsPage(bool options) { m_optionsPage = options; }

private:
    std::string m_title;
    std::string m_status;
    std::string m_hint;
    std::string m_note;
    std::string m_connection;
    int m_connectionPing = -1;
    Tone m_tone = Tone::Info;
    std::vector<prompts::Prompt> m_prompts;
    bool m_joining = false;
    bool m_optionsPage = false;
    int m_tick = 0;
    int m_joinTicks = 0;    //(frames since the "connecting" screen came up)
};


/// A row of button prompts (centered on x): the controller's buttons or the keys, whichever was used last
class MI_PromptRow : public UI_Control {
public:
    MI_PromptRow(short x, short y)
        : UI_Control(x, y)
    {}

    // (asked every frame: the keys can change in the Controls)
    void SetPrompts(std::function<std::vector<prompts::Prompt>()> row) { m_row = std::move(row); }
    void Draw() override;

private:
    std::function<std::vector<prompts::Prompt>()> m_row;
};


/// Word-wrapped text, centered on x, at most `maxLines` lines of the large menu font
class MI_WrappedText : public UI_Control {
public:
    enum class Tone { Info, Good, Warn, Error };    //(the status icons of SmwTheme.h)

    MI_WrappedText(short x, short y, short width, int maxLines);

    void SetText(std::string text, Tone tone = Tone::Info);
    const std::string& text() const { return m_text; }
    /// Drawn in a panel (the menus' blue), with the tone's icon at its left
    void SetBoxed(bool boxed) { m_boxed = boxed; }
    void Draw() override;

private:
    std::string m_text;
    short m_width = 0;
    int m_maxLines = 1;
    Tone m_tone = Tone::Info;
    bool m_boxed = false;
};


/// A horizontal progress bar
class MI_ProgressBar : public UI_Control {
public:
    MI_ProgressBar(short x, short y, short width, short height);

    void Draw() override;

private:
    short m_width = 0;
    short m_height = 0;
    float m_fraction = 0.0f;
};
