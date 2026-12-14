#pragma once
// Prestatiemeter (F3): per onderdeel de tijd op de processor (CPU) en op de videokaart (GPU, timer-queries),
// gemiddeld over een seconde. OV_PROF=bestand schrijft elke seconde een regel (tests).
#include "../engine/gl.h"
extern long long g_drawCalls;  // renderer.cpp
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

namespace Prof {

struct Section {
    std::string name;
    double cpuAcc = 0, gpuAcc = 0;  // ms opgeteld in deze seconde
    double cpu = 0, gpu = 0;        // gemiddelde ms per frame (vorige seconde)
    bool hasGpu = false;
};

struct State {
    bool on = false;          // overlay zichtbaar
    bool gpuOk = false;       // timer-queries beschikbaar
    std::vector<Section> s;
    int frames = 0;
    double secT = 0, fps = 0, frameMs = 0;
    long long draws = 0, drawsAcc = 0, lastDraws = 0;   // drawMesh-aanroepen per frame
    FILE* log = nullptr;
    // GPU: per frame paren tijdstempels, uitgelezen een paar frames later
    static const int RING = 4, MAXQ = 64;
    GLuint q[RING][MAXQ] = {};
    int qn[RING] = {}, qsec[RING][MAXQ / 2] = {};
    int ring = 0;
    bool qInit = false;
};
inline State& st() { static State s; return s; }
inline double nowMs() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

inline int index(const char* name) {
    State& S = st();
    for (size_t i = 0; i < S.s.size(); i++)
        if (S.s[i].name == name) return (int)i;
    S.s.push_back({name});
    return (int)S.s.size() - 1;
}
inline bool active() { return st().on || st().log; }

inline void gpuStamp(int sec, bool begin) {
    State& S = st();
    if (!S.gpuOk || !active()) return;
    if (!S.qInit) {
        for (int r = 0; r < State::RING; r++) glGenQueries(State::MAXQ, S.q[r]);
        S.qInit = true;
    }
    int r = S.ring;
    if (S.qn[r] >= State::MAXQ) return;
    if (begin && S.qn[r] % 2 != 0) return;
    if (!begin && S.qn[r] % 2 != 1) return;
    if (begin) S.qsec[r][S.qn[r] / 2] = sec;
    glQueryCounter(S.q[r][S.qn[r]++], GL_TIMESTAMP);
}

// Meet een blok code; gpu = ook de videokaarttijd (alleen voor teken-onderdelen, niet genest)
struct Scope {
    int i;
    double t0;
    bool gpu;
    Scope(const char* name, bool gpu_ = false) : i(index(name)), t0(nowMs()), gpu(gpu_) {
        if (gpu) gpuStamp(i, true);
    }
    ~Scope() {
        if (gpu) gpuStamp(i, false);
        st().s[i].cpuAcc += nowMs() - t0;
        if (gpu) st().s[i].hasGpu = true;
    }
};

// aan het eind van elk frame
inline void endFrame(double frameMs) {
    State& S = st();
    S.frames++;
    S.drawsAcc += g_drawCalls;
    g_drawCalls = 0;
    if (S.gpuOk && S.qInit) {
        // het oudste vak in de ring uitlezen (RING-1 frames geleden geschreven)
        int r = (S.ring + 1) % State::RING;
        for (int k = 0; k + 1 < S.qn[r]; k += 2) {
            GLuint64 a = 0, b = 0;
            glGetQueryObjectui64v(S.q[r][k], GL_QUERY_RESULT, &a);
            glGetQueryObjectui64v(S.q[r][k + 1], GL_QUERY_RESULT, &b);
            if (b > a) S.s[S.qsec[r][k / 2]].gpuAcc += (double)(b - a) / 1e6;
        }
        S.qn[r] = 0;
        S.ring = r;
    }
    double t = nowMs();
    if (S.secT == 0) S.secT = t;
    if (t - S.secT >= 1000.0 && S.frames > 0) {
        double sec = (t - S.secT) / 1000.0;
        S.fps = S.frames / sec;
        S.frameMs = 1000.0 / std::max(1.0, S.fps);
        for (Section& x : S.s) {
            x.cpu = x.cpuAcc / S.frames;
            x.gpu = x.gpuAcc / S.frames;
            x.cpuAcc = x.gpuAcc = 0;
        }
        long long dr = S.drawsAcc / S.frames;
        if (S.log) {
            fprintf(S.log, "fps %.1f frame %.1f ms draws %lld |", S.fps, S.frameMs, dr);
            for (const Section& x : S.s) fprintf(S.log, " %s %.2f/%.2f", x.name.c_str(), x.cpu, x.gpu);
            fprintf(S.log, "\n");
            fflush(S.log);
        }
        S.lastDraws = dr;
        S.drawsAcc = 0;
        S.frames = 0;
        S.secT = t;
    }
    (void)frameMs;
}

}  // namespace Prof
