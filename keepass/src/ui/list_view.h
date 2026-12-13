// SPDX-License-Identifier: MIT
// Keyboard-driven list: one highlighted row, scrolls to keep it visible.
#pragma once

#include "theme.h"

#include <string>
#include <vector>

namespace ui {

struct Row {
    std::string icon;    // LV_SYMBOL_* or a short label (e.g. "User")
    std::string text;
    std::string detail;  // right-aligned, dimmed
    lv_color_t icon_color = color::accent();
    lv_color_t text_color = color::text();
    const lv_font_t* text_font = nullptr;  // default: body font
    bool label_icon = false;  // icon is a text label (fixed 56 px column) rather than a symbol
};

class ListView {
public:
    ListView(lv_obj_t* parent, int height);
    void set_rows(const std::vector<Row>& rows, int selected = 0);
    void set_text(int index, const std::string& text, lv_color_t color);
    void set_detail(int index, const std::string& detail, lv_color_t color);
    void select(int index);
    void move(int delta);
    int selected() const { return selected_; }
    int size() const { return static_cast<int>(rows_.size()); }
    lv_obj_t* obj() const { return box_; }

private:
    struct RowObjs {
        lv_obj_t* row;
        lv_obj_t* text;
        lv_obj_t* detail;
    };
    lv_obj_t* box_;
    std::vector<RowObjs> rows_;
    int selected_ = -1;
};

}  // namespace ui
