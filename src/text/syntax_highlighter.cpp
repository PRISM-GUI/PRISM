#include <prism/text/syntax.hpp>
#include <prism/text/syntax_match.hpp>

#include <prism/core/utf8.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <utility>

// Follows KSyntaxHighlighting's AbstractHighlighter::highlightLine (MIT),
// https://invent.kde.org/frameworks/syntax-highlighting/-/blob/master/src/lib/abstracthighlighter.cpp
namespace prism::text::syntax {

namespace {

using match_detail::Compiled;
using std::string;
using std::string_view;

constexpr std::size_t npos = string::npos;
constexpr int endless_limit = 1024;
// A definition that pushes without popping would otherwise grow the stack, and the state table, line by line.
constexpr std::size_t max_stack_depth = 256;
// Real definitions nest includes a few levels; a hostile one with thousands would overflow the logic
// thread's stack in the recursion that splices them. Deeper includes are dropped, like a stack push past its cap.
constexpr std::size_t max_include_depth = 64;

// One context of the stack, and the captures a dynamic rule of it substitutes.
struct Frame {
    const Definition* def = nullptr;
    std::size_t context = 0;
    std::vector<string> captures;

    auto operator<=>(const Frame&) const = default;
};
using Stack = std::vector<Frame>;

// A rule with the definition it was written in, and its own attribute (null: the context's).
struct FlatRule {
    const Rule* rule;
    const Definition* def;
    const ItemData* item;
};

// A context with its IncludeRules spliced in place.
struct FlatContext {
    const Context* source;
    const Definition* def;
    const ItemData* item;
    std::vector<FlatRule> rules;
    bool has_dynamic = false;
};

struct Target {
    const Definition* def;
    std::size_t context;
};

using ContextKey = std::pair<const Definition*, std::size_t>;

const ItemData* item_named(const Definition& def, const string& name) {
    if (name.empty()) return nullptr;
    const auto found = std::ranges::find(def.item_datas, name, &ItemData::name);
    return found == def.item_datas.end() ? nullptr : &*found;
}

bool is_stay(const ContextSwitch& s) { return s.pops == 0 && s.push.empty(); }

// KDE: a context's lineEmptyContext is its lineEndContext unless it names one of its own.
const ContextSwitch& empty_line_switch(const Context& c) { return is_stay(c.line_empty) ? c.line_end : c.line_empty; }

// simplify: new Style values (operator, control flow, built-in...) with theme colors when the mapped look is not enough
constexpr std::array<std::optional<Style>, 31> style_table = {
    std::nullopt,           // normal
    Style::keyword,         // keyword
    Style::function,        // function
    std::nullopt,           // variable
    Style::keyword,         // control_flow
    std::nullopt,           // operator_
    Style::function,        // built_in
    Style::preprocessor,    // extension
    Style::preprocessor,    // preprocessor
    Style::preprocessor,    // attribute
    Style::string,          // character
    Style::string,          // special_char
    Style::string,          // string
    Style::string,          // verbatim_string
    Style::string,          // special_string
    Style::preprocessor,    // import
    Style::type,            // data_type
    Style::number,          // dec_val
    Style::number,          // base_n
    Style::number,          // floating
    Style::number,          // constant
    Style::comment,         // comment
    Style::comment,         // documentation
    Style::comment,         // annotation
    Style::comment,         // comment_var
    Style::comment,         // region_marker
    std::nullopt,           // information
    Style::warning,         // warning
    Style::error,           // alert
    std::nullopt,           // others
    Style::error,           // error
};

static_assert(style_table.size() == static_cast<std::size_t>(DefaultStyle::error) + 1);

std::optional<Style> style_of(const ItemData* item) {
    return item ? style_table[static_cast<std::size_t>(item->style)] : std::nullopt;
}

std::vector<Span> spans_of(const std::vector<Run>& runs) {
    std::vector<Span> spans;
    for (const auto& run : runs) {
        const auto style = style_of(run.item);
        if (!style || run.begin == run.end) continue;
        if (!spans.empty() && spans.back().end == run.begin && spans.back().style == *style)
            spans.back().end = run.end;
        else
            spans.push_back(Span{run.begin, run.end, *style});
    }
    return spans;
}

// The line being scanned: where the scan is, the run being grown, and the columns rules may skip.
struct Scan {
    Stack stack;
    string_view line;
    std::size_t offset = 0, run_begin = 0;
    const ItemData* current = nullptr;
    bool continued = false;
    std::vector<std::pair<const Rule*, std::size_t>> skips;
    std::vector<Run>& out;
};

// The first character boundary at or after `at`: a rule that counts bytes may end inside a character.
std::size_t boundary_from(string_view line, std::size_t at) {
    while (at < line.size() && (static_cast<unsigned char>(line[at]) & 0xC0) == 0x80) ++at;
    return at;
}

struct Step {
    enum class Kind { none, look_ahead, advance } kind = Kind::none;
    std::size_t end = 0;
    const ItemData* item = nullptr;
};

} // namespace

struct KdeHighlighter::Impl {
    using State = Highlighter::State;

