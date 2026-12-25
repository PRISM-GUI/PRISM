# Icons

PRISM's mono font holds 438 icons, the [Codicons](https://microsoft.github.io/vscode-codicons/dist/codicon.html).
An icon is a character, so it goes wherever text goes: a button, a label, a tab, a menu, a tree row.
Each has a name in `prism/ui/icons.hpp`.

```cpp
#include <prism/ui/icons.hpp>

namespace icons = prism::ui::icons;

struct Player {
    core::Field<ui::Button> play{{.text = std::string{icons::play}, .primary = false, .flat = true}};
    core::Field<ui::Button> save{{.text = std::string{icons::save} + " Save"}};

    void view(app::ViewBuilder& vb) {
        vb.hstack([&] {
            vb.widget(play).tooltip("Play");
            vb.widget(save);
        });
    }
};
```

In Python:

```python
from prism import icons

play = prism.button(icons.play, flat=True, tooltip="Play")
```

| Name | Gives |
|---|---|
| `icons::play`, `icons::trash`, ... | one icon, as a `std::string_view` |
| `icons::for_file("main.cpp")` | the icon of a file by its name, or a page |
| `icons::all()` | all of them with their names, for a list to choose from |

The widget gallery's catalog lists them all.
An icon alone needs a tooltip: it is the button's name for who cannot see it.
On a small board, whose font holds fewer characters, use an [image](button.md) instead.

A name with a `_` at its end, `export_`, is a word C++ keeps for itself.
