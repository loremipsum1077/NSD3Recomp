// The Mouse mod (D3_MOD_MOUSE): a mouse alongside the controller.
//
// The Switch build keeps some of the PC engine's mouse code, but neither its menus nor its
// click-to-move use it: the console UI sends every input to the control with controller
// focus and never hit-tests the pointer, and a click in the world resolves its target
// from the controller's picking. So the pointer here works the console's own controls:
//
//   in menus    hovering a list row selects it (and gives its list the focus), a left
//               click on it presses A; a left click on a button presses the pad button
//               it answers to (a dialog's "{icon:button1} Accept" is A, button2 is B);
//               tabs, the Game Settings window's stages and pages (UIConsoleGameSettings.cpp's
//               patch) and the key prompts at a screen's top work by click too
//   in game     holding the left button walks toward the pointer (the left stick is
//               tilted from the hero toward it); the right button holds A, the primary
//               skill, which also talks, opens and picks up
//
// Those are the defaults. The Options menu's "Mods: Keyboard and mouse" page gives each of
// the five buttons (left, right, middle and the two side buttons) "walk", "nothing" or a
// controller button to hold in a game: setting mouse_buttons, such as
// "left=walk,right=a,middle=x,back=none,forward=zr" (the buttons' words as in the keys
// setting, src/host/keys.cpp). A left click on a menu still clicks it, whatever it does in a
// game.
//
// With PC-style controls (setting pc_controls, src/mods/pc_controls.cpp) the mouse is on and
// its defaults are the PC game's: the left button is "attack" (walk to the pointer; an enemy
// under the pointer gets the primary skill; a person, object or item there is walked to and
// used) and the right button "skill6" (the skill on the game's Skill 6 button, wherever
// Mods: Controls put it).
//
// The decomp's InputPlatformUpdate is patched to call D3ModMouseUpdate() once per input
// update, on the thread that runs the UI. D3_MOUSE_TRACE=1 prints what each click hit.
#include "X/Client/CGame.h"
#include "X/Client/Camera/CameraManager.h"
#include "X/Client/Input/Input.h"
#include "X/Client/UserInterface/Controls/UIButtonControl.h"
#include "X/Client/UserInterface/Controls/UIConsoleListboxControl.h"
#include "X/Client/UserInterface/Controls/UIControlControl.h"
#include "X/Client/UserInterface/Controls/UIRadioButtonControl.h"
#include "X/Client/UserInterface/Controls/UIRadioButtonGroupControl.h"
#include "X/Client/UserInterface/Controls/UIWindowControl.h"
#include "X/Client/UserInterface/Interface/UIGame.h"
#include "X/Client/UserInterface/UI.h"
#include "X/Client/UserInterface/UIAttributes.h"
#include "X/Client/UserInterface/UIMessage.h"
#include "X/Client/UserInterface/UITypes.h"
#include "X/Client/UserInterface/UIUtils.h"
#include "X/Client/Definitions/ControllerSchemeDefinition.h"
#include "X/Common/ActorCommonData.h"
#include "X/Common/Player.h"
#include "X/Common/SNO/SNOFiles.h"
#include "X/Common/SNO/SNOGroups.h"
#include "X/Common/WorldPlace.h"
#include "X/Sigma/Math/Ray.h"

#include <atomic>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

UI & UIGet();                          // X/Client/UserInterface/UI.cpp
const UIID & UI_GetControllerFocus();  // X/Client/UserInterface/UI.cpp
BOOL UI_SendMessage(const UIID & idRecipient, const UIMsg & msg, const uintptr dwParam);  // X/Client/UserInterface/UI.cpp

extern "C" {
// src/host/window.h
enum { D3_MOUSE_MOVE, D3_MOUSE_DOWN, D3_MOUSE_UP, D3_MOUSE_WHEEL };
enum { D3_MOUSE_LEFT, D3_MOUSE_MIDDLE, D3_MOUSE_RIGHT, D3_MOUSE_BACK, D3_MOUSE_FORWARD };
enum {
    D3_PAD_A = 0, D3_PAD_B, D3_PAD_X, D3_PAD_Y, D3_PAD_STICK_L, D3_PAD_STICK_R, D3_PAD_L, D3_PAD_R,
    D3_PAD_ZL, D3_PAD_ZR, D3_PAD_PLUS, D3_PAD_MINUS, D3_PAD_LEFT, D3_PAD_UP, D3_PAD_RIGHT, D3_PAD_DOWN
};
struct d3_mouse_event {
    int type;
    int button;
    int wheel;
    float x, y;
};
int d3_mouse_take(struct d3_mouse_event * out, int max);
void d3_pad_tap(int button, int milliseconds);
void d3_mouse_stick(int x, int y);
void d3_mouse_buttons(uint64_t buttons);
int d3_overlay_is_open(void);
int d3_input_last_keyboard(void);
// src/gfx/metal/nvn_metal.mm; absent from builds without the Metal renderer.
__attribute__((weak)) void d3_present_size(int * width, int * height);
}

int D3ModPcMousePad(bool bSkill6);  // src/mods/pc_controls.cpp
bool D3ModPcControlsOn();            // src/mods/pc_controls.cpp
bool D3ModHideoutBuilderMouse(int nType, int nButton, int nWheel, int nX, int nY) __attribute__((weak));  // src/mods/hideout_builder.cpp

bool D3ModGameScreenOpen();  // src/mods/pc_controls.cpp
bool D3ModScreenTabClick(int nPlace, int nCount);  // ConsoleScreenManager.cpp's patch
int D3ModLegendInputAt(const IVector2D & ptPixels);  // ConsoleScreenManager.cpp's patch
int D3ModPadOfControllerInput(int nInput);  // src/mods/pc_controls.cpp
int D3ModPcPadOfLabel(const char * szText, bool bWhole);  // src/mods/pc_controls.cpp
// UIConsoleGameSettings.cpp's patch
void D3ModGameSettingsTab(int nPlace, int nCount);
bool D3ModGameSettingsStage(const UIID & id);
int D3ModGameSettingsButtons(const UIID & id);
bool D3ModGameSettingsQuests(const UIID & id);
bool D3ModGameSettingsArrow(const IVector2D & ptPixels);
bool D3ModGameSettingsWheel(int nStep);
extern UIID UIWND_CONSOLE_GAME_SETTINGS;  // UIIDs.cpp
extern UIID UIDLG_SKILL_PAGE;  // X/Client/UserInterface/UIGlobals.cpp
namespace UISkills { void DisplayToggle(const UIID &); }  // X/Client/UserInterface/Interface/UISkills.cpp
UIID D3ModTopModalDialog();  // ConsoleScreenManager.cpp's patch
namespace UIConversation {  // X/Client/UserInterface/Interface/UIConversations.cpp
BOOL CanCancel(); BOOL IsCancelButtonOnCooldown(); void ConsoleAdvance(const UIID & id, const int32 nControllerIndex); }

