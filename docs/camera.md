# Free camera

Version 0.1.0.225 adds a free camera. It moves, turns, rolls and zooms the game's own main camera after the game has placed it for the frame. The game then culls and renders from the new view and computes the previous-frame matrices and DLSS motion vectors itself.

The runtime reads the optional `ef-vulkan-camera.ini` file beside the runtime DLL at startup and on F10. Leave the file absent to keep the feature off. The runtime then neither connects to the game code nor installs hooks. Use UTF-8 and at most 4096 bytes, including any BOM. An invalid file retains the previous selection.

The file needs the `[camera]` section and a toggle key. Every other key can be omitted. These are the defaults.

```ini
[camera]
enabled=on
toggle=f7
forward=up
back=down
left=left
right=right
up=prior
down=next
yaw_left=numpad4
yaw_right=numpad6
pitch_up=numpad8
pitch_down=numpad2
roll_left=numpad7
roll_right=numpad9
zoom_in=add
zoom_out=subtract
faster=multiply
slower=divide
reset=numpad5
lock=numpad0
move_speed=1.5
turn_speed=45
zoom_speed=1.5
```

`toggle` has no default. The example uses `f7`. Without a toggle key the feature stays off.

Key names are the same as in script key bindings: `a` to `z`, `0` to `9`, other single characters on the current keyboard layout, `f1` to `f24` except `f10`, `numpad0` to `numpad9`, `add`, `subtract`, `multiply`, `divide`, `decimal`, `up`, `down`, `left`, `right`, `prior` (Page Up), `next` (Page Down), `home`, `end`, `insert`, `delete`, `space`, `return`, `back`, `tab`, `escape`, `shift`, `control`, `alt`, `oem_2`, `oem_5` and the mouse buttons `lbutton`, `rbutton`, `mbutton`, `xbutton1` and `xbutton2`. A `vk_` prefix is accepted. Each action takes one key, not a combination. A character that has no key on the current layout is rejected. `off` unbinds an action. Two actions cannot share a key. If a script or the enabled menu uses the toggle key alone, the script takes precedence. The runtime then disables the toggle and reports the conflict.

## Controls

The toggle works whenever the game window has focus. The other keys work only while the free camera is on. The runtime reads key state only and never blocks keys from the game. Keys that the game also binds keep their game function.

* Forward, back, left, right, up and down move along the camera's own axes.
* Yaw, pitch and roll turn about the camera's own axes.
* Zoom in and zoom out change the field of view. The view stays between 1 and 150 degrees.
* `faster` doubles and `slower` halves the speed of all controls, from 1/8 to 8 times.
* `reset` returns to the game's view.
* `lock` holds the current view in place. The camera then stops following the game camera, and the movement keys move the held view. Press `lock` again to resume following the game camera with the previous offset.

The speeds are in metres per second, degrees per second and magnification per second. `move_speed` accepts values up to 1000, `turn_speed` up to 720 and `zoom_speed` from just above 1 to 100. A frame never advances by more than 0.1 seconds.

Turning the free camera off restores the game's view once. Turning it on again restores the previous offset. Lock mode does not persist across toggles. `enabled=off` also restores the view, and the hooks stay idle until a later reload enables the feature.

## Behaviour

The camera follows the game camera. Character control, collision and camera input in the game are unchanged. The game does not know the view has moved. Interactions, targeting and screen-space game effects still use the player position and the game's own camera logic. The game's photo mode and marketing camera are not used. Time scale, input and the interface are unchanged.

The free camera applies only to the camera that the game's camera manager reports as its main camera. A new main camera starts from its own view with the current offset.

## Report

The runtime log contains a `Free camera` line when the state changes. `hooks` counts the installed engine hooks, at most 2. `on` and `mode` show the current switch and mode. `overlays` counts the frames in which the runtime changed the camera. `failures` counts errors from the game code that the runtime caught. An `unavailable` line lists the missing game methods.
