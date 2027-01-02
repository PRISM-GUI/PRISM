#include "text_tab.hpp"

#include <prism/text/ansi.hpp>

namespace gallery {

TextTab::TextTab() {
    prism::text::AnsiDecoder decoder;
    std::vector<prism::text::AnsiLine> lines;
    for (const char* raw : sample_log) lines.push_back(decoder.line(raw));
    log.append(std::move(lines));
    log.set_link_click([this](const prism::text::Document&, const std::string& target) {
        clicked.set({"Clicked: " + target});
    });
}

void TextTab::view(prism::app::ViewBuilder& vb) {
    vb.hstack([&] {
        vb.remember_split(split);
        vb.vstack([&] {
            vb.widget(code_label);
            vb.code_editor(code, "cpp").rows(8).tooltip("A text::Document: only the lines in sight are laid out");
            vb.widget(log_label);
            vb.log_view(log).rows(6);
            vb.widget(clicked);
        });
        vb.handle();
        vb.vstack([&] {
            vb.widget(prose_label);
            vb.widget(prose).tooltip("Click inside the Hebrew word: the caret follows the right-to-left run");
            vb.widget(rtl).tooltip("A single-line field with mixed directions");
            vb.widget(notice);
        });
    });
}

} // namespace gallery
