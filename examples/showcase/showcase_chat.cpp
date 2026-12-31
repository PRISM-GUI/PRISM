// A chat's transcript as Markdown: the user's messages in bubbles on the right, the replies on the left.
#include "showcase_common.hpp"

#include <prism/text/markdown.hpp>

using namespace prism;

struct Chat {
    text::Document transcript = text::markdown(
        "<div data-bubble=\"right\" data-tone=\"info\" data-meta=\"14:02\">\n\nWhy does the build fail on Windows?\n\n</div>\n\n"
        "<div data-bubble=\"right\" data-tone=\"info\" data-meta=\"14:02\">\n\nThe log is in `build/meson-logs`.\n\n</div>\n\n"
        "<div data-bubble=\"left\" data-meta=\"14:03\">\n\nThe linker cannot find `SDL3.lib`: the wrap was built "
        "for another architecture. Wipe the build folder and configure it again.\n\n</div>\n\n"
        "<div data-bubble=\"right\" data-tone=\"info\" data-meta=\"14:05\">\n\nThat was it, thanks!\n\n</div>\n\n");

    void view(app::ViewBuilder& vb) { vb.text_view(transcript); }
};

int main(int argc, char* argv[]) {
    Chat model;
    return showcase(argc, argv, model, 440, 300);
}