namespace {

const int kTapMilliseconds = 100;
const float kWalkDeadZonePixels = 24;  // closer to the hero than this, stand still

IVector2D gPoint(0, 0);
bool gbPointerSeen = false;  // the pointer has moved over the window (gPoint is real)
// The last left click, for D3ModMouseClickIn (screens that pick by other means than buttons
// and lists); cleared at the next update.
IVector2D gClickPoint(0, 0);
bool gbClickPending = false;
UIID gidLastPicture((uint64)-1);  // the picture button clicked before, see D3ModMouseUpdate
UIID gidDeferredButton((uint64)-1);
int gnPressAIn = 0;  // updates until a delayed A press, 0 for none
UIID gidLastItemList((uint64)-1);  // the list and row of the last item clicked, see ClickItemRow
int32 gnLastItemRow = -1;
UIID gidPendingItemList((uint64)-1);  // a row to select next update (the screen focuses its list first)
int32 gnPendingItemRow = -1;
bool gbPendingItemAct = false;
int gnPendingItemUpdates = 0;  // screen updates left to (re)select it
int gnPendingItemAge = 0;      // mouse updates since, for screens without the inventory's patch
UIID gidWatchItemList((uint64)-1);  // D3_MOUSE_TRACE: the clicked list, its highlight traced a while
int gnWatchItemUpdates = 0;
UIID gidLastFocus((uint64)-1);  // D3_MOUSE_TRACE: focus changes
UIID gidClickAgain((uint64)-1);  // a picture button to click again next update (see RunClick's callers)
  // GetUIIDNone's value; a picture button clicked last update, see PressButtonAt

// What each mouse button does in a game (by D3_MOUSE_*): walk, nothing, or hold a pad button.
enum { kMouseButtons = 5, BIND_SKILL6 = -4, BIND_ATTACK = -3, BIND_WALK = -2, BIND_NONE = -1 };
const char * const kMouseWords[kMouseButtons] = {"left", "middle", "right", "back", "forward"};
struct Bind
{
    const char * szWord;  // in the setting
    int nPad;             // D3_PAD_*, or BIND_*
};
const Bind kBinds[] = {
    {"walk", BIND_WALK}, {"none", BIND_NONE}, {"attack", BIND_ATTACK}, {"skill6", BIND_SKILL6},
    {"a", D3_PAD_A}, {"b", D3_PAD_B}, {"x", D3_PAD_X}, {"y", D3_PAD_Y},
    {"l", D3_PAD_L}, {"r", D3_PAD_R}, {"zl", D3_PAD_ZL}, {"zr", D3_PAD_ZR},
    {"plus", D3_PAD_PLUS}, {"minus", D3_PAD_MINUS},
    {"dup", D3_PAD_UP}, {"ddown", D3_PAD_DOWN}, {"dleft", D3_PAD_LEFT}, {"dright", D3_PAD_RIGHT},
    {"l3", D3_PAD_STICK_L}, {"r3", D3_PAD_STICK_R},
};
const int kBindCount = sizeof kBinds / sizeof kBinds[0];
const int kDefaultBinds[kMouseButtons] = {0 /* left: walk */, 1, 4 /* right: A */, 1, 1};
const int kPcBinds[kMouseButtons] = {2 /* left: attack */, 1, 3 /* right: skill6 */, 1, 1};

const int * DefaultBinds()
{
    return D3ModPcControlsOn() ? kPcBinds : kDefaultBinds;
}

unsigned gnBindGeneration;  // of the settings gnarBind was read at, plus one
int gnarBind[kMouseButtons];  // index in kBinds

const int * Binds()
{
    const unsigned nGeneration = d3_mod_generation() + 1;
    if (gnBindGeneration == nGeneration)
    {
        return gnarBind;
    }
    memcpy(gnarBind, DefaultBinds(), sizeof gnarBind);
    const char * sz = d3_mod_str("mouse_buttons");
    while (*sz)
    {
        const char * szEnd = sz + strcspn(sz, ",");
        const char * szEq = (const char *)memchr(sz, '=', szEnd - sz);
        for (int m = 0; szEq && m < kMouseButtons; m++)
        {
            if ((size_t)(szEq - sz) != strlen(kMouseWords[m]) || strncasecmp(sz, kMouseWords[m], szEq - sz) != 0)
            {
                continue;
            }
            for (int b = 0; b < kBindCount; b++)
            {
                if ((size_t)(szEnd - szEq - 1) == strlen(kBinds[b].szWord) && strncasecmp(szEq + 1, kBinds[b].szWord, szEnd - szEq - 1) == 0)
                {
                    gnarBind[m] = b;
                }
            }
        }
        sz = *szEnd ? szEnd + 1 : szEnd;
    }
    gnBindGeneration = nGeneration;
    return gnarBind;
}

int BindOf(int nButton)
{
    return nButton >= 0 && nButton < kMouseButtons ? kBinds[Binds()[nButton]].nPad : BIND_NONE;
}

bool MouseOn()
{
    return d3_mod_on("mouse") || D3ModPcControlsOn();
}

bool gHeld[kMouseButtons];  // pressed on the world, and doing something there
bool gWalking;              // the stick is tilted toward the pointer

bool AnyHeld()
{
    for (bool b : gHeld)
    {
        if (b)
        {
            return true;
        }
    }
    return false;
}

bool Trace()
{
    static int trace = getenv("D3_MOUSE_TRACE") != NULL;
    return trace;
}

bool UIReady()
{
    return CGameIsValid() && CGameGet().ptUIGlobals != NULL && UIGet().pmapElements != NULL;
}

float Area(const Rect2D & rect)
{
    return (rect.right - rect.left) * (rect.bottom - rect.top);
}

// The dialog on top of the console's modal stack (Change Difficulty over the pause menu, a
// confirmation), or none. The screen under a dialog keeps its lists and buttons active; the
// pointer only works the dialog's own controls while one is up, or hovering the screen
// under it took the focus away from the dialog.
UIID TopDialog()
{
    const UIID idDialog = D3ModTopModalDialog();
    if (idDialog == GetUIIDNone() || !UI_TestID(idDialog) || !UI_GetControlFromID(idDialog).IsActive())
    {
        return GetUIIDNone();
    }
    return idDialog;
}

bool OutsideDialog(const UIControl & tControl, const UIID & idDialog)
{
    return idDialog != GetUIIDNone() && !tControl.HasParent(idDialog);
}

bool InWorld();

// Whether the Game Settings window (or Change Difficulty, the same window) is the one on top.
bool InGameSettings()
{
    return TopDialog() == UIWND_CONSOLE_GAME_SETTINGS;
}

// A list's data source, which knows the rows that can't be selected (a locked quest), is private
// to the list; an explicit instantiation may name it.
template <ConsoleListBoxDataSource * UIConsoleListBox::* kMember>
struct ListSource
{
    friend ConsoleListBoxDataSource * SourceOf(UIConsoleListBox & tList) { return tList.*kMember; }
};
ConsoleListBoxDataSource * SourceOf(UIConsoleListBox & tList);
template struct ListSource<&UIConsoleListBox::m_ptDataSource>;

bool IsRowEnabled(UIConsoleListBox & tList, int32 nRow)
{
    ConsoleListBoxDataSource * ptSource = SourceOf(tList);
    return ptSource == NULL || nRow >= ptSource->GetNumItems() || ptSource->IsItemEnabled(tList, nRow);
}

// Whether the pointer over a list's row selects it. Not a row the controller can't reach; and in
// Game Settings only the list of the stage it is at, as the focus is what it goes by.
bool HoverSelects(UIConsoleListBox & tList, int32 nRow)
{
    if (InGameSettings() && (tList.GetID() != UI_GetControllerFocus() || D3ModGameSettingsQuests(tList.GetID())))
    {
        return false;
    }
    return IsRowEnabled(tList, nRow);
}

// Most console menus are list boxes: the list has the focus and a selected row. Finds the
// visible row under the point, in the smallest list that has one there.
UIConsoleListBox * ListRowAt(const IVector2D & point, int32 & nRow)
{
    UIConsoleListBox * ptBest = NULL;
    const UIID idDialog = TopDialog();
    POS pos = UIGet().pmapElements->GetStartAssoc();
    while (pos)
    {
        uint64 nID;
        UIControl * pControl;
        UIGet().pmapElements->GetNextAssoc(pos, nID, pControl);
        if (pControl == NULL || !pControl->IsType(UIT_CONSOLELISTBOX) || !pControl->IsActive())
        {
            continue;
        }
        UIConsoleListBox & tList = static_cast<UIConsoleListBox &>(*pControl);
        if (!tList.IsInside(point) || tList.GetFirstVisibleItemIndex() < 0 ||
            (ptBest && Area(tList.GetWindowRect()) >= Area(ptBest->GetWindowRect())) || OutsideDialog(tList, idDialog))
        {
            continue;
        }
        for (int32 i = tList.GetFirstVisibleItemIndex(); i <= tList.GetLastVisibleItemIndex(); i++)
        {
            const UIID & idItem = tList.GetItemUIID(i);
            if (idItem == GetUIIDNone() || !UI_TestID(idItem))
            {
                continue;
            }
            UIControl & tItem = UI_GetControlFromID(idItem);
            if (tItem.IsType(UIT_WINDOW) && static_cast<UIWindow &>(tItem).IsInside(point))
            {
                ptBest = &tList;
                nRow = i;
                break;
            }
        }
    }
    return ptBest;
}

// A list that has more rows than it shows, near the point: the smallest whose box, a little
// taller (menus draw their scroll arrows just above and below the rows), holds it. nSide is -1
// when the point is in the list's top half, 1 in its bottom half.
UIConsoleListBox * ScrollableListNear(const IVector2D & point, int & nSide)
{
    Vector2D vecUIC;
    ConvertPixelsToUIC(Vector2D((float)point.x, (float)point.y), vecUIC);
    UIConsoleListBox * ptBest = NULL;
    const UIID idDialog = TopDialog();
    POS pos = UIGet().pmapElements->GetStartAssoc();
    while (pos)
    {
        uint64 nID;
        UIControl * pControl;
        UIGet().pmapElements->GetNextAssoc(pos, nID, pControl);
        if (pControl == NULL || !pControl->IsType(UIT_CONSOLELISTBOX) || !pControl->IsActive())
        {
            continue;
        }
        UIConsoleListBox & tList = static_cast<UIConsoleListBox &>(*pControl);
        if (tList.GetFirstVisibleItemIndex() < 0 || tList.GetNumItems() <= tList.GetNumVisibleItems())
        {
            continue;
        }
        const Rect2D & r = tList.GetWindowRect();
        const float flMargin = 40.0f;
        if (vecUIC.x < r.left || vecUIC.x > r.right || vecUIC.y < r.top - flMargin || vecUIC.y > r.bottom + flMargin ||
            (ptBest && Area(r) >= Area(ptBest->GetWindowRect())) || OutsideDialog(tList, idDialog))
        {
            continue;
        }
        ptBest = &tList;
        nSide = vecUIC.y > (r.top + r.bottom) * 0.5f ? 1 : -1;
    }
    return ptBest;
}

// Scrolls a list by whole rows (down for nRows > 0), as the PC's wheel and scroll arrows do.
void ScrollList(UIConsoleListBox & tList, int nRows)
{
    const int32 nVisibleRows = tList.GetNumVisibleRows();
    const int32 nPerRow = nVisibleRows > 0 ? Math::Max(1, tList.GetNumVisibleItems() / nVisibleRows) : 1;
    const int32 nLastFirst = Math::Max(0, tList.GetNumItems() - tList.GetNumVisibleItems());
    int32 nFirst = tList.GetFirstVisibleItemIndex() + nRows * nPerRow;
    nFirst = Math::Max(0, Math::Min(nFirst, nLastFirst + nPerRow - 1));
    nFirst -= nFirst % nPerRow;
    if (Trace())
    {
        fprintf(stderr, "mouse: list %016llx scrolls %d rows, first item %d -> %d of %d\n",
                (unsigned long long)tList.GetID().nIDHash, nRows, tList.GetFirstVisibleItemIndex(), nFirst, tList.GetNumItems());
    }
    if (nFirst != tList.GetFirstVisibleItemIndex())
    {
        tList.SetFirstVisibleItemIndex(nFirst);
        // The rows that moved under the pointer: the one there now is the selected one.
        int32 nRow = -1;
        if (ListRowAt(gPoint, nRow) == &tList && nRow != tList.GetSelectedIndex() && HoverSelects(tList, nRow))
        {
            tList.SetSelectedIndex(nRow);
        }
    }
}

// Any other control that can take controller focus (the smallest one under the point).
UIWindow * FocusableAt(const IVector2D & point)
{
    UIWindow * ptBest = NULL;
    const UIID idDialog = TopDialog();
    POS pos = UIGet().pmapElements->GetStartAssoc();
    while (pos)
    {
        uint64 nID;
        UIControl * pControl;
        UIGet().pmapElements->GetNextAssoc(pos, nID, pControl);
        if (pControl == NULL || !pControl->IsType(UIT_WINDOW) || pControl->IsType(UIT_CONSOLELISTBOX) ||
            !pControl->CanAcceptControllerFocus() || !pControl->IsActive())
        {
            continue;
        }
        UIWindow & tWindow = static_cast<UIWindow &>(*pControl);
        if (tWindow.IsInside(point) && (ptBest == NULL || Area(tWindow.GetWindowRect()) < Area(ptBest->GetWindowRect())) &&
            !OutsideDialog(tWindow, idDialog))
        {
            ptBest = &tWindow;
        }
    }
    return ptBest;
}

bool HasText(UIButton & tButton)
{
    LPCSTR szText = tButton.GetText().GetText();
    return szText != NULL && szText[0] != 0;
}

// Of two buttons under the pointer, the smaller; of two the same size, the one with text (Game
// Settings' bar has an unused fifth tab, with no name, that covers part of the fourth).
bool ButtonIsOver(UIButton & tButton, UIButton & tOther)
{
    const float fArea = Area(tButton.GetWindowRect()), fOther = Area(tOther.GetWindowRect());
    if (fabsf(fArea - fOther) <= fOther * 0.01f)
    {
        return HasText(tButton) && !HasText(tOther);
    }
    return fArea < fOther;
}

// UIButton keeps its click function protected; the console UI runs it only for a
// controller press.
struct ButtonClick : UIButton {
    static void (UIButton::*Function())(UIAttributeType, const BOOL) { return &ButtonClick::sRunOnClickFunction; }
    static UIWindowFunctionsPtr * UIWindow::* Functions() { return &ButtonClick::m_pFunctionsPtr; }
};

// A button left over from the PC game that opens its skill window: an invisible one is just right of
// the health globe (game_button_hirelingSkillsUp). The console's UI has no such window, and the game
// stops with an error when it looks for it (#578). A click there is one on the world.
bool OpensMissingWindow(UIButton & tButton)
{
    const UIWindowFunctionsPtr * ptFunctions = tButton.*ButtonClick::Functions();
    return ptFunctions != NULL && ptFunctions->pfnOnClick == &UISkills::DisplayToggle && !UI_TestID(UIDLG_SKILL_PAGE);
}

UIButton * ButtonAt(const IVector2D & point)
{
    UIButton * ptBest = NULL;
    const UIID idDialog = TopDialog();
    POS pos = UIGet().pmapElements->GetStartAssoc();
    while (pos)
    {
        uint64 nID;
        UIControl * pControl;
        UIGet().pmapElements->GetNextAssoc(pos, nID, pControl);
        if (pControl == NULL || !pControl->IsType(UIT_BUTTON) || !pControl->IsActive())
        {
            continue;
        }
        UIButton & tButton = static_cast<UIButton &>(*pControl);
        if (tButton.IsInside(point) && (ptBest == NULL || ButtonIsOver(tButton, *ptBest)) && !OutsideDialog(tButton, idDialog) &&
            !OpensMissingWindow(tButton))
        {
            ptBest = &tButton;
        }
    }
    return ptBest;
}

bool HasClickFunction(UIButton & tButton)
{
    const UIWindowFunctionsPtr * ptFunctions = tButton.*ButtonClick::Functions();
    return ptFunctions != NULL && ptFunctions->pfnOnClick != NULL;
}

// The tabs at the top of a screen set (INVENTORY, SKILLS, ...) are buttons with names and no
// action of their own; the controller steps through them with the shoulder buttons. A click on
// one goes to its screen, by the tab's place in its row: the named buttons beside it, left to
// right (D3ModScreenTabClick, ConsoleScreenManager.cpp's patch). Game Settings' tabs are its
// stages. Returns whether the button was such a tab.
bool ClickTab(UIButton & tTab)
{
    LPCSTR szText = tTab.GetText().GetText();
    if (!szText || !szText[0] || strchr(szText, '{') || D3ModPcPadOfLabel(szText, false) >= 0)
    {
        return false;
    }
    const bool bGameSettings = InGameSettings();
    int32 nRow = -1;
    if (ListRowAt(gPoint, nRow) != NULL)
    {
        return false;
    }
    const Rect2D & rTab = tTab.GetWindowRect();
    int nCount = 0, nPlace = 0;
    POS pos = UIGet().pmapElements->GetStartAssoc();
    while (pos)
    {
        uint64 nID;
        UIControl * pControl;
        UIGet().pmapElements->GetNextAssoc(pos, nID, pControl);
        if (pControl == NULL || !pControl->IsType(UIT_BUTTON) || !pControl->IsActive() || pControl->GetParent() != tTab.GetParent())
        {
            continue;
        }
        UIButton & tButton = static_cast<UIButton &>(*pControl);
        const Rect2D & r = tButton.GetWindowRect();
        LPCSTR szOther = tButton.GetText().GetText();
        if (fabsf(r.top - rTab.top) > 2.0f || fabsf(r.bottom - rTab.bottom) > 2.0f || !szOther || !szOther[0] ||
            strchr(szOther, '{') || tButton.GetUIAction() != -1 || tButton.IsType(UIT_RADIOBUTTON))
        {
            continue;
        }
        nCount++;
        if (r.left < rTab.left)
        {
            nPlace++;
        }
    }
    bool bTab = nCount >= 2 && (bGameSettings || D3ModScreenTabClick(nPlace, nCount));
    if (bTab && bGameSettings && tTab.IsEnabled())  // Quest is gray in Adventure Mode
    {
        D3ModGameSettingsTab(nPlace, nCount);
    }
    if (Trace())
    {
        fprintf(stderr, "mouse: tab \"%s\" %d of %d%s\n", szText, nPlace, nCount, bTab ? "" : ", not a tab");
    }
    return bTab;
}

void RunClick(UIButton & tButton)
{
    if (tButton.IsEnabled() && (tButton.m_pfnClickPredicate == NULL || tButton.m_pfnClickPredicate(tButton.GetID())))
    {
        (tButton.*ButtonClick::Function())(ATT_ONCLICK, FALSE);
    }
}

bool OverListRow(const IVector2D & point)
{
    int32 nRow = -1;
    return ListRowAt(point, nRow) != NULL;
}

// Presses a button the way the controller would. Returns whether it was a button.
bool PressButtonAt(const IVector2D & point)
{
    UIButton * ptButton = ButtonAt(point);
    if (ptButton == NULL)
    {
        return false;
    }
    if (Trace())
    {
        fprintf(stderr, "mouse: button \"%s\" action %d\n", ptButton->GetText().GetText(), ptButton->GetUIAction());
    }
    // One of a row to choose from (Change Difficulty's columns): chosen, as the d-pad does.
    if (ptButton->IsType(UIT_RADIOBUTTON))
    {
        UIRadioButton & tRadio = static_cast<UIRadioButton &>(*ptButton);
        const UIID idGroup = tRadio.GetRadioButtonGroup();
        if (idGroup != GetUIIDNone() && UI_TestID(idGroup))
        {
            UIRadioButtonGroup & tGroup = UI_GetRadioButtonGroupFromID(idGroup);
            const int nKind = InGameSettings() ? D3ModGameSettingsButtons(idGroup) : 0;
            if (!tRadio.IsEnabled() || (nKind != 0 && !D3ModGameSettingsStage(idGroup)))
            {
                return true;
            }
            const bool bChosen = tGroup.GetSelectedValue() == tRadio.GetValue();
            tGroup.SetSelection(tRadio.GetValue(), FALSE);
            if (nKind == 1 || (nKind == 2 && bChosen))
            {
                d3_pad_tap(D3_PAD_A, kTapMilliseconds);
            }
            return true;
        }
    }
    if (ptButton->GetUIAction() == -1 && ClickTab(*ptButton))
    {
        return true;
    }
    if (ptButton->GetUIAction() == -1)
    {
        // No controller action of its own. A dialog's buttons read "{icon:button1} Accept",
        // "{icon:button2} Cancel": the dialog listens for that pad button (1 to 4 are A, B,
        // X, Y), so press it. Otherwise run its click function, as a touch would.
        LPCSTR szText = ptButton->GetText().GetText();
        LPCSTR szIcon = szText ? strstr(szText, "{icon:button") : NULL;
        const int nNamed = D3ModPcPadOfLabel(szText, false);  // "[Enter] Accept" with PC-style controls
        if (nNamed >= 0)
        {
            d3_pad_tap(nNamed, kTapMilliseconds);
        }
        else if (szIcon && szIcon[12] >= '1' && szIcon[12] <= '4' && (szIcon[13] < '0' || szIcon[13] > '9'))
        {
            d3_pad_tap(D3_PAD_A + (szIcon[12] - '1'), kTapMilliseconds);
        }
        else if (!szText || !szText[0])
        {
            // A picture button (a slot icon on an inventory's ring): a screen's patch may take
            // the click this frame (D3ModMouseClickIn); if none does, its click function runs
            // at the next update.
            gidDeferredButton = ptButton->GetID();
        }
        else if (!HasClickFunction(*ptButton) && OverListRow(point))
        {
            return false;  // only a list row's text: the row is clicked
        }
        else
        {
            RunClick(*ptButton);
        }
        return true;
    }
    BufferedInput tPress;
    tPress.eInputMsg = INPUTMSG_CONTROLLERBUTTONDOWN;
    tPress.tBufControllerData.nControllerIndex = 0;
    for (InputButton eButton = 0; eButton < 18; eButton++)
    {
        tPress.tBufControllerData.eInputButton = eButton;
        if (Controller::ActionButtonMatch(ptButton->GetUIAction(), tPress))
        {
            UI_SendMessage(ptButton->GetID(), UI_INPUT, (uintptr)&tPress);
            break;
        }
    }
    return true;
}

// D3_MOUSE_TRACE: the active windows under a click, to find what a screen's parts are.
void TraceControlsAt(const IVector2D & point)
{
    POS pos = UIGet().pmapElements->GetStartAssoc();
    while (pos)
    {
        uint64 nID;
        UIControl * pControl;
        UIGet().pmapElements->GetNextAssoc(pos, nID, pControl);
        if (pControl == NULL || !pControl->IsType(UIT_WINDOW) || !pControl->IsActive() ||
            !static_cast<UIWindow &>(*pControl).IsInside(point))
        {
            continue;
        }
        const Rect2D & r = static_cast<UIWindow &>(*pControl).GetWindowRect();
        fprintf(stderr, "mouse: under %d,%d id %016llx %s%s%s rect %.0f,%.0f-%.0f,%.0f\n", point.x, point.y,
                (unsigned long long)nID, pControl->IsType(UIT_BUTTON) ? "button " : "",
                pControl->IsType(UIT_CONSOLELISTBOX) ? "list " : "", pControl->CanAcceptControllerFocus() ? "focusable" : "",
                r.left, r.top, r.right, r.bottom);
    }
}

// Moves the selection or focus to what is under the pointer. Returns whether there was
// something to select there.
bool Hover()
{
    int32 nRow = -1;
    if (UIConsoleListBox * ptList = ListRowAt(gPoint, nRow))
    {
        if (!HoverSelects(*ptList, nRow))
        {
            return false;
        }
        if (ptList->CanAcceptControllerFocus() && ptList->GetID() != UI_GetControllerFocus())
        {
            UI_SetControllerFocus(ptList->GetID());
        }
        ptList->SetSelectedIndex(nRow);
        return true;
    }
    if (UIWindow * ptControl = InGameSettings() ? NULL : FocusableAt(gPoint))
    {
        if (ptControl->GetID() != UI_GetControllerFocus())
        {
            UI_SetControllerFocus(ptControl->GetID());
        }
        return true;
    }
    return false;
}

// An item on a console screen (the inventory's, a vendor's or artisan's list): a picture button
// in a list's row. Its own click does nothing that shows; the row is what the list selects, and A
// acts on the selected item. A left click selects the item's row (to look at it); a right click
// (bAct) then presses A on it (equip, buy, craft), as the PC's right click does. The legend's
// actions can be clicked too.
bool ClickItemRow(bool bAct)
{
    UIButton * ptButton = ButtonAt(gPoint);
    LPCSTR szText = ptButton ? ptButton->GetText().GetText() : NULL;
    if (ptButton == NULL || ptButton->GetUIAction() != -1 || (szText && szText[0]))
    {
        return false;
    }
    int32 nRow = -1;
    UIConsoleListBox * ptList = ListRowAt(gPoint, nRow);
    if (ptList == NULL)
    {
        return false;
    }
    // Selected at the next update: the screen's patch (UIConsoleInventoryScreen.cpp) first gives
    // the item's list the focus if its slot ring had it, which selects the list's last item.
    const bool bAgain = false;  // a second left click only selects again
    gidPendingItemList = ptList->GetID();
    gnPendingItemRow = nRow;
    gbPendingItemAct = bAct || bAgain;
    gnPendingItemUpdates = 3;
    gnPendingItemAge = 0;
    if (bAct || bAgain)
    {
        gidLastItemList = GetUIIDNone();
        gnLastItemRow = -1;
    }
    else
    {
        gidLastItemList = ptList->GetID();
        gnLastItemRow = nRow;
    }
    if (Trace())
    {
        fprintf(stderr, "mouse: item click list %016llx row %d%s\n", (unsigned long long)ptList->GetID().nIDHash, nRow,
                bAct || bAgain ? ", then A" : "");
    }
    return true;
}

// The key prompts beside a screen's tabs ("[Q]" and "[E]" with PC-style controls) are texts of
// their own: the pad button the one under the point names, or -1.
int KeyPromptAt(const IVector2D & point)
{
    const UIID idDialog = TopDialog();
    POS pos = UIGet().pmapElements->GetStartAssoc();
    while (D3ModPcControlsOn() && pos)
    {
        uint64 nID;
        UIControl * pControl;
        UIGet().pmapElements->GetNextAssoc(pos, nID, pControl);
        if (pControl == NULL || !pControl->IsType(UIT_TEXT) || !pControl->IsActive())
        {
            continue;
        }
        UIText & tText = static_cast<UIText &>(*pControl);
        LPCSTR szText = tText.GetText().GetText();
        if (szText && szText[0] == '[' && tText.IsInside(point) && !OutsideDialog(tText, idDialog))
        {
            const int nPad = D3ModPcPadOfLabel(szText, true);
            if (nPad >= 0)
            {
                return nPad;
            }
        }
    }
    return -1;
}

// A left click in the Game Settings window on what its stages are made of: the arrows and lists.
// The window goes to the list's stage first; a click on an act, a step or a tag chooses it, one
// on a quest shows its steps.
bool ClickGameSettings()
{
    if (!InGameSettings())
    {
        return false;
    }
    if (D3ModGameSettingsArrow(gPoint))
    {
        return true;
    }
    int32 nRow = -1;
    UIConsoleListBox * ptList = ListRowAt(gPoint, nRow);
    if (ptList == NULL)
    {
        return false;
    }
    if (IsRowEnabled(*ptList, nRow) && D3ModGameSettingsStage(ptList->GetID()))
    {
        ptList->SetSelectedIndex(nRow);
        if (!D3ModGameSettingsQuests(ptList->GetID()))
        {
            d3_pad_tap(D3_PAD_A, kTapMilliseconds);
        }
    }
    return true;
}

// A left click on the UI. Returns whether the UI took it.
bool ClickUI()
{
    // The button legend at the bottom of console screens: a click on an action presses its
    // button.
    const int nLegendInput = D3ModLegendInputAt(gPoint);
    const int nLegendPad = nLegendInput >= 0 ? D3ModPadOfControllerInput(nLegendInput) : -1;
    if (Trace() && nLegendInput >= 0)
    {
        fprintf(stderr, "mouse: legend input %d presses pad %d\n", nLegendInput, nLegendPad);
    }
    if (nLegendPad >= 0)
    {
        d3_pad_tap(nLegendPad, 3 * kTapMilliseconds);
        return true;
    }
    const int nPromptPad = InWorld() ? -1 : KeyPromptAt(gPoint);
    if (nPromptPad >= 0)
    {
        if (Trace())
        {
            fprintf(stderr, "mouse: key prompt presses pad %d\n", nPromptPad);
        }
        d3_pad_tap(nPromptPad, kTapMilliseconds);
        return true;
    }
    if (ClickGameSettings() || ClickItemRow(false))
    {
        return true;
    }
    if (PressButtonAt(gPoint))
    {
        return true;
    }
    if (Hover())
    {
        if (Trace())
        {
            int32 nRow = -1;
            UIConsoleListBox * ptList = ListRowAt(gPoint, nRow);
            fprintf(stderr, "mouse: click selects %s %016llx row %d, focus %016llx, presses A\n", ptList ? "list" : "control",
                    ptList ? (unsigned long long)ptList->GetID().nIDHash : 0ull, nRow,
                    (unsigned long long)UI_GetControllerFocus().nIDHash);
        }
        d3_pad_tap(D3_PAD_A, kTapMilliseconds);
        return true;
    }
    // Beside a long list's rows (its scroll arrows): scroll it a row.
    int nSide = 0;
    if (UIConsoleListBox * ptList = ScrollableListNear(gPoint, nSide))
    {
        ScrollList(*ptList, nSide);
        return true;
    }
    return false;
}

bool InWorld()
{
    return PlayerGetFirstInGame() != NULL && !D3ModGameScreenOpen() && !GameIsPaused();
}

// Tilts the left stick from the hero toward the pointer, full when it is far.
void Walk()
{
    Player * ptPlayer = PlayerGetFirstInGame();
    ActorCommonData * ptACD = ptPlayer ? ACDTryToGet(ptPlayer->idPlayerACD) : NULL;
    Vector2D vecHero;
    if (!ptACD || !WorldPointToScreenPoint(ptACD->GetPlace().wp, vecHero, -1))
    {
        d3_mouse_stick(0, 0);
        return;
    }
    float flX = gPoint.x - vecHero.x;
    float flY = vecHero.y - gPoint.y;  // the stick's Y points up
    float flLength = sqrtf(flX * flX + flY * flY);
    if (flLength < kWalkDeadZonePixels)
    {
        d3_mouse_stick(0, 0);
        return;
    }
    d3_mouse_stick((int)(flX / flLength * 32767), (int)(flY / flLength * 32767));
}

// The "attack" bind (PC-style controls): what the left button was pressed on.
ACDID gidTarget = ACDID_INVALID;
int gnScreenHeight = 900;
// After a click is let go, the hero keeps going, as on the PC: to the person, object or item
// clicked (then uses it), or to the spot on the ground. Until there, a new click, a menu or
// kGoMilliseconds.
enum { GO_NONE, GO_ACTOR, GO_SPOT };
int geGo = GO_NONE;
ACDID gidGo = ACDID_INVALID;
Vector3D gwpGo(0.0f, 0.0f, 0.0f);
uint64 gnGoUntil = 0;
const uint64 kGoMilliseconds = 6000;

uint64 NowMs()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

// PC-style controls: until when a skill just used aims at the pointer though the hero was on the
// way to a click (the stick is still tilted that way for an update or two). Set on the input
// thread for keys.
std::atomic<uint64> gnCastUntil{0};
const uint64 kCastMilliseconds = 200;

// The ground under the pointer, at the hero's height.
bool SpotAtPointer(const ActorCommonData & tHero, Vector3D & wp)
{
    LineSeg3D tSeg;
    ScreenPointToWorldLineSeg(gPoint, tSeg, -1);
    const Vector3D wpHero = tHero.GetPlace().wp;
    if (fabsf(tSeg.wr.wvDirection.z) < 1e-4f)
    {
        return false;
    }
    const float t = (wpHero.z - tSeg.wr.wpOrigin.z) / tSeg.wr.wvDirection.z;
    if (t < 0)
    {
        return false;
    }
    tSeg.wr.GetEndpoint(t, wp);
    return true;
}

// How far the pointer is from an actor on the screen, in pixels: from the segment between its
// feet and about its top, so a click on a tall monster's body counts. Negative when it isn't
// on the screen.
float PointerDistance(const ActorCommonData & tACD)
{
    const WorldPlace tPlace = tACD.GetPlace();
    const float flHeight = tACD.GetRadius() * 2.0f + 1.0f;
    Vector3D wpTop = tPlace.wp;
    wpTop.z += flHeight;
    Vector2D vecFeet, vecTop;
    if (!WorldPointToScreenPoint(tPlace.wp, vecFeet, -1) || !WorldPointToScreenPoint(wpTop, vecTop, -1))
    {
        return -1.0f;
    }
    const float dx = vecTop.x - vecFeet.x, dy = vecTop.y - vecFeet.y;
    const float flLen = dx * dx + dy * dy;
    float t = flLen > 0 ? ((gPoint.x - vecFeet.x) * dx + (gPoint.y - vecFeet.y) * dy) / flLen : 0.0f;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    const float ex = gPoint.x - (vecFeet.x + t * dx), ey = gPoint.y - (vecFeet.y + t * dy);
    return sqrtf(ex * ex + ey * ey);
}

bool IsEnemy(const ActorCommonData & tHero, const ActorCommonData & tACD)
{
    return tACD.IsMonster() && tACD.IsAlive() && tACD.IsTargetable() && !tACD.IsHidden() && ACDIsHostile(tHero, tACD, FALSE);
}

bool IsUsable(const ActorCommonData & tHero, const ActorCommonData & tACD)
{
    if (tACD.IsHidden() || !tACD.IsInWorld())
    {
        return false;
    }
    return tACD.IsNPC() || tACD.IsItem() || (tACD.IsGizmo() && tACD.IsOperatableGizmo(tHero.id, FALSE));
}

// The enemy, or else the person, object or item, nearest the pointer on the screen.
ACDID ActorAtPointer(const ActorCommonData & tHero)
{
    const float flReach = 40.0f * gnScreenHeight / 1080.0f;
    const WorldPlace tHerePlace = tHero.GetPlace();
    ACDID idBest = ACDID_INVALID;
    bool bBestEnemy = false;
    float flBest = flReach;
    ACDIterator tIt;
    while (ActorCommonDataIterate(tIt))
    {
        const ActorCommonData * pt = tIt.ptElement;
        if (!pt || pt->id == tHero.id || pt->GetPlace().idSWorld != tHerePlace.idSWorld ||
            WorldPlaceDistanceSquared(pt->GetPlace(), tHerePlace) > 90.0f * 90.0f)
        {
            continue;
        }
        const bool bEnemy = IsEnemy(tHero, *pt);
        if (!bEnemy && !IsUsable(tHero, *pt))
        {
            continue;
        }
        const float fl = PointerDistance(*pt);
        if (fl < 0 || fl > flReach || (bBestEnemy && !bEnemy))
        {
            continue;
        }
        if (fl < flBest || (bEnemy && !bBestEnemy))
        {
            idBest = pt->id;
            flBest = fl;
            bBestEnemy = bEnemy;
        }
    }
    return idBest;
}

// The enemy under the pointer, looked up at most once per update.
ACDID gidPointed = ACDID_INVALID;
bool gbPointedKnown = false;

ACDID PointedEnemy()
{
    if (!gbPointedKnown)
    {
        gbPointedKnown = true;
        gidPointed = ACDID_INVALID;
        Player * ptPlayer = PlayerGetFirstInGame();
        const ActorCommonData * ptHero = ptPlayer ? ACDTryToGet(ptPlayer->idPlayerACD) : NULL;
        const ACDID id = ptHero ? ActorAtPointer(*ptHero) : ACDID_INVALID;
        const ActorCommonData * ptACD = id != ACDID_INVALID ? ACDTryToGet(id) : NULL;
        if (ptACD && IsEnemy(*ptHero, *ptACD))
        {
            gidPointed = id;
        }
    }
    return gidPointed;
}

// Tilts the stick from the hero toward a point on the screen.
void TiltToward(const ActorCommonData & tHero, const Vector2D & vecTo)
{
    Vector2D vecHero;
    if (!WorldPointToScreenPoint(tHero.GetPlace().wp, vecHero, -1))
    {
        return;
    }
    const float flX = vecTo.x - vecHero.x, flY = vecHero.y - vecTo.y;
    const float flLength = sqrtf(flX * flX + flY * flY);
    if (flLength > 1.0f)
    {
        d3_mouse_stick((int)(flX / flLength * 32767), (int)(flY / flLength * 32767));
    }
}

// One update of a held "attack" button. Returns true when it walks (the stick is tilted).
bool Attack(bool bPressed, uint64_t & buttons)
{
    Player * ptPlayer = PlayerGetFirstInGame();
    ActorCommonData * ptHero = ptPlayer ? ACDTryToGet(ptPlayer->idPlayerACD) : NULL;
    if (!ptHero)
    {
        return false;
    }
    ActorCommonData * ptTarget = gidTarget != ACDID_INVALID ? ACDTryToGet(gidTarget) : NULL;
    // Held on an enemy, another one under the pointer takes its place (#588); with none there, the
    // hero keeps attacking the first.
    const ACDID idPointed = PointedEnemy();
    const bool bSwitch = ptTarget && idPointed != ACDID_INVALID && idPointed != gidTarget && IsEnemy(*ptHero, *ptTarget);
    if (bPressed || bSwitch || !ptTarget || !(IsEnemy(*ptHero, *ptTarget) || IsUsable(*ptHero, *ptTarget)))
    {
        // On the press, or once the target is gone: what is under the pointer now. While held
        // after the press, only an enemy is taken (as the PC game keeps attacking).
        gidTarget = ActorAtPointer(*ptHero);
        ptTarget = gidTarget != ACDID_INVALID ? ACDTryToGet(gidTarget) : NULL;
        if (ptTarget && !bPressed && !IsEnemy(*ptHero, *ptTarget))
        {
            ptTarget = NULL;
            gidTarget = ACDID_INVALID;
        }
        if (Trace() && ptTarget)
        {
            fprintf(stderr, "mouse: attack target %s %s\n", IsEnemy(*ptHero, *ptTarget) ? "enemy" : "usable",
                    SNOToString(ACTOR_SNO, ptTarget->GetActorSNO()).str());
        }
    }
    if (!ptTarget)
    {
        Vector3D wp;
        if (bPressed || geGo == GO_SPOT)
        {
            geGo = SpotAtPointer(*ptHero, wp) ? GO_SPOT : GO_NONE;
            gwpGo = wp;
            gnGoUntil = NowMs() + kGoMilliseconds;
        }
        Walk();
        return true;
    }
    if (!IsEnemy(*ptHero, *ptTarget))
    {
        geGo = GO_ACTOR;
        gidGo = ptTarget->id;
        gnGoUntil = NowMs() + kGoMilliseconds;
    }
    else
    {
        geGo = GO_NONE;
    }
    Vector2D vecTarget;
    if (!WorldPointToScreenPoint(ptTarget->GetPlace().wp, vecTarget, -1))
    {
        Walk();
        return true;
    }
    const int nPrimary = D3ModPcMousePad(false);
    if (IsEnemy(*ptHero, *ptTarget))
    {
        // Face it and use the primary skill; the game's targeting takes the enemy that way.
        TiltToward(*ptHero, vecTarget);
        if (nPrimary >= 0)
        {
            buttons |= 1ull << nPrimary;
        }
        return true;
    }
    // A person, object or item: walk there, then use it with A (talk, open, pick up).
    const float flNear = ptTarget->GetRadius() + ptHero->GetRadius() + 6.0f;
    if (WorldPlaceDistanceSquared(ptTarget->GetPlace(), ptHero->GetPlace()) > flNear * flNear)
    {
        TiltToward(*ptHero, vecTarget);
        return true;
    }
    d3_mouse_stick(0, 0);
    d3_pad_tap(D3_PAD_A, kTapMilliseconds);
    gidTarget = ACDID_INVALID;
    geGo = GO_NONE;
    for (bool & b : gHeld)  // used once, as a click on the PC
    {
        b = false;
    }
    return false;
}

// With no button held: one update of going where the last click was. True while it walks.
bool GoOn()
{
    if (geGo == GO_NONE)
    {
        return false;
    }
    Player * ptPlayer = PlayerGetFirstInGame();
    ActorCommonData * ptHero = ptPlayer ? ACDTryToGet(ptPlayer->idPlayerACD) : NULL;
    if (!ptHero || NowMs() > gnGoUntil)
    {
        geGo = GO_NONE;
        return false;
    }
    Vector3D wpTo = gwpGo;
    float flNear = 3.0f;
    ActorCommonData * ptTarget = geGo == GO_ACTOR ? ACDTryToGet(gidGo) : NULL;
    if (geGo == GO_ACTOR)
    {
        if (!ptTarget || !IsUsable(*ptHero, *ptTarget))
        {
            geGo = GO_NONE;
            return false;
        }
        wpTo = ptTarget->GetPlace().wp;
        flNear = ptTarget->GetRadius() + ptHero->GetRadius() + 6.0f;
    }
    const Vector3D wpHero = ptHero->GetPlace().wp;
    const float dx = wpTo.x - wpHero.x, dy = wpTo.y - wpHero.y;
    if (dx * dx + dy * dy <= flNear * flNear)
    {
        d3_mouse_stick(0, 0);
        if (geGo == GO_ACTOR)
        {
            d3_pad_tap(D3_PAD_A, kTapMilliseconds);  // talk, open, pick up
        }
        geGo = GO_NONE;
        return false;
    }
    Vector2D vecTo;
    if (!WorldPointToScreenPoint(wpTo, vecTo, -1))
    {
        geGo = GO_NONE;
        return false;
    }
    TiltToward(*ptHero, vecTo);
    return true;
}

// The ground under the pointer, worked out once per update for the game's aiming
// (D3ModMouseAimDirection), while the hero is played and the pointer is over the window: with
// PC-style controls, or with the mouse on and the keyboard or mouse used last (#588).
bool gbAim = false;
int32 gnAimController = -1;
Vector3D gwpAim(0.0f, 0.0f, 0.0f);

void UpdateAim()
{
    gbAim = false;
    if (!(D3ModPcControlsOn() || (MouseOn() && d3_input_last_keyboard())) || !gbPointerSeen || !UIReady() || !InWorld())
    {
        return;
    }
    Player * ptPlayer = PlayerGetFirstInGame();
    ActorCommonData * ptHero = ptPlayer ? ACDTryToGet(ptPlayer->idPlayerACD) : NULL;
    Vector3D wp;
    if (ptHero && SpotAtPointer(*ptHero, wp))
    {
        gwpAim = wp;
        gnAimController = ptPlayer->nControllerIndex;
        gbAim = true;
    }
}

// PC-style controls: a left click while a conversation's dialog is up goes to its next line
// (the console's B in a conversation, UIConversation::ConsoleAdvance), as on the PC, rather than
// walking. True when it did.
bool AdvanceConversation()
{
    Player * ptPlayer = PlayerGetFirstInGame();
    if (!D3ModPcControlsOn() || ptPlayer == NULL || !UIConversation::CanCancel())
    {
        return false;
    }
    if (!UIConversation::IsCancelButtonOnCooldown())
    {
        if (Trace())
        {
            fprintf(stderr, "mouse: click advances the conversation\n");
        }
        UIConversation::ConsoleAdvance(GetUIIDNone(), ptPlayer->nControllerIndex);
    }
    return true;
}

}  // namespace

