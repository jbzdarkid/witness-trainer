#include "pch.h"
#include "Richedit.h"
#include "Version.h"
#include "shellapi.h"
#include "Shlobj.h"

#include "Trainer.h"
#include "Hotkeys.h"

#include <unordered_set>

#define HEARTBEAT           0x401
#define SAVE_POS            0x402
#define LOAD_POS            0x403
#define NOCLIP_SPEED        0x404
#define SPRINT_SPEED        0x405
#define FOV_CURRENT         0x406
#define NOCLIP_ENABLED      0x407
#define CAN_SAVE            0x408
#define DOORS_PRACTICE      0x409
#define INFINITE_CHALLENGE  0x410
#define OPEN_CONSOLE        0x411
#define ACTIVATE_GAME       0x412
#define OPEN_SAVES          0x413
#define SHOW_PANELS         0x414
#define SHOW_NEARBY         0x415
#define EXPORT              0x416
#define START_TIMER         0x417
#define SNAP_TO_PANEL       0x419
#define DISTANCE_GATING     0x420
#define EP_OVERLAY          0x421
#define CLAMP_AIM           0x422
#define OPEN_DOOR           0x423
#define NOCLIP_UP           0x424
#define NOCLIP_DOWN         0x425
#define KEY_RELEASED        0x426
#define OPEN_KEYBINDS       0x427

// Feature requests:
// - Bug report can submit via google forms? Maybe also a 'help/about' which has a button for generic feedback?
// - show solve collision
//   The trick here is going to be immediate-mode UI, coupled with determining which entities are presenting collision.
// - show player collision
// - Icon for trainer
//   https://stackoverflow.com/questions/40933304
// - Save settings to some file, and reload them on trainer start
// - CreateRemoteThread + VirtualAllocEx allows me to *run* code in another process. This seems... powerful!
// - SuspendThread as a way to pause the game when an assert fires? Then I could investigate...
// - Change the solution fade time so that you can TP to puzzle (or whatever) and see what you traced. This will be easier than GDI+ nonsense.
//   It's still hard though.

// Bad/Hard ideas:
// - Basic timer, Show time of last challenge / last 20 challenges
//   Out of scope.
// - Avoid hanging the UI during load; call Trainer::ctor on a background thread.
//   Instead, I just sped up the sigscan.
// - Show currently traced line (hard, requires changes in Memory)
//   Would also require figuring out what needs to be changed to properly reset "panel data".
//   I actually figured out how to do this, but drawing the line is a behemoth.
// - _timing asl to the trainer? Just something simple would be good enough, mostly
// - LOD hack
// - Change current save name
//   Not possible -- the name of the save is created dynamically from the save file

// Globals
HWND g_hwnd;
HINSTANCE g_hInstance;
std::shared_ptr<Trainer> g_trainer;
std::shared_ptr<Memory> g_witnessProc;
HWND g_noclipSpeed, g_currentPos, g_savedPos, g_fovCurrent, g_sprintSpeed, g_activePanel, g_panelDist, g_panelName, g_panelState, g_panelPicture, g_activateGame, g_snapToPanel, g_snapToLabel, g_canSave, g_videoData, g_flyUp, g_flyDown, g_occludingMesh;

std::vector<float> g_savedCameraPos = {0.0f, 0.0f, 0.0f};
std::vector<float> g_savedCameraAng = {0.0f, 0.0f};
int previousPanel = -1;
std::vector<float> previousPanelStart;

#define SetWindowTextA(...) static_assert(false, "Call SetStringText instead of SetWindowTextA");
#define SetWindowTextW(...) static_assert(false, "Call SetStringText instead of SetWindowTextW");
#undef SetWindowText
#define SetWindowText(...) static_assert(false, "Call SetStringText instead of SetWindowText");

void SetStringText(HWND hwnd, const std::string& text) {
    static std::unordered_map<HWND, std::string> hwndText;
    auto search = hwndText.find(hwnd);
    if (search != hwndText.end()) {
        if (search->second == text) return;
        search->second = text;
    } else {
        hwndText[hwnd] = text;
    }

#pragma push_macro("SetWindowTextA")
#undef SetWindowTextA
    SetWindowTextA(hwnd, text.c_str());
#pragma pop_macro("SetWindowTextA")
}

