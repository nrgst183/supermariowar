#include "MI_PlayerSelect.h"

#include "GameValues.h"
#include "ResourceManager.h"
#include "ui/MI_Image.h"


MI_PlayerSelect::MI_PlayerSelect(gfxSprite * nspr, short x, short y, std::string name, short width, short indent)
    : UI_Control(x, y)
    , spr(nspr)
    , szName(std::move(name))
    , iWidth(width)
    , iIndent(indent)
{
    miModifyImage = std::make_unique<MI_Image>(nspr, m_pos.x, m_pos.y - 6, 32, 128, 78, 78, 4, 1, 8);
    miModifyImage->setVisible(false);

    const short iSpacing = (width - indent - 136) / 5;
    for (size_t i = 0; i < iPlayerPosition.size(); i++) {
        iPlayerPosition[i] = iSpacing + indent + i * (iSpacing + 34);
    }

    SetImagePosition();
}

MenuCodeEnum MI_PlayerSelect::Modify(bool modify)
{
    miModifyImage->setVisible(modify);
    fModifying = modify;
    return MENU_CODE_MODIFY_ACCEPTED;
}

MenuCodeEnum MI_PlayerSelect::SendInput(CPlayerInput* playerInput)
{
    for (int iPlayer = 0; iPlayer < 4; iPlayer++) {
        if (playerInput->outputControls[iPlayer].menu_right.fPressed) {
            if (++iSelectedPlayer > 3)
                iSelectedPlayer = 0;

            SetImagePosition();
        }

        if (playerInput->outputControls[iPlayer].menu_left.fPressed) {
            if (--iSelectedPlayer < 0)
                iSelectedPlayer = 3;

            SetImagePosition();
        }

        if (playerInput->outputControls[iPlayer].menu_up.fPressed) {
            if (--game_values.playercontrol[iSelectedPlayer] < ControlNone)
                game_values.playercontrol[iSelectedPlayer] = ControlCpu;

            if (game_values.playercontrol[iSelectedPlayer] == ControlNone) {
                int iCountPlayers = 0;
                for (int iPlayer = 0; iPlayer < 4; iPlayer++) {
                    if (game_values.playercontrol[iPlayer] != ControlNone)
                        iCountPlayers++;
                }

                if (iCountPlayers < 2)
                    game_values.playercontrol[iSelectedPlayer] = ControlCpu;
            }
        }

        if (playerInput->outputControls[iPlayer].menu_down.fPressed) {
            if (++game_values.playercontrol[iSelectedPlayer] > ControlCpu)
                game_values.playercontrol[iSelectedPlayer] = ControlNone;

            if (game_values.playercontrol[iSelectedPlayer] == ControlNone) {
                int iCountPlayers = 0;
                for (int iPlayer = 0; iPlayer < 4; iPlayer++) {
                    if (game_values.playercontrol[iPlayer] != ControlNone)
                        iCountPlayers++;
                }

                if (iCountPlayers < 2)
                    game_values.playercontrol[iSelectedPlayer] = ControlHuman;
            }
        }

        if (playerInput->outputControls[iPlayer].menu_select.fPressed || playerInput->outputControls[iPlayer].menu_cancel.fPressed) {
            miModifyImage->setVisible(false);
            fModifying = false;
            return MENU_CODE_UNSELECT_ITEM;
        }
    }

    return MENU_CODE_NONE;
}

void MI_PlayerSelect::SetImagePosition()
{
    miModifyImage->SetPosition(m_pos.x + iPlayerPosition[iSelectedPlayer] - 22, m_pos.y - 7);
}

void MI_PlayerSelect::Update()
{
    miModifyImage->Update();
}

void MI_PlayerSelect::Draw()
{
    if (!m_visible)
        return;

    spr->draw(m_pos.x, m_pos.y, {0, (fSelected ? 64 : 0), iIndent - 16, 64});
    spr->draw(m_pos.x + iIndent - 16, m_pos.y, {0, (fSelected ? 192 : 128), 32, 64});
    spr->draw(m_pos.x + iIndent + 16, m_pos.y, {528 - iWidth + iIndent, (fSelected ? 64 : 0), iWidth - iIndent - 16, 64});

    rm->menu_font_large.drawScrolling(m_pos.x + 16, m_pos.y + 20, iIndent - 8, szName.c_str(), fSelected);

    miModifyImage->Draw();

    for (short iPlayer = 0; iPlayer < 4; iPlayer++) {
        spr->draw(m_pos.x + iPlayerPosition[iPlayer], m_pos.y + 16, {game_values.playercontrol[iPlayer] * 34 + 32, 206, 34, 32});
    }
}

bool MI_PlayerSelect::PointerPress(short x, short y, MenuCodeEnum& code)
{
    code = MENU_CODE_NONE;
    if (y < m_pos.y + 12 || y >= m_pos.y + 52)
        return false;
    for (int iPlayer = 0; iPlayer < 4; iPlayer++) {
        const int left = m_pos.x + iPlayerPosition[iPlayer] - 4;
        if (x < left || x >= left + 42)
            continue;
        iSelectedPlayer = static_cast<short>(iPlayer);
        SetImagePosition();
        //(as down on it: off, player, CPU in turn, with two players at least)
        if (++game_values.playercontrol[iPlayer] > ControlCpu)
            game_values.playercontrol[iPlayer] = ControlNone;
        if (game_values.playercontrol[iPlayer] == ControlNone) {
            int iCountPlayers = 0;
            for (int k = 0; k < 4; k++)
                iCountPlayers += game_values.playercontrol[k] != ControlNone;
            if (iCountPlayers < 2)
                game_values.playercontrol[iPlayer] = ControlHuman;
        }
        return true;
    }
    return false;
}
