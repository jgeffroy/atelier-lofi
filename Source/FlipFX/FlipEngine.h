#pragma once

// FlipFX engine (JUCE-independent). Written from scratch.
//
// Performance multi-effect built on a rolling buffer (16 s). Ten effects, each triggered by a pad /
// automation flag, a MIDI note or its lane of a tempo-synced step sequencer (all OR-ed), with optional
// trigger quantisation.
//   time effects (one at a time, by priority): Spinback, Tape Stop (+ restart), Reverse, Scratch,
//                                              Halftime, Stutter
//   modulators (stackable, after the time stage): Gate, Filter sweep, Crush, Echo throw
// Jumps of the read head are crossfaded with a second head; entering / leaving the time stage is faded.

#include "../RetroDSP.h"
#include <array>
#include <vector>
#include <atomic>

namespace flip
{
using namespace retro;

enum Fx { Reverse = 0, TapeStop, Stutter, Halftime, Scratch, Spinback, Gate, Filter, Crush, Echo, kNumFx };
static const char* const kFxNames[kNumFx] = { "Reverse", "Tape Stop", "Stutter", "Halftime", "Scratch", "Spinback",
                                              "Gate", "Filter", "Crush", "Echo" };
// musical lengths in beats (quarter note = 1)
static const double kLenBeats[] = { 1.0 / 16, 1.0 / 8, 1.0 / 4, 1.0 / 2, 1.0, 2.0, 4.0, 8.0 };
static const char* const kLenNames[] = { "1/64", "1/32", "1/16", "1/8", "1/4", "1/2", "1 bar", "2 bars" };
constexpr int kNumLens = 8;
static const double kEchoBeats[] = { 1.0 / 4, 1.0 / 2, 3.0 / 4, 1.0, 1.5, 2.0 };
static const char* const kEchoNames[] = { "1/16", "1/8", "1/8 D", "1/4", "1/4 D", "1/2" };
static const double kQuantBeats[] = { 0.0, 1.0 / 8, 1.0 / 4, 1.0 / 2, 1.0, 4.0 };
static const char* const kQuantNames[] = { "Off", "1/32", "1/16", "1/8", "1/4", "1 bar" };
static const double kStepBeats[] = { 1.0 / 8, 1.0 / 4, 1.0 / 2 };
static const char* const kStepNames[] = { "1/32", "1/16", "1/8" };

inline double lenBeats (int i) { return kLenBeats[std::clamp (i, 0, kNumLens - 1)]; }

struct Params
{
    // global
    bool seqOn = false; int stepLen = 1; int seqSteps = 16; int quantize = 0;
    double mix = 1.0, outGainDb = 0.0; bool bypass = false;
    std::array<bool, kNumFx> trig {};
    // time effects
    int revLen = 0;                              // 0 = continuous, else kLenBeats[revLen - 1]
    int stopLen = 4, startLen = 3; double stopCurve = 0.0;     // startLen 0 = instant, else kLenBeats[startLen - 1]
    int stutLen = 3; double stutDecay = 0.0, stutPitch = 0.0, stutShrink = 0.0, stutGate = 1.0;
    double halfSpeed = 0.5; int halfLen = 6;
    int scrRate = 3; double scrDepth = 0.5;
    int spinLen = 4; double spinSpeed = 3.0;
    // modulators
    int gateRate = 2; double gateDuty = 0.5, gateSmooth = 0.2;
    int filtType = 0; double filtFrom = 18000.0, filtTo = 300.0, filtRes = 0.3; int filtLen = 5;
    double crushBits = 6.0, crushRate = 0.25, crushMix = 1.0;
    int echoTime = 2; double echoFb = 0.55, echoTone = 4000.0, echoMix = 0.6;
};

// Topology-preserving state variable filter (safe under fast modulation)
struct Svf
{
    double ic1 = 0, ic2 = 0;
    void reset() { ic1 = ic2 = 0; }
    void process (double x, double g, double k, double& lp, double& bp, double& hp)
    {
        const double a1 = 1.0 / (1.0 + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const double v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2;
        lp = v2; bp = v1; hp = x - k * v1 - v2;
    }
};

class Engine
{
public:
    void prepare (double sampleRate)
    {
        fs = sampleRate;
        bufLen = 1; while (bufLen < (int) (fs * 16.0)) bufLen <<= 1;
        for (auto& b : buf) b.assign ((size_t) bufLen, 0.0f);
        echoLen = 1; while (echoLen < (int) (fs * 4.5)) echoLen <<= 1;
        for (auto& e : echoBuf) e.assign ((size_t) echoLen, 0.0f);
        fadeStep = 1.0 / (0.004 * fs);
        reset();
    }