// Use the same game pixel coordinates as the PC picker. UpdateAim has
// already checked the current screen, player and ground under the pointer.
bool D3ModMouseChannelPoint(int controller, IVector2D & point)
{
    if (!gbAim || controller != gnAimController || !d3_input_last_keyboard()) return false;
    point = gPoint;
    return true;
}

// For ConsoleTargeting.cpp's patch (#588): whether the player on controller nControllerIndex aims
// with the pointer now, rather than with a stick.
bool D3ModMouseAims(int nControllerIndex)
{
    return gbAim && nControllerIndex == gnAimController && d3_input_last_keyboard();
}

// And the enemy their skills go to: the one under the pointer, or else the one a held "attack"
// button is on. ACDID_INVALID for none.
ACDID D3ModMouseTarget(int nControllerIndex)
{
    if (!D3ModMouseAims(nControllerIndex))
    {
        return ACDID_INVALID;
    }
    const ACDID idPointed = PointedEnemy();
    if (idPointed != ACDID_INVALID || gidTarget == ACDID_INVALID)
    {
        return idPointed;
    }
    for (int m = 0; m < kMouseButtons; m++)
    {
        if (gHeld[m] && BindOf(m) == BIND_ATTACK)
        {
            Player * ptPlayer = PlayerGetFirstInGame();
            const ActorCommonData * ptHero = ptPlayer ? ACDTryToGet(ptPlayer->idPlayerACD) : NULL;
            const ActorCommonData * ptACD = ACDTryToGet(gidTarget);
            return ptHero && ptACD && IsEnemy(*ptHero, *ptACD) ? gidTarget : ACDID_INVALID;
        }
    }
    return ACDID_INVALID;
}

