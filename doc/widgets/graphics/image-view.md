# Image view

A picture to look at closely. The wheel zooms where the pointer is, a drag moves the picture, and a double click goes
from all of it to its real size and back.

```cpp
struct Look {
    widgets::ImageView picture;

    Look() { picture.show(*render::load_image("map.png")); }

    void view(app::ViewBuilder& vb) { vb.canvas(picture); }
};
```

It is in `prism/widgets/image_view.hpp`. For a picture that is only shown, use [`ui::Picture`](../controls/picture.md).

| Member | What it does |
|---|---|
| `show(image)` | Shows another picture, or none. One of the same size keeps the zoom and the place, so you can compare two. |
| `show(first, moving)` | The same for a GIF or an animated PNG that plays: its first picture, and a `render::MovingPicture`. |
| `fit()` | All of it, as large as the room there is, but no larger than it is. The start. |
| `set_scale(scale)` | How large a pixel of the picture is drawn, from 0.01 to 64. |
| `set_spots(spots)` | Places that one can click, each an `area` in the picture's pixels and a `tip`: outlined under the pointer. Another picture has none until it is given its own. |
| `show_spot(index)` | Outlines one of them until another is given, and brings it to the middle when the picture is larger than the view. |
| `spot_clicked` | Tells which one was clicked, by its place in that list. Where two lie over each other, the last one is meant. |
| `zoom` | The `Field` holding both: `scale`, and `fits` while all of it is shown. |

With the keyboard, once it is clicked: `+` and `-` zoom, `1` is the real size and `0` all of it.
