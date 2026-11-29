#pragma once

// SnapShape engine (JUCE-independent). Written from scratch.
//
// Transient shaper built on a differential envelope (level-independent, no threshold needed):
//   attack measure  T = fast envelope / slow envelope (dB)      -> grows at each onset
//   sustain measure S = long-release envelope / short-release   -> grows while the sound decays
//   gain (dB) = attack x T + sustain x S, limited to the selected range, optionally gated by a threshold.
// Up to three Linkwitz-Riley bands with their own detectors (Band Link blends them with a full-band
// detector), look-ahead on the audio path, focus filters and external sidechain on the detector,
// transient saturation, separate tilt EQ for transient and sustain, listen modes, soft clipper and a
// phase-matched dry path for parallel mixing.

#include "../RetroDSP.h"
#include <array>
#include <vector>
#include <atomic>

namespace snap
{
using namespace retro;

struct Params
{
    int bands = 1;                       // 1..3
    double xover1 = 150.0, xover2 = 2500.0;
    double attack = 0.0, sustain = 0.0;  // -1..1
    int rangeIdx = 0;                    // 12 / 24 / 48 dB (also x1 / x2 / x4 on the effect)
    double attackMs = 15.0, sustainMs = 250.0;
    int shape = 1;                       // 0 sharp, 1 mid, 2 soft
    double sensitivity = 1.0;
    double thresholdDb = -90.0;          // <= -89 = off
    double lookaheadMs = 2.0;
    double stereoLink = 1.0, bandLink = 0.0;
    std::array<double, 3> bandAttack { 1.0, 1.0, 1.0 }, bandSustain { 1.0, 1.0, 1.0 };   // -2..2 multipliers
    double focusHp = 20.0, focusLp = 20000.0;
    bool externalSc = false;
    int listen = 0;                      // 0 out, 1 transient, 2 sustain, 3 delta, 4 sidechain
    double warmth = 0.0, transientTone = 0.0, sustainTone = 0.0;   // 0..1, -1..1, -1..1
    bool clipper = true;
    double outGainDb = 0.0, mix = 1.0; bool bypass = false;
};

inline void setAllpass (Biquad& b, double fs, double f, double q)
{
    const double w = 2 * kPi * std::clamp (f, 10.0, fs * 0.45) / fs, al = std::sin (w) / (2 * q), c = std::cos (w);
    b.set (1 - al, -2 * c, 1 + al, 1 + al, -2 * c, 1 - al);
}

// Linkwitz-Riley 4th-order 3-way split (phase coherent: bands sum to an allpass)
struct Crossover
{
    Biquad lp1a, lp1b, hp1a, hp1b, lp2a, lp2b, hp2a, hp2b, ap2;
    void set (double fs, double f1, double f2)
    {
        for (auto* b : { &lp1a, &lp1b }) b->lowpass (fs, f1, 0.7071);
        for (auto* b : { &hp1a, &hp1b }) b->highpass (fs, f1, 0.7071);
        for (auto* b : { &lp2a, &lp2b }) b->lowpass (fs, f2, 0.7071);
        for (auto* b : { &hp2a, &hp2b }) b->highpass (fs, f2, 0.7071);
        setAllpass (ap2, fs, f2, 0.7071);
    }
    void reset() { for (auto* b : { &lp1a, &lp1b, &hp1a, &hp1b, &lp2a, &lp2b, &hp2a, &hp2b, &ap2 }) b->reset(); }
    void split (double x, int bands, double* out)
    {
        if (bands <= 1) { out[0] = x; out[1] = out[2] = 0; return; }
        const double lo = lp1b.process (lp1a.process (x)), hi = hp1b.process (hp1a.process (x));
        if (bands == 2) { out[0] = lo; out[1] = hi; out[2] = 0; return; }
        out[0] = ap2.process (lo);
        out[1] = lp2b.process (lp2a.process (hi));
        out[2] = hp2b.process (hp2a.process (hi));
    }
};

struct Follower
{
    double e = 0, aA = 1, aR = 0.001;
    void set (double fs, double attMs, double relMs)
    {
        aA = 1.0 - std::exp (-1.0 / (std::max (0.01, attMs) * 0.001 * fs));
        aR = 1.0 - std::exp (-1.0 / (std::max (0.1, relMs) * 0.001 * fs));
    }
    void reset() { e = 0; }
    double process (double x) { e += (x > e ? aA : aR) * (x - e); return e; }
};

// Sliding-window maximum (monotonic queue): holds rectified peaks over about one period, so a steady
// low note gives a flat detector (no gain ripple, no distortion) while onsets are still seen instantly
struct SlidingMax
{
    std::vector<double> val; std::vector<long long> idx; int head = 0, tail = 0, cap = 1; long long n = 0; int win = 1;
    void init (int maxWin) { cap = maxWin + 2; val.assign ((size_t) cap, 0.0); idx.assign ((size_t) cap, 0); reset(); }
    void setWindow (int w) { win = std::clamp (w, 1, cap - 2); }
    void reset() { head = tail = 0; n = 0; }
    double process (double x)
    {
        while (tail != head && val[(size_t) ((tail - 1 + cap) % cap)] <= x) tail = (tail - 1 + cap) % cap;
        val[(size_t) tail] = x; idx[(size_t) tail] = n; tail = (tail + 1) % cap;
        while (idx[(size_t) head] <= n - win) head = (head + 1) % cap;
        ++n;
        return val[(size_t) head];
    }
};

// Detector for one band (one per channel)
struct Detector
{
    SlidingMax hold;
    Biquad pre;                  // light smoothing of the held peaks
    Follower fast, slow, longR, shortR, gate;
    void reset() { hold.reset(); pre.reset(); fast.reset(); slow.reset(); longR.reset(); shortR.reset(); gate.reset(); }
    // returns T and S in dB
    void process (double x, double& T, double& S, double& lvlDb)
    {
        const double r = std::max (0.0, pre.process (hold.process (std::abs (x))));
        const double f = fast.process (r), s = slow.process (r), l = longR.process (r), h = shortR.process (r);
        constexpr double eps = 1e-7;
        T = std::max (0.0, 20.0 * std::log10 ((f + eps) / (s + eps)));
        S = std::clamp (20.0 * std::log10 ((l + eps) / (h + eps)), 0.0, 40.0);
        lvlDb = 20.0 * std::log10 (gate.process (r) + 1e-9);
    }
};

struct MeterFrame { float inPk, outPk, gainDb[3], trans; };

class Engine
{
public:
    static constexpr double kMaxLookMs = 10.0;
    static constexpr int kMeterSize = 1024;

