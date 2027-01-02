# Picture

A picture shows an image on its own: a logo, a preview, a plot rendered elsewhere.

```cpp
#include <prism/render/image_decoder.hpp>   // render::load_image

struct Splash {
    core::Field<ui::Picture> logo{{.image = *render::load_image("logo.png"),
                                   .size = core::Size{core::Width{200}, core::Height{100}},
                                   .description = "The PRISM logo"}};

    void view(app::ViewBuilder& vb) { vb.widget(logo); }
};
```

## `ui::Picture`

| Member | Type | Default | Meaning |
|---|---|---|---|
| `image` | `std::shared_ptr<const render::Image>` | none | what it shows |
| `size` | `std::optional<core::Size>` | none | the box it fits in, proportions kept and centred; none: the image's own size |
| `description` | `std::string` | `""` | what it shows, for assistive technology |

## Getting an image

- `render::load_image(path)` reads a PNG, JPEG, SVG, BMP, GIF, QOI or TGA file. It returns a
  `std::expected<std::shared_ptr<const render::Image>, std::string>`: the image, or why it failed.
  Pass a box as its second argument to draw an SVG in it; any other image is scaled down into that box.
- `render::decode_image(bytes)` does the same from bytes in memory, a download say.
  Of an animated GIF or PNG, both give the first picture; [Image view](../graphics/image-view.md) plays it.
  Both take `render::DecodeOptions`: `fit` is the box to scale into
  and `format` is `rgba8888` or `rgb565`, the format the destination reads without converting.
- `render::Image::from_rgba(width, height, pixels)` wraps pixels you computed: 4 bytes per
  pixel, row after row. It returns a `std::expected` too.
- `render::Image::from_rgb565(width, height, words)` wraps one packed `uint16_t` per pixel:
  half the memory, no alpha, for a panel that reads 565 directly.
- `prism::raster::paint_image<P>(width, height, paint)` draws into a canvas and freezes it as
  an image, in P's format.

The file loaders are safe to call from any thread: a decode holds the decoder registry's lock
shared, so decodes run side by side, and a decoder that is not reentrant serialises itself.

## Using it

A picture takes no focus and no input. Setting a new image redraws it.

## See also

- [Button](button.md) and [Menu](../popups/menu.md) items: both take an `icon`.
- [Image view](../graphics/image-view.md): a picture the user zooms and moves, or an animation.
- [Canvas](../graphics/canvas.md): `dl.image(img, rect)` draws an image among your own drawing.
