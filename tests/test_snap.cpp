// Standalone tests for the SnapShape engine
#include "../Source/SnapShape/SnapEngine.h"
#include <cstdio>
#include <vector>
#include <cmath>
using namespace snap;
static int fails = 0;
#define CHECK(c, msg) do { if (c) std::printf ("ok   %s\n", msg); else { std::printf ("FAIL %s\n", msg); ++fails; } } while (0)

// synthetic drum: 4 hits per second, sine body + noise click, exponential decay
static std::vector<double> drums (double fs, double sec, double amp, double bodyHz = 70.0)
{
    std::vector<double> x ((size_t) (fs * sec)); Rng r; r.s = 5;
    for (size_t i = 0; i < x.size(); ++i)
    {
        const double t = std::fmod (i / fs, 0.25);
        const double env = std::exp (-t / 0.12), click = std::exp (-t / 0.004);
        x[i] = amp * (0.7 * env * std::sin (2 * kPi * bodyHz * t) + 0.5 * click * r.next());
    }
    return x;
}
struct Res { double peakDb, tailDb; };
// average level of the first 8 ms after each hit vs 100-200 ms after, output relative to input (dB)
static Res measure (const Params& p, double fs, double amp, double bodyHz = 70.0)
{
    auto x = drums (fs, 3.0, amp, bodyHz);
    Engine e; e.prepare (fs); e.setParams (p); e.reset();
    const int L = e.latencySamples();
    std::vector<double> y (x.size());
    for (size_t i = 0; i < x.size(); ++i) { double a = x[i], b = x[i]; e.process (a, b, 0, 0); y[i] = a; }
    double pi = 0, po = 0, ti = 0, to = 0;
    for (size_t i = (size_t) fs; i + (size_t) L < x.size(); ++i)
    {
        const double t = std::fmod (i / fs, 0.25);
        const double xi = x[i] * x[i], yo = y[i + (size_t) L] * y[i + (size_t) L];
        if (t < 0.008) { pi += xi; po += yo; }
        if (t > 0.10 && t < 0.20) { ti += xi; to += yo; }
    }
    return { 10 * std::log10 (po / pi), 10 * std::log10 (to / ti) };
}