    void prepare (double sampleRate)
    {
        fs = sampleRate;
        const int maxLook = (int) std::ceil (kMaxLookMs * 0.001 * fs) + 4;
        for (auto& d : delay) d.init (maxLook + 8);
        for (auto& cd : det) for (auto& d : cd) d.hold.init ((int) (fs / 20.0) + 4);
        meterHop = std::max (1, (int) (fs * 0.004));
        prepared = true;
        setParams (p, true);
        reset();
    }
    int latencySamples() const { return look; }

    void reset()
    {
        for (int c = 0; c < 2; ++c)
        {
            delay[c].clear(); xo[c].reset(); xoDry[c].reset(); xoSc[c].reset(); focusHp[c].reset(); focusLp[c].reset();
            tiltTLo[c].reset(); tiltTHi[c].reset(); tiltSLo[c].reset(); tiltSHi[c].reset();
            for (int b = 0; b < 4; ++b) det[c][b].reset();
            for (int b = 0; b < 3; ++b) gSm[c][b] = 0.0;
            clipX1[c] = 0;
        }
        meterAcc = 0; mIn = mOut = mTrans = 0; for (auto& g : mGain) g = 0;
    }

    void setParams (const Params& np, bool force = false)
    {
        const bool resetNeeded = force || np.bands != p.bands;
        p = np;
        if (! prepared) return;
        bands = std::clamp (p.bands, 1, 3);
        const double f1 = std::clamp (p.xover1, 20.0, 2000.0), f2 = std::clamp (std::max (p.xover2, f1 * 1.5), 200.0, 18000.0);
        look = (int) std::lround (std::clamp (p.lookaheadMs, 0.0, kMaxLookMs) * 0.001 * fs);
        range = p.rangeIdx == 0 ? 12.0 : (p.rangeIdx == 2 ? 48.0 : 24.0);
        rangeMul = range / 12.0;              // the range also scales the effect: x1 / x2 / x4
        // detector times: band 0 (lowest) gets slower envelopes so the gain cannot follow single cycles
        const double att = std::clamp (p.attackMs, 0.5, 200.0), sus = std::clamp (p.sustainMs, 10.0, 5000.0);
        for (int c = 0; c < 2; ++c)
        {
            xo[c].set (fs, f1, f2); xoDry[c].set (fs, f1, f2); xoSc[c].set (fs, f1, f2);
            focusHp[c].highpass (fs, std::clamp (p.focusHp, 10.0, 5000.0), 0.7071);
            focusLp[c].lowpass (fs, std::clamp (p.focusLp, 200.0, 22000.0), 0.7071);
            for (int b = 0; b < 4; ++b)
            {
                // hold window ~ one period of the lowest frequency the detector sees
                const double lowest = (bands == 1 || b == 0 || b == 3) ? 40.0 : (b == 1 ? f1 : f2);
                det[c][b].hold.setWindow ((int) std::lround (fs / std::max (20.0, lowest)));
                det[c][b].pre.lowpass (fs, 2000.0, 0.5);
                det[c][b].fast.set (fs, 0.1, att * 3.0);
                det[c][b].slow.set (fs, att, att * 3.0);
                det[c][b].longR.set (fs, 2.0, sus);
                det[c][b].shortR.set (fs, 2.0, std::min (25.0, sus * 0.3));
                det[c][b].gate.set (fs, 0.5, 80.0);
            }
            // transient / sustain tilt EQ (around 1 kHz, up to +-9 dB)
            tiltTLo[c].lowShelf (fs, 250.0, -9.0 * p.transientTone); tiltTHi[c].highShelf (fs, 3000.0, 9.0 * p.transientTone);
            tiltSLo[c].lowShelf (fs, 250.0, -9.0 * p.sustainTone);   tiltSHi[c].highShelf (fs, 3000.0, 9.0 * p.sustainTone);
        }
        const double smMs = p.shape == 0 ? 0.15 : (p.shape == 2 ? 6.0 : 1.2);
        for (int b = 0; b < 3; ++b)
        {
            double ms = smMs;
            if (b == 0 && bands > 1) ms = std::max (ms, 1000.0 / (4.0 * f1));     // low band: at least a quarter period
            if (bands == 1) ms = std::max (ms, 0.6);
            gCoef[b] = 1.0 - std::exp (-1.0 / (ms * 0.001 * fs));
        }
        outGain = dbToGain (p.outGainDb);
        warmDrive = 1.0 + 5.0 * std::clamp (p.warmth, 0.0, 1.0);
        if (resetNeeded) reset();
    }

