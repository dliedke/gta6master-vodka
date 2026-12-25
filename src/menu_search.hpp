#pragma once

#include <imgui.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

struct ImGuiContext;

// Global menu search. The menu draws every tab once into an invisible window while a capture is
// running; the ImGui item hooks (IMGUI_ENABLE_TEST_ENGINE) record each labelled widget, so new
// widgets become searchable without a hand-kept list. The same hooks scroll to and flash the
// widget a result points at.
namespace menu_search {

// Lower case, accents and Arabic vowel marks removed, white space collapsed. UTF-8 in and out.
[[nodiscard]] std::string normalize(std::string_view text);
// The normalized words of a query.
[[nodiscard]] std::vector<std::string> terms(std::string_view query);
// True when every term occurs in `normalized`, in any order. No terms match everything.
[[nodiscard]] bool matches(std::string_view normalized, const std::vector<std::string>& terms);
// The visible part of an ImGui label, without the "##id" suffix and outer spaces.
[[nodiscard]] std::string_view visible_label(std::string_view label);
// Moves `query` to the front of `recent` (most recent first), drops entries that normalize to
// the same text and keeps at most `limit`. Blank queries are ignored.
void remember(std::vector<std::string>& recent, std::string_view query, std::size_t limit = 8);

// Turns the item hooks on for this context.
void install(ImGuiContext* context);

struct Item {
    int tab{};
    std::string label;   // As drawn.
    std::string section; // Section header above the widget, or empty.
};

// Call inside an ImGui window. Until end_capture(), every labelled widget drawn while a scope is
// set is recorded, including widgets outside the visible area. Collapsed headers stay closed.
// ImGui skips the contents of a window drawn with a style alpha of 0, so hide it off screen.
void begin_capture();
// The recorded widgets in drawing order. A label seen twice keeps its first tab.
[[nodiscard]] std::vector<Item> end_capture();
// The tab whose contents are being drawn, or -1 outside tab contents.
void set_scope(int tab);
// The section header drawn above the following widgets.
void set_section(std::string_view label);

// The next time `tab` draws a widget with this label (within a second), its window scrolls to
// it and the widget flashes.
void request_jump(int tab, std::string_view label);
// The tab of a jump still looking for its widget, or -1.
[[nodiscard]] int pending_jump_tab();

// True when the item with the keyboard or controller focus (drawn this frame or the last) is a
// slider, drag or text field. The same hook lets D-pad Left and Right adjust a focused slider
// without pressing A first.
[[nodiscard]] bool focused_item_inputable();

// Lists side by side: ImGui only moves sideways to a row at about the same height, so a short list
// could not be reached from a low row of the other one.
// True when the last item is focused and the controller (or an arrow key) moves away from it in
// this direction; ImGui's own move is cancelled, and the caller chooses where the focus goes.
[[nodiscard]] bool take_nav_move(ImGuiDir direction);
// Puts the controller's focus on the last item and scrolls to it.
void focus_last_item();

// The search box: ImGui::InputTextWithHint that can also be emptied from outside. `clear` drops the
// text and the focus; ImGui alone would put back what was typed since the box got the focus.
bool search_input(const char* label, const char* hint, char* query, std::size_t size, bool clear,
    ImGuiInputTextFlags flags = 0, ImGuiInputTextCallback callback = nullptr, void* user_data = nullptr);

// Call after a text field: true when it is being typed in and D-pad Right was pressed. ImGui keeps the
// D-pad inside such a field; this ends the typing, and the caller chooses where the focus goes.
[[nodiscard]] bool take_pad_right();

// Call in the page's child window while it shows the search: the controller enters it on the first
// row. ImGui would go back to the item it left there, a tab or an older result that is gone.
void enter_page_at_top();

// Call before EndTabBar: puts the controller's focus on the selected tab, so the D-pad continues
// from there when the tabs come back after a search.
void focus_selected_tab();

// Call before EndTabBar: when another tab was chosen this frame, the window around the tab bar
// opens it at the top. A pending jump still scrolls to its widget afterwards.
void scroll_top_on_tab_change();

} // namespace menu_search
