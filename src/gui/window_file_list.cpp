/*
 * window_file_list.cpp
 *
 *  Created on: 23. 7. 2019
 *      Author: mcbig
 *  Refactoring by DRracer 2020-04-08
 */
#include <algorithm>
#include <cstring>
#include "window_file_list.hpp"
#include "WindowMenuItems.hpp"
#include "gui.hpp"
#include "config.h"
#include "sound.hpp"
#include "i18n.h"
#include "ScreenHandler.hpp"
#include "cmath_ext.h"
#include "gui_invalidate.hpp"
#include "img_resources.hpp"
#include <config_store/store_instance.hpp>
#if _DEBUG
    #include "bsod.h"
#endif

GuiFileSort::GuiFileSort() {
    sort = static_cast<WF_Sort_t>(config_store().file_sort.get());
}

GuiFileSort &GuiFileSort::instance() {
    static GuiFileSort ret;
    return ret;
}

WF_Sort_t GuiFileSort::Get() {
    return instance().sort;
}

void GuiFileSort::Set(WF_Sort_t val) {
    if (instance().sort == val) {
        return;
    }

    config_store().file_sort.set(static_cast<uint8_t>(val));
    instance().sort = val;
}

void window_file_list_t::set_scroll_offset(int set) {
    if (scroll_offset() == set) {
        return;
    }

    // -1/+1 because ldv counts ".." as index -1
    // The ldv window is sized to match the screen, so it can reach any scroll_offset
    // within the menu's max_scroll_offset. Adopt the offset it actually set to stay
    // in sync even if the request was out of bounds (e.g. a stale restored position
    // after the directory content changed).
    const int actual = ldv.set_window_offset(set - 1) + 1;

    // This must be called AFTER ldv.set_window_offset, as it updates the texts based on the newly shifted window
    WindowMenuVirtualBase::set_scroll_offset(actual);
}

bool window_file_list_t::IsPathRoot(const char *path) const {
    return (path[0] == 0 || (strcmp(path, root) == 0));
}

void window_file_list_t::Load(WF_Sort_t sort, const char *canonical_at_cursor, const char *top_canonical) {
    // An empty saved name is "no anchor", same as nullptr. Otherwise the
    // selected file is never used to position the list.
    if (canonical_at_cursor && canonical_at_cursor[0] == '\0') {
        canonical_at_cursor = nullptr;
    }
    if (top_canonical && top_canonical[0] == '\0') {
        top_canonical = nullptr;
    }

    ldv.ChangeDirectory(
        canonical_path,
        (sort == WF_SORT_BY_NAME) ? LDV::SortPolicy::BY_NAME : LDV::SortPolicy::BY_CRMOD_DATETIME,
        top_canonical ?: canonical_at_cursor);

    // Now, ldv has adjusted its window offset and we need to synchronize scroll_offset with it properly.
    {
        // +1 because ldv counts ".." as index -1
        const int anchor_index = ldv.window_offset() + 1;

        int target_scroll_offset = std::min(anchor_index, max_scroll_offset());

        // If !top_canonical -> we're trying to just focus canonical_at_cursor.
        // In this case, it doesn't necessarily have to be on the top and we can be a bit smarter.
        // If the item is within the first visible window, we won't scroll on it, keep the scroll offset on 0
        if (!top_canonical && anchor_index < max_items_on_screen_count()) {
            target_scroll_offset = 0;
        }

        // We might have changed the target_scroll_offset, so update ldv to match it
        ldv.set_window_offset(target_scroll_offset - 1);

        // And hard set the scroll offset for the menu itself
        IWindowMenu::set_scroll_offset(target_scroll_offset);
    }

    WindowMenuVirtualSized::setup_items();

    // Focus item if appropriate
    {
        std::optional<int> target_focused_index;

        // If we've been given canonical_at_cursor, try looking it up in the ldv window
        if (canonical_at_cursor) {
            // A short name selects that entry: another file's long name can be
            // the same text. A longer name is the selected file.
            const bool short_name = strlen(canonical_at_cursor) <= filename_defs::max_short_filename_length;
            std::optional<int> display_match;
            std::optional<int> canonical_match;
            for (int i = 0, e = ldv.WindowSize(); i < e; i++) {
                const char *canonical = ldv.canonical_name_at(i).first;
                const char *display = ldv.display_name_at(i).first;
                const int index = scroll_offset() + i;
                if (short_name) {
                    if (canonical != nullptr && strcmp(canonical_at_cursor, canonical) == 0) {
                        canonical_match = index;
                        break;
                    }
                    if (!display_match && display != nullptr && strcmp(canonical_at_cursor, display) == 0) {
                        display_match = index;
                    }
                } else if (display != nullptr && strcmp(canonical_at_cursor, display) == 0) {
                    display_match = index;
                    break;
                } else if (!canonical_match && canonical != nullptr && strcmp(canonical_at_cursor, canonical) == 0) {
                    canonical_match = index;
                }
            }
            if (short_name) {
                target_focused_index = canonical_match ? canonical_match : display_match;
            } else {
                target_focused_index = display_match ? display_match : canonical_match;
            }
        }

        if (!target_focused_index && should_focus_item_on_init()) {
            // Try avoid highlighting ".." if there's any file in the dir
            target_focused_index = (item_count() > 1) ? 1 : 0;
        }

        move_focus_to_index(target_focused_index);
    }
}

const char *window_file_list_t::current_display(bool *isFile) const {
    const auto focused_slot = this->focused_slot();
    debug_assert(focused_slot);

    auto i = ldv.display_name_at(*focused_slot);
    if (isFile) {
        *isFile = (i.second == LDV::EntryType::FILE);
    }

    return i.first;
}

const char *window_file_list_t::current_canonical(bool *isFile) const {
    const char *result = nullptr;
    bool is_file = false;

    if (const auto focused_slot = this->focused_slot()) {
        auto i = ldv.canonical_name_at(*focused_slot);
        is_file = (i.second == LDV::EntryType::FILE);
        result = i.first;
    }

    if (isFile) {
        *isFile = is_file;
    }

    return result;
}

const char *window_file_list_t::top_item_canonical() {
    return ldv.canonical_name_at(0).first;
}

window_file_list_t::window_file_list_t(window_t *parent, Rect16 rc, const char *root)
    : WindowMenuVirtualSized(parent, rc, CloseScreenReturnBehavior::no)
    , root(root)
    , ldv(max_items_on_screen_count()) {

    debug_assert(max_items_on_screen_count() <= item_buffer_size);

    DisableLongHoldScreenAction();
    Enable();
    strlcpy(canonical_path, root, filename_defs::path_buffer_size);
}

void window_file_list_t::setup_item(ItemVariant &variant, int index) {
    debug_assert(index_to_slot(index));

    const auto &entry = ldv.display_name_at(*index_to_slot(index));

    if (index == 0 && IsPathRoot(canonical_path) && strcmp(entry.first, "..") == 0) {
        variant.emplace<MI_RETURN>();

    } else {
        // This is ok - file list keeps the address of the item same & valid while the item is in the window
        const auto label = string_view_utf8::MakeRAM(entry.first);
        const auto icon = (entry.second == LDV::EntryType::DIR) ? &img::folder_full_16x16 : nullptr;
        variant.emplace<WindowMenuItem>(label, icon);
    }
}
