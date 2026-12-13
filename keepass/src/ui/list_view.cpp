// SPDX-License-Identifier: MIT
#include "list_view.h"

#include <algorithm>

namespace ui {

ListView::ListView(lv_obj_t* parent, int height) {
    box_ = lv_obj_create(parent);
    lv_obj_remove_style_all(box_);
    lv_obj_set_size(box_, 320, height);
    lv_obj_set_flex_flow(box_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollbar_mode(box_, LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_set_style_width(box_, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(box_, color::dim(), LV_PART_SCROLLBAR);
}

void ListView::set_rows(const std::vector<Row>& rows, int selected) {
    lv_obj_clean(box_);
    rows_.clear();
    selected_ = -1;
    const Fonts& f = fonts();
    for (const Row& r : rows) {
        lv_obj_t* row = lv_obj_create(box_);
        lv_obj_remove_style_all(row);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(row, 320, kRowH);
        lv_obj_set_style_bg_color(row, color::selected(), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);

        int x = 6;
        if (!r.icon.empty()) {
            lv_obj_t* icon = make_label(row, r.label_icon ? f.small : f.icons, r.icon_color, r.icon);
            if (r.label_icon) {
                lv_label_set_long_mode(icon, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_size(icon, 54, lv_font_get_line_height(f.small));
            }
            lv_obj_align(icon, LV_ALIGN_LEFT_MID, x, 0);
            x += r.label_icon ? 58 : 20;
        }
        lv_obj_t* detail = nullptr;
        int detail_w = 0;
        if (!r.detail.empty()) {
            detail = make_label(row, f.small, color::dim(), r.detail);
            lv_obj_update_layout(detail);
            detail_w = std::min<int>(lv_obj_get_width(detail), 130);
            lv_label_set_long_mode(detail, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_size(detail, detail_w, lv_font_get_line_height(f.small));
            lv_obj_set_style_text_align(detail, LV_TEXT_ALIGN_RIGHT, 0);
            lv_obj_align(detail, LV_ALIGN_RIGHT_MID, -6, 0);
        }
        lv_obj_t* text = make_label(row, r.text_font ? r.text_font : f.body, r.text_color, r.text);
        lv_label_set_long_mode(text, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(text, 320 - x - 8 - (detail_w ? detail_w + 8 : 0),
                        lv_font_get_line_height(r.text_font ? r.text_font : f.body));
        lv_obj_align(text, LV_ALIGN_LEFT_MID, x, 0);
        rows_.push_back({row, text, detail});
    }
    if (!rows_.empty()) select(std::clamp(selected, 0, size() - 1));
}

void ListView::set_text(int index, const std::string& text, lv_color_t c) {
    if (index < 0 || index >= size()) return;
    if (std::string(lv_label_get_text(rows_[index].text)) != text) lv_label_set_text(rows_[index].text, text.c_str());
    lv_obj_set_style_text_color(rows_[index].text, c, 0);
}

void ListView::set_detail(int index, const std::string& detail, lv_color_t c) {
    if (index < 0 || index >= size() || !rows_[index].detail) return;
    lv_label_set_text(rows_[index].detail, detail.c_str());
    lv_obj_set_style_text_color(rows_[index].detail, c, 0);
}

void ListView::select(int index) {
    if (rows_.empty()) return;
    index = std::clamp(index, 0, size() - 1);
    if (selected_ >= 0 && selected_ < size()) lv_obj_set_style_bg_opa(rows_[selected_].row, LV_OPA_TRANSP, 0);
    selected_ = index;
    lv_obj_set_style_bg_opa(rows_[selected_].row, LV_OPA_COVER, 0);
    lv_obj_scroll_to_view(rows_[selected_].row, LV_ANIM_OFF);
}

void ListView::move(int delta) {
    if (rows_.empty()) return;
    int next = selected_ + delta;
    if (delta == 1 || delta == -1) next = (next + size()) % size();  // wrap with single steps
    select(next);
}

}  // namespace ui