// For ControllerUtils.cpp's patch: the world direction from the hero of the
// player on controller nControllerIndex toward the ground under the pointer, so skills fired with
// the stick let go aim there and turn the hero, as on the PC. False with the mod off, the pointer
// off the world (a menu open) or on the hero.
bool D3ModMouseAimDirection(int nControllerIndex, float & flX, float & flY)
{
    if (!gbAim || nControllerIndex != gnAimController)
    {
        return false;
    }
    Player * ptPlayer = PlayerGetFirstInGame();
    const ActorCommonData * ptHero = ptPlayer ? ACDTryToGet(ptPlayer->idPlayerACD) : NULL;
    if (ptHero == NULL)
    {
        return false;
    }
    const Vector3D wpHero = ptHero->GetPlace().wp;
    const float dx = gwpAim.x - wpHero.x, dy = gwpAim.y - wpHero.y;
    const float flLength = sqrtf(dx * dx + dy * dy);
    if (flLength < 0.5f)
    {
        return false;
    }
    flX = dx / flLength;
    flY = dy / flLength;
    return true;
}

// A skill's key or button went down (src/mods/pc_controls.cpp for the keys): it ends the walk to
// the last click and aims at the pointer, as on the PC.
void D3ModMouseSkillPressed()
{
    if (geGo != GO_NONE)
    {
        gnCastUntil = NowMs() + kCastMilliseconds;
    }
}