void SetStringText(HWND hwnd, const std::wstring& text) {
    static std::unordered_map<HWND, std::wstring> hwndText;
    auto search = hwndText.find(hwnd);
    if (search != hwndText.end()) {
        if (search->second == text) return;
        search->second = text;
    } else {
        hwndText[hwnd] = text;
    }

#pragma push_macro("SetWindowTextW")
#undef SetWindowTextW
    SetWindowTextW(hwnd, text.c_str());
#pragma pop_macro("SetWindowTextW")
}

void SetPosAndAngText(HWND hwnd, const std::vector<float>& pos, const std::vector<float>& ang) {
    assert(pos.size() == 3, "[Internal error] Attempted to set position of <> 3 elements");
    assert(ang.size() == 2, "[Internal error] Attempted to set angle of <> 2 elements");
    std::wstring text(128, '\0');
    swprintf_s(text.data(), text.size(), L"X %.3f\nY %.3f\nZ %.3f\n\u0398 %.8f\n\u03A6 %.8f", pos[0], pos[1], pos[2], ang[0], ang[1]);
    SetStringText(hwnd, text);
}

void SetFloatText(HWND hwnd, float f) {
    std::wstring text(15, '\0');
    int size = swprintf_s(text.data(), text.size() + 1, L"%.8g", f);
    text.resize(size);
    SetStringText(hwnd, text);
}

std::wstring GetWindowString(HWND hwnd) {
    SetLastError(0); // GetWindowTextLength does not clear LastError.
    int length = GetWindowTextLengthW(hwnd);
    std::wstring text(length, L'\0');
    length = GetWindowTextW(hwnd, text.data(), static_cast<int>(text.size() + 1)); // Length includes the null terminator
    text.resize(length);
    return text;
}

float GetWindowFloat(HWND hwnd) {
    return wcstof(GetWindowString(hwnd).c_str(), nullptr);
}

void SetVideoData(const Trainer::VideoData& videoData) {
#if _DEBUG
    std::string text(1024, '\0');
    sprintf_s(text.data(), text.size(), "Next sound index: %d\nMax sound index: %d\nDry sound ID: 0x%05X (index: %d)\nVideo: %s\nFrame: %05d / %05d\n",
        videoData.nextUnusedIdIdx,
        videoData.numUnusedIds,
        videoData.videoDrySoundId,
        videoData.videoDrySoundIdIdx,
        videoData.fileName.c_str(),
        videoData.currentFrame,
        videoData.totalFrames);
    SetStringText(g_videoData, text);
#endif
}

// We can do 3 different things in this function:
// activePanel != -1, previousPanel != activePanel -> Started solving a panel, show information about it
// activePanel != -1, previousPanel == activePanel -> Actively solving a panel, show information about it
// activePanel == -1, previousPanel != -1 -> Stopped solving a panel, show information about the previous panel.
void SetActivePanel(int activePanel) {
    if (activePanel != -1) previousPanel = activePanel;

    std::string typeName = "entity";

    if (g_trainer) {
        std::shared_ptr<Trainer::EntityData> entityData = g_trainer->GetEntityData(previousPanel);
        if (!entityData) {
            SetStringText(g_panelName, "");
            SetStringText(g_panelState, "");
            SetStringText(g_panelDist, "");
            CheckDlgButton(g_hwnd, SNAP_TO_PANEL, false);
            EnableWindow(g_snapToLabel, false);
            EnableWindow(g_snapToPanel, false);
        } else {
            typeName = entityData->type;
            SetStringText(g_panelName, "Name: " + entityData->name);
            SetStringText(g_panelState, entityData->state);
            if (!entityData->startPoint.empty()) {
                previousPanelStart = entityData->startPoint;
            }
            if (!previousPanelStart.empty()) {
                auto cameraPos = g_trainer->GetCameraPos();
                auto distance = sqrt(pow(previousPanelStart[0] - cameraPos[0], 2) + pow(previousPanelStart[1] - cameraPos[1], 2) + pow(previousPanelStart[2] - cameraPos[2], 2));
                SetStringText(g_panelDist, "Distance: " + std::to_string(distance));
                SetStringText(g_snapToLabel, "Lock view to " + entityData->type);
                EnableWindow(g_snapToLabel, true);
                EnableWindow(g_snapToPanel, true);
            }
        }
    }

    std::stringstream ss;
    if (activePanel != -1) {
        ss << "Active " << typeName << ":";
    } else if (previousPanel != -1) {
        ss << "Previous " << typeName << ":";
    } else {
        ss << "No active entity";
    }
    if (previousPanel != -1) {
        ss << " 0x" << std::hex << std::setfill('0') << std::setw(5) << previousPanel;
    }
    SetStringText(g_activePanel, ss.str());
}

