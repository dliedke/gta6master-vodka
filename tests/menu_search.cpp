// Menu search: text matching, recent searches, and the ImGui hooks that index and find widgets.
// Runs ImGui without a window or renderer.
#include "menu_search.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const char* what) {
    if (!condition) {
        std::printf("FAILED: %s\n", what);
        ++failures;
    }
}

bool has_item(const std::vector<menu_search::Item>& items, const char* label, int tab, const char* section) {
    return std::any_of(items.begin(), items.end(), [&](const menu_search::Item& item) {
        return item.label == label && item.tab == tab && item.section == section;
    });
}

bool has_label(const std::vector<menu_search::Item>& items, const char* label) {
    return std::any_of(items.begin(), items.end(),
        [&](const menu_search::Item& item) { return item.label == label; });
}

void text_matching() {
    using menu_search::normalize;
    check(normalize("  Ação   Rápida ") == "acao rapida", "accents, case and spaces are folded");
    check(normalize("GOD Mode") == "god mode", "upper case is folded");
    check(normalize("\xEF\xBC\xA1\xEF\xBC\xA2") == "ab", "full-width letters are folded");
    check(normalize("") .empty(), "empty text stays empty");

    const auto query = menu_search::terms("  mode   GOD ");
    check(query.size() == 2 && query[0] == "mode" && query[1] == "god", "query splits into words");
    check(menu_search::matches("infinite god mode", query), "words match in any order");
    check(!menu_search::matches("god", query), "every word must match");
    check(menu_search::matches("anything", menu_search::terms("   ")), "a blank query matches everything");
    check(menu_search::matches(normalize("Velocidade máxima"), menu_search::terms("MAXIMA")),
        "accents in the label do not matter");

    check(menu_search::visible_label("Clear###clear_recent") == "Clear", "### id is removed");
    check(menu_search::visible_label("  Speed##slider") == "Speed", "## id and spaces are removed");
    check(menu_search::visible_label("##hidden").empty(), "hidden labels are empty");
}

void recent_searches() {
    std::vector<std::string> recent;
    menu_search::remember(recent, "god");
    menu_search::remember(recent, "vehicle");
    menu_search::remember(recent, "  ");
    check(recent.size() == 2 && recent[0] == "vehicle", "most recent first, blanks ignored");
    menu_search::remember(recent, "GÓD");
    check(recent.size() == 2 && recent[0] == "GÓD" && recent[1] == "vehicle", "same search moves to the front");
    for (int i = 0; i < 20; ++i) menu_search::remember(recent, "q" + std::to_string(i), 8);
    check(recent.size() == 8 && recent[0] == "q19", "list keeps the limit");
}

void new_frame() {
    auto& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(800.0f, 600.0f);
    io.DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
}

void end_frame() {
    ImGui::Render();
}

// A tab with more content than fits: a section, buttons far below the fold, a child window and a
// collapsed header.
void draw_tab(int tab) {
    menu_search::set_scope(tab);
    menu_search::set_section("Main##sec");
    ImGui::SeparatorText("Main##sec");
    for (int i = 0; i < 60; ++i) {
        char label[32];
        std::snprintf(label, sizeof(label), "Button %d##b", i);
        ImGui::Button(label);
    }
    ImGui::BeginChild("Inner", ImVec2(0.0f, 80.0f), ImGuiChildFlags_Borders);
    static bool inside = false;
    ImGui::Checkbox("Inside child", &inside);
    ImGui::EndChild();
    if (ImGui::CollapsingHeader("Closed header")) {
        static bool hidden = false;
        ImGui::Checkbox("Hidden option", &hidden);
    }
    menu_search::set_scope(-1);
}

void capture() {
    new_frame();
    ImGui::SetNextWindowPos(ImVec2(-5000.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(400.0f, 200.0f));
    ImGui::Begin("##index", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_NoSavedSettings);
    menu_search::begin_capture();
    ImGui::PushID(3);
    draw_tab(3);
    ImGui::PopID();
    const auto items = menu_search::end_capture();
    ImGui::End();
    end_frame();

    check(has_item(items, "Button 0", 3, "Main"), "first widget is recorded with its section");
    check(has_item(items, "Button 59", 3, "Main"), "widgets below the fold of an off-screen window are recorded");
    check(has_item(items, "Inside child", 3, "Main"), "widgets inside child windows are recorded");
    check(has_label(items, "Closed header"), "collapsing headers are recorded");
    check(!has_label(items, "Hidden option"), "contents of a closed header stay hidden");
    check(!has_label(items, "Inner"), "child windows are not recorded as widgets");
    check(!ImGui::GetCurrentContext() || !ImGui::GetIO().WantCaptureKeyboard, "capture leaves no active widget");
}

float jump_scroll() {
    float scroll = 0.0f;
    for (int frame = 0; frame < 4; ++frame) {
        new_frame();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(400.0f, 200.0f));
        ImGui::Begin("Menu", nullptr, ImGuiWindowFlags_NoSavedSettings);
        draw_tab(5);
        scroll = ImGui::GetScrollY();
        ImGui::End();
        end_frame();
    }
    return scroll;
}