// For the aiming patches: such a skill was just used.
bool D3ModMouseCasting()
{
    return gnCastUntil != 0 && NowMs() < gnCastUntil;
}

// For ConsoleTargeting.cpp's patch: how far the ground under the pointer is from the hero, for a
// skill aimed at the ground; negative when there is no aim (see above).
float D3ModMouseAimDistance(int nControllerIndex)
{
    float flX, flY;
    if (!D3ModMouseAimDirection(nControllerIndex, flX, flY))
    {
        return -1.0f;
    }
    const ActorCommonData * ptHero = ACDTryToGet(PlayerGetFirstInGame()->idPlayerACD);
    const Vector3D wpHero = ptHero->GetPlace().wp;
    const float dx = gwpAim.x - wpHero.x, dy = gwpAim.y - wpHero.y;
    return sqrtf(dx * dx + dy * dy);
}

// For src/mods/pc_controls.cpp: the word of what a mouse button does in a game (D3_MOUSE_*).
const char * D3ModMouseBindWord(int nButton)
{
    if (!MouseOn() || nButton < 0 || nButton >= kMouseButtons)
    {
        return "none";
    }
    return kBinds[Binds()[nButton]].szWord;
}

// For the console screens' patches (RingWrapper.cpp's): whether the left button was clicked
// on the control id in the last update. True once per click (D3ModMouseClickOver: without
// using the click up).
static bool ClickOver(const UIID & id)
{
    if (!gbClickPending || id == GetUIIDNone() || !UI_TestID(id))
    {
        return false;
    }
    UIControl & tControl = UI_GetControlFromID(id);
    return tControl.IsType(UIT_WINDOW) && tControl.IsActive() && static_cast<UIWindow &>(tControl).IsInside(gClickPoint);
}