bool ToggleOptionAndReturnNewState(int message) {
    bool enabled = IsDlgButtonChecked(g_hwnd, message);
    CheckDlgButton(g_hwnd, message, !enabled);
    return !enabled;
}

void LaunchSteamGame(int gameId) {
    // Steam does not like launching games with arguments. Just accept it.
    std::string steamUrl = "steam://rungameid/" + std::to_string(gameId);
    ShellExecuteA(g_hwnd, "open", steamUrl.c_str(), NULL, NULL, SW_SHOWDEFAULT);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_DESTROY:
        {
            std::weak_ptr<Trainer> trainer = g_trainer;

            // Signal to stop all work on background threads (and not start new work)
            g_trainer->StopHeartbeat();

            // Pump messages until (presumably) all threads are done with work
            while (trainer.use_count() > 1) {
                MSG msg;
                if (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&msg);
                    DispatchMessage(&msg);
                }
            }

            // Free the (presumed) last reference
            g_trainer = nullptr;

            // Pump messages until all threads are *actually* done with work.
            while (trainer.use_count() > 0) {
                MSG msg;
                if (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&msg);
                    DispatchMessage(&msg);
                }
            }

            // Now that the trainer's destructor has finally run, we are safe to tear down the system.
            PostQuitMessage(0);
            return 0;
        }
        case WM_ERASEBKGND:
        {
            RECT rc;
            ::GetClientRect(hwnd, &rc);
            HBRUSH brush = CreateSolidBrush(RGB(255,255,255));
            FillRect((HDC)wParam, &rc, brush);
            DeleteObject(brush);
            return TRUE;
        }
        case WM_CTLCOLORSTATIC:
            // Get rid of the gross gray background. https://stackoverflow.com/a/4495814
            SetTextColor((HDC)wParam, RGB(0, 0, 0));
            SetBkColor((HDC)wParam, RGB(255, 255, 255));
            SetBkMode((HDC)wParam, OPAQUE);
            static HBRUSH s_solidBrush = CreateSolidBrush(RGB(255, 255, 255));
            return (LRESULT)s_solidBrush;
        case HEARTBEAT:
            if (!g_trainer || !g_trainer->HeartbeatActive()) break; // We are shutting down, do not process any actions
            switch ((ProcStatus)wParam) {
            case ProcStatus::Stopped:
            case ProcStatus::NotRunning:
                // Reset the title & launch text but nothing else (trainer manages itself).
                SetStringText(g_hwnd, WINDOW_TITLE);
                SetStringText(g_activateGame, L"Launch game");
                break;
            case ProcStatus::Started:
                // Process just started, enforce our settings.
                SetStringText(g_hwnd, L"Attaching to The Witness...");
                // Safety check in case we were running on old patch (where there is no FOV control)
                if (GetWindowFloat(g_fovCurrent) == 0) {
                    SetFloatText(g_fovCurrent, g_trainer->GetFov());
                }
                [[fallthrough]];
            case ProcStatus::Reload:
                // Or, we started a new game / loaded a save, in which case some of the entity data might have been reset. Basically the same.
                SetStringText(g_hwnd, WINDOW_TITLE);
                SetActivePanel(-1);
                previousPanel = -1;
                g_trainer->SetNoclipSpeed(GetWindowFloat(g_noclipSpeed));
                g_trainer->SetSprintSpeed(GetWindowFloat(g_sprintSpeed));
                g_trainer->SetFov(GetWindowFloat(g_fovCurrent));
                g_trainer->SetNoclip(IsDlgButtonChecked(hwnd, NOCLIP_ENABLED));
                g_trainer->SetCanSave(IsDlgButtonChecked(hwnd, CAN_SAVE));
                g_trainer->SetRandomDoorsPractice(IsDlgButtonChecked(hwnd, DOORS_PRACTICE));
                g_trainer->SetInfiniteChallenge(IsDlgButtonChecked(hwnd, INFINITE_CHALLENGE));
                g_trainer->SetConsoleOpen(IsDlgButtonChecked(hwnd, OPEN_CONSOLE));
                g_trainer->SetEPOverlay(IsDlgButtonChecked(hwnd, EP_OVERLAY));
                g_trainer->SetChallengePillarsPractice(true);
                SetStringText(g_activateGame, L"Switch to game");
                break;
            case ProcStatus::AlreadyRunning:
                // Process was already running, and we just started. Load settings from the game.
                SetStringText(g_hwnd, WINDOW_TITLE);
                SetFloatText(g_noclipSpeed, g_trainer->GetNoclipSpeed());
                SetFloatText(g_sprintSpeed, g_trainer->GetSprintSpeed());
                SetFloatText(g_fovCurrent, g_trainer->GetFov());
                CheckDlgButton(hwnd, NOCLIP_ENABLED, g_trainer->GetNoclip());
                EnableWindow(g_flyUp, g_trainer->GetNoclip());
                EnableWindow(g_flyDown, g_trainer->GetNoclip());
                CheckDlgButton(hwnd, CAN_SAVE, g_trainer->CanSave());
                CheckDlgButton(hwnd, DOORS_PRACTICE, g_trainer->GetRandomDoorsPractice());
                CheckDlgButton(hwnd, INFINITE_CHALLENGE, g_trainer->GetInfiniteChallenge());
                CheckDlgButton(hwnd, OPEN_CONSOLE, g_trainer->GetConsoleOpen());
                CheckDlgButton(hwnd, EP_OVERLAY, g_trainer->GetEPOverlay());
                SetStringText(g_activateGame, L"Switch to game");
                break;
            case ProcStatus::Running:
                // Process was already running, and so were we (this recurs every heartbeat). Enforce settings and apply repeated actions.
                g_trainer->SetNoclip(IsDlgButtonChecked(hwnd, NOCLIP_ENABLED));

                // Check to see if we're holding the 'fly up' or 'fly down' buttons, then move the camera accordingly.
                if (SendMessage(g_flyUp, BM_GETSTATE, NULL, NULL) & BST_PUSHED) {
                    auto pos = g_trainer->GetCameraPos();
                    pos[2] += 0.01f * GetWindowFloat(g_noclipSpeed);
                    pos[2] = CLAMP(pos[2], -10000.0f, 10000.0f);
                    g_trainer->SetCameraPos(pos);
                } else if (SendMessage(g_flyDown, BM_GETSTATE, NULL, NULL) & BST_PUSHED) {
                    auto pos = g_trainer->GetCameraPos();
                    pos[2] -= 0.01f * GetWindowFloat(g_noclipSpeed);
                    pos[2] = CLAMP(pos[2], -10000.0f, 10000.0f);
                    g_trainer->SetCameraPos(pos);
                }

                // If we are the foreground window, set FOV. Otherwise, read FOV.
                if (g_hwnd == GetForegroundWindow()) {
                    g_trainer->SetFov(GetWindowFloat(g_fovCurrent));
                } else {
                    SetFloatText(g_fovCurrent, g_trainer->GetFov());
                }

                // Continuously update the 'snap target' if one is selected
                if (IsDlgButtonChecked(hwnd, SNAP_TO_PANEL) && previousPanel != -1) {
                    g_trainer->SnapToPoint(previousPanelStart);
                }

                // Settings which are always sourced from the game, since they are not editable in the trainer.
                // For performance reasons (redrawing text is expensive), these display fields update 10x slower.
                static int64_t update = 0;
                if (++update % 10 == 0) {
                    SetPosAndAngText(g_currentPos, g_trainer->GetCameraPos(), g_trainer->GetCameraAng());
                    SetActivePanel(g_trainer->GetActivePanel());
    #if _DEBUG
                    SetVideoData(g_trainer->GetVideoData());
    #endif
                    SetStringText(g_occludingMesh, g_trainer->GetOccludingMesh());
                }
                break;
            }
            return 0;
        case WM_COMMAND:
            break; // LOWORD(wParam) contains the actual command, handled below
        default:
            return DefWindowProc(hwnd, message, wParam, lParam);
    }

    // All commands should execute on a background thread, to avoid hanging the UI.
    std::thread t([trainer = g_trainer, wParam] {
#pragma warning (disable: 4101)
        void* g_trainer; // This thread must hold a local reference to g_trainer, to avoid it being freed while the thread is running.
        SetCurrentThreadName(L"Command Helper");
        if (!trainer || !trainer->HeartbeatActive()) return; // We are shutting down, do not process any actions

        if (HIWORD(wParam) == 0x400) return; // Message was not triggered by the user.
        WORD command = LOWORD(wParam);
        if (command == INFINITE_CHALLENGE)      trainer->SetInfiniteChallenge(ToggleOptionAndReturnNewState(INFINITE_CHALLENGE));
        else if (command == DOORS_PRACTICE)     trainer->SetRandomDoorsPractice(ToggleOptionAndReturnNewState(DOORS_PRACTICE));
        else if (command == OPEN_CONSOLE)       trainer->SetConsoleOpen(ToggleOptionAndReturnNewState(OPEN_CONSOLE));
        else if (command == EP_OVERLAY)         trainer->SetEPOverlay(ToggleOptionAndReturnNewState(EP_OVERLAY));
        else if (command == CLAMP_AIM)          trainer->ClampAimingPhi(ToggleOptionAndReturnNewState(CLAMP_AIM));
        else if (command == NOCLIP_ENABLED) {
            // Fix up the player position when exiting noclip
            if (IsDlgButtonChecked(g_hwnd, NOCLIP_ENABLED)) {
                // The player position is from the feet, not the eyes, so we have to adjust slightly.
                auto playerPos = trainer->GetCameraPos();
                playerPos[2] -= 1.69f;
                trainer->SetPlayerPos(playerPos);
            }
            trainer->SetNoclip(ToggleOptionAndReturnNewState(NOCLIP_ENABLED));
            EnableWindow(g_flyUp, IsDlgButtonChecked(g_hwnd, NOCLIP_ENABLED));
            EnableWindow(g_flyDown, IsDlgButtonChecked(g_hwnd, NOCLIP_ENABLED));
        } else if (command == CAN_SAVE) {
            if (IsDlgButtonChecked(g_hwnd, CAN_SAVE)) {
                // If the game is running, request one last save before disabling saving
                if (trainer) {
                    EnableWindow(g_canSave, false); // This can take a little while, prevent accidental re-clicks by disabling the checkbox.
                    bool saved = trainer->SaveCampaign();
                    EnableWindow(g_canSave, true);
                    if (!saved) return; // If we failed to save after the timeout, don't toggle the checkbox.
                }
            }
            trainer->SetCanSave(ToggleOptionAndReturnNewState(CAN_SAVE));
        } else if (command == ACTIVATE_GAME) {
            if (GetWindowString(g_activateGame) == L"Launch game") LaunchSteamGame(210970);
            else g_witnessProc->BringToFront();
        } else if (command == OPEN_SAVES) {
            PWSTR outPath;
            SHGetKnownFolderPath(FOLDERID_RoamingAppData, SHGFP_TYPE_CURRENT, NULL, &outPath);
            std::wstring savesFolder = outPath;
            CoTaskMemFree(outPath);
            savesFolder += L"\\The Witness";
            ShellExecute(NULL, L"open", savesFolder.c_str(), NULL, NULL, SW_SHOWDEFAULT);
        } else if (command == OPEN_KEYBINDS) {
            std::wstring hotkeyFile = Hotkeys::Get()->GetHotkeyFilePath();
            ShellExecute(NULL, L"open", hotkeyFile.c_str(), NULL, NULL, SW_SHOWDEFAULT);
        } else if (command == SNAP_TO_PANEL) {
            if (HIWORD(wParam) == STN_CLICKED && IsWindowEnabled(g_snapToPanel)) {
                bool enabled = IsDlgButtonChecked(g_hwnd, SNAP_TO_PANEL);
                CheckDlgButton(g_hwnd, SNAP_TO_PANEL, !enabled);
            }
        } else if (command == NOCLIP_UP) {
            PostMessage(g_flyUp, BM_SETSTATE, true, NULL);
        } else if (command == NOCLIP_DOWN) {
            PostMessage(g_flyDown, BM_SETSTATE, true, NULL);
        } else if (command == KEY_RELEASED) {
            PostMessage(g_flyUp, BM_SETSTATE, false, NULL);
            PostMessage(g_flyDown, BM_SETSTATE, false, NULL);
        }

        if (command == NOCLIP_SPEED)         trainer->SetNoclipSpeed(GetWindowFloat(g_noclipSpeed));
        else if (command == FOV_CURRENT)     {} // Because we constantly update FOV, we should not respond to this command here.
        else if (command == SPRINT_SPEED)    trainer->SetSprintSpeed(GetWindowFloat(g_sprintSpeed));
        else if (command == SHOW_PANELS)     trainer->ShowMissingPanels();
        else if (command == SHOW_NEARBY)     trainer->ShowNearbyEntities();
        else if (command == EXPORT)          trainer->ExportEntities();
        else if (command == DISTANCE_GATING) trainer->DisableDistanceGating();
        else if (command == OPEN_DOOR)       trainer->OpenNearbyDoors();
        else if (command == SAVE_POS) {
            g_savedCameraPos = trainer->GetCameraPos();
            g_savedCameraAng = trainer->GetCameraAng();
            SetPosAndAngText(g_savedPos, g_savedCameraPos, g_savedCameraAng);
        } else if (command == LOAD_POS) {
            if (g_savedCameraPos[0] != 0 || g_savedCameraPos[1] != 0 || g_savedCameraPos[2] != 0) { // Prevent TP to origin (i.e. if the user hasn't set a position yet)
                trainer->SetCameraPos(g_savedCameraPos);
                trainer->SetCameraAng(g_savedCameraAng);

                // The player position is from the feet, not the eyes, so we have to adjust slightly.
                auto playerPos = g_savedCameraPos;
                playerPos[2] -= 1.69f;
                trainer->SetPlayerPos(playerPos);
                SetPosAndAngText(g_currentPos, g_savedCameraPos, g_savedCameraAng);
            }
        }
    });
    t.detach();

    return DefWindowProc(hwnd, message, wParam, lParam);
}