    std::shared_ptr<const Definition> main;
    IncludeResolver resolve;
    Compiled compiled;
    std::map<string, std::shared_ptr<const Definition>, std::less<>> definitions;
    std::map<ContextKey, FlatContext> flats;
    std::map<std::pair<const Definition*, string>, std::optional<Target>> targets;
    std::vector<Stack> stacks;
    std::map<Stack, State> ids;
    bool warned_depth = false;

    Impl(std::shared_ptr<const Definition> def, IncludeResolver r)
        : main(std::move(def)), resolve(std::move(r)),
          compiled([this](string_view name) { return definition_named(name); }) {
        definitions.emplace(main->name, main);
        intern(Stack{Frame{main.get(), 0, {}}});
    }

    State intern(const Stack& stack) {
        const auto [it, added] = ids.try_emplace(stack, static_cast<State>(stacks.size()));
        // simplify: every distinct stack is kept for the highlighter's life; an LRU bound when a long session shows it growing
        if (added) stacks.push_back(stack);
        return it->second;
    }

    const Definition* definition_named(string_view name) {
        const auto found = definitions.find(name);
        if (found != definitions.end()) return found->second.get();
        auto def = resolve ? resolve(name) : nullptr;
        return definitions.emplace(string(name), std::move(def)).first->second.get();
    }

    // "Name", "Name##Def" or "##Def" (that definition's first context), as written in `scope`.
    std::optional<Target> compute_target(const Definition& scope, const string& spec) {
        const auto hash = spec.find("##");
        const Definition* def = hash == npos ? &scope : definition_named(string_view(spec).substr(hash + 2));
        if (!def || def->contexts.empty()) return std::nullopt;
        const auto name = spec.substr(0, hash);
        if (name.empty()) return Target{def, 0};
        const auto found = std::ranges::find(def->contexts, name, &Context::name);
        if (found == def->contexts.end()) return std::nullopt;
        return Target{def, static_cast<std::size_t>(found - def->contexts.begin())};
    }

    std::optional<Target> target(const Definition& scope, const string& spec) {
        const auto key = std::pair(&scope, spec);
        if (const auto cached = targets.find(key); cached != targets.end()) return cached->second;
        return targets.emplace(key, compute_target(scope, spec)).first->second;
    }

    void splice_include(FlatContext& out, const Rule& include, const Definition& def, std::set<ContextKey>& open) {
        const auto inner = target(def, include.include);
        if (!inner || open.contains({inner->def, inner->context})) return;
        if (open.size() >= max_include_depth) {
            if (!warned_depth) std::fprintf(stderr, "prism: syntax: includes nested deeper than %zu in \"%s\" are skipped\n", max_include_depth, def.name.c_str());
            warned_depth = true;
            return;
        }
        const FlatContext& included = flat(*inner, open);
        if (include.include_attrib) out.item = included.item;
        out.rules.insert(out.rules.end(), included.rules.begin(), included.rules.end());
    }

