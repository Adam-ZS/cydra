#pragma once

class UI;

namespace webui {
// Phone control panel. Starts its own AP, serves a dashboard at
// http://192.168.4.1/ and runs deauth / beacon jobs while the page polls.
void control(UI &ui);
// Clear cached SD mount state so the next SD access remounts the card.
void sdReleased();
}