LRESULT CALLBACK KeyboardAndMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION) {
        // Only steal hotkeys when we (or the game) are the active window.
        auto foreground = GetForegroundWindow();
        if (g_hwnd == foreground || g_witnessProc->IsForeground()) {
            int64_t found = Hotkeys::Get()->CheckMatchingHotkey(wParam, lParam);
            if (found) {
                PostMessage(g_hwnd, WM_COMMAND, found, NULL);

                // If this command is a keydown, do not send it to the game in case it overlaps with the user's keybinds.
                if (found != KEY_RELEASED) return -1;
            }
        }
    }
    return CallNextHookEx(NULL, nCode, wParam, lParam);
}

HWND CreateTooltip(HWND target, LPCWSTR hoverText) {
    HWND tooltip = CreateWindow(TOOLTIPS_CLASS, NULL,
        WS_POPUP | TTS_ALWAYSTIP,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        target, NULL, g_hInstance, NULL);

    // Note that this requires Common Controls 6.0.0.0 to work -- see manifest settings.
    TOOLINFO toolInfo;
    toolInfo.cbSize = sizeof(toolInfo);
    toolInfo.hwnd = g_hwnd;
    toolInfo.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    toolInfo.uId = (UINT_PTR)target;
    toolInfo.lpszText = const_cast<wchar_t*>(hoverText);
    SendMessage(tooltip, TTM_ADDTOOL, 0, (LPARAM)&toolInfo);
    return tooltip;
}

