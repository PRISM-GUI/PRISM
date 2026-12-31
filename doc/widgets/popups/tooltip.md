# Tooltip

A tooltip is a hint that shows when the pointer rests on a widget.
A click, a key or a scroll hides it. Long text wraps.

```cpp
struct Toolbar {
    core::Field<ui::Button> save{{"Save"}};

    void view(app::ViewBuilder& vb) {
        vb.widget(save).tooltip("Write the file to disk");
    }
};
```

## Three ways to set one

| Where | How |
|---|---|
| in `view()` | `vb.widget(x).tooltip("...")`; text views and editors take `.tooltip` too |
| on a reflected member | `[[=core::tooltip<"...">]]` before the member |
| for a widget placed by code you do not write | `vb.tooltip_for(field, "...")`, called before it is placed |

```cpp
struct Mixer {
    [[=core::tooltip<"Output level, in dB">]] core::Field<ui::Slider<>> gain;
};
```

## A tooltip that follows the data

`.tooltip` also takes a `Field<std::string>` or a function: read again each time the pointer comes to rest, not once
when the widget is built. Buttons each row of a list builds the same way can then say which row they act on, and say
it still once the row has changed.

```cpp
vb.widget(row.stop).tooltip([&row] { return "Stop " + row.name.get() + "'s agent"; });
vb.widget(save).tooltip(save_hint);   // a Field<std::string>
```

An empty text is no tooltip. A tooltip set by `tooltips_from` (a binding's) is read again too.

A widget with no text of its own, an icon-only button say, should have a tooltip:
assistive technology reads it as the widget's name.

## See also

- [What every widget does](../common.md).