    void reset()
    {
        for (auto& b : buf) std::fill (b.begin(), b.end(), 0.0f);
        for (auto& e : echoBuf) std::fill (e.begin(), e.end(), 0.0f);
        w = 0; cur = -1; pendingTe = -1; tw = 0; xf = 0;
        for (auto& s : st) s = FxState();
        for (auto& f : svf) f.reset();
        echoW = 0; echoSend = 0; for (auto& l : echoLp) l = 0; crushHold[0] = crushHold[1] = 0; crushPh = 0;
        gateEnv = 1; filtWet = 0; crushWet = 0;
        prevActive.fill (false);
    }

    // host transport for this sample block
    void setTransport (bool playing, double ppq, double bpmIn) { isPlaying = playing; ppqPos = ppq; bpm = bpmIn > 1 ? bpmIn : 120.0; }
    void setParams (const Params& np) { p = np; outGain = dbToGain (p.outGainDb); }
    void setMidiHeld (int fx, bool held) { if (fx >= 0 && fx < kNumFx) midiHeld[(size_t) fx] = held; }
    void setPattern (int fx, uint32_t bits) { if (fx >= 0 && fx < kNumFx) pattern[(size_t) fx] = bits; }
    int currentStep() const { return stepNow; }
    bool fxActive (int fx) const { return st[(size_t) fx].on; }

