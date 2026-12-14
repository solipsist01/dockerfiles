#pragma once
// Laadscherm bij het opstarten. main zet de stappen en het hook; lange stukken werk roepen Loading::tick(f) aan
// (f = 0..1 binnen de huidige stap, of -1 als dat niet bekend is). Het hook verwerkt de Windows-berichten (het venster
// blijft reageren) en tekent het scherm hooguit ~25 keer per seconde, dus vaak aanroepen kost bijna niets.
// Alleen vanuit de hoofdthread aanroepen (OpenGL en het venster horen daar).
#include <functional>

namespace Loading {
extern std::function<void(float)> hook;
inline void tick(float frac = -1.0f) {
    if (hook) hook(frac);
}
}  // namespace Loading