HWND CreateLabel(int x, int y, int width, int height, LPCWSTR text = L"", __int64 message = 0) {
    return CreateWindow(L"STATIC", text,
        WS_TABSTOP | WS_VISIBLE | WS_CHILD | SS_LEFT | SS_NOTIFY,
        x, y, width, height,
        g_hwnd, (HMENU)message, g_hInstance, NULL);
}

HWND CreateLabel(int x, int y, int width, LPCWSTR text, __int64 message = 0) {
    return CreateLabel(x, y, width, 16, text, message);
}

HWND CreateButton(int x, int& y, int width, LPCWSTR text, __int64 message, LPCSTR hotkeyName) {
    HWND button = CreateWindow(L"BUTTON", text,
        WS_TABSTOP | WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
        x, y, width, 26,
        g_hwnd, (HMENU)message, g_hInstance, NULL);
    y += 30;

    Hotkeys::Get()->RegisterHotkey(hotkeyName, message);
    std::wstring hoverText = Hotkeys::Get()->GetHoverText(hotkeyName);
    CreateTooltip(button, hoverText.c_str());

    return button;
}

HWND CreateCheckbox(int x, int& y, __int64 message, const std::wstring& hoverText) {
    HWND checkbox = CreateWindow(L"BUTTON", NULL,
        WS_VISIBLE | WS_CHILD | BS_CHECKBOX,
        x, y + 2, 12, 12,
        g_hwnd, (HMENU)message, g_hInstance, NULL);
    y += 20;
    CreateTooltip(checkbox, hoverText.c_str());
    return checkbox;
}