// D3_MOUSE_TRACE lines from the screens' patches.
void D3ModMouseTrace(const char * szFormat, ...)
{
    if (!Trace())
    {
        return;
    }
    va_list args;
    va_start(args, szFormat);
    vfprintf(stderr, szFormat, args);
    va_end(args);
}

bool D3ModMouseClickOver(const UIID & id)
{
    return ClickOver(id);
}

bool D3ModMouseClickIn(const UIID & id)
{
    if (!ClickOver(id))
    {
        return false;
    }
    gbClickPending = false;
    return true;
}

// For the console inventory screen's patch (UIConsoleInventoryScreen.cpp), at the end of each of
// its updates: selects the item row a click asked for (ClickItemRow). Done there, after the
// screen's views have updated, and on its next two updates too: a list just given the focus
// selects its last item in its own update. Then A, if the click asked for it.
void D3ModMouseItemSelect()
{
    if (gidPendingItemList != GetUIIDNone() && UIReady() && UI_TestID(gidPendingItemList))
    {
        UIControl & tList = UI_GetControlFromID(gidPendingItemList);
        if (tList.IsType(UIT_CONSOLELISTBOX) && tList.IsActive())
        {
            UIConsoleListBox & tListBox = static_cast<UIConsoleListBox &>(tList);
            if (tListBox.CanAcceptControllerFocus() && tListBox.GetID() != UI_GetControllerFocus())
            {
                UI_SetControllerFocus(tListBox.GetID());
            }
            // The last time always, so the row's highlight is drawn with the list focused.
            if (Trace())
            {
                fprintf(stderr, "mouse: item select %d left, list %016llx index %d -> %d, focus %016llx\n", gnPendingItemUpdates,
                        (unsigned long long)tListBox.GetID().nIDHash, tListBox.GetSelectedIndex(), gnPendingItemRow,
                        (unsigned long long)UI_GetControllerFocus().nIDHash);
            }
            if (tListBox.GetSelectedIndex() != gnPendingItemRow || gnPendingItemUpdates == 1)
            {
                tListBox.SetSelectedIndex(-1);
                tListBox.SetSelectedIndex(gnPendingItemRow);
            }
            if (gnPendingItemUpdates == 1)
            {
                // The row's highlight is drawn when the row is refreshed while the list has the
                // focus; the screen may have refreshed it before the focus came back to the list.
                if (tListBox.GetID() == UI_GetControllerFocus() && tListBox.GetSelectedIndex() == gnPendingItemRow)
                {
                    tListBox.RefreshItem(gnPendingItemRow);
                }
                gidWatchItemList = tListBox.GetID();
                gnWatchItemUpdates = 30;
            }
            if (gbPendingItemAct && gnPendingItemUpdates == 1)
            {
                gnPressAIn = 3;  // once the list's view has taken the selection
            }
        }
    }
    if (--gnPendingItemUpdates <= 0)
    {
        gidPendingItemList = GetUIIDNone();
    }
}

