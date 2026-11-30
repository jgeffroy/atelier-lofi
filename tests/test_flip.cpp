// Standalone tests for the FlipFX engine
#include "../Source/FlipFX/FlipEngine.h"
#include <cstdio>
#include <vector>
#include <cmath>
using namespace flip;
static int fails = 0;
#define CHECK(c, msg) do { if (c) std::printf ("ok   %s\n", msg); else { std::printf ("FAIL %s\n", msg); ++fails; } } while (0)

struct Out { std::vector<double> l; double maxJump = 0; };
// input: 220 Hz sine with slow AM; trigger fx between t1 and t2 seconds
static Out run (Params p, int fx, double t1, double t2, double sec = 3.0, double fs = 48000, bool seq = false, uint32_t pat = 0)
{
    Engine e; e.prepare (fs); e.setParams (p);
    if (seq) e.setPattern (fx, pat);
    Out o; const int n = (int) (fs * sec); o.l.resize ((size_t) n);
    double prev = 0;
    for (int i = 0; i < n; ++i)
    {
        const double t = i / fs;
        if (! seq) { p.trig[(size_t) fx] = (t >= t1 && t < t2); e.setParams (p); }
        if (i % 256 == 0) e.setTransport (true, t * 2.0, 120.0);    // 120 BPM -> 2 beats / s
        double x = 0.5 * std::sin (2 * kPi * 220 * t) * (0.6 + 0.4 * std::sin (2 * kPi * 0.7 * t)), l = x, r = x;
        e.process (l, r);
        o.l[(size_t) i] = l;
        if (i > 0) o.maxJump = std::max (o.maxJump, std::abs (l - prev));
        prev = l;
    }
    return o;
}
static double rms (const std::vector<double>& x, double fs, double a, double b)
{
    double s = 0; int n = 0; for (int i = (int) (a * fs); i < (int) (b * fs); ++i) { s += x[(size_t) i] * x[(size_t) i]; ++n; } return std::sqrt (s / std::max (1, n));
}
// dominant frequency by zero crossings
static double zcFreq (const std::vector<double>& x, double fs, double a, double b)
{
    int z = 0; for (int i = (int) (a * fs) + 1; i < (int) (b * fs); ++i) if ((x[(size_t) i - 1] < 0) != (x[(size_t) i] < 0)) ++z; return z / 2.0 / (b - a);
}

int main()
{
    const double fs = 48000;
    Params p;
    // the largest sample-to-sample step of the clean input is 2*pi*220/48000*0.5 ~ 0.0144
    Out base = run (p, 0, 9, 9);
    std::printf ("     input max step %.4f\n", base.maxJump);
    for (int f = 0; f < kNumFx; ++f)
    {
        Params q;
        Out o = run (q, f, 1.0, 2.0);
        char m[120]; std::snprintf (m, 120, "%-9s no clicks (max step %.4f), finite", kFxNames[f], o.maxJump);
        bool fin = true; for (double v : o.l) if (! std::isfinite (v)) fin = false;
        CHECK (fin && (f == Crush || o.maxJump < 0.06), m);   // crush steps are the effect itself
    }
    {
        Params q; q.halfSpeed = 0.5; Out o = run (q, Halftime, 1.0, 2.5);
        const double f = zcFreq (o.l, fs, 1.1, 1.4);
        std::printf ("     halftime pitch %.1f Hz (input 220)\n", f);
        CHECK (std::abs (f - 110) < 8, "halftime plays an octave down");
    }
    {
        Params q; q.stopLen = 4; Out o = run (q, TapeStop, 1.0, 2.5);
        const double fA = zcFreq (o.l, fs, 1.0, 1.1), fB = zcFreq (o.l, fs, 1.3, 1.4);
        const double tail = rms (o.l, fs, 1.6, 2.4);
        std::printf ("     tape stop: %.0f Hz -> %.0f Hz, then rms %.4f\n", fA, fB, tail);
        CHECK (fB < fA * 0.6 && tail < 0.01, "tape stop slows down then stops");
    }
    {
        Params q; q.stutLen = 3; Out o = run (q, Stutter, 1.0, 2.0);  // 1/8 at 120 BPM = 0.25 s
        double err = 0, ref = 0;
        for (int i = (int) (1.5 * fs); i < (int) (1.75 * fs); ++i) { const double a = o.l[(size_t) i], b = o.l[(size_t) i + (size_t) (0.25 * fs)]; err += (a - b) * (a - b); ref += a * a; }
        std::printf ("     stutter repeat similarity %.1f dB\n", 10 * std::log10 (err / ref + 1e-12));
        CHECK (err / ref < 0.01, "stutter repeats the captured slice");
    }
    {
        Params q; q.seqOn = true;
        Out o = run (q, Gate, 0, 0, 3.0, fs, true, 0x0F0Fu);   // steps 0-3 and 8-11 on (1/16 at 120 BPM = 0.125 s)
        const double gOn = rms (o.l, fs, 1.02, 1.1), gOff = rms (base.l, fs, 1.02, 1.1);
        std::printf ("     sequencer gate: rms with gate %.3f vs input %.3f\n", gOn, gOff);
        CHECK (gOn < gOff * 0.8, "sequencer triggers the gate");
    }
    {
        Params q; q.revLen = 0; Out o = run (q, Reverse, 1.0, 1.5);
        // reversed content must match the input played backwards from the trigger point
        double err = 0, ref = 0;
        for (int k = 2000; k < 20000; ++k) { const double a = o.l[(size_t) (fs * 1.0) + (size_t) k], b = base.l[(size_t) (fs * 1.0) - (size_t) k]; err += (a - b) * (a - b); ref += b * b; }
        std::printf ("     reverse vs backwards input %.1f dB\n", 10 * std::log10 (err / ref + 1e-12));
        CHECK (err / ref < 0.01, "reverse plays the buffer backwards");
    }
    std::printf (fails ? "\n%d FAILURES\n" : "\nALL OK\n", fails);
    return fails ? 1 : 0;
}