    void process (double& l, double& r, double scL, double scR)
    {
        double in[2] = { l, r };
        double sc[2] = { p.externalSc ? scL : l, p.externalSc ? scR : r };
        if (p.bypass)
        {
            for (int c = 0; c < 2; ++c) { delay[c].write ((float) in[c]); in[c] = delay[c].read ((double) look); }
            l = in[0]; r = in[1]; return;
        }

        // ---- detection (undelayed)
        double T[2][4], S[2][4], lv[2][4];
        for (int c = 0; c < 2; ++c)
        {
            double s = focusLp[c].process (focusHp[c].process (sc[c]));
            focusOut[c] = s;
            double sb[3];
            xoSc[c].split (s, bands, sb);
            for (int b = 0; b < bands; ++b) det[c][b].process (sb[b], T[c][b], S[c][b], lv[c][b]);
            det[c][3].process (s, T[c][3], S[c][3], lv[c][3]);     // full band (for Band Link)
        }
        const double link = std::clamp (p.stereoLink, 0.0, 1.0), blink = std::clamp (p.bandLink, 0.0, 1.0);
        const double thrOn = p.thresholdDb > -89.0;
        double gainDb[2][3], transW = 0.0, susW = 0.0;
        for (int c = 0; c < 2; ++c)
            for (int b = 0; b < bands; ++b)
            {
                auto mixLink = [&] (double (&a)[2][4], int bb) { const double m = std::max (a[0][bb], a[1][bb]); return a[c][bb] + (m - a[c][bb]) * link; };
                double t = mixLink (T, b), s = mixLink (S, b);
                if (bands > 1) { t += (mixLink (T, 3) - t) * blink; s += (mixLink (S, 3) - s) * blink; }
                double g = (p.attack * p.bandAttack[(size_t) b] * t + 1.6 * p.sustain * p.bandSustain[(size_t) b] * s) * p.sensitivity * rangeMul;
                if (thrOn)
                {
                    const double L = std::max (lv[0][b], lv[1][b]);
                    g *= std::clamp ((L - p.thresholdDb) / 6.0 + 0.5, 0.0, 1.0);
                }
                gainDb[c][b] = std::clamp (g, -range, range);
                transW = std::max (transW, std::clamp (t * p.sensitivity / 12.0, 0.0, 1.0));
                susW = std::max (susW, std::clamp (s * p.sensitivity / 12.0, 0.0, 1.0));
            }

        // ---- audio (delayed by the look-ahead)
        double out[2], dryOut[2];
        float gm[3] = { 0, 0, 0 };
        for (int c = 0; c < 2; ++c)
        {
            delay[c].write ((float) in[c]);
            const double x = delay[c].read ((double) look);
            double xb[3], xd[3];
            xo[c].split (x, bands, xb);
            xoDry[c].split (x, bands, xd);
            double y = 0.0, d = 0.0;
            for (int b = 0; b < bands; ++b)
            {
                gSm[c][b] += (gainDb[c][b] - gSm[c][b]) * gCoef[b];
                double v = xb[b] * dbToGain (gSm[c][b]);
                if (p.warmth > 0.0)
                {
                    const double w = std::clamp (p.warmth, 0.0, 1.0) * transW;
                    const double s = std::tanh (v * warmDrive) / warmDrive;
                    v += (s - v) * w;
                }
                y += v; d += xd[b];
                if (std::abs (gSm[c][b]) > std::abs (gm[b])) gm[b] = (float) gSm[c][b];
            }
            // transient / sustain tone
            const double yt = tiltTHi[c].process (tiltTLo[c].process (y));
            const double ys = tiltSHi[c].process (tiltSLo[c].process (y));
            if (p.transientTone != 0.0) y += (yt - y) * transW;
            if (p.sustainTone != 0.0) y += (ys - y) * susW * (1.0 - transW);
            out[c] = y; dryOut[c] = d;
        }

        for (int c = 0; c < 2; ++c)
        {
            double y = out[c];
            switch (p.listen)
            {
                case 1: y *= transW; break;
                case 2: y *= (1.0 - transW); break;
                case 3: y -= dryOut[c]; break;
                case 4: y = focusOut[c]; break;
                default: break;
            }
            y *= outGain;
            if (p.clipper && p.listen != 4) y = softClip (y, c);
            double o = p.listen == 0 ? dryOut[c] * outGain + (y - dryOut[c] * outGain) * std::clamp (p.mix, 0.0, 1.0) : y;
            (c == 0 ? l : r) = std::clamp (o, -4.0, 4.0);   // safety: never beyond +12 dBFS
        }

        // ---- metering
        mIn = std::max (mIn, (float) std::max (std::abs (in[0]), std::abs (in[1])));
        mOut = std::max (mOut, (float) std::max (std::abs (l), std::abs (r)));
        mTrans = std::max (mTrans, (float) transW);
        for (int b = 0; b < 3; ++b) if (std::abs (gm[b]) > std::abs (mGain[b])) mGain[b] = gm[b];
        if (++meterAcc >= meterHop)
        {
            const int w = meterWrite.load (std::memory_order_relaxed);
            meter[(size_t) (w & (kMeterSize - 1))] = { mIn, mOut, { mGain[0], mGain[1], mGain[2] }, mTrans };
            meterWrite.store (w + 1, std::memory_order_release);
            meterAcc = 0; mIn = mOut = mTrans = 0; for (auto& g : mGain) g = 0;
        }
    }

