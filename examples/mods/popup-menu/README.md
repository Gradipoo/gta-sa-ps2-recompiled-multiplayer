# popup-menu

A list menu with four entries (car, weapons, weather, heal).

| | Open | Choose | Close |
|---|---|---|---|
| Keyboard | O | Up / Down, Enter | Backspace |
| Controller | Select + D-pad down | D-pad, Cross | Circle |
| Touch | the "Menu" button at the top | tap a row | the X |

The weather entry leaves the menu open so you can step through the types.

How it works: `ui.menu(title, items, on_select)` draws the list on the HUD and handles the keys. `on_select(index)`
runs on a pick and the menu closes unless the function returns `true`. While it is open the player is frozen so the arrow keys
do not move CJ. `hud.print("Done.", 1500)` shows free text. `pad.chord` reads the controller, `hud.button` draws the button.

Needs a running game with a loaded save, and API 0.7 (`game.api`). `mods reload` then `lua reload` after copying the folder.