void jump() {
    check(jump_scroll() == 0.0f, "the page starts at the top");
    menu_search::request_jump(5, "Button 50##other");
    check(menu_search::pending_jump_tab() == 5, "a jump waits for its tab");
    const float scroll = jump_scroll();
    check(scroll > 100.0f, "a jump scrolls to a widget below the fold");
    check(menu_search::pending_jump_tab() == -1, "a jump ends once the widget is found");

    menu_search::request_jump(4, "Button 1");
    jump_scroll();
    check(menu_search::pending_jump_tab() == 4, "a jump ignores other tabs");
}

// Like the menu: pages live in a child of a root window that overflows a little, and the tab's
// contents only appear on the frame the jump runs, so the child's scroll limit is stale then.
void jump_in_child() {
    float root_scroll = 0.0f;
    float page_scroll = 0.0f;
    for (int frame = 0; frame < 6; ++frame) {
        const bool tab_open = frame >= 2;
        if (frame == 2) menu_search::request_jump(6, "Button 50");
        new_frame();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(400.0f, 200.0f));
        ImGui::Begin("Shell", nullptr, ImGuiWindowFlags_NoSavedSettings);
        ImGui::BeginChild("Pages", ImVec2(0.0f, 150.0f), ImGuiChildFlags_Borders);
        if (tab_open) draw_tab(6);
        page_scroll = ImGui::GetScrollY();
        ImGui::EndChild();
        ImGui::Dummy(ImVec2(10.0f, 60.0f));
        root_scroll = ImGui::GetScrollY();
        ImGui::End();
        end_frame();
    }
    check(page_scroll > 100.0f, "a jump scrolls the page child");
    check(root_scroll == 0.0f, "a jump never scrolls the root window");
}

// Another tab opens at the top from its first frame, staying on a tab keeps its scroll, and a
// search jump into another tab still reaches its widget.
void tab_change() {
    int select = -1;
    int shown = -1;
    float scroll = 0.0f;
    float set_scroll = -1.0f;
    const auto frame = [&] {
        new_frame();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(400.0f, 200.0f));
        ImGui::Begin("Tabs", nullptr, ImGuiWindowFlags_NoSavedSettings);
        ImGui::BeginChild("TabPages", ImVec2(0.0f, 150.0f), ImGuiChildFlags_Borders);
        scroll = ImGui::GetScrollY();
        if (set_scroll >= 0.0f) ImGui::SetScrollY(set_scroll);
        set_scroll = -1.0f;
        if (ImGui::BeginTabBar("Bar")) {
            for (int tab = 7; tab < 9; ++tab) {
                const auto label = "Tab " + std::to_string(tab);
                if (ImGui::BeginTabItem(label.c_str(), nullptr,
                        select == tab ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None)) {
                    shown = tab;
                    draw_tab(tab);
                    ImGui::EndTabItem();
                }
            }
            select = -1;
            menu_search::scroll_top_on_tab_change();
            ImGui::EndTabBar();
        }
        ImGui::EndChild();
        ImGui::End();
        end_frame();
    };
    for (int i = 0; i < 3; ++i) frame();
    set_scroll = 300.0f;
    for (int i = 0; i < 3; ++i) frame();
    check(shown == 7 && scroll == 300.0f, "a tab keeps its scroll while it stays open");
    select = 8;
    for (int i = 0; i < 4 && shown != 8; ++i) frame();
    check(shown == 8 && scroll == 0.0f, "another tab opens at the top from its first frame");
    menu_search::request_jump(7, "Button 50");
    select = 7;
    for (int i = 0; i < 5; ++i) frame();
    check(shown == 7 && scroll > 100.0f, "a jump into another tab still scrolls to its widget");
}