namespace {

// D3_MOUSE_TRACE: who moves the focus, and whether the clicked row's highlight shows.
void TraceFocusAndHighlight()
{
    if (!Trace() || !UIReady())
    {
        return;
    }
    const UIID & idFocus = UI_GetControllerFocus();
    if (idFocus != gidLastFocus)
    {
        fprintf(stderr, "mouse: focus %016llx -> %016llx\n", (unsigned long long)gidLastFocus.nIDHash,
                (unsigned long long)idFocus.nIDHash);
        gidLastFocus = idFocus;
    }
    if (gnWatchItemUpdates > 0 && UI_TestID(gidWatchItemList))
    {
        UIControl & tList = UI_GetControlFromID(gidWatchItemList);
        if (tList.IsType(UIT_CONSOLELISTBOX))
        {
            UIConsoleListBox & tListBox = static_cast<UIConsoleListBox &>(tList);
            const int32 nIndex = tListBox.GetSelectedIndex();
            int nShown = -1;
            if (nIndex >= 0 && UI_TestID(tListBox.GetItemUIID(nIndex)))
            {
                UIID idSelected = UIIDCreateFromParent(tListBox.GetItemUIID(nIndex), ".LayoutRoot.Selected");
                nShown = UI_TestID(idSelected) ? (UI_GetWindowFromID(idSelected).IsActive() ? 1 : 0) : -2;
            }
            if (gnWatchItemUpdates % 5 == 0 || gnWatchItemUpdates == 29)
            {
                fprintf(stderr, "mouse: watch list %016llx row %d highlight %d focused %d\n",
                        (unsigned long long)gidWatchItemList.nIDHash, nIndex, nShown, idFocus == gidWatchItemList);
            }
        }
        gnWatchItemUpdates--;
    }
}

}  // namespace