int main()
{
    const double fs = 48000;
    {
        Params p; p.clipper = false;
        Res r0 = measure (p, fs, 0.3);
        std::printf ("     neutral: attack %.2f dB, tail %.2f dB\n", r0.peakDb, r0.tailDb);
        CHECK (std::abs (r0.peakDb) < 0.2 && std::abs (r0.tailDb) < 0.2, "neutral settings are transparent");
        for (int range = 0; range < 3; ++range)
        {
            p.rangeIdx = range;
            p.attack = 1; p.sustain = 0; Res a = measure (p, fs, 0.05);
            p.attack = -1; Res b = measure (p, fs, 0.05);
            p.attack = 0; p.sustain = 1; Res c = measure (p, fs, 0.05);
            p.sustain = -1; Res d = measure (p, fs, 0.05);
            std::printf ("     range %d: attack +100%% -> %+.1f dB | -100%% -> %+.1f dB | sustain +100%% tail %+.1f dB | -100%% tail %+.1f dB\n",
                         range, a.peakDb, b.peakDb, c.tailDb, d.tailDb);
        }
        p = Params(); p.clipper = false; p.attack = 1;
        Res lo = measure (p, fs, 0.02), hi = measure (p, fs, 0.5);
        std::printf ("     level independence: -34 dBFS hit %+.2f dB, -6 dBFS hit %+.2f dB\n", lo.peakDb, hi.peakDb);
        CHECK (std::abs (lo.peakDb - hi.peakDb) < 1.0, "attack boost independent of level");
        CHECK (lo.peakDb > 6.0, "attack +100 % boosts the onset by > 6 dB");
        p.attack = 0; p.sustain = -1; Res s = measure (p, fs, 0.2);
        CHECK (s.tailDb < -8.0, "sustain -100 % cuts the tail by > 8 dB");
        p = Params(); p.clipper = false; p.thresholdDb = -20; p.attack = 1;
        Res g1 = measure (p, fs, 0.02);   // below threshold
        CHECK (std::abs (g1.peakDb) < 1.0, "threshold: quiet hits untouched");
    }
    {
        // phase-matched parallel: 3 bands, effect neutral, mix 50 % must null against the delayed input
        Params p; p.bands = 3; p.mix = 0.5; p.clipper = false;
        auto x = drums (fs, 1.0, 0.3);
        Engine e; e.prepare (fs); e.setParams (p); e.reset();
        const int L = e.latencySamples();
        std::vector<double> y (x.size());
        for (size_t i = 0; i < x.size(); ++i) { double a = x[i], b = x[i]; e.process (a, b, 0, 0); y[i] = a; }
        // compare with the crossover-allpassed input: run a second engine at mix 0
        p.mix = 0.0; Engine e2; e2.prepare (fs); e2.setParams (p); e2.reset();
        double err = 0, ref = 0;
        for (size_t i = 0; i < x.size(); ++i) { double a = x[i], b = x[i]; e2.process (a, b, 0, 0); err += (a - y[i]) * (a - y[i]); ref += a * a; }
        std::printf ("     3-band mix 50 %% vs dry path: %.1f dB (latency %d)\n", 10 * std::log10 (err / ref + 1e-30), L);
        CHECK (err / ref < 1e-6, "multiband dry/wet is phase matched");
        // multiband: attack on the high band only should leave the 70 Hz body alone
        p = Params(); p.bands = 2; p.xover1 = 300; p.attack = 1; p.bandAttack = { 0.0, 1.0, 1.0 }; p.clipper = false;
        Res r = measure (p, fs, 0.3);
        std::printf ("     2 bands, attack on highs only: onset %+.1f dB, tail %+.1f dB\n", r.peakDb, r.tailDb);
    }
    {
        Rng rng; rng.s = 31; bool finite = true; double pk = 0;
        for (int round = 0; round < 60; ++round)
        {
            Params q;
            q.bands = 1 + (int) (rng.uniform() * 3); q.xover1 = 40 + 900 * rng.uniform(); q.xover2 = 1000 + 9000 * rng.uniform();
            q.attack = rng.next(); q.sustain = rng.next(); q.rangeIdx = (int) (rng.uniform() * 3);
            q.attackMs = 0.5 + 100 * rng.uniform(); q.sustainMs = 10 + 2000 * rng.uniform(); q.shape = (int) (rng.uniform() * 3);
            q.sensitivity = 0.25 + 3.75 * rng.uniform(); q.thresholdDb = rng.uniform() > 0.5 ? -90 : -80 + 80 * rng.uniform();
            q.lookaheadMs = 10 * rng.uniform(); q.stereoLink = rng.uniform(); q.bandLink = rng.uniform();
            for (int b = 0; b < 3; ++b) { q.bandAttack[(size_t) b] = 2 * rng.next(); q.bandSustain[(size_t) b] = 2 * rng.next(); }
            q.focusHp = 10 + 2000 * rng.uniform(); q.focusLp = 300 + 20000 * rng.uniform(); q.externalSc = rng.uniform() > 0.7;
            q.listen = (int) (rng.uniform() * 5); q.warmth = rng.uniform(); q.transientTone = rng.next(); q.sustainTone = rng.next();
            q.clipper = rng.uniform() > 0.3; q.outGainDb = -12 + 24 * rng.uniform(); q.mix = rng.uniform();
            const double sr = rng.uniform() > 0.5 ? 44100 : 96000;
            auto x = drums (sr, 0.5, 0.9);
            Engine e; e.prepare (sr); e.setParams (q); e.reset();
            for (size_t i = 0; i < x.size(); ++i)
            {
                double a = x[i], b = -x[i]; e.process (a, b, x[i] * 0.5, x[i] * 0.5);
                if (! std::isfinite (a) || ! std::isfinite (b)) finite = false;
                pk = std::max (pk, std::max (std::abs (a), std::abs (b)));
                if (i == x.size() / 2) { q.bands = 1 + (int) (rng.uniform() * 3); q.lookaheadMs = 10 * rng.uniform(); e.setParams (q); }
            }
        }
        std::printf ("     random rounds peak %.2f\n", pk);
        CHECK (finite, "random parameters: finite output");
    }
    std::printf (fails ? "\n%d FAILURES\n" : "\nALL OK\n", fails);
    return fails ? 1 : 0;
}
