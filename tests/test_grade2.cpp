// Standalone tests for the SampleGrade 2 engine
#include "../Source/SampleGrade2/Grade2Engine.h"
#include <cstdio>
#include <vector>
#include <cmath>
using namespace grade2;
static int fails = 0;
#define CHECK(c, msg) do { if (c) std::printf ("ok   %s\n", msg); else { std::printf ("FAIL %s\n", msg); ++fails; } } while (0)

static double tone (const Params& p, double f, double amp, double fs, double* h2 = nullptr)
{
    Engine e; e.prepare (fs); e.setParams (p); e.reset();
    const int n = (int) (fs * 0.6), a = (int) (fs * 0.3);
    double re = 0, im = 0, r2 = 0, i2 = 0, wsum = 0;
    for (int i = 0; i < n; ++i)
    {
        double x = amp * std::sin (2 * kPi * f * i / fs), l = x, r = x; e.process (l, r);
        if (i >= a)
        {
            const double w = 0.5 - 0.5 * std::cos (2 * kPi * (i - a) / (n - a - 1)); wsum += w;
            re += l * w * std::cos (2 * kPi * f * i / fs); im += l * w * std::sin (2 * kPi * f * i / fs);
            r2 += l * w * std::cos (4 * kPi * f * i / fs); i2 += l * w * std::sin (4 * kPi * f * i / fs);
        }
    }
    if (h2) *h2 = std::sqrt (r2 * r2 + i2 * i2) / std::sqrt (re * re + im * im);
    return 20 * std::log10 (2 * std::sqrt (re * re + im * im) / wsum / amp);
}

int main()
{
    for (double fs : { 44100.0, 48000.0, 96000.0 })
    {
        // latency: dry/wet null at low frequency with the codec off
        Params p; p.mode = 0; p.codecLevels = 0; p.noiseDb = -150; p.lowCutHz = 5;
        Engine e; e.prepare (fs); e.setParams (p); e.reset();
        std::vector<double> x ((size_t) fs), wet (x.size()), dry (x.size());
        for (size_t i = 0; i < x.size(); ++i) x[i] = 0.3 * std::sin (2 * kPi * 300 * i / fs);
        for (size_t i = 0; i < x.size(); ++i) { double l = x[i], r = x[i]; e.process (l, r); wet[i] = l; }
        int best = 0; double bc = -1;
        for (int d = 0; d < 200; ++d)
        {
            double c = 0; for (size_t i = 20000; i < 40000; ++i) c += wet[i] * x[i - (size_t) d];
            if (c > bc) { bc = c; best = d; }
        }
        char msg[96]; std::snprintf (msg, 96, "fs %.0f: latency %d vs measured %d", fs, e.latencySamples(), best);
        CHECK (std::abs (best - e.latencySamples()) <= 2, msg);
    }
    {
        Params p; p.noiseDb = -150; p.codecLevels = 0;
        std::printf ("     1 kHz gain per mode (dB):");
        for (int m = 0; m < kNumModes; ++m) { p.mode = m; std::printf (" %.2f", tone (p, 1000, 0.1, 44100)); }
        std::printf ("\n");
        p.mode = 1; CHECK (tone (p, 9500, 0.1, 44100) < -18.0, "A Standard: anti-alias above 9.5 kHz");
        p.mode = 3; CHECK (tone (p, 2500, 0.1, 44100) < -25.0, "A Lo-Fi 2: anti-alias above 2.5 kHz");
        p.mode = 1; double h2; tone (p, 1000, 0.95, 44100, &h2); CHECK (h2 > 0.01, "asymmetric clip near 0 dBFS adds H2");
        p.inGainDb = 12; tone (p, 1000, 0.5, 44100, &h2); std::printf ("     +12 dB drive H2 %.1f %%\n", 100 * h2); CHECK (h2 > 0.05, "drive adds strong H2");
    }
    {
        Rng rng; rng.s = 99; bool finite = true; double pk = 0;
        for (int round = 0; round < 60; ++round)
        {
            Params q;
            q.mode = (int) (rng.uniform() * kNumModes); q.inGainDb = -24 + 60 * rng.uniform(); q.clipDb = -24 + 30 * rng.uniform();
            q.clipAsym = rng.uniform() > 0.5 ? -1 : rng.uniform() * 0.95; q.clipSoft = rng.uniform();
            q.aaSlope = (int) (rng.uniform() * 6); q.aaFreq = 0.25 + 1.75 * rng.uniform(); q.aliasing = rng.uniform();
            q.rateMul = 0.25 + 1.75 * rng.uniform(); q.bits = 2 + 14 * rng.uniform(); q.codecLevels = rng.uniform() > 0.3 ? 2 + 62 * rng.uniform() : (rng.uniform() > 0.5 ? 0 : -1);
            q.codecAdapt = 0.25 + 3.75 * rng.uniform(); q.interp = (int) (rng.uniform() * 4) - 1; q.images = 3 * rng.uniform();
            q.outLpHz = rng.uniform() > 0.5 ? -1 : 1000 + 21000 * rng.uniform(); q.lowCutHz = 5 + 300 * rng.uniform();
            q.noiseDb = rng.uniform() > 0.5 ? -200 : -100 + 70 * rng.uniform(); q.hum = rng.uniform(); q.hum60 = rng.uniform() > 0.5;
            q.authenticLevel = rng.uniform() > 0.5; q.mix = rng.uniform(); q.outGainDb = -12 + 12 * rng.uniform();
            const double fs = rng.uniform() > 0.66 ? 96000 : (rng.uniform() > 0.5 ? 48000 : 44100);
            Engine e; e.prepare (fs); e.setParams (q); e.reset();
            for (int i = 0; i < (int) (fs * 0.3); ++i)
            {
                double x = 0.8 * std::sin (2 * kPi * 180 * i / fs) * std::sin (2 * kPi * 2 * i / fs) + 0.2 * rng.next(), l = x, r = -x;
                e.process (l, r);
                if (! std::isfinite (l) || ! std::isfinite (r)) finite = false;
                pk = std::max (pk, std::max (std::abs (l), std::abs (r)));
                if (i == (int) (fs * 0.15)) { q.mode = (int) (rng.uniform() * kNumModes); q.rateMul = 0.25 + 1.75 * rng.uniform(); e.setParams (q); }
            }
        }
        std::printf ("     random rounds peak %.2f\n", pk);
        CHECK (finite, "random parameters: finite output");
        CHECK (pk < 8.0, "random parameters: bounded output");
    }
    std::printf (fails ? "\n%d FAILURES\n" : "\nALL OK\n", fails);
    return fails ? 1 : 0;
}