// The Vehicle tab's layout: a category list and a clipped vehicle list side by side, driven by a
// controller. The D-pad must cross between them, even when no row is level with the focused one,
// and X must open the row's menu.
void controller_lists() {
    auto& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    std::string focused;
    bool popup = false;
    bool popup_focus = false;
    int focus_category = 0;
    int vehicles = 300;
    const auto frame = [&] {
        new_frame();
        ImGui::SetKeyOwner(ImGuiKey_GamepadFaceLeft, ImHashStr("##pad_menu_button"));
        focused.clear();
        popup = popup_focus = false;
        bool enter = false;
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(600.0f, 500.0f));
        ImGui::Begin("Lists", nullptr, ImGuiWindowFlags_NoSavedSettings);
        ImGui::BeginChild("Page", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
        const auto note = [&](const std::string& name) {
            if (ImGui::IsItemFocused()) focused = name;
        };
        constexpr ImGuiChildFlags flags = ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened;
        ImGui::BeginChild("Categories", ImVec2(150.0f, 200.0f), flags);
        for (int i = 0; i < 5; ++i) {
            const auto name = "category " + std::to_string(i);
            ImGui::Selectable(name.c_str());
            if (i == focus_category) {
                menu_search::focus_last_item();
                focus_category = -1;
            } else if (menu_search::take_nav_move(ImGuiDir_Right)) {
                enter = true;
            }
            note(name);
        }
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("Vehicles", ImVec2(0.0f, 200.0f), flags);
        ImGuiListClipper clipper;
        clipper.Begin(vehicles);
        if (enter) clipper.IncludeItemByIndex(0);
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                ImGui::PushID(i);
                ImGui::InvisibleButton("##star", ImVec2(16.0f, 16.0f));
                ImGui::SameLine();
                const auto name = "vehicle " + std::to_string(i);
                ImGui::Selectable(name.c_str());
                if (enter && i == 0) menu_search::focus_last_item();
                else if (menu_search::take_nav_move(ImGuiDir_Left)) focus_category = 4;
                note(name);
                if (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false))
                    ImGui::OpenPopup("##menu");
                if (ImGui::BeginPopupContextItem("##menu")) {
                    static bool on = false;
                    popup = true;
                    ImGui::MenuItem("Remove");
                    ImGui::Checkbox("Colour", &on);
                    ImGui::SetItemDefaultFocus();
                    popup_focus = ImGui::IsItemFocused();
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        ImGui::Button("Below");
        note("below");
        ImGui::EndChild();
        ImGui::End();
        end_frame();
    };
    const auto press = [&](ImGuiKey key) {
        io.AddKeyEvent(key, true);
        frame();
        frame();
        io.AddKeyEvent(key, false);
        for (int i = 0; i < 4; ++i) frame();
    };
    for (int i = 0; i < 3; ++i) frame();
    check(focused == "category 0", "the controller starts on the first category");
    press(ImGuiKey_GamepadDpadRight);
    check(focused == "vehicle 0", "D-pad Right moves from the categories to the vehicles");
    for (int i = 0; i < 30; ++i) press(ImGuiKey_GamepadDpadDown);
    check(focused == "vehicle 30", "D-pad Down scrolls through the clipped vehicle list");
    press(ImGuiKey_GamepadFaceLeft);
    check(popup, "X opens the vehicle's menu and it stays open");
    check(popup_focus, "the menu starts on the colour option");
    press(ImGuiKey_GamepadFaceRight);
    check(!popup && focused == "vehicle 30", "B closes the menu and returns to the vehicle");
    press(ImGuiKey_GamepadDpadLeft);
    check(focused == "category 4", "D-pad Left moves back to the open category");
    press(ImGuiKey_GamepadFaceLeft);
    check(focused == "category 4", "X leaves the focus alone where it has no use");
    press(ImGuiKey_GamepadDpadRight);
    check(focused == "vehicle 0", "D-pad Right reaches a row scrolled out of view");
    press(ImGuiKey_GamepadDpadLeft);
    vehicles = 1;
    press(ImGuiKey_GamepadDpadRight);
    check(focused == "vehicle 0", "D-pad Right reaches a list shorter than the category's row");
    press(ImGuiKey_GamepadDpadLeft);
    press(ImGuiKey_GamepadDpadDown);
    check(focused == "below", "D-pad Down leaves the lists");
}

