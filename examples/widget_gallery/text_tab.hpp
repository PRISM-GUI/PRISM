// Text: a code editor, prose in many scripts (Hebrew and Arabic mixed with English, read right to
// left), a right-to-left field, and read-only text that can still be selected and copied.
#pragma once

#include <prism/prism.hpp>

namespace gallery {

inline constexpr const char* sample_code = R"(// Edit me: Tab indents, Ctrl+Z undoes, the caret beside a bracket shows its match.
struct Settings {   // a long line scrolls sideways: the code editor does not wrap, a swipe or the caret moves it along
    core::Field<ui::Slider<>> volume{{.value = 0.6}};
    core::Field<ui::Checkbox> mute{{.label = "Mute"}};
};
// The window builds itself from the struct.
)";

inline constexpr const char* sample_prose =
    "Latin: café, naïve, Ångström, ﬁligree.\n"
    "Greek: Καλημέρα κόσμε. Cyrillic: Привет, мир.\n"
    "Hebrew: \xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d \xd7\xa2\xd7\x95\xd7\x9c\xd7\x9d (shalom olam).\n"
    "Arabic: \xd9\x85\xd8\xb1\xd8\xad\xd8\xa8\xd8\xa7 \xd8\xa8\xd8\xa7\xd9\x84\xd8\xb9\xd8\xa7\xd9\x84\xd9\x85 (marhaban bil-alam).\n"
    "Mixed: the word \xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d means peace; \xd8\xb3\xd9\x84\xd8\xa7\xd9\x85 too.\n"
    "Combining marks: e\xcc\x81 is one character for the caret and Backspace.\n"
    // A Hebrew paragraph: right-aligned, and its wrapped lines keep its direction.
    "שלום עולם! זוהי פסקה בעברית שנקראת מימין לשמאל, והמילה PRISM שבתוכה נשארת משמאל לימין.";

// What a build tool prints: colors as escape codes, and a link (OSC 8) on the file and line.
inline constexpr const char* sample_log[] = {
    "\x1b[2m$ ninja\x1b[0m",
    "[1/2] Compiling \x1b[36msrc/main.cpp\x1b[0m",
    "\x1b]8;;src/main.cpp:12\x1b\\src/main.cpp:12:5\x1b]8;;\x1b\\: \x1b[1;31merror\x1b[0m: expected ';'",
    "\x1b[33mwarning\x1b[0m: 1 unused variable",
    "\x1b[32mbuild finished\x1b[0m",
};

struct TextTab {
    prism::core::Field<prism::ui::Label<>> title{{.value = "Text", .heading = true}};
    prism::core::Field<prism::ui::Label<>> code_label{{"Code: vb.code_editor(doc, \"cpp\"): colors, line numbers, matching brackets, Tab indents"}};
    prism::text::Document code{sample_code};
    prism::core::Field<prism::ui::Label<>> log_label{{"Log: vb.log_view(doc): terminal colors, clickable links, follows the end"}};
    prism::text::Document log;
    prism::core::Field<prism::ui::Label<>> clicked{{"Click the link in the log"}};
    prism::core::Field<prism::ui::Label<>> prose_label{{"Prose (Noto Sans): graphemes, line breaks, right-to-left runs"}};
    prism::core::Field<prism::ui::TextArea<>> prose{{.value = sample_prose, .rows = 9,
                                                     .font = prism::render::FontRole::Ui}};
    prism::core::Field<prism::ui::TextField<>> rtl{{.value = "\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d world",
                                                    .placeholder = "Type Hebrew or Arabic"}};
    prism::core::Field<prism::ui::TextArea<>> notice{{
        .value = "Read-only: select and copy this text, but you cannot change it.",
        .rows = 1, .read_only = true, .font = prism::render::FontRole::Ui}};

    TextTab();                                // text_tab.cpp; captures `this`: the tab never moves
    void view(prism::app::ViewBuilder& vb);
};

} // namespace gallery