    // meter ring (read by the UI)
    std::array<MeterFrame, kMeterSize> meter {};
    std::atomic<int> meterWrite { 0 };
    int activeBands() const { return bands; }

private:
    // soft clipper: linear up to -3 dBFS, smooth knee to a 0 dBFS ceiling
    double softClip (double x, int) const
    {
        const double a = std::abs (x), k = 0.708;
        if (a <= k) return x;
        const double over = (a - k) / (1.0 - k);
        const double y = k + (1.0 - k) * std::tanh (over);
        return x < 0 ? -y : y;
    }

    Params p;
    bool prepared = false;
    double fs = 48000;
    int bands = 1, look = 0;
    double range = 24, rangeMul = 2, outGain = 1, warmDrive = 1;
    std::array<double, 3> gCoef { 0.1, 0.1, 0.1 };
    DelayBuf delay[2];
    Crossover xo[2], xoDry[2], xoSc[2];
    Biquad focusHp[2], focusLp[2], tiltTLo[2], tiltTHi[2], tiltSLo[2], tiltSHi[2];
    Detector det[2][4];
    double gSm[2][3] {};
    double focusOut[2] {};
    double clipX1[2] {};
    int meterHop = 192, meterAcc = 0;
    float mIn = 0, mOut = 0, mTrans = 0, mGain[3] {};
};
} // namespace snap
