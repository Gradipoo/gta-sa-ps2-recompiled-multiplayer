# Icon packs for the touch buttons

You can replace the pictures on the touch buttons with your own.

## Use a pack

1. Get the pack's zip file onto your device.
2. Open the settings: *Controls > Touch layout > Import icon pack > Choose file*, and pick the zip.
3. The pack is used at once. *Button icons* switches between *Built-in*, *PS2 buttons* and your packs.

On a computer you can also put a folder of pictures into `icon_packs/<pack name>/` in the game's data folder
(beside `touch_controls.json`), then start the game again.

## Make a pack

Start from [icon-pack-template.zip](icon-pack-template.zip): it holds every built-in picture under the right name.
Replace the ones you want and zip them again. A pack may hold only a few pictures; the rest stay built-in.
The zip's inner folder name is the pack's name. Importing a pack with the same name replaces it.

| File | Button |
|---|---|
| `fire.svg` | attack, when no weapon picture fits |
| `fire_melee.svg`, `fire_gun.svg`, `fire_smg.svg`, `fire_shotgun.svg` | attack with a melee weapon, pistol, SMG, shotgun |
| `fire_rifle.svg`, `fire_sniper.svg`, `fire_heavy.svg`, `fire_thrown.svg`, `fire_spray.svg` | attack with a rifle, sniper rifle, heavy weapon, thrown weapon, spray can or extinguisher |
| `sprint.svg`, `jump.svg`, `crouch.svg`, `aim.svg`, `action.svg` | on foot |
| `enter.svg`, `exit.svg` | get into and out of a vehicle |
| `gas.svg`, `brake.svg`, `h_brake.svg`, `horn.svg`, `thrust.svg` | vehicles |
| `behind.svg`, `look_l.svg`, `look_r.svg`, `camera.svg` | looking around |
| `weapon.svg`, `radio.svg`, `mission.svg`, `pause.svg` | weapon change, radio, side mission, pause |

Picture rules:

- SVG made of filled `<path>` shapes, with a `viewBox`. Convert lines (strokes), circles, rectangles, text and
  transforms to paths first ("Stroke to path" / "Object to path" in Inkscape).
- Colours are ignored: every picture is drawn white on the button.
- No background shape. A plain square behind the picture is left out; any other background hides the picture. At most 1 MB per picture and 32 MB per zip.

Share only pictures you are allowed to share, and credit their authors in the zip.
The template's pictures are from [game-icons.net](https://game-icons.net) (CC BY 3.0) or drawn for this project;
`CREDITS.md` inside it lists which.
