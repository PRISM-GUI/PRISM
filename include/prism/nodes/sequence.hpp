#pragma once

#include <prism/core/types.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace prism::nodes {

// The rows of a sequence diagram (Diagram::set_sequence), without a board: heads in a row, a
// lifeline under each, and the steps one under the other. Sizes are in graph units.

enum class NoteSide { over, left, right };

struct SequenceStep {
    enum class Kind { message, note, frame, section, end };   // frame, section, end: a loop or an alternative round steps
    Kind kind = Kind::message;
    std::uint32_t link = 0;          // a message's LinkId
    std::uint32_t from = 0, to = 0;  // the cards a message joins, or a note lies over
    std::string text{};              // the label, the note, or the title
    NoteSide side = NoteSide::over;
};

struct SequenceRows {
    std::vector<float> top;      // each step's distance under the heads
    std::vector<float> height;
    float total = 0.f;           // where the lifelines end
};

SequenceRows sequence_rows(const std::vector<SequenceStep>& steps);

// Where each head goes, in the order of `cards`: far enough apart for the messages between them to
// show their labels.
// simplify: a text's width is guessed from its length (nothing here measures text), so a label of
// very wide letters can come close to a lifeline. Upgrade path: hand in the board's measurer.
std::map<std::uint32_t, core::Point> sequence_heads(const std::vector<std::uint32_t>& cards,
                                                    const std::map<std::uint32_t, core::Size>& sizes,
                                                    const std::vector<SequenceStep>& steps);

// The lines of a note, split at its line ends.
std::vector<std::string> note_lines(const std::string& text);

inline constexpr float message_drop = 32.f;       // from a message's row down to its arrow: its label fits above
inline constexpr float self_drop = 12.f;          // the same for a message to its own sender, whose label is beside
inline constexpr float self_width = 32.f, self_height = 18.f;   // that message's loop
inline constexpr float note_text_size = 11.f, note_line = 15.f, note_pad = 8.f, note_gap = 10.f;
inline constexpr float frame_pad = 12.f;          // round a frame's steps, left and right

} // namespace prism::nodes