    void process (double& l, double& r)
    {
        const double spb = fs * 60.0 / bpm;                  // samples per beat
        const double beatInc = 1.0 / spb;

        // ---- write input to the rolling buffer
        buf[0][(size_t) (w & (bufLen - 1))] = (float) l;
        buf[1][(size_t) (w & (bufLen - 1))] = (float) r;
        const double dry[2] = { l, r };

        // ---- triggers (pads | MIDI | sequencer), quantised
        const double sb = kStepBeats[std::clamp (p.stepLen, 0, 2)];
        const int steps = std::clamp (p.seqSteps, 1, 32);
        stepNow = isPlaying ? (int) std::fmod (std::floor (ppqPos / sb), (double) steps) : -1;
        if (stepNow < 0 && isPlaying) stepNow += steps;
        const double qb = kQuantBeats[std::clamp (p.quantize, 0, 5)];
        const bool gridHit = qb > 0 && isPlaying && std::floor (ppqPos / qb) != std::floor ((ppqPos - beatInc) / qb);
        for (int f = 0; f < kNumFx; ++f)
        {
            auto& S = st[(size_t) f];
            const bool seq = p.seqOn && stepNow >= 0 && ((pattern[(size_t) f] >> stepNow) & 1u);
            const bool want = p.trig[(size_t) f] || midiHeld[(size_t) f] || seq;
            if (want && ! prevActive[(size_t) f]) S.pending = true;
            if (! want) { S.pending = false; if (S.on) release (f); }
            if (S.pending && (qb <= 0 || ! isPlaying || seq || gridHit)) { S.pending = false; start (f, spb); }
            prevActive[(size_t) f] = want;
        }

        // ---- time stage: pick the active time effect by priority
        int want = -1;
        for (int f : { Spinback, TapeStop, Reverse, Scratch, Halftime, Stutter })
            if (st[(size_t) f].on || st[(size_t) f].tail) { want = f; break; }
        if (want != cur)
        {
            if (tw <= 0.0) { cur = want; xf = 0; }            // switch while silent
            pendingTe = want;
        }
        const double twTarget = (cur >= 0 && pendingTe == cur) ? 1.0 : 0.0;
        tw += std::clamp (twTarget - tw, -fadeStep, fadeStep);
        if (tw <= 0.0 && pendingTe != cur) { cur = pendingTe; xf = 0; }

        double y[2] = { dry[0], dry[1] };
        if (cur >= 0)
        {
            double t[2]; double amp = 1.0;
            runTime (cur, spb, t, amp);
            for (int c = 0; c < 2; ++c) y[c] = dry[c] + (t[c] * amp - dry[c]) * tw;
        }

        // ---- modulators
        // gate
        {
            auto& S = st[Gate];
            double target = 1.0;
            if (S.on)
            {
                const double rateBeats = lenBeats (p.gateRate);
                const double ph = std::fmod (S.elapsed * beatInc / rateBeats, 1.0);
                target = ph < std::clamp (p.gateDuty, 0.02, 0.98) ? 1.0 : 0.0;
                S.elapsed += 1.0;
            }
            const double sm = 1.0 / ((0.0003 + 0.012 * p.gateSmooth) * fs);
            gateEnv += (target - gateEnv) * std::min (1.0, sm);
            y[0] *= gateEnv; y[1] *= gateEnv;
        }
        // filter sweep
        {
            auto& S = st[Filter];
            filtWet += std::clamp ((S.on ? 1.0 : 0.0) - filtWet, -fadeStep * 0.5, fadeStep * 0.5);
            if (filtWet > 0.0)
            {
                double x = 1.0;
                if (S.on) { x = std::min (1.0, S.elapsed / std::max (1.0, lenBeats (p.filtLen) * spb)); S.elapsed += 1.0; }
                const double f0 = std::clamp (p.filtFrom, 20.0, 20000.0), f1 = std::clamp (p.filtTo, 20.0, 20000.0);
                const double fc = std::min (f0 * std::pow (f1 / f0, x), fs * 0.45);
                const double g = std::tan (kPi * fc / fs), k = 2.0 - 1.95 * std::clamp (p.filtRes, 0.0, 1.0);
                for (int c = 0; c < 2; ++c)
                {
                    double lp, bp, hp; svf[c].process (y[c], g, k, lp, bp, hp);
                    const double o = p.filtType == 0 ? lp : (p.filtType == 1 ? hp : bp);
                    y[c] += (o - y[c]) * filtWet;
                }
            }
        }
        // crush
        {
            auto& S = st[Crush];
            crushWet += std::clamp ((S.on ? 1.0 : 0.0) - crushWet, -fadeStep, fadeStep);
            if (crushWet > 0.0)
            {
                crushPh += std::clamp (p.crushRate, 0.005, 1.0);
                if (crushPh >= 1.0) { crushPh -= 1.0; crushHold[0] = y[0]; crushHold[1] = y[1]; }
                const double q = std::pow (2.0, std::clamp (p.crushBits, 1.0, 16.0) - 1.0);
                for (int c = 0; c < 2; ++c)
                {
                    const double o = std::round (crushHold[c] * q) / q;
                    y[c] += (o - y[c]) * crushWet * std::clamp (p.crushMix, 0.0, 1.0);
                }
            }
        }
        // echo throw (send only while held, tail rings out)
        {
            auto& S = st[Echo];
            echoSend += std::clamp ((S.on ? 1.0 : 0.0) - echoSend, -fadeStep, fadeStep);
            const double d = std::min ((double) echoLen - 4, kEchoBeats[std::clamp (p.echoTime, 0, 5)] * spb);
            const double a = 1.0 - std::exp (-2 * kPi * std::clamp (p.echoTone, 200.0, 20000.0) / fs);
            for (int c = 0; c < 2; ++c)
            {
                const double rp = (double) echoW - d;
                const int i0 = (int) std::floor (rp); const double fr = rp - i0;
                const double e0 = echoBuf[c][(size_t) (i0 & (echoLen - 1))], e1 = echoBuf[c][(size_t) ((i0 + 1) & (echoLen - 1))];
                const double e = e0 + (e1 - e0) * fr;
                echoLp[c] += (e - echoLp[c]) * a;
                const double fb = std::tanh (echoLp[c] * std::clamp (p.echoFb, 0.0, 0.97) * 1.0);
                echoBuf[c][(size_t) (echoW & (echoLen - 1))] = (float) (y[c] * echoSend + fb);
                y[c] += echoLp[c] * std::clamp (p.echoMix, 0.0, 1.0);
            }
            ++echoW;
        }

        // ---- mix and output
        for (int c = 0; c < 2; ++c)
        {
            double o = p.bypass ? dry[c] : (dry[c] + (y[c] - dry[c]) * std::clamp (p.mix, 0.0, 1.0)) * outGain;
            (c == 0 ? l : r) = std::clamp (o, -4.0, 4.0);
        }
        ++w;
        ppqPos += beatInc;
        for (int f : { Reverse, TapeStop, Stutter, Halftime, Scratch, Spinback }) if (st[(size_t) f].on || st[(size_t) f].tail) st[(size_t) f].elapsed += 1.0;
    }

private:
    struct FxState
    {
        bool on = false, pending = false, tail = false;
        double elapsed = 0, t0 = 0, pos = 0, v = 1, vol = 1, rate = 1, slice = 0, lp = 0;
        int repeat = 0;
    };

