// What uses what: the order that cuts circles at their lightest links, and the links that only repeat others.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/nodes/dependency_order.hpp>

#include <algorithm>
#include <limits>
#include <numeric>
#include <random>
#include <vector>

using namespace prism::nodes;

namespace {

long long backward_weight(const std::vector<std::size_t>& ranks, const std::vector<Dependency>& links) {
    long long out = 0;
    for (const auto& l : links)
        if (ranks[l.from] > ranks[l.to]) out += l.weight;
    return out;
}

long long least_backward(std::size_t count, const std::vector<Dependency>& links) {
    std::vector<std::size_t> ranks(count);
    std::iota(ranks.begin(), ranks.end(), std::size_t{0});
    long long best = std::numeric_limits<long long>::max();
    do best = std::min(best, backward_weight(ranks, links));
    while (std::ranges::next_permutation(ranks).found);
    return best;
}

} // namespace

TEST_CASE("without a circle every link runs forward, and items that are free keep their order") {
    const std::vector<Dependency> links{{3, 0}, {0, 1}};
    CHECK(backward_weight(dependency_ranks(4, links), links) == 0);
    CHECK(dependency_ranks(3, {}) == std::vector<std::size_t>{0, 1, 2});
    CHECK(dependency_ranks(0, {}).empty());
}

TEST_CASE("a circle is cut at its lightest link, whichever comes first") {
    // 0 is a base everything uses; it uses 2 once.
    const std::vector<Dependency> links{{0, 2, 1}, {1, 0, 9}, {2, 0, 30}, {2, 1, 4}};
    const auto ranks = dependency_ranks(3, links);
    CHECK(ranks == std::vector<std::size_t>{2, 1, 0});
    CHECK(dependency_roles(ranks, links) ==
          std::vector{LinkRole::backward, LinkRole::needed, LinkRole::implied, LinkRole::needed});
}

TEST_CASE("the order is the best one, or near it, on small tangles") {
    std::mt19937 random{7};
    long long found = 0, least = 0;
    for (int round = 0; round < 60; ++round) {
        std::vector<Dependency> links;
        for (std::size_t a = 0; a < 6; ++a)
            for (std::size_t b = 0; b < 6; ++b)
                if (a != b && random() % 2 == 0) links.push_back({a, b, static_cast<int>(random() % 20) + 1});
        const auto ranks = dependency_ranks(6, links);
        found += backward_weight(ranks, links);
        least += least_backward(6, links);
    }
    CHECK(static_cast<double>(found) <= 1.05 * static_cast<double>(least));
}

TEST_CASE("a link others make up for is implied; one link of the same pair stays needed") {
    const std::vector<Dependency> links{{0, 1}, {1, 2}, {0, 2}, {0, 1}, {1, 1}};
    const auto roles = dependency_roles(dependency_ranks(3, links), links);
    CHECK(roles == std::vector{LinkRole::needed, LinkRole::needed, LinkRole::implied, LinkRole::needed, LinkRole::needed});
}