// The same arguments as Button.
std::pair<HWND, HWND> CreateLabelAndCheckbox(int x, int& y, int width, LPCWSTR text, __int64 message, LPCSTR hotkeyName) {
    // We need a distinct message (HMENU) for the label so that when we call CheckDlgButton it targets the checkbox, not the label.
    // However, we only use the low word (bottom 2 bytes) for logic, so we can safely modify the high word to make it distinct.
    auto label = CreateLabel(x + 20, y, width, text, message + 0x10000);

    Hotkeys::Get()->RegisterHotkey(hotkeyName, message);
    std::wstring hoverText = Hotkeys::Get()->GetHoverText(hotkeyName);
    CreateTooltip(label, hoverText.c_str());

    auto checkbox = CreateCheckbox(x, y, message, hoverText);
    return {label, checkbox};
}

HWND CreateText(int x, int& y, int width, LPCWSTR defaultText = L"", __int64 message = NULL) {
    HWND text = CreateWindow(MSFTEDIT_CLASS, defaultText,
        WS_TABSTOP | WS_VISIBLE | WS_CHILD | WS_BORDER,
        x, y, width, 26,
        g_hwnd, (HMENU)message, g_hInstance, NULL);
    y += 30;
    return text;
}

HWND CreateDropdown(int& x, int y, int width, const std::vector<std::wstring>& options, __int64 message) {
    HWND hwnd = CreateWindow(WC_COMBOBOX, L"",
        CBS_DROPDOWNLIST | CBS_HASSTRINGS | WS_CHILD | WS_OVERLAPPED | WS_VISIBLE | WS_VSCROLL,
        x, y, width - 5, 100,
        g_hwnd, (HMENU)message, g_hInstance, NULL);

    for (const auto& option : options) {
        SendMessage(hwnd, CB_ADDSTRING, NULL, (LPARAM)option.data());
    }
    SendMessage(hwnd, CB_SETCURSEL, (WPARAM)0, NULL);

    x += width;
    return hwnd;
}

