// [sa] A small question over the running game: a title, a line, one or two answers, gone by itself after some seconds. Nothing stops and
// no menu opens. Answers: a tap or a click on a button, D-pad right (yes) / left (no) as the game's own conversations have them, or one
// key for yes. While it is up those two pad buttons, that key and a finger that starts on a button are the card's, not the game's.
// A card that only leads somewhere is answered by its key, a tap, or D-pad right held; the game keeps the pad.
// Control command `askcard`: its state, its buttons' places, `askcard demo` (tools/quicksave_live.py).
#pragma once

#include "platform/touch/touch.h"

#include <cstdint>
#include <functional>
#include <string>

namespace ui::askcard
{
    struct Ask
    {
        std::string title, text, yes, no; // English texts (ui/gametext.h), looked up where they are drawn
        int key = 0;                      // the key for yes, 0: none. Its owner asks answerYes() when it is pressed
        double seconds = 10.0;
        std::function<void()> onYes;      // main thread
        // Only leads somewhere: no buttons, small and at the top, the pad and the keys stay the game's. A tap or a click on it is onYes; `text` names the way there
        // and a keyboard (`text`, {0} the key) or a pad (`textPad`, {0} the button, which is held), `textTouch` is shown on a touchscreen
        bool leads = false;
        bool stays = false; // until hideCard(): after a while it is one small line
        std::string textTouch, textPad;
    };

    void showCard(Ask ask);  // any thread; replaces the one that is up
    void hideCard();         // any thread
    bool cardUp();           // any thread
    bool answerYes();    // main thread: false when no card is up
    void takePad(uint16_t &btns); // game thread, each pad poll: the report, active low
    bool cardFinger(const touch::Finger &f); // main thread; true: it is the card's
    void install();
    void draw();         // main thread, inside the Dear ImGui frame; nothing is done while no card is up
}
