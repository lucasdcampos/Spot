#pragma once

#include <imgui.h>

// The shortcuts that work anywhere in the editor, which its menus show, it handles and the shortcuts window lists.
namespace Spot::Editor::Shortcuts {

inline constexpr ImGuiKeyChord NewScene = ImGuiMod_Ctrl | ImGuiKey_N;
inline constexpr ImGuiKeyChord OpenScene = ImGuiMod_Ctrl | ImGuiKey_O;
inline constexpr ImGuiKeyChord Save = ImGuiMod_Ctrl | ImGuiKey_S;
inline constexpr ImGuiKeyChord SaveAs = ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S;
inline constexpr ImGuiKeyChord SaveAll = ImGuiMod_Ctrl | ImGuiMod_Alt | ImGuiKey_S;
inline constexpr ImGuiKeyChord Close = ImGuiMod_Ctrl | ImGuiKey_W;
inline constexpr ImGuiKeyChord Preferences = ImGuiMod_Ctrl | ImGuiKey_Comma;
inline constexpr ImGuiKeyChord ShowShortcuts = ImGuiKey_F1;
inline constexpr ImGuiKeyChord Exit = ImGuiMod_Alt | ImGuiKey_F4;
inline constexpr ImGuiKeyChord Undo = ImGuiMod_Ctrl | ImGuiKey_Z;
inline constexpr ImGuiKeyChord Redo = ImGuiMod_Ctrl | ImGuiKey_Y;
inline constexpr ImGuiKeyChord RedoToo = ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z;
inline constexpr ImGuiKeyChord Cut = ImGuiMod_Ctrl | ImGuiKey_X;
inline constexpr ImGuiKeyChord Copy = ImGuiMod_Ctrl | ImGuiKey_C;
inline constexpr ImGuiKeyChord Paste = ImGuiMod_Ctrl | ImGuiKey_V;
inline constexpr ImGuiKeyChord Duplicate = ImGuiMod_Ctrl | ImGuiKey_D;
inline constexpr ImGuiKeyChord Delete = ImGuiKey_Delete;
inline constexpr ImGuiKeyChord Rename = ImGuiKey_F2;
inline constexpr ImGuiKeyChord SelectAll = ImGuiMod_Ctrl | ImGuiKey_A;
inline constexpr ImGuiKeyChord CreateEmptyEntity = ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_N;
inline constexpr ImGuiKeyChord Play = ImGuiMod_Ctrl | ImGuiKey_P;
inline constexpr ImGuiKeyChord Pause = ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_P;
inline constexpr ImGuiKeyChord Step = ImGuiMod_Ctrl | ImGuiMod_Alt | ImGuiKey_P;
inline constexpr ImGuiKeyChord LeaveGame = ImGuiMod_Shift | ImGuiKey_F1;
inline constexpr ImGuiKeyChord RunGame = ImGuiKey_F5;
inline constexpr ImGuiKeyChord StopGame = ImGuiMod_Shift | ImGuiKey_F5;
inline constexpr ImGuiKeyChord BuildCode = ImGuiMod_Ctrl | ImGuiKey_B;
inline constexpr ImGuiKeyChord SelectTool = ImGuiKey_Q;
inline constexpr ImGuiKeyChord MoveTool = ImGuiKey_W;
inline constexpr ImGuiKeyChord RotateTool = ImGuiKey_E;
inline constexpr ImGuiKeyChord ScaleTool = ImGuiKey_R;
inline constexpr ImGuiKeyChord LocalAxes = ImGuiKey_X;

} // namespace Spot::Editor::Shortcuts