    FlatContext build_flat(const Target& at, std::set<ContextKey>& open) {
        const Context& source = at.def->contexts[at.context];
        FlatContext out{&source, at.def, item_named(*at.def, source.attribute), {}};
        open.emplace(at.def, at.context);
        for (const Rule& rule : source.rules) {
            if (rule.kind == RuleKind::IncludeRules)
                splice_include(out, rule, *at.def, open);
            else
                out.rules.push_back({&rule, at.def, item_named(*at.def, rule.attribute)});
        }
        open.erase({at.def, at.context});
        out.has_dynamic = std::ranges::any_of(out.rules, [](const FlatRule& r) { return r.rule->dynamic; });
        return out;
    }

    const FlatContext& flat(const Target& at, std::set<ContextKey>& open) {
        const ContextKey key{at.def, at.context};
        if (const auto cached = flats.find(key); cached != flats.end()) return cached->second;
        auto built = build_flat(at, open);
        return flats.emplace(key, std::move(built)).first->second;
    }

    const FlatContext& flat_of(const Frame& frame) {
        std::set<ContextKey> open;
        return flat({frame.def, frame.context}, open);
    }

    const ItemData* top_item(const Stack& stack) { return flat_of(stack.back()).item; }

    // "A!B!C" names several contexts, pushed in order; one that cannot be found is left out.
    std::vector<Target> targets_of(const Definition& scope, string_view spec) {
        std::vector<Target> out;
        for (const auto part : std::views::split(spec, '!')) {
            const string name(part.begin(), part.end());
            if (const auto at = name.empty() ? std::nullopt : target(scope, name)) out.push_back(*at);
        }
        return out;
    }

    void push_frame(Stack& stack, const Target& at, std::vector<string> captures) {
        if (stack.size() >= max_stack_depth) return;
        std::set<ContextKey> open;
        if (!flat(at, open).has_dynamic) captures.clear();
        stack.push_back(Frame{at.def, at.context, std::move(captures)});
    }

    // KDE's AbstractHighlighterPrivate::switchContext. `scope` is where the switch was written.
    // False when it tried to pop the initial context.
    bool switch_context(Stack& stack, const ContextSwitch& sw, const Definition& scope, std::vector<string> captures) {
        if (is_stay(sw)) return true;
        const std::size_t pops = static_cast<std::size_t>(sw.pops);
        const bool survived = stack.size() > pops;
        stack.resize(std::max<std::size_t>(1, stack.size() - std::min(pops, stack.size())));
        if (sw.push.empty()) return survived;
        const auto targets = targets_of(scope, sw.push);
        if (targets.empty()) return survived;
        for (const Target& at : targets) push_frame(stack, at, captures);
        return true;
    }

    bool skipped(const Scan& s, const Rule& rule) const {
        const auto found = std::ranges::find(s.skips, &rule, &std::pair<const Rule*, std::size_t>::first);
        return found != s.skips.end() && (found->second == npos || found->second > s.offset);
    }

    void remember_skip(Scan& s, const FlatRule& fr) {
        if (fr.rule->dynamic) return;
        const auto next = match_detail::next_candidate(*fr.rule, *fr.def, s.line, s.offset, s.stack.back().captures, compiled, true);
        if (next == s.offset) return;
        const auto found = std::ranges::find(s.skips, fr.rule, &std::pair<const Rule*, std::size_t>::first);
        if (found == s.skips.end())
            s.skips.emplace_back(fr.rule, next);
        else
            found->second = next;
    }

    // KDE ignores a rule that matched no text; one that only looks ahead must go somewhere.
    static bool usable(const Rule& rule) { return !(rule.look_ahead && is_stay(rule.context)); }

