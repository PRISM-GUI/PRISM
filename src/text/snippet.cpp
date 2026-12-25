#include <prism/text/snippet.hpp>

#include <algorithm>
#include <charconv>
#include <map>
#include <optional>

namespace prism::text {

namespace {

constexpr int deepest = 32;   // placeholders in placeholders: further in they are text

struct Node {
    std::optional<int> number{};   // a stop; without: text, or what is in a variable's default
    std::string text{};
    std::vector<Node> inside{};
    bool has_default = false;
};

bool starts_name(char c) { return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool is_digit(char c) { return c >= '0' && c <= '9'; }

// Nothing is read twice: what is not closed ends with the source.
class Reader {
public:
    explicit Reader(std::string_view source) : s_(source) {}

    std::vector<Node> nodes(int depth) {
        std::vector<Node> out;
        while (i_ < s_.size() && !(depth > 0 && s_[i_] == '}')) {
            if (auto special = s_[i_] == '$' ? after_dollar(depth) : std::nullopt) out.push_back(std::move(*special));
            else add_text(out, character("$}\\"));
        }
        return out;
    }

private:
    std::string_view s_;
    std::size_t i_ = 0;

    bool take(char c) {
        const bool there = i_ < s_.size() && s_[i_] == c;
        i_ += there;
        return there;
    }

    char character(std::string_view escaped) {
        if (s_[i_] == '\\' && i_ + 1 < s_.size() && escaped.contains(s_[i_ + 1])) ++i_;
        return s_[i_++];
    }

    static void add_text(std::vector<Node>& out, char c) {
        if (out.empty() || out.back().number || !out.back().inside.empty()) out.emplace_back();
        out.back().text += c;
    }

    std::optional<Node> after_dollar(int depth) {
        const std::size_t start = i_++;
        const bool braces = take('{');
        auto node = name();
        if (node && (!braces || rest(*node, depth))) return node;
        i_ = start;
        return std::nullopt;
    }

    std::optional<Node> name() {
        const std::size_t from = i_;
        if (i_ < s_.size() && is_digit(s_[i_])) {
            while (i_ < s_.size() && is_digit(s_[i_])) ++i_;
            int number = 0;
            const bool fits = std::from_chars(s_.data() + from, s_.data() + i_, number).ec == std::errc{};
            return fits ? std::optional{Node{.number = number}} : std::nullopt;
        }
        while (i_ < s_.size() && (starts_name(s_[i_]) || (i_ > from && is_digit(s_[i_])))) ++i_;
        return i_ > from ? std::optional{Node{}} : std::nullopt;
    }

    bool rest(Node& node, int depth) {
        if (take('}')) return true;
        if (depth < deepest && take(':')) {
            node.inside = nodes(depth + 1);
            node.has_default = true;
            take('}');
            return true;
        }
        if (node.number && take('|')) {
            node.inside = {Node{.text = first_choice()}};
            node.has_default = true;
            return true;
        }
        if (take('/')) {
            skip_transform();
            return true;
        }
        return false;
    }

    std::string first_choice() {
        std::string first;
        bool in_first = true;
        while (i_ < s_.size() && s_[i_] != '|') {
            in_first = in_first && s_[i_] != ',';
            const char c = character("$}\\,|");
            if (in_first) first += c;
        }
        take('|');
        take('}');
        return first;
    }

    void skip_transform() {
        for (int open = 1; i_ < s_.size() && open > 0; ++i_) {
            if (s_[i_] == '\\' && i_ + 1 < s_.size()) ++i_;
            else open += s_[i_] == '{' ? 1 : s_[i_] == '}' ? -1 : 0;
        }
    }
};

using Defaults = std::map<int, const Node*>;

void find_defaults(const std::vector<Node>& nodes, Defaults& out) {
    for (const Node& n : nodes) {
        if (n.number && n.has_default) out.emplace(*n.number, &n);
        find_defaults(n.inside, out);
    }
}

// Without what the stops within it show in turn: a default that names itself, or many that name each other, stay short.
std::string plain(const std::vector<Node>& nodes) {
    std::string out;
    for (const Node& n : nodes) out += n.text + plain(n.inside);
    return out;
}

void write(const std::vector<Node>& nodes, const Defaults& defaults, ParsedSnippet& out, std::size_t& ends) {
    for (const Node& n : nodes) {
        out.text += n.text;
        if (!n.number) {
            write(n.inside, defaults, out, ends);
            continue;
        }
        const std::size_t mine = out.places.size();
        out.places.push_back({.number = *n.number, .begin = out.text.size(), .open = ends++});
        const auto shown = defaults.find(*n.number);
        if (shown != defaults.end() && shown->second == &n) write(n.inside, defaults, out, ends);
        else if (shown != defaults.end()) out.text += plain(shown->second->inside);
        out.places[mine].end = out.text.size();
        out.places[mine].close = ends++;
    }
}

Position after(Position from, std::string_view text) {
    const auto breaks = static_cast<std::size_t>(std::ranges::count(text, '\n'));
    return breaks == 0 ? Position{from.block, from.byte + text.size()} : Position{from.block + breaks, text.size() - text.rfind('\n') - 1};
}

bool within(const Range& r, Position p) { return r.begin <= p && p <= r.end; }

} // namespace

ParsedSnippet parse_snippet(std::string_view source) {
    const std::vector<Node> nodes = Reader(source).nodes(0);
    Defaults defaults;
    find_defaults(nodes, defaults);
    ParsedSnippet out;
    std::size_t ends = 0;
    write(nodes, defaults, out, ends);
    if (!std::ranges::contains(out.places, 0, &SnippetPlace::number))
        out.places.push_back({.number = 0, .begin = out.text.size(), .end = out.text.size(), .open = ends, .close = ends + 1});
    return out;
}

void SnippetStops::add(const ParsedSnippet& snippet, Position at) {
    const std::string_view text = snippet.text;
    const std::size_t before = ends_;
    for (const SnippetPlace& p : snippet.places) {
        auto stop = std::ranges::find(stops_, p.number, &Stop::number);
        if (stop == stops_.end()) stop = stops_.insert(stops_.end(), Stop{p.number});
        stop->places.push_back({{after(at, text.substr(0, p.begin)), after(at, text.substr(0, p.end))}, before + p.open, before + p.close});
        ends_ = std::max(ends_, before + p.close + 1);
    }
    std::ranges::sort(stops_, {}, [](const Stop& s) { return std::pair{s.number == 0, s.number}; });
}

std::vector<Range> SnippetStops::current() const {
    std::vector<Range> out;
    if (current_ < stops_.size())
        for (const Place& p : stops_[current_].places) out.push_back(p.range);
    return out;
}

bool SnippetStops::holds(Position caret) const {
    return std::ranges::any_of(current(), [&](const Range& r) { return within(r, caret); });
}

void SnippetStops::step(int direction) {
    if (direction > 0 && !at_last()) ++current_;
    if (direction < 0 && current_ > 0) --current_;
}

// What is typed in the current stop makes it longer, also at its ends, and not those that touch it; a stop written within
// it goes when its text is replaced.
void SnippetStops::follow(const Replaced& edit) {
    if (current_ >= stops_.size()) return;
    const auto& filling = stops_[current_].places;
    const auto found = std::ranges::find_if(filling, [&](const Place& p) { return within(p.range, edit.begin) && within(p.range, edit.old_end); });
    const std::optional<Place> in = found == filling.end() ? std::nullopt : std::optional{*found};
    const bool erases = edit.begin != edit.old_end;
    const auto swallowed = [&](const Place& p) {
        return erases && in && p.open > in->open && p.close < in->close && edit.begin <= p.range.begin && p.range.end <= edit.old_end;
    };
    for (Stop& s : stops_) {
        std::erase_if(s.places, swallowed);
        for (Place& p : s.places) {
            p.range.begin = moved_by(edit, p.range.begin, !in || p.open > in->open);
            p.range.end = std::max(p.range.begin, moved_by(edit, p.range.end, in && p.close > in->open));
        }
    }
    const int number = stops_[current_].number;
    std::erase_if(stops_, [](const Stop& s) { return s.places.empty(); });
    current_ = static_cast<std::size_t>(std::ranges::find(stops_, number, &Stop::number) - stops_.begin());
}

} // namespace prism::text
