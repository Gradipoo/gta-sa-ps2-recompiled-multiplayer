# photo-camera

A fixed camera 6 m in front of you (1.5 m up) that looks at you; walk around and the camera stays where it was put.

| | On and off | A metre higher |
|---|---|---|
| Keyboard | P | U |
| Controller | Select + D-pad left | Select + D-pad right |
| Touch | the "Camera" button at the top | the "Raise" button |

After five steps the camera is back at the lowest.

How it works: `camera.setFixed(x, y, z, lookX, lookY, lookZ)` sets the game's fixed camera (the script commands
SET_FIXED_CAMERA_POSITION and POINT_CAMERA_AT_POINT); `camera.restore()` returns to the game camera behind the player.
`hud.text` shows the hint each frame while it is on, with the names of the controls you use (`pad.device`, `pad.label`).

Needs a running game with a loaded save, and API 0.7. The API has no field of view, no camera that follows the player and no camera shake.