// Leaving a search from the box while it is being typed in, and from a result: the text goes, the
// tabs come back, and the controller continues on the open tab.
void leave_search() {
    auto& io = ImGui::GetIO();
    char query[32]{};
    bool clear = false;
    bool focus_box = false;
    bool focus_tab = false;
    bool box_active = false;
    bool tabs = false;
    std::string focused;
    int select = 1;
    const auto frame = [&] {
        new_frame();
        focused.clear();
        tabs = false;
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(600.0f, 500.0f));
        ImGui::Begin("Search", nullptr, ImGuiWindowFlags_NoSavedSettings);
        if (focus_box) ImGui::SetKeyboardFocusHere();
        focus_box = false;
        const bool clear_now = clear;
        clear = false;
        menu_search::search_input("##box", "hint", query, sizeof(query), clear_now,
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory,
            [](ImGuiInputTextCallbackData*) { return 0; });
        box_active = ImGui::IsItemActive();
        if (ImGui::IsItemFocused()) focused = "box";
        const bool to_cancel = query[0] && menu_search::take_pad_right();
        if (query[0]) {
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                query[0] = '\0';
                clear = focus_tab = true;
            }
            if (to_cancel) menu_search::focus_last_item();
            if (ImGui::IsItemFocused()) focused = "cancel";
        }
        ImGui::BeginChild("SearchPages", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
        if (query[0]) {
            menu_search::enter_page_at_top();
            for (const char* name : {"result 0", "result 1"}) {
                ImGui::Selectable(name);
                if (ImGui::IsItemFocused()) focused = name;
            }
        } else if (ImGui::BeginTabBar("SearchBar")) {
            tabs = true;
            for (int tab = 0; tab < 2; ++tab) {
                const auto name = "tab " + std::to_string(tab);
                const bool open = ImGui::BeginTabItem(name.c_str(), nullptr,
                    select == tab ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None);
                if (ImGui::IsItemFocused()) focused = name;
                if (open) {
                    ImGui::Button("Option");
                    if (ImGui::IsItemFocused()) focused = "option";
                    ImGui::EndTabItem();
                }
            }
            select = -1;
            if (focus_tab) menu_search::focus_selected_tab();
            focus_tab = false;
            ImGui::EndTabBar();
        }
        ImGui::EndChild();
        ImGui::End();
        end_frame();
    };
    const auto press = [&](ImGuiKey key, bool leave) {
        io.AddKeyEvent(key, true);
        clear = focus_tab = leave;
        frame();
        frame();
        io.AddKeyEvent(key, false);
        for (int i = 0; i < 4; ++i) frame();
    };
    const auto type = [&] {
        focus_box = true;
        for (int i = 0; i < 3; ++i) frame();
        io.AddInputCharactersUTF8("god");
        for (int i = 0; i < 6; ++i) frame();
    };
    for (int i = 0; i < 4; ++i) frame();
    for (const auto key : {ImGuiKey_GamepadFaceRight, ImGuiKey_Escape}) {
        type();
        check(std::string(query) == "god" && box_active && !tabs, "typing shows the results");
        press(key, true);
        check(!query[0] && !box_active && tabs, "leaving the search from its box brings the tabs back");
        check(focused == "tab 1", "the focus goes to the tab that was open");
    }
    press(ImGuiKey_GamepadDpadDown, false);
    check(focused == "option", "the D-pad continues into the tab");
    type();
    press(ImGuiKey_GamepadDpadRight, false);
    press(ImGuiKey_GamepadDpadDown, false);
    press(ImGuiKey_GamepadFaceDown, false);  // Into the page, which is a child window.
    check(focused == "result 0", "the controller enters the results on the first one");
    press(ImGuiKey_GamepadDpadDown, false);
    check(focused == "result 1", "the D-pad moves through the results");
    press(ImGuiKey_GamepadFaceRight, true);
    check(!query[0] && tabs && focused == "tab 1", "leaving the search from a result brings the tabs back");
    type();
    press(ImGuiKey_GamepadDpadRight, false);
    check(focused == "cancel" && std::string(query) == "god", "D-pad Right goes from the typed text to Cancel");
    press(ImGuiKey_GamepadDpadLeft, false);
    check(focused == "box" && !box_active, "D-pad Left goes back to the box");
    press(ImGuiKey_GamepadDpadRight, false);
    check(focused == "cancel", "D-pad Right goes from the focused box to Cancel");
    press(ImGuiKey_GamepadFaceDown, false);
    check(!query[0] && tabs && focused == "tab 1", "Cancel brings the tabs back");
}

} // namespace

int main() {
    text_matching();
    recent_searches();

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->AddFontDefault();
    menu_search::install(ImGui::GetCurrentContext());
    capture();
    jump();
    jump_in_child();
    tab_change();
    controller_lists();
    leave_search();
    ImGui::DestroyContext();

    if (failures == 0) std::printf("menu search tests passed\n");
    return failures == 0 ? 0 : 1;
}
