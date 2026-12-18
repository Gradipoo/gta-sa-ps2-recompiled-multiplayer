# Touch button icons

The action icons on the on-screen touch buttons come from [game-icons.net](https://game-icons.net), licensed under
[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/).
Changes: recoloured, resized, drawn from their paths at run time (`look_l` is mirrored).

| Button job (file) | Icon on game-icons.net | Author |
|---|---|---|
| enter | car-door | Delapouite |
| exit | exit-door | Delapouite |
| fire | punch | Lorc |
| sprint | sprint | Lorc |
| jump | drawn for this project | - |
| gas | speedometer | Delapouite |
| brake | stop-sign | Delapouite |
| thrust | afterburn | Lorc |
| h_brake | gear-stick | Delapouite |
| aim | reticule | Lorc |
| behind | anticlockwise-rotation | Delapouite |
| crouch | drawn for this project | - |
| horn | megaphone | Delapouite |
| action | histogram | Delapouite |
| weapon | pistol-gun | John Colburn |
| look_l | look-at | Delapouite |
| look_r | look-at | Delapouite |
| mission | flag-objective | Delapouite |
| camera | video-camera | Delapouite |
| pause | pause-button | Guard13007 |
| radio | radio-tower | Delapouite |
| fire_melee | baseball-bat | Delapouite |
| fire_gun | pistol-gun | John Colburn |
| fire_smg | uzi | Delapouite |
| fire_shotgun | sawed-off-shotgun | Delapouite |
| fire_rifle | ak47 | Skoll |
| fire_sniper | winchester-rifle | Skoll |
| fire_heavy | rocket-flight | Lorc |
| fire_thrown | grenade | Lorc |
| fire_spray | aerosol | Lorc |

## Swapping an icon

- Without building: put `<job>.svg` in a `touch_icons` folder beside `touch_controls.json` and restart the game.
- In the source: replace the file in this folder, update the table above and build.

Only `<path>` shapes are drawn, in one colour; transforms are ignored. game-icons.net SVGs work as they are
(take the version with no background square).
