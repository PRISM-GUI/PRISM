// A terminal window: your shell in a term::Terminal, about as small as an app gets.
#include <prism/prism.hpp>
#include <prism/terminal/terminal.hpp>

#include <cstdio>
#include <cstdlib>

namespace {

struct Shell {
    prism::term::Terminal term;

    void view(prism::app::ViewBuilder& vb) { vb.block(term); }
};

std::string users_shell() {
    const char* shell = std::getenv("SHELL");
    return shell && *shell ? shell : "/bin/sh";
}

} // namespace

int main() {
    Shell shell;
    if (const auto started = shell.term.run({.command = {users_shell()}}); !started) {
        std::fprintf(stderr, "%s\n", started.error().message().c_str());
        return 1;
    }
    prism::app::model_app("Terminal", shell, [&](prism::app::AppContext& ctx) {
        shell.term.on_exit([&ctx](int) { ctx.close_main_window(); });
        shell.term.focus();
    });
}
