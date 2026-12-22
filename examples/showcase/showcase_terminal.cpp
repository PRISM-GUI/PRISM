#include "showcase_common.hpp"

#include <prism/terminal/terminal.hpp>

using namespace prism;

struct TerminalShowcase {
    term::Terminal term;

    void view(app::ViewBuilder& vb) { vb.block(term); }
};

int main(int argc, char* argv[]) {
    TerminalShowcase model;
    model.term.feed("\x1b[1;32mada@lab\x1b[0m:\x1b[1;34m~/project\x1b[0m$ git log --oneline --graph\r\n"
                    "* \x1b[33me2dfd3a\x1b[0m (\x1b[1;36mHEAD -> \x1b[1;32mmain\x1b[0m) a terminal\r\n"
                    "* \x1b[33m38dbbe8\x1b[0m the colour bar\r\n"
                    "\x1b[1;32mada@lab\x1b[0m:\x1b[1;34m~/project\x1b[0m$ table\r\n"
                    "┌───────┬──────┐\r\n│ speed │ 42.0 │\r\n│ load  │ \x1b[32m▂▃▅▇\x1b[0m │\r\n└───────┴──────┘\r\n"
                    "\x1b[1;32mada@lab\x1b[0m:\x1b[1;34m~/project\x1b[0m$ ");
    return showcase(argc, argv, model, 520, 220);
}
