#pragma once
// Werkzaamheden (buitendienststelling) Eindhoven - Boxtel: geen treinen tussen Eindhoven en Tilburg / 's-Hertogenbosch,
// in plaats daarvan treinvervangende bussen Boxtel - Best - Eindhoven (data/bus/lijnntvbx.txt, "alleen werk").
// Vast per datum (iedereen in multiplayer ziet hetzelfde): ongeveer een op de vijf dagen. Test: OV_WERK=1 / OV_WERK=0.
#include <ctime>
#include <cstdlib>
#include <cstdint>

inline bool werkVandaag() {
    static int cached = -1;
    if (cached >= 0) return cached == 1;
    if (const char* e = getenv("OV_WERK")) return (cached = atoi(e) ? 1 : 0) == 1;
    time_t now = time(nullptr);
    const tm* lt = localtime(&now);
    uint32_t h = (uint32_t)(lt->tm_year + 1900) * 10000u + (lt->tm_mon + 1) * 100u + lt->tm_mday;  // bijv. 20261225
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    cached = (h % 5u) == 0 ? 1 : 0;
    return cached == 1;
}
