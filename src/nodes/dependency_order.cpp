#include <prism/nodes/dependency_order.hpp>

#include <algorithm>
#include <numeric>

namespace prism::nodes {
namespace {

struct Pull {
    std::size_t other;
    long long out, in;   // the weight of the links to `other`, and from it
};
using Pulls = std::vector<std::vector<Pull>>;   // by item

constexpr int sift_passes = 16;   // each only lowers the weight that runs backward; few are ever needed

Pulls pulls_of(std::size_t count, std::span<const Dependency> links) {
    Pulls out(count);
    for (const auto& l : links) {
        if (l.from == l.to) continue;
        out[l.from].push_back({l.to, l.weight, 0});
        out[l.to].push_back({l.from, 0, l.weight});
    }
    return out;
}

// Items nothing left points at go to the front, those that point at nothing left to the back; when there are
// neither, the one that gives the most and takes the least goes to the front.
std::vector<std::size_t> greedy_line(const Pulls& pulls) {
    std::vector<long long> out(pulls.size(), 0), in(pulls.size(), 0);
    for (std::size_t i = 0; i < pulls.size(); ++i)
        for (const auto& p : pulls[i]) {
            out[i] += p.out;
            in[i] += p.in;
        }
    std::vector<std::size_t> left(pulls.size()), front, back;
    std::iota(left.begin(), left.end(), std::size_t{0});
    const auto take = [&](std::vector<std::size_t>::iterator at, std::vector<std::size_t>& side) {
        for (const auto& p : pulls[*at]) {
            in[p.other] -= p.out;
            out[p.other] -= p.in;
        }
        side.push_back(*at);
        left.erase(at);
    };
    while (!left.empty()) {
        if (const auto source = std::ranges::find_if(left, [&](std::size_t i) { return in[i] == 0; }); source != left.end()) take(source, front);
        else if (const auto sink = std::ranges::find_if(left, [&](std::size_t i) { return out[i] == 0; }); sink != left.end()) take(sink, back);
        else take(std::ranges::max_element(left, {}, [&](std::size_t i) { return out[i] - in[i]; }), front);
    }
    front.insert(front.end(), back.rbegin(), back.rend());
    return front;
}

// Moves the item at `at` where the least weight runs backward; false when it is there already.
bool sift(std::vector<std::size_t>& line, std::size_t at, const Pulls& pulls, std::vector<long long>& ahead) {
    const std::size_t item = line[at];
    // What the item gains by being before `other` rather than after it.
    for (const auto& p : pulls[item]) ahead[p.other] += p.out - p.in;
    long long best = 0;
    std::size_t to = at;
    long long gain = 0;
    for (std::size_t i = at; i-- > 0;)
        if (gain += ahead[line[i]]; gain > best) best = gain, to = i;
    gain = 0;
    for (std::size_t i = at + 1; i < line.size(); ++i)
        if (gain -= ahead[line[i]]; gain > best) best = gain, to = i;
    for (const auto& p : pulls[item]) ahead[p.other] = 0;
    const auto begin = line.begin();
    const auto offset = [&](std::size_t i) { return begin + static_cast<std::ptrdiff_t>(i); };
    if (to < at) std::rotate(offset(to), offset(at), offset(at + 1));
    if (to > at) std::rotate(offset(at), offset(at + 1), offset(to + 1));
    return to != at;
}

} // namespace

std::vector<std::size_t> dependency_ranks(std::size_t count, std::span<const Dependency> links) {
    const Pulls pulls = pulls_of(count, links);
    std::vector<std::size_t> line = greedy_line(pulls);
    std::vector<long long> ahead(count, 0);
    bool moved = true;
    for (int pass = 0; pass < sift_passes && moved; ++pass) {
        moved = false;
        for (std::size_t at = 0; at < line.size(); ++at) moved = sift(line, at, pulls, ahead) || moved;
    }
    std::vector<std::size_t> ranks(count);
    for (std::size_t i = 0; i < line.size(); ++i) ranks[line[i]] = i;
    return ranks;
}

std::vector<LinkRole> dependency_roles(std::span<const std::size_t> ranks, std::span<const Dependency> links) {
    std::vector<LinkRole> out(links.size(), LinkRole::needed);
    std::vector<std::vector<std::size_t>> forward(ranks.size());   // item → its links that run forward, nearest end first
    for (std::size_t i = 0; i < links.size(); ++i) {
        if (ranks[links[i].from] > ranks[links[i].to]) out[i] = LinkRole::backward;
        else if (links[i].from != links[i].to) forward[links[i].from].push_back(i);
    }
    for (auto& of : forward) std::ranges::stable_sort(of, {}, [&](std::size_t i) { return ranks[links[i].to]; });

    // An end already reached from the same item through a nearer one is implied.
    std::vector<std::size_t> reached(ranks.size(), ranks.size()), open;   // reached: from which item, last
    for (std::size_t item = 0; item < forward.size(); ++item)
        for (const std::size_t link : forward[item]) {
            const std::size_t end = links[link].to;
            if (reached[end] == item) {
                const bool twin = std::ranges::any_of(forward[item], [&](std::size_t o) { return o != link && links[o].to == end && out[o] == LinkRole::needed; });
                if (!twin) out[link] = LinkRole::implied;
                continue;
            }
            reached[end] = item;
            open.assign(1, end);
            while (!open.empty()) {
                const std::size_t at = open.back();
                open.pop_back();
                for (const std::size_t next : forward[at])
                    if (const std::size_t to = links[next].to; reached[to] != item) {
                        reached[to] = item;
                        open.push_back(to);
                    }
            }
        }
    return out;
}

} // namespace prism::nodes