void D3ModMouseUpdate()
{
    gbPointedKnown = false;
    TraceFocusAndHighlight();
    // The second of an item's two clicks, an update after the first (see above).
    if (gidClickAgain != GetUIIDNone() && UIReady() && UI_TestID(gidClickAgain))
    {
        UIControl & tAgain = UI_GetControlFromID(gidClickAgain);
        if (tAgain.IsType(UIT_BUTTON) && tAgain.IsActive())
        {
            RunClick(static_cast<UIButton &>(tAgain));
        }
    }
    gidClickAgain = GetUIIDNone();
    // A list on a screen that isn't the inventory's kind: selected from here after a while.
    if (gidPendingItemList != GetUIIDNone() && ++gnPendingItemAge > 8)
    {
        D3ModMouseItemSelect();
    }
    if (gbClickPending && gidDeferredButton != GetUIIDNone() && UIReady() && UI_TestID(gidDeferredButton))
    {
        UIControl & tControl = UI_GetControlFromID(gidDeferredButton);
        if (tControl.IsType(UIT_BUTTON) && tControl.IsActive())
        {
            // The first click on an item selects it; a second click on the same one does what
            // A does to it (equip, buy, craft), as the console's A on the selected item.
            // Twice, an update apart: the game's item takes two clicks to be selected (the first
            // only reaches its view), so one click selects it.
            RunClick(static_cast<UIButton &>(tControl));
            gidClickAgain = gidDeferredButton;
            if (gidDeferredButton == gidLastPicture)
            {
                gnPressAIn = 3;
                gidLastPicture = GetUIIDNone();
            }
            else
            {
                gidLastPicture = gidDeferredButton;
            }
        }
    }
    if (Trace() && gidDeferredButton != GetUIIDNone())
    {
        fprintf(stderr, "mouse: picture button %s\n", gbClickPending ? "clicked" : "taken by its screen");
    }
    gidDeferredButton = GetUIIDNone();
    gbClickPending = false;
    if (gnPressAIn > 0 && --gnPressAIn == 0)
    {
        if (Trace())
        {
            fprintf(stderr, "mouse: presses A, focus %016llx\n", (unsigned long long)UI_GetControllerFocus().nIDHash);
        }
        d3_pad_tap(D3_PAD_A, kTapMilliseconds);
    }
    if (!MouseOn() || d3_overlay_is_open())
    {
        d3_mouse_event discard[64];
        while (d3_mouse_take(discard, 64)) {}
        memset(gHeld, 0, sizeof gHeld);
        geGo = GO_NONE;
        d3_mouse_buttons(0);
        if (gWalking) d3_mouse_stick(0, 0);
        gWalking = false;
        gbAim = false;
        return;
    }
    int width = 0, height = 0;
    if (d3_present_size)
    {
        d3_present_size(&width, &height);
    }
    if (width <= 0 || height <= 0)
    {
        width = 1600;
        height = 900;
    }
    gnScreenHeight = height;
    bool arPressed[kMouseButtons] = {};

    d3_mouse_event events[64];
    int count;
    while ((count = d3_mouse_take(events, 64)) > 0)
    {
        for (int i = 0; i < count; i++)
        {
            const d3_mouse_event & e = events[i];
            IVector2D point((int32)floorf(e.x * width), (int32)floorf(e.y * height));
            bool moved = point.x != gPoint.x || point.y != gPoint.y;
            gPoint = point;
            gbPointedKnown = false;
            gbPointerSeen = true;
            if (e.type == D3_MOUSE_UP && e.button >= 0 && e.button < kMouseButtons)
            {
                gHeld[e.button] = false;  // even while the UI is busy, or the button stays held (#91)
            }
            if (!UIReady())
            {
                if (Trace() && e.type == D3_MOUSE_DOWN)
                {
                    fprintf(stderr, "mouse: button %d down dropped, UI not ready\n", e.button);
                }
                continue;
            }
            if (D3ModHideoutBuilderMouse && (moved || e.type != D3_MOUSE_MOVE) && D3ModHideoutBuilderMouse(e.type, e.button, e.wheel, point.x, point.y))
            {
                continue;
            }
            switch (e.type)
            {
            case D3_MOUSE_MOVE:
                if (moved && !AnyHeld())
                {
                    Hover();
                }
                break;
            case D3_MOUSE_DOWN:
                if (e.button < 0 || e.button >= kMouseButtons)
                {
                    break;
                }
                // PC-style controls: a left click in a conversation goes to its next line.
                if (e.button == D3_MOUSE_LEFT && InWorld() && AdvanceConversation())
                {
                    break;
                }
                if (e.button == D3_MOUSE_LEFT)
                {
                    gClickPoint = gPoint;
                    gbClickPending = true;
                    // Only for clicks on a screen: a click on the world has dozens of windows
                    // under it, and a line each slowed the game with the log on a slow drive.
                    if (Trace() && !InWorld())
                    {
                        TraceControlsAt(gPoint);
                    }
                }
                // The right button on a screen's item (a picture button) selects it and does what
                // A does to it at once, as the PC's right click equips or buys.
                if (e.button == D3_MOUSE_RIGHT && !InWorld() && UIReady() && ClickItemRow(true))
                {
                    // As a left click for the screen's patch, which gives the list the focus.
                    gClickPoint = gPoint;
                    gbClickPending = true;
                    break;
                }
                if (e.button == D3_MOUSE_RIGHT && !InWorld())
                {
                    UIButton * ptPicture = ButtonAt(gPoint);
                    LPCSTR szPicture = ptPicture ? ptPicture->GetText().GetText() : NULL;
                    if (ptPicture && ptPicture->GetUIAction() == -1 && (!szPicture || !szPicture[0]))
                    {
                        // The game's item takes two clicks, an update apart, to be selected (the
                        // first only reaches its view); A is pressed after, once it has moved.
                        RunClick(*ptPicture);
                        gidClickAgain = ptPicture->GetID();
                        gnPressAIn = 3;
                        gidLastPicture = GetUIIDNone();
                        if (Trace())
                        {
                            fprintf(stderr, "mouse: right click on a picture button presses A\n");
                        }
                        break;
                    }
                }
                // The left button clicks menus first; the others leave the HUD's buttons alone.
                if (e.button == D3_MOUSE_LEFT ? !ClickUI() && InWorld() : InWorld() && ButtonAt(gPoint) == NULL)
                {
                    gHeld[e.button] = BindOf(e.button) != BIND_NONE;
                    arPressed[e.button] = gHeld[e.button];
                }
                if (Trace())
                {
                    fprintf(stderr, "mouse: button %d down at %d,%d held %d does %s (player %d, screen %d, paused %d)\n", e.button,
                            gPoint.x, gPoint.y, gHeld[e.button], kBinds[Binds()[e.button]].szWord, PlayerGetFirstInGame() != NULL,
                            PlayerGetFirstInGame() != NULL && D3ModGameScreenOpen(),
                            PlayerGetFirstInGame() != NULL && GameIsPaused());
                }
                break;
            case D3_MOUSE_UP:
                break;  // handled above
            case D3_MOUSE_WHEEL:
                // The wheel scrolls the long list under the pointer, on a screen.
                if (e.wheel != 0 && !InWorld())
                {
                    int nSide = 0;
                    UIConsoleListBox * ptList = ScrollableListNear(gPoint, nSide);
                    if (InGameSettings() && (ptList == NULL || D3ModGameSettingsQuests(ptList->GetID())))
                    {
                        D3ModGameSettingsWheel(e.wheel > 0 ? -1 : 1);
                    }
                    else if (ptList)
                    {
                        ScrollList(*ptList, e.wheel > 0 ? -1 : 1);
                    }
                }
                break;
            }
        }
    }

    if (!UIReady() || !InWorld())
    {
        memset(gHeld, 0, sizeof gHeld);
        memset(arPressed, 0, sizeof arPressed);
        geGo = GO_NONE;
    }
    for (int m = 0; m < kMouseButtons; ++m)
    {
        if (arPressed[m] && BindOf(m) == BIND_SKILL6) D3ModMouseSkillPressed();
    }
    if (D3ModMouseCasting()) geGo = GO_NONE;

    // Down and up can arrive in one update. Sample the press once in that
    // case. Otherwise release on the actual up, even for a channel.
    uint64_t buttons = 0;
    bool bWalk = false, bSteered = false;
    for (int m = 0; m < kMouseButtons; m++)
    {
        if (!gHeld[m] && !arPressed[m]) continue;
        const int nPad = BindOf(m);
        if (nPad == BIND_WALK)
        {
            bWalk = true;
        }
        else if (nPad == BIND_ATTACK)
        {
            bSteered = Attack(arPressed[m], buttons) || bSteered;
        }
        else
        {
            const int pad = nPad == BIND_SKILL6 ? D3ModPcMousePad(true) : nPad;
            if (pad >= 0) buttons |= 1ull << pad;
        }
    }
    d3_mouse_buttons(buttons);
    if (!AnyHeld())
    {
        bSteered = GoOn();
    }
    if (bWalk)
    {
        Walk();
    }
    else if (gWalking && !bSteered)
    {
        d3_mouse_stick(0, 0);
    }
    gWalking = bWalk || bSteered;
    UpdateAim();
}

// For the Options page's mouse rows (src/mods/options_page.inc): what button nButton
// (D3_MOUSE_*) does, as an index in the choices, and the choices.
int D3ModMouseChoices()
{
    return kBindCount;
}

int D3ModMouseChoicePad(int nChoice)
{
    return nChoice >= 0 && nChoice < kBindCount ? kBinds[nChoice].nPad : BIND_NONE;
}

int D3ModMouseChoice(int nButton)
{
    return nButton >= 0 && nButton < kMouseButtons ? Binds()[nButton] : 1;
}

void D3ModMouseChoose(int nButton, int nChoice)
{
    if (nButton < 0 || nButton >= kMouseButtons || nChoice < 0 || nChoice >= kBindCount)
    {
        return;
    }
    int arBind[kMouseButtons];
    memcpy(arBind, Binds(), sizeof arBind);
    arBind[nButton] = nChoice;
    char szValue[160] = "";
    int n = 0;
    for (int m = 0; m < kMouseButtons; m++)
    {
        if (arBind[m] != DefaultBinds()[m])
        {
            n += snprintf(szValue + n, sizeof szValue - n, "%s%s=%s", n ? "," : "", kMouseWords[m], kBinds[arBind[m]].szWord);
        }
    }
    d3_mod_set("mouse_buttons", szValue);
    fprintf(stderr, "mouse: %s = %s\n", kMouseWords[nButton], kBinds[nChoice].szWord);
}