    Step first_match(Scan& s) {
        for (const FlatRule& fr : flat_of(s.stack.back()).rules) {
            const Rule& rule = *fr.rule;
            if (!usable(rule) || skipped(s, rule)) continue;
            auto m = match_detail::match_rule(rule, *fr.def, s.line, s.offset, s.stack.back().captures, compiled, true);
            if (!m) {
                remember_skip(s, fr);
                continue;
            }
            if (m->empty || (m->length == 0 && !rule.look_ahead)) continue;
            switch_context(s.stack, rule.context, *fr.def, std::move(m->captures));
            if (rule.look_ahead) return {Step::Kind::look_ahead, s.offset, nullptr};
            const auto end = boundary_from(s.line, s.offset + m->length);
            s.continued = end == s.line.size() && rule.kind == RuleKind::LineContinue;
            return {Step::Kind::advance, end, fr.item ? fr.item : top_item(s.stack)};
        }
        return {};
    }

    Step next_step(Scan& s) {
        const Step matched = first_match(s);
        if (matched.kind != Step::Kind::none) return matched;
        const FlatContext& top = flat_of(s.stack.back());
        if (top.source->has_fallthrough) {
            switch_context(s.stack, top.source->fallthrough, *top.def, {});
            return {Step::Kind::look_ahead, s.offset, nullptr};
        }
        return {Step::Kind::advance, core::utf8::next(s.line, s.offset), top.item};
    }

    void close_run(Scan& s, const ItemData* next_item) {
        if (next_item == s.current) return;
        if (s.offset > 0) s.out.push_back(Run{s.run_begin, s.offset, s.current});
        s.run_begin = s.offset;
        s.current = next_item;
    }

    void scan_line(Scan& s) {
        std::size_t last = s.offset;
        int stalled = 0;
        while (s.offset < s.line.size()) {
            if (last == s.offset) {
                if (++stalled > endless_limit) break;
            } else {
                last = s.offset;
                stalled = 0;
            }
            const Step step = next_step(s);
            if (step.kind == Step::Kind::look_ahead) continue;
            close_run(s, step.item);
            s.offset = step.end;
        }
        if (s.run_begin < s.line.size()) s.out.push_back(Run{s.run_begin, s.line.size(), s.current});
    }

    template <typename SwitchOf>
    void switch_at_line_boundary(Stack& stack, SwitchOf switch_of, bool stop_after_empty_switch) {
        for (int i = 0; i < endless_limit; ++i) {
            const FlatContext& top = flat_of(stack.back());
            const ContextSwitch& sw = switch_of(*top.source);
            if (is_stay(sw)) return;
            if (!switch_context(stack, sw, *top.def, {})) return;
            if (stop_after_empty_switch && flat_of(stack.back()).source->stop_empty_line_loop) return;
        }
    }

    State run_line(string_view line, State before, std::vector<Run>& out) {
        Stack stack = before < stacks.size() ? stacks[before] : stacks[0];
        if (line.empty()) {
            switch_at_line_boundary(stack, empty_line_switch, true);
            out.push_back(Run{0, 0, top_item(stack)});
            return intern(stack);
        }
        const auto clean = match_detail::utf8_sanitized(line);
        if (clean) line = *clean;
        Scan scan{std::move(stack), line, 0, 0, nullptr, false, {}, out};
        scan.current = top_item(scan.stack);
        scan_line(scan);
        if (!scan.continued)
            switch_at_line_boundary(scan.stack, [](const Context& c) -> const ContextSwitch& { return c.line_end; }, false);
        return intern(scan.stack);
    }
};

KdeHighlighter::KdeHighlighter(std::shared_ptr<const Definition> def, IncludeResolver resolve)
    : impl_(std::make_unique<Impl>(std::move(def), std::move(resolve))) {}

KdeHighlighter::~KdeHighlighter() = default;

CommentMarks KdeHighlighter::comment_marks() const { return impl_->main->comments; }

KdeHighlighter::State KdeHighlighter::runs(string_view line, State before, std::vector<Run>& out) const {
    if (impl_->main->contexts.empty()) return 0;
    return impl_->run_line(line, before, out);
}

KdeHighlighter::State KdeHighlighter::highlight(string_view line, State before, std::vector<Span>& out) const {
    std::vector<Run> runs_of_line;
    const State after = runs(line, before, runs_of_line);
    const auto spans = spans_of(runs_of_line);
    out.insert(out.end(), spans.begin(), spans.end());
    return after;
}

} // namespace prism::text::syntax