    double read (int c, double pos) const
    {
        pos = std::clamp (pos, (double) (w - bufLen + 4), (double) w);
        const long long i = (long long) std::floor (pos); const double f = pos - (double) i;
        auto at = [&] (long long k) { return (double) buf[c][(size_t) (k & (bufLen - 1))]; };
        const double p0 = at (i - 1), p1 = at (i), p2 = at (i + 1 > w ? w : i + 1), p3 = at (i + 2 > w ? w : i + 2);
        const double c1 = 0.5 * (p2 - p0), c2 = p0 - 2.5 * p1 + 2.0 * p2 - 0.5 * p3, c3 = 0.5 * (p3 - p0) + 1.5 * (p1 - p2);
        return ((c3 * f + c2) * f + c1) * f + p1;
    }

    void jump (double from, double rate)            // start a crossfade from the old head position
    {
        xfPos = from; xfRate = rate; xf = 1.0;
    }

    void start (int f, double spb)
    {
        auto& S = st[(size_t) f];
        S = FxState(); S.on = true; S.t0 = (double) w; S.pos = (double) w;
        switch (f)
        {
            case Stutter: S.slice = std::max (16.0, lenBeats (p.stutLen) * spb); S.rate = 1.0; break;
            case TapeStop: S.v = 1.0; break;
            case Spinback: S.v = -std::clamp (p.spinSpeed, 1.0, 8.0); break;
            default: break;
        }
        if (f == Gate || f == Filter || f == Crush || f == Echo) { S.elapsed = 0; }
        if (f < Gate && cur >= 0 && cur != f && tw > 0.0) jump (headPos, 1.0);
    }

    void release (int f)
    {
        auto& S = st[(size_t) f];
        S.on = false;
        if (f == TapeStop && p.startLen > 0) { S.tail = true; S.elapsed = 0; }   // restart phase
    }

