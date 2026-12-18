# Native colour palette

Add `menu-palette` to `requires` in the native manifest. This lets a Present list display a colour wheel, drag a strength slider and select up to four targets. The author keeps the commands that read and save material values. The layout and interaction code runs in the native runtime.

Use a separate namespace for each pack. Run the panel from the menu's focused page after the current input has been published. The example shows one page in a file whose namespace is `Example\Colours`.

```ini
namespace=Example\Colours

[Present]
post run=CommandListColours

[CommandListColours]
if $open && $display_palette
    $aspect=res_height/res_width
    $main_x=0.6
    $main_y=0.1
    $main_w=0.35
    $main_h=0.6
    $context=1
    palette.layout=Example\Colours
    $hval=$saved_hue/360
    $sval=$saved_saturation
    $gval=$saved_strength/5
    $has_s=1
    $has_g=1
    $held=$pointer_pressed
    $clicked=$held && !$previous
    $previous=$held
    CommandListApply=ref CommandListSave
    palette.draw=Example\Colours
endif

[CommandListSave]
if $action == 0
    $saved_hue=$hval*360
    $saved_saturation=$sval
    $saved_strength=$gval*5
elif $action == 1 || $action == 5
    $saved_hue=0
    $saved_saturation=1
    $saved_strength=1
elif $action == 2
    $saved_hue=frac(time*17)*360
endif
```

## Values in the selected namespace

* `palette.layout` reads `$context`, `$aspect` and the normalized rectangle `$main_x`, `$main_y`, `$main_w`, `$main_h`. It proposes `$x`, `$y`, `$w`, `$h` beside the main panel. A pack can override those four values before calling `palette.draw`. The aspect is height divided by width for a viewport, or the ratio of the horizontal and vertical layout units. A context change resets the wheel mode and drag.
* Supply hue in turns in `$hval`. The wheel measures clockwise from the right. A click at its centre keeps the previous hue. Set `$has_s`, `$has_v` and `$has_g` for the available channels and provide `$sval`, `$vval` and `$gval` in the range 0–1. The secondary wheel adjusts value or, if unavailable, strength. The slider adjusts strength.
* Supply the one-frame press in `$clicked` and the current pressed state in `$held`. The runtime updates `$mode`, `$drag`, `$changed`, `$action`, `$target_x` and `$target_y`. Release, lost focus and a gap in drawing cancel dragging. Each scope draws at most once per frame.
* Use `CommandListApply` in that namespace for edits (0), reset (1), randomization (2) and clearing the page (5). The callback can refresh the displayed values. Enable the target row with `$show_targets=1` and set `$count` to 1–4. Bind `ResourceTarget0` through `ResourceTarget3` as needed. A selection updates the zero-based `$selected` and invokes `CommandListChoose` in the same namespace.
* The commands run during Present or from a command list it calls. They cannot run inside a draw override or a scalar menu action.

## Optional artwork

The default search checks `Mods/模块依赖/ModularPalette/resources`, then `Mods/UI/ModularPalette/resources`. Pass a UTF-8 directory relative to the file containing the command to select a different skin. The resolved path must stay inside Mods. Missing artwork uses the built-in controls.

```ini
palette.draw=Example\Colours,../../../模块依赖/ModularPalette/resources
```

The skin uses `LeftPanel.buf`, `ColorWheel.buf`, `ColorWheelBlack.buf`, `Cross.buf`, `ColorWheelReset.buf`, `Monochrome.buf`, `Randomize.buf`, `ClearPage.buf`, `GlowTrack.png`, `Slider.buf`, `ButtonBackground.buf` and `Selected1.buf`. No shared INI or shader file is needed by these two commands.
