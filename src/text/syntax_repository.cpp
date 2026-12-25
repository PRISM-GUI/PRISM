#include <prism/text/syntax.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace prism::text::syntax {

namespace {

using std::string;
using std::string_view;
namespace fs = std::filesystem;

constexpr std::size_t npos = string::npos;

string lowercase(string_view s) {
    string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::optional<string> read_file(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    return string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void report_skipped(const fs::path& file) {
    std::fprintf(stderr, "prism: syntax: %s is not a readable KDE definition; it is skipped\n", file.string().c_str());
}

std::shared_ptr<const Definition> parse_file(const fs::path& file) {
    const auto text = read_file(file);
    auto def = text ? parse_definition(*text) : std::nullopt;
    if (!def) report_skipped(file);
    return def ? std::make_shared<const Definition>(std::move(*def)) : nullptr;
}

std::optional<Definition> read_header(const fs::path& file) {
    const auto text = read_file(file);
    return text ? parse_header(*text) : std::nullopt;
}

// The *.xml files directly in `dir`; a folder that cannot be read has none.
std::vector<fs::path> xml_files(const fs::path& dir) {
    std::vector<fs::path> files;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code kind_ec;
        if (it->path().extension() == ".xml" && it->is_regular_file(kind_ec)) files.push_back(it->path());
    }
    std::ranges::sort(files);   // directory order is unspecified: with equal versions, the first name wins everywhere
    return files;
}

// A `[...]` class: characters, and ranges `a-z`. `cls` is what lies between the brackets, without `!`.
bool in_class(string_view cls, char c) {
    for (std::size_t i = 0; i < cls.size(); ++i) {
        if (i + 2 < cls.size() && cls[i + 1] == '-') {
            if (cls[i] <= c && c <= cls[i + 2]) return true;
            i += 2;
        } else if (cls[i] == c) {
            return true;
        }
    }
    return false;
}

// The pattern after the one character, `?` or `[...]` at its front, when that matches `c`.
std::optional<string_view> char_rest(string_view pattern, char c) {
    if (pattern.front() == '?') return pattern.substr(1);
    const auto close = pattern.find(']', 1);
    if (pattern.front() == '[' && close != npos) {
        const string_view cls = pattern.substr(1, close - 1);
        const bool negated = cls.starts_with('!');
        if (in_class(negated ? cls.substr(1) : cls, c) != negated) return pattern.substr(close + 1);
        return std::nullopt;
    }
    if (pattern.front() == c) return pattern.substr(1);
    return std::nullopt;
}

// KDE's file globs: `*`, `?`, `[...]`; any other character stands for itself. Case-sensitive, as KDE's WildcardMatcher is. Iterative with one
// backtrack point (the last `*`): linear in the pattern times the text, where trying every split of
// every star is exponential in a hostile pattern.
bool glob_match(string_view pattern, string_view text) {
    string_view after_star, resume;
    bool starred = false;
    for (;;) {
        if (!pattern.empty() && pattern.front() == '*') {
            pattern.remove_prefix(1);
            after_star = pattern;
            resume = text;
            starred = true;
            continue;
        }
        if (pattern.empty() && text.empty()) return true;
        if (!pattern.empty() && !text.empty()) {
            if (const auto rest = char_rest(pattern, text.front())) {
                pattern = *rest;
                text.remove_prefix(1);
                continue;
            }
        }
        if (!starred || resume.empty()) return false;
        resume.remove_prefix(1);
        text = resume;
        pattern = after_star;
    }
}

bool matches_any(const std::vector<string>& globs, string_view file_name) {
    return std::ranges::any_of(globs, [&](const string& glob) { return glob_match(glob, file_name); });
}

} // namespace

void Repository::add_folder(const fs::path& dir) {
    if (!std::ranges::contains(folders_, dir)) folders_.push_back(dir);
    read_folder(dir);
    text::highlighters_changed().emit();
}

void Repository::remove_folder(const fs::path& dir) {
    if (std::erase(folders_, dir) == 0) return;
    retire_highlighters();
    entries_.clear();
    seen_.clear();
    for (const auto& folder : folders_) read_folder(folder);
    text::highlighters_changed().emit();
}

void Repository::read_folder(const fs::path& dir) {
    bool changed = false;
    for (const auto& file : xml_files(dir)) {
        if (!is_news(file)) continue;
        auto header = read_header(file);
        if (!header) {
            report_skipped(file);
            continue;
        }
        const string key = lowercase(header->name);
        const auto found = entries_.find(key);
        if (found != entries_.end() && header->version <= found->second.header.version) continue;
        RepositoryEntry entry;
        entry.header = std::move(*header);
        entry.file = file;
        if (!std::exchange(changed, true)) retire_highlighters();
        entries_.insert_or_assign(key, std::move(entry));
    }
}

bool Repository::is_news(const fs::path& file) {
    std::error_code no_size, no_time;
    const FileStamp now{fs::file_size(file, no_size), fs::last_write_time(file, no_time)};
    if (no_size || no_time) return true;
    const auto [seen, first] = seen_.try_emplace(file.native(), now);
    return first || std::exchange(seen->second, now) != now;
}

// A highlighter resolved its includes when it was built: a new or newer definition reaches it only through a new one.
// simplify: the retired list only grows, one highlighter per definition used before a folder was added;
// views keep the old highlighter until they follow highlighters_changed. Upgrade path: drop retired ones once no view holds them.
void Repository::retire_highlighters() {
    for (auto& [key, entry] : entries_)
        if (entry.highlighter) retired_.push_back(std::move(entry.highlighter));
}

std::shared_ptr<const Definition> Repository::definition(string_view name) const {
    const auto found = entries_.find(lowercase(name));
    if (found == entries_.end()) return nullptr;
    const RepositoryEntry& entry = found->second;
    if (!entry.parsed) {
        entry.parsed = true;
        entry.full = parse_file(entry.file);
    }
    return entry.full;
}

const KdeHighlighter* Repository::by_name(string_view name) const {
    const auto found = entries_.find(lowercase(name));
    if (found == entries_.end()) return nullptr;
    const RepositoryEntry& entry = found->second;
    if (!entry.highlighter) {
        auto def = definition(name);
        if (!def) return nullptr;
        entry.highlighter = std::make_unique<KdeHighlighter>(
            std::move(def), [this](string_view include) { return definition(include); });
    }
    return entry.highlighter.get();
}

std::optional<string> Repository::name_for_file(string_view file_name) const {
    const RepositoryEntry* best = nullptr;
    for (const auto& [key, entry] : entries_) {
        const bool wins = !best || entry.header.priority > best->header.priority;
        if (wins && matches_any(entry.header.extensions, file_name)) best = &entry;
    }
    if (!best) return std::nullopt;
    return best->header.name;
}

std::vector<string> Repository::names() const {
    std::vector<string> out;
    for (const auto& [key, entry] : entries_) out.push_back(entry.header.name);
    return out;
}

Repository& repository() {
    static Repository repo;
    return repo;
}

void install_repository_lookup() {
    set_highlighter_lookup([](string_view name) -> const Highlighter* { return repository().by_name(name); });
}

} // namespace prism::text::syntax
