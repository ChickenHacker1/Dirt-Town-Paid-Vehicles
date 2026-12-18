#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>

namespace framework::gui {

// A native combo with keyboard navigation even when the host disables it.
// Submit options in order while the dropdown is open.
class Dropdown {
public:
    Dropdown(const char* id, const char* preview, ImU32 field_focus_color = 0) {
        const float padding_y = ImGui::GetStyle().WindowPadding.y;
        constexpr int visible_rows = 12;
        const float line = ImGui::GetTextLineHeightWithSpacing();
        const float width = ImGui::CalcItemWidth();
        float height = visible_rows * line - ImGui::GetStyle().ItemSpacing.y + 2.0f * padding_y;
        const auto& viewport = *ImGui::GetWindowViewport();
        const float below = viewport.WorkPos.y + viewport.WorkSize.y - ImGui::GetStyle().DisplaySafeAreaPadding.y -
                            ImGui::GetCursorScreenPos().y - ImGui::GetFrameHeight();
        // Keep room for a useful list below the field. Near the bottom of a
        // viewport, let the native popup placement flip it above the field.
        if (below >= 3.0f * line + 2.0f * padding_y) height = std::min(height, below);
        ImGui::SetNextWindowSizeConstraints({width, 0.0f}, {width, height});

        auto& g = *ImGui::GetCurrentContext();
        auto* window = ImGui::GetCurrentWindowRead();
        const ImGuiID field = window->GetID(id);
        const bool local_keyboard = (g.IO.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard) == 0;
        const bool native_cursor = g.NavCursorVisible;
        const ImGuiID activate_down = g.NavActivateDownId;
        bool show_local_focus = false;
        bool tabbed_here = false;
        bool opened_with_key = false;
        auto& storage = *ImGui::GetStateStorage();
        const ImGuiID focus = ImHashStr("##DropdownKeyboardFocus", 0, field);
        if (local_keyboard && !window->SkipItems) {
            // The stock editor disables directional navigation but still tabs
            // through input fields. Let Tab focus this field without opening it.
            g.NextItemData.ItemFlagsSet |= ImGuiItemFlags_Inputable;
            const bool focused = g.NavWindow == window && g.NavId == field;
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || (!focused && g.NavWindow == window))
                storage.SetBool(focus, false);
            tabbed_here = focused && g.NavActivateId == field && (g.NavActivateFlags & ImGuiActivateFlags_FromTabbing);
            if (tabbed_here) {
                storage.SetBool(focus, true);
                g.NavActivateDownId = 0;
            }
            show_local_focus = focused && storage.GetBool(focus);
            if (show_local_focus) {
                g.NavCursorVisible = true;
                const ImGuiID popup = ImHashStr("##ComboPopup", 0, field);
                if (!(g.CurrentItemFlags & ImGuiItemFlags_Disabled) &&
                    !ImGui::IsPopupOpen(popup, ImGuiPopupFlags_None) &&
                    ImGui::IsRectVisible({width, ImGui::GetFrameHeight()}) && accept_key(field)) {
                    ImGui::OpenPopupEx(popup, ImGuiPopupFlags_None);
                    opened_with_key = true;
                }
            }
        }
        if (field_focus_color) ImGui::PushStyleColor(ImGuiCol_NavCursor, field_focus_color);
        open_ = ImGui::BeginCombo(id, preview);
        if (field_focus_color) ImGui::PopStyleColor();
        if (show_local_focus) g.NavCursorVisible = native_cursor;
        if (tabbed_here) g.NavActivateDownId = activate_down;
        if (open_ && !opened_with_key && local_keyboard && g.NavWindow == ImGui::GetCurrentWindowRead())
            handle_keyboard(field, storage, focus);
    }

    ~Dropdown() {
        if (open_) ImGui::EndCombo();
    }

    Dropdown(const Dropdown&) = delete;
    Dropdown& operator=(const Dropdown&) = delete;

    explicit operator bool() const { return open_; }

    bool option(int row_id, const char* label, bool selected) {
        ImGui::PushID(row_id);
        const bool chosen = option(label, selected);
        ImGui::PopID();
        return chosen;
    }

    bool option(const char* label, bool selected) {
        auto& g = *ImGui::GetCurrentContext();
        const bool native_cursor = g.NavCursorVisible;
        g.NavCursorVisible |= keyboard_cursor_;
        bool chosen = ImGui::Selectable(label, selected);
        if (keyboard_cursor_) g.NavCursorVisible = native_cursor;
        if (keyboard_select_ && ImGui::IsItemFocused() && !(g.LastItemData.ItemFlags & ImGuiItemFlags_Disabled)) {
            ImGui::CloseCurrentPopup();
            keyboard_select_ = false;
            chosen = true;
        }
        if (selected) ImGui::SetItemDefaultFocus();
        return chosen;
    }

private:
    static bool take_key(ImGuiKey key, ImGuiID owner, ImGuiInputFlags flags = ImGuiInputFlags_None) {
        if (!ImGui::IsKeyPressed(key, flags, owner)) return false;
        ImGui::SetKeyOwner(key, owner, ImGuiInputFlags_LockUntilRelease);
        return true;
    }

    static bool accept_key(ImGuiID owner) {
        return take_key(ImGuiKey_Enter, owner) || take_key(ImGuiKey_KeypadEnter, owner) ||
               take_key(ImGuiKey_Space, owner);
    }

    void handle_keyboard(ImGuiID field, ImGuiStorage& storage, ImGuiID focus) {
        if (take_key(ImGuiKey_Escape, field)) {
            ImGui::CloseCurrentPopup();
            return;
        }
        auto& g = *ImGui::GetCurrentContext();
        const auto dir = take_key(ImGuiKey_UpArrow, field, ImGuiInputFlags_Repeat) ? ImGuiDir_Up :
                         take_key(ImGuiKey_DownArrow, field, ImGuiInputFlags_Repeat) ? ImGuiDir_Down : ImGuiDir_None;
        if (dir != ImGuiDir_None && g.NavId) {
            // Submit a normal ImGui scoring request for this popup's option
            // column. ImGui moves focus and scrolls the result into view.
            auto rect = ImGui::WindowRectRelToAbs(g.NavWindow, g.NavWindow->NavRectRel[g.NavLayer]);
            rect.Min.x = rect.Max.x = rect.GetCenter().x;
            g.NavScoringRect = g.NavScoringNoClipRect = rect;
            ImGui::NavMoveRequestSubmit(dir, dir, ImGuiNavMoveFlags_None, ImGuiScrollFlags_KeepVisibleEdgeY);
            storage.SetBool(focus, true);
        }
        keyboard_cursor_ = storage.GetBool(focus);
        keyboard_select_ = accept_key(field);
    }

    bool open_ = false;
    bool keyboard_cursor_ = false;
    bool keyboard_select_ = false;
};

}  // namespace framework::gui