void CreateComponents() {
    // Column 1
    int x = 10;
    int y = 10;

    CreateLabelAndCheckbox(x, y, 100, L"Noclip Enabled", NOCLIP_ENABLED, "noclip_enabled");

    g_flyUp = CreateButton(x, y, 70, L"Fly up", NOCLIP_UP, "fly_up");
    EnableWindow(g_flyUp, false);
    y -= 30;
    g_flyDown = CreateButton(x + 80, y, 70, L"Fly down", NOCLIP_DOWN, "fly_down");
    EnableWindow(g_flyDown, false);

    CreateLabel(x, y + 4, 100, L"Noclip Speed");
    g_noclipSpeed = CreateText(100, y, 130, L"10", NOCLIP_SPEED);

    CreateLabel(x, y + 4, 100, L"Sprint Speed");
    g_sprintSpeed = CreateText(100, y, 130, L"2", SPRINT_SPEED);

    CreateLabel(x, y + 4, 100, L"Field of View");
    g_fovCurrent = CreateText(100, y, 130, L"50.534012", FOV_CURRENT);

    auto [_, canSave] = CreateLabelAndCheckbox(x, y, 185, L"Can save the game", CAN_SAVE, "can_save_game");
    g_canSave = canSave;
    CheckDlgButton(g_hwnd, CAN_SAVE, true);

    CreateLabelAndCheckbox(x, y, 185, L"Random Doors Practice", DOORS_PRACTICE, "doors_practice");

    CreateLabelAndCheckbox(x, y, 185, L"Disable Challenge time limit", INFINITE_CHALLENGE, "challenge_timer");

    CreateLabelAndCheckbox(x, y, 185, L"Open the Console", OPEN_CONSOLE, "open_console");

    CreateLabelAndCheckbox(x, y, 185, L"Show Entity Solvability", EP_OVERLAY, "ep_overlay");

    CreateLabelAndCheckbox(x, y, 185, L"Enable vertical aim limit", CLAMP_AIM, "clamp_aim");
    CheckDlgButton(g_hwnd, CLAMP_AIM, true);

    CreateButton(x, y, 110, L"Save Position", SAVE_POS, "save_position");
    y -= 30;
    CreateButton(x + 120, y, 110, L"Load Position", LOAD_POS, "load_position");
    g_currentPos = CreateLabel(x + 5,   y, 110, 80);
    g_savedPos   = CreateLabel(x + 125, y, 110, 80);
    SetPosAndAngText(g_currentPos, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f });
    SetPosAndAngText(g_savedPos,   { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f });
    y += 90;

    CreateLabel(x, y, 200, L"Occluding entity mesh:");
    y += 16;
    g_occludingMesh = CreateLabel(x, y, 500, L"");
    y += 30;

#if _DEBUG
    g_videoData = CreateLabel(x, y, 250, 100);
