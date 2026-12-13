# Native outfit menus

Declare `menu` alongside `base-textures` in the package manifest. A native menu uses EFMI variables and ordinary texture resources. The runtime supplies the control logic and quad shaders. This example expects an existing `outfit.dds` in the same directory as the entry.

```ini
[Constants]
global $active = 1
global persist $outfit = 0
global persist $tint = 0.5
global persist $saved_tint = 0.5

[ResourceOutfit]
filename=outfit.dds

[NativeMenuWardrobe]
active=$active
design=1000,500
toggle=f7,xb_start
cursor=120,120
move=-20,0,xb_dpad_left
move=20,0,xb_dpad_right
move=0,-20,xb_dpad_up
move=0,20,xb_dpad_down
accept=xb_a
alternate=xb_x
close=escape,xb_b
panel=*,60,60,350,220,none
button=1,90,90,70,70,ResourceOutfit,NativeActionNext
slider=1,90,180,290,24,none,$tint,0,1
button=1,90,220,290,30,none,NativeActionLoad,NativeActionSave

[NativeActionNext]
cycle=$outfit,3

[NativeActionSave]
copy=$saved_tint,$tint

[NativeActionLoad]
copy=$tint,$saved_tint
```

The `active` expression is required. Bind it to the actual outfit's availability. An optional `character` expression gates shortcuts and the closed-menu opener. A menu releases its input focus when disabled, hidden or unfocused. A currently focused legacy modular menu takes priority.

* `design` specifies the coordinate units. `canvas=x,y,width,height` places that region in normalized window coordinates. Control rectangles use top-left design coordinates. A page of `*` displays the control on all pages. Page 1 opens first unless the section specifies another `page`.
* A `panel`, `button` or `slider` starts with page, x, y, width, height and image resource. Use `none` for the built-in background. Buttons append a primary and optional secondary action. Sliders append the destination variable, start and end values, with an optional fractional edge inset below 0.5.
* An `opener` takes x, y, width, height and an image. A `shortcut` takes the destination page followed by keys. A `move` takes a horizontal and vertical step before the keys. Key lists contain alternatives. Each alternative can be a chord. Mouse actions default to left and right buttons.
* Native actions run ordered assignments. `set` takes a variable and number. `cycle` takes a variable and count. `copy` takes destination and source, optionally gain and offset, then an optional low and high clamp. `wheel` and `unwheel` take a destination, source, radius and centre variable. `page` changes the page and `close=1` dismisses the menu.
* Presets save, load and reset only fields explicitly assigned by their actions. Declare the values to keep as `global persist`. The native runtime reads the existing values and saves its own changes in `ef-vulkan-user.ini`.

## Conditional actions

Add `menu-actions` to the manifest alongside `menu` to call a scalar command list from the last line of a native action.

```ini
[NativeActionEars]
cycle=$ears,2
run=CommandListChoose

[CommandListChoose]
if $ears
    $hat=0
endif
```

The callback sees the edited values before the page changes and before the frame's `Present post` commands. A callback may use arithmetic, local variables, conditions, pointer coordinates, time and static calls to other unique command lists in the same native package. The loader checks all branches and nested targets, including those defined in later entries. Resource operations, rendering, compute dispatches and recursion are invalid. A runtime conflict or invalid assignment rolls the edit group back, including pending persistence changes.