    void runTime (int f, double spb, double* out, double& amp)
    {
        auto& S = st[(size_t) f];
        const double e = S.elapsed;
        double pos = (double) w, rate = 1.0;
        amp = 1.0;
        switch (f)
        {
            case Reverse:
            {
                if (p.revLen <= 0) pos = S.t0 - e;
                else
                {
                    const double L = std::max (64.0, lenBeats (p.revLen - 1) * spb);
                    const double k = std::fmod (e, L);
                    if (k < 1.0 && e > 0) jump (headPos, -1.0);
                    pos = S.t0 - k;
                }
                rate = -1.0;
                break;
            }
            case TapeStop:
            {
                if (S.on)
                {
                    const double T = std::max (64.0, lenBeats (p.stopLen) * spb);
                    const double x = std::min (1.0, e / T);
                    const double expo = std::pow (2.0, 1.5 * std::clamp (p.stopCurve, -1.0, 1.0));
                    S.v = std::pow (1.0 - x, expo);
                }
                else   // restart
                {
                    const double T = std::max (64.0, lenBeats (p.startLen - 1) * spb);
                    const double x = std::min (1.0, e / T);
                    S.v = std::max (S.v, std::pow (x, 1.0 / std::pow (2.0, 1.5 * std::clamp (p.stopCurve, -1.0, 1.0))));
                    if (x >= 1.0) S.tail = false;          // back at full speed: fade back to live
                }
                S.pos += S.v; pos = S.pos; rate = S.v;
                amp = std::min (1.0, std::sqrt (S.v) * 1.4);
                break;
            }
            case Stutter:
            {
                if (S.lp >= S.slice)
                {
                    jump (headPos, S.rate);
                    S.lp = 0; ++S.repeat;
                    S.vol *= 1.0 - 0.5 * std::clamp (p.stutDecay, 0.0, 1.0);
                    S.rate = std::clamp (S.rate * std::pow (2.0, std::clamp (p.stutPitch, -12.0, 12.0) / 12.0), 0.125, 4.0);
                    S.slice = std::max (16.0, S.slice * (1.0 - 0.5 * std::clamp (p.stutShrink, 0.0, 1.0)));
                }
                pos = S.t0 + S.lp; rate = S.rate;
                const double g = std::clamp (p.stutGate, 0.05, 1.0);
                const double ph = S.lp / S.slice;
                amp = S.vol * (ph < g ? 1.0 : std::max (0.0, 1.0 - (ph - g) * S.slice / (0.003 * fs)));
                S.lp += S.rate;
                break;
            }
            case Halftime:
            {
                const double L = std::max (256.0, lenBeats (p.halfLen) * spb);
                if (S.lp >= L * std::clamp (p.halfSpeed, 0.1, 1.0) && e > 0)
                {
                    jump (headPos, p.halfSpeed);
                    S.t0 = (double) w; S.lp = 0;
                }
                rate = std::clamp (p.halfSpeed, 0.1, 1.0);
                pos = S.t0 + S.lp; S.lp += rate;
                break;
            }
            case Scratch:
            {
                // the record keeps moving forward; the hand pulls it back and lets it go (lag 0 .. D)
                const double P = std::max (64.0, lenBeats (p.scrRate) * spb);
                const double D = std::clamp (p.scrDepth, 0.0, 1.0) * 0.5 * spb;
                const double ph = 2 * kPi * e / P;
                pos = (double) w - D * (0.5 - 0.5 * std::cos (ph));
                rate = 1.0 - D * 0.5 * std::sin (ph) * 2 * kPi / P;
                break;
            }
            case Spinback:
            {
                const double T = std::max (64.0, lenBeats (p.spinLen) * spb);
                const double x = std::min (1.0, e / T);
                S.v = -std::clamp (p.spinSpeed, 1.0, 8.0) * (1.0 - x) * (1.0 - x);
                S.pos += S.v; pos = S.pos; rate = S.v;
                amp = std::min (1.0, std::sqrt (std::abs (S.v)));
                break;
            }
            default: break;
        }
        headPos = pos;
        for (int c = 0; c < 2; ++c) out[c] = read (c, pos);
        if (xf > 0.0)
        {
            xfPos += xfRate;
            for (int c = 0; c < 2; ++c) out[c] = out[c] * (1.0 - xf) + read (c, xfPos) * xf;
            xf = std::max (0.0, xf - fadeStep);
        }
    }

    Params p;
    double fs = 48000, bpm = 120, ppqPos = 0; bool isPlaying = false;
    int bufLen = 1, echoLen = 1;
    std::vector<float> buf[2], echoBuf[2];
    long long w = 0, echoW = 0;
    std::array<FxState, kNumFx> st {};
    std::array<bool, kNumFx> midiHeld {}, prevActive {};
    std::array<uint32_t, kNumFx> pattern {};
    int cur = -1, pendingTe = -1, stepNow = -1;
    double tw = 0, fadeStep = 0.005, headPos = 0, xf = 0, xfPos = 0, xfRate = 1;
    Svf svf[2];
    double gateEnv = 1, filtWet = 0, crushWet = 0, crushHold[2] {}, crushPh = 0;
    double echoSend = 0, echoLp[2] {};
    double outGain = 1;
};
} // namespace flip