#endif

    // Column 2
    x = 270;
    y = 10;

    g_activateGame = CreateButton(x, y, 200, L"Launch game", ACTIVATE_GAME, "launch_game");
    CreateButton(x, y, 200, L"Open save folder", OPEN_SAVES, "open_save_folder");
    CreateButton(x, y, 200, L"Open keybinds file", OPEN_KEYBINDS, "open_keybinds");

    g_activePanel = CreateLabel(x, y, 200, L"No active entity");
    y += 20;

    g_panelDist = CreateLabel(x, y, 200, L"");
    y += 20;

    g_panelName = CreateLabel(x, y, 200, L"");
    y += 20;

    g_panelState = CreateLabel(x, y, 200, L"");
    y += 20;

    std::tie(g_snapToLabel, g_snapToPanel) = CreateLabelAndCheckbox(x, y, 200, L"Lock view to entity", SNAP_TO_PANEL, "snap_to_panel");
    EnableWindow(g_snapToLabel, false);
    EnableWindow(g_snapToPanel, false);

    CreateButton(x, y, 200, L"Show unsolved panels", SHOW_PANELS, "show_unsolved");

    CreateButton(x, y, 200, L"Disable distance gating", DISTANCE_GATING, "distance_gating");

    CreateButton(x, y, 200, L"Open nearby doors", OPEN_DOOR, "open_doors");

    // Required to 'unselect' any hold-based keybinds
    Hotkeys::Get()->RegisterHotkey("key_released", KEY_RELEASED);

#ifdef _DEBUG
    CreateButton(x, y, 200, L"Show nearby entities", SHOW_NEARBY, "show_nearby");
    CreateButton(x, y, 200, L"Export all entities", EXPORT, "export_entities");
#endif
}

int APIENTRY wWinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE hPrevInstance, _In_ LPWSTR lpCmdLine, _In_ int nCmdShow) {
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) return hr;
    LoadLibrary(L"Msftedit.dll");

    // Callstack reconstruction is now operated via cli (and then reads from clipboard).
    // This is a bit more portable than pasting into a textbox, since not all trainers have a suitable textbox.
    if (wcsncmp(L"-callstack", lpCmdLine, 11) == 0) {
        if (IsClipboardFormatAvailable(CF_UNICODETEXT) && OpenClipboard(g_hwnd)) {
            HGLOBAL hglb = GetClipboardData(CF_UNICODETEXT);
            WCHAR *data = (WCHAR*)GlobalLock(hglb);
            std::wstring clipboardContents(data, data + GlobalSize(hglb));
            RegenerateCallstack(clipboardContents);
            GlobalUnlock(hglb);
            CloseClipboard();
        }
    }

    WNDCLASS wndClass = {
        CS_HREDRAW | CS_VREDRAW,
        WndProc,
        0,
        0,
        hInstance,
        NULL,
        NULL,
        NULL,
        WINDOW_CLASS,
        WINDOW_CLASS,
    };
    RegisterClass(&wndClass);

#ifndef _DEBUG
    int height = 500;
#else // Debug mode has some extra *stuff* at the bottom for the sounds. Make the box bigger to handle it.
    int height = 600;
#endif

    RECT rect;
    GetClientRect(GetDesktopWindow(), &rect);
    g_hwnd = CreateWindow(WINDOW_CLASS, WINDOW_TITLE,
        WS_SYSMENU | WS_MINIMIZEBOX,
        rect.right - 550, 200, 500, height,
        nullptr, nullptr, hInstance, nullptr);
    ShowWindow(g_hwnd, nCmdShow);
    UpdateWindow(g_hwnd);
    g_hInstance = hInstance;

    CreateComponents();
    Hotkeys::Get()->SanityCheckHotkeys();

    g_witnessProc = std::make_shared<Memory>(L"witness64_d3d11.exe", L"witness64_d3d11.exe", L"The Witness");
    g_trainer = std::make_shared<Trainer>(g_witnessProc);
    g_trainer->StartHeartbeat(g_hwnd, HEARTBEAT);

    HHOOK hooks[2] = {};
    // Don't hook when a debugger is attached. While debugging, we are paused (and thus cannot run the hook). So, we will timeout on every hook call!
    if (!IsDebuggerPresent()) {
        hooks[0] = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardAndMouseProc, hInstance, NULL);
        hooks[1] = SetWindowsHookExW(WH_MOUSE_LL, KeyboardAndMouseProc, hInstance, NULL);
    }

    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    for (const auto& hook : hooks) {
        if (hook) UnhookWindowsHookEx(hook);
    }

    CoUninitialize();
    return (int)msg.wParam;
}
