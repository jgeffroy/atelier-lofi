#pragma once

// SampleGrade 2 engine (JUCE-independent). Written from scratch, calibrated on measurements of two
// late-90s phrase samplers (sweeps, level staircases, bursts, idle noise and drum breaks recorded
// through the real units). Not derived from any manufacturer code.
//
// Measured structure, reproduced here (everything runs at an oversampled rate, x4 at 44.1/48 kHz):
//   input gain -> asymmetric hard clip (ADC / input stage) -> anti-alias filter (elliptic, scaled to the
//   grade rate; lets a little aliasing through just above Nyquist) -> sampling at the grade rate
//   -> optional PCM bit depth -> adaptive ADPCM codec (constant SNR, transient crunch)
//   -> playback: interpolation to the DAC rate (none / linear / cubic) -> zero-order hold at the DAC rate
//      with no reconstruction filter (images left in, band-limited edges) -> output analog low-pass
//   -> idle noise and hum -> decimation to the host rate -> dry/wet, level.
// No dynamic compression was found on the measured units.

#include "../RetroDSP.h"
#include <array>
#include <vector>

namespace grade2
{
using retro::Biquad;
using retro::OnePoleLP;
using retro::Rng;
using retro::kPi;
using retro::dbToGain;

// normalised analog elliptic prototypes (passband edge = 1 rad/s), sections {zero, pole w0, pole Q}
struct AASection { double wz, w0, Q; };
struct AAProto { int n; double dc; AASection s[4]; };
static const AAProto kAAHifi     { 3, 0.966051, { { 5.844195, 0.481939, 0.658739 }, { 2.243746, 0.828229, 1.835709 }, { 1.718928, 1.021678, 7.291539 } } };
static const AAProto kAASteep    { 3, 0.891251, { { 4.346645, 0.426057, 0.784764 }, { 1.735109, 0.816796, 2.757595 }, { 1.374822, 0.998034, 12.169027 } } };
static const AAProto kAAGentle2  { 1, 0.891251, { { 17.641657, 1.050847, 0.958994 } } };
static const AAProto kAAGentle2b { 1, 0.966051, { { 7.719695, 1.396690, 0.838457 } } };
static const AAProto kAAGentle   { 1, 0.891251, { { 9.937627, 1.052647, 0.964396 } } };
static const AAProto kAAMed4     { 2, 0.944061, { { 5.893547, 0.627092, 0.718077 }, { 2.527665, 1.031015, 3.264731 } } };
static const AAProto kAABrick8   { 4, 0.966051, { { 5.699933, 0.392888, 0.652216 }, { 2.117126, 0.699032, 1.657357 }, { 1.523132, 0.914469, 4.198569 }, { 1.355883, 1.009582, 15.736812 } } };

enum Interp { InterpNone = 0, InterpLinear, InterpCubic };

struct ModeDef
{
    const char* name;
    double R, D;            // grade (sampling) rate, DAC rate
    int interp;             // R -> D interpolation
    const AAProto* aa; double aaRatio;   // anti-alias prototype and passband edge / R
    double levels;          // ADPCM magnitude levels (0 = codec off)
    double outLpHz; int outLpOrder;      // output analog low-pass
    double clipPos, clipNeg;             // clip levels (linear, at 0 dB input gain)
    double levelDb;         // measured output level of the unit (for "authentic level")
    double noiseDb, noiseLowShare;       // idle noise (dBFS, input-referred) and share of it below 200 Hz
};

static const ModeDef kModes[] =
{
    { "A: Hi-Fi (31.25 kHz)",     31250.0,  31250.0, InterpNone,   &kAAHifi,     0.48, 10, 14500.0, 2, 1.0, 0.60,  -5.0, -59.0, 0.40 },
    { "A: Standard (15.63 kHz)",  15625.0,  15625.0, InterpNone,   &kAASteep,    0.53,  8, 24000.0, 1, 1.0, 0.60,  -7.7, -59.0, 0.40 },
    { "A: Lo-Fi 1 (7.81 kHz)",     7812.5,  15625.0, InterpLinear, &kAASteep,    0.53,  8, 24000.0, 1, 1.0, 0.60, -11.4, -58.5, 0.50 },
    { "A: Lo-Fi 2 (3.91 kHz)",     3906.25, 15625.0, InterpLinear, &kAASteep,    0.50,  6, 24000.0, 1, 1.0, 0.60,  -7.1, -61.5, 0.60 },
    { "B: Standard (44.1 kHz)",   44100.0,  44100.0, InterpNone,   &kAAHifi,     0.45, 64, 30000.0, 1, 1.0, 0.80,   1.2, -48.0, 0.75 },
    { "B: Long (22.05 kHz)",      22050.0,  22050.0, InterpNone,   &kAAGentle2,  0.36, 24, 30000.0, 1, 1.0, 0.80,   1.2, -48.0, 0.75 },
    { "B: Lo-Fi (11.025 kHz)",    11025.0,  22050.0, InterpNone,   &kAAGentle2b, 0.36, 12, 22000.0, 1, 1.0, 0.80,   1.2, -48.0, 0.75 },
};
constexpr int kNumModes = (int) (sizeof (kModes) / sizeof (kModes[0]));

struct Params
{
    int mode = 1;
    // input
    double inGainDb = 0.0, clipDb = 0.0, clipAsym = -1.0 /* -1 = mode */, clipSoft = 0.0;
    // anti-alias
    int aaSlope = 0;              // 0 mode, 1 off, 2 gentle, 3 medium, 4 steep, 5 brick
    double aaFreq = 1.0;          // x cutoff
    double aliasing = 0.0;        // 0..1 extra unfiltered blend
    // sampling and codec
    double rateMul = 1.0;         // x grade rate
    double bits = 16.0;           // PCM bit depth before the codec (4..16)
    double codecLevels = -1.0;    // -1 = mode, 0 = off, 2..64
    double codecAdapt = 1.0;      // x adaptation speed
    // playback
    int interp = -1;              // -1 = mode
    double images = 1.0;          // 0 filtered .. 1 raw hold .. 2 exaggerated
    double outLpHz = -1.0;        // -1 = mode
    double lowCutHz = 10.0;
    // noise
    double noiseDb = -200.0;      // <= -199 = mode value; else absolute (input-referred)
    double hum = 0.0; bool hum60 = false;
    // output
    bool authenticLevel = false;
    double outGainDb = 0.0, mix = 1.0; bool bypass = false;
};

// Linear-phase FIR resampler (integer factor), odd length -> integer delay of kTaps/2 base samples
struct Resampler
{
    static constexpr int kHalfTaps = 16;     // base-rate samples on each side
    int os = 4, N = 129;
    std::vector<double> h, upBuf, dnBuf; int upPos = 0, dnPos = 0;
    void init (int factor)
    {
        os = factor; N = 2 * kHalfTaps * os + 1;
        h.assign ((size_t) N, 0.0);
        const double fc = 0.5 / os * 0.955, beta = 9.0, M = (N - 1) / 2.0;
        auto i0 = [] (double x) { double s = 1, t = 1; for (int k = 1; k < 40; ++k) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; } return s; };
        double sum = 0;
        for (int n = 0; n < N; ++n)
        {
            const double m = n - M, r = m / M;
            const double sinc = m == 0 ? 2 * fc : std::sin (2 * kPi * fc * m) / (kPi * m);
            h[(size_t) n] = sinc * i0 (beta * std::sqrt (std::max (0.0, 1 - r * r))) / i0 (beta);
            sum += h[(size_t) n];
        }
        for (auto& v : h) v /= sum;
        upBuf.assign ((size_t) (2 * N), 0.0); dnBuf.assign ((size_t) (2 * N), 0.0); upPos = dnPos = 0;
    }
    void reset() { std::fill (upBuf.begin(), upBuf.end(), 0.0); std::fill (dnBuf.begin(), dnBuf.end(), 0.0); upPos = dnPos = 0; }
    // push one base sample, produce os oversampled samples (polyphase: phase k uses taps k, k+os, ...)
    void up (double x, double* out)
    {
        const int L = 2 * kHalfTaps + 1;
        upBuf[(size_t) upPos] = x; upBuf[(size_t) (upPos + L)] = x; upPos = (upPos + 1) % L;
        for (int k = 0; k < os; ++k)
        {
            double s = 0;
            for (int j = 0, n = k; n < N; ++j, n += os) s += h[(size_t) n] * upBuf[(size_t) (upPos + L - 1 - j)];
            out[k] = s * os;
        }
    }
    double down (const double* in)
    {
        for (int k = 0; k < os; ++k) { dnBuf[(size_t) dnPos] = in[k]; dnBuf[(size_t) (dnPos + N)] = in[k]; dnPos = (dnPos + 1) % N; }
        double s = 0;
        for (int n = 0; n < N; ++n) s += h[(size_t) n] * dnBuf[(size_t) (dnPos + N - 1 - n)];
        return s;
    }
};

// Jayant-style adaptive ADPCM with M magnitude levels (first-order predictor)
struct Adpcm
{
    double pred = 0.0, step = 0.01;
    std::array<double, 64> mult {}; int M = 8;
    void configure (double levels, double adapt)
    {
        M = std::clamp ((int) std::lround (levels), 2, 64);
        const int lo = M / 2;
        for (int m = 0; m < M; ++m)
        {
            const double base = m < lo ? 0.92 : 1.15 + (2.6 - 1.15) * (M - lo > 1 ? (double) (m - lo) / (M - lo - 1) : 1.0);
            mult[(size_t) m] = std::exp (std::log (base) * adapt);
        }
    }
    void reset() { pred = 0.0; step = 0.01; }
    double process (double v)
    {
        const double d = v - pred;
        const int m = std::min (M - 1, (int) (std::abs (d) / step));
        const double q = (m + 0.5) * step * (d < 0 ? -1.0 : 1.0);
        pred = std::clamp (pred + q, -1.0, 1.0);
        step = std::clamp (step * mult[(size_t) m], 1e-5, 0.5);
        return pred;
    }
};

class Engine
{
public:
    void prepare (double sampleRate)
    {
        fs = sampleRate;
        os = fs <= 50000.0 ? 4 : (fs <= 100000.0 ? 2 : 1);
        fos = fs * os;
        for (auto& r : rs) r.init (os);
        dryLen = 4096;
        for (auto& d : dry) d.assign ((size_t) dryLen, 0.0);
        prepared = true;
        setParams (p, true);
        reset();
    }

    int latencySamples() const { return latency; }

    void reset()
    {
        for (int c = 0; c < 2; ++c)
        {
            rs[c].reset(); ch[c].clearState(); ch[c].codec.reset();
            for (auto& b : ch[c].aa) b.reset();
            for (auto& b : ch[c].recon) b.reset();
            ch[c].outLp1.reset(); ch[c].outLp2.reset(); ch[c].lowCut.reset(); ch[c].noiseLow.reset(); ch[c].noiseHi.reset();
            std::fill (dry[c].begin(), dry[c].end(), 0.0);
        }
        rng[0].s = 0x1234567u; rng[1].s = 0x89ABCDEu;
        dryPos = 0; humPhase = 0; fade = 0.0;
    }

    void setParams (const Params& np, bool force = false)
    {
        const bool structural = force || np.mode != p.mode || np.aaSlope != p.aaSlope || np.interp != p.interp;
        p = np;
        if (! prepared) return;
        md = &kModes[std::clamp (p.mode, 0, kNumModes - 1)];

        R = md->R * std::clamp (p.rateMul, 0.1, 4.0);
        D = std::max (R, md->D * std::clamp (p.rateMul, 0.1, 4.0));
        D = std::min (D, fos * 0.45);
        R = std::min (R, D);
        incR = R / fos; incD = D / fos;
        interp = p.interp < 0 ? md->interp : std::clamp (p.interp, 0, 2);
        if (D <= R * 1.0001) interp = InterpNone;

        // input stage
        inGain = dbToGain (p.inGainDb);
        const double asym = p.clipAsym < 0 ? 1.0 - md->clipNeg / md->clipPos : std::clamp (p.clipAsym, 0.0, 0.95);
        clipP = md->clipPos * dbToGain (p.clipDb); clipN = clipP * (1.0 - asym);
        soft = std::clamp (p.clipSoft, 0.0, 1.0);

        // anti-alias filter
        const AAProto* proto = md->aa;
        switch (p.aaSlope) { case 1: proto = nullptr; break; case 2: proto = &kAAGentle; break; case 3: proto = &kAAMed4; break;
                             case 4: proto = &kAASteep; break; case 5: proto = &kAABrick8; break; default: break; }
        aaN = 0; aaGain = 1.0;
        if (proto != nullptr)
        {
            const double fc = std::min (md->aaRatio * R * std::clamp (p.aaFreq, 0.1, 4.0), fos * 0.45);
            aaN = proto->n; aaGain = std::sqrt (proto->dc);   // centre the passband ripple on 0 dB
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < aaN; ++i) analog2 (ch[c].aa[(size_t) i], proto->s[i], fc);
        }
        alias = std::clamp (p.aliasing, 0.0, 1.0);

        // codec
        codecLv = p.codecLevels < 0 ? md->levels : p.codecLevels;
        codecOn = codecLv >= 1.5;
        for (auto& c : ch) c.codec.configure (codecLv, std::clamp (p.codecAdapt, 0.1, 6.0));
        qStep = p.bits >= 15.99 ? 0.0 : 2.0 / std::pow (2.0, std::clamp (p.bits, 1.0, 16.0));

        // playback
        images = std::clamp (p.images, 0.0, 3.0);
        const double lp = p.outLpHz > 0 ? p.outLpHz : md->outLpHz;
        for (auto& c : ch)
        {
            for (int i = 0; i < 3; ++i) c.recon[(size_t) i].lowpass (fos, std::min (0.45 * D, fos * 0.45), kButterQ[i]);
            if (md->outLpOrder >= 2 && p.outLpHz <= 0) c.outLp2.lowpass (fos, std::min (lp, fos * 0.45), 0.7071);
            else c.outLp2.set (1, 0, 0, 1, 0, 0);
            if (md->outLpOrder >= 2 && p.outLpHz <= 0) c.outLp1.a = 1.0; else c.outLp1.set (fos, std::min (lp, fos * 0.45));
            if (lp >= 29000.0) c.outLp1.a = 1.0;
            c.lowCut.highpass (fs, std::max (5.0, p.lowCutHz), 0.7071);
            c.noiseLow.lowpass (fs, 150.0, 0.7071);
            c.noiseHi.lowpass (fs, std::min (lp, fs * 0.45), 0.7071);
        }

        // noise and hum (input-referred, before the mode level)
        const double nDb = p.noiseDb <= -199.0 ? md->noiseDb : p.noiseDb;
        const double nTot = nDb <= -120.0 ? 0.0 : dbToGain (nDb);
        noiseLow = nTot * std::sqrt (md->noiseLowShare) * 4.5;         // compensates the narrow band of the low-pass
        noiseHi = nTot * std::sqrt (1.0 - md->noiseLowShare) * 1.0;
        humAmp = 0.03 * std::clamp (p.hum, 0.0, 1.0) * (1.0 + 30.0 * nTot);
        humInc = (p.hum60 ? 60.0 : 50.0) / fs;

        level = p.authenticLevel ? dbToGain (md->levelDb) : 1.0;
        outGain = dbToGain (p.outGainDb);

        // latency: resampler + mean hold / interpolation delay + band-limited edge (1 oversampled sample)
        const double holdDelay = 0.5 / R + (interp == InterpLinear ? 1.0 / R : interp == InterpCubic ? 2.0 / R : 0.0) + (D > R ? 0.5 / D : 0.0);
        // plus the low-frequency group delay of the minimum-phase filters (anti-alias, output low-pass)
        double gd = 0.0;
        for (int i = 0; i < aaN; ++i) gd += groupDelay (ch[0].aa[(size_t) i]);
        gd += groupDelay (ch[0].outLp2);
        if (ch[0].outLp1.a < 1.0) gd += (1.0 - ch[0].outLp1.a) / ch[0].outLp1.a;
        latency = (os > 1 ? 2 * Resampler::kHalfTaps : 0) + (int) std::lround (fs * holdDelay + (1.0 + gd) / os);
        if (structural) fade = 0.0;
    }

    void process (double& l, double& r)
    {
        double in[2] = { l, r };
        double dr[2];
        for (int c = 0; c < 2; ++c)
        {
            dry[c][(size_t) dryPos] = in[c];
            dr[c] = dry[c][(size_t) ((dryPos - latency + dryLen * 4) % dryLen)];
        }
        dryPos = (dryPos + 1) % dryLen;
        if (p.bypass) { l = dr[0]; r = dr[1]; return; }

        double y[2];
        for (int c = 0; c < 2; ++c)
        {
            double hi[4], out[4];
            if (os > 1) rs[c].up (in[c], hi); else hi[0] = in[c];
            for (int k = 0; k < os; ++k) out[k] = runOs (ch[c], hi[k]);
            y[c] = os > 1 ? rs[c].down (out) : out[0];
        }

        // idle noise / hum (analog output), low cut, level, mix
        humPhase += humInc; if (humPhase >= 1) humPhase -= 1;
        const double hum = humAmp * (std::sin (2 * kPi * humPhase) + 0.35 * std::sin (6 * kPi * humPhase));
        if (fade < 1.0) fade = std::min (1.0, fade + 1.0 / (0.03 * fs));
        for (int c = 0; c < 2; ++c)
        {
            auto& C = ch[c];
            double v = y[c];
            if (noiseLow > 0 || noiseHi > 0) v += C.noiseLow.process (rng[c].next()) * noiseLow + C.noiseHi.process (rng[c].next()) * noiseHi;
            v += hum;
            v = C.lowCut.process (v) * level * fade;
            const double o = (dr[c] + (v - dr[c]) * std::clamp (p.mix, 0.0, 1.0)) * outGain;
            (c == 0 ? l : r) = o;
        }
    }

    double gradeRate() const { return R; }
    double dacRate() const { return D; }
    double codecLevelsUsed() const { return codecOn ? codecLv : 0.0; }
    int oversampling() const { return os; }

private:
    static constexpr double kButterQ[3] = { 0.5176380902, 0.7071067812, 1.9318516526 };

    struct Chan
    {
        std::array<Biquad, 4> aa; std::array<Biquad, 3> recon;
        OnePoleLP outLp1; Biquad outLp2, lowCut, noiseLow, noiseHi;
        Adpcm codec;
        double xPrev = 0, phR = 0, phD = 0;
        double s0 = 0, s1 = 0, s2 = 0, s3 = 0;     // R-rate history (newest = s0)
        double held = 0, pendingStep = 0, pendingTau = 0; bool pending = false;
        double outPrev = 0;
        void clearState() { xPrev = phR = phD = 0; s0 = s1 = s2 = s3 = 0; held = pendingStep = pendingTau = 0; pending = false; outPrev = 0; }
    };

    // analog section (s^2 + wz^2) / (s^2 + w0/Q s + w0^2), scaled to fc and DC-normalised, bilinear at fos
    void analog2 (Biquad& b, const AASection& s, double fc)
    {
        const double wc = 2 * kPi * fc;
        const double K = wc / std::tan (std::min (wc / (2 * fos), 1.55));  // prewarp at fc
        const double wz = s.wz * wc, w0 = s.w0 * wc, Q = s.Q;
        const double gn = (w0 * w0) / (wz * wz);
        const double b0 = gn * (K * K + wz * wz), b1 = gn * 2 * (wz * wz - K * K), b2 = b0;
        const double a0 = K * K + w0 / Q * K + w0 * w0, a1 = 2 * (w0 * w0 - K * K), a2 = K * K - w0 / Q * K + w0 * w0;
        b.set (b0, b1, b2, a0, a1, a2);
    }

    // group delay (oversampled samples) of a biquad at 200 Hz, by phase difference
    double groupDelay (const Biquad& b) const
    {
        auto ph = [&] (double f)
        {
            const double w = 2 * kPi * f / fos;
            const double nr = b.b0 + b.b1 * std::cos (w) + b.b2 * std::cos (2 * w), ni = -b.b1 * std::sin (w) - b.b2 * std::sin (2 * w);
            const double dr = 1.0 + b.a1 * std::cos (w) + b.a2 * std::cos (2 * w), di = -b.a1 * std::sin (w) - b.a2 * std::sin (2 * w);
            return std::atan2 (ni, nr) - std::atan2 (di, dr);
        };
        const double f1 = 150.0, f2 = 250.0;
        double d = ph (f2) - ph (f1);
        while (d > kPi) d -= 2 * kPi;
        while (d < -kPi) d += 2 * kPi;
        return -d / (2 * kPi * (f2 - f1) / fos);
    }

    double clip (double x) const
    {
        if (soft > 0.0)
        {
            const double c = x > 0 ? clipP : clipN;
            const double h = std::abs (x) / c;
            const double hard = std::min (h, 1.0), sft = std::tanh (h);
            return (x > 0 ? 1 : -1) * c * (hard + (sft - hard) * soft);
        }
        return std::clamp (x, -clipN, clipP);
    }

    double runOs (Chan& C, double x)
    {
        // input stage
        x = clip (x * inGain);
        // anti-alias (with optional unfiltered blend)
        double a = x;
        if (aaN > 0)
        {
            for (int i = 0; i < aaN; ++i) a = C.aa[(size_t) i].process (a);
            a *= aaGain;
            a += (x - a) * alias;
        }

        // ---- sampling at R (fractional instant interpolated between oversampled samples)
        C.phR += incR;
        if (C.phR >= 1.0)
        {
            C.phR -= 1.0;
            const double frac = 1.0 - C.phR / incR;              // position of the instant between xPrev and a
            double s = C.xPrev + (a - C.xPrev) * frac;
            if (qStep > 0) s = std::round (s / qStep) * qStep;
            s = std::clamp (s, -1.0, 1.0);
            if (codecOn) s = C.codec.process (s);
            C.s3 = C.s2; C.s2 = C.s1; C.s1 = C.s0; C.s0 = s;
        }
        C.xPrev = a;

        // ---- DAC events at D: value from the R stream
        double out = C.held;
        bool stepNow = false; double stepVal = 0, tau = 0;
        C.phD += incD;
        if (C.phD >= 1.0)
        {
            C.phD -= 1.0;
            tau = C.phD / incD;                                   // time since the event (oversampled samples)
            double v;
            const double t = std::clamp (C.phR / incR * incR, 0.0, 1.0);   // fraction of R period elapsed
            switch (interp)
            {
                case InterpLinear: v = C.s1 + (C.s0 - C.s1) * t; break;
                case InterpCubic:
                {
                    const double p0 = C.s3, p1 = C.s2, p2 = C.s1, p3 = C.s0;
                    v = p1 + 0.5 * t * (p2 - p0 + t * (2 * p0 - 5 * p1 + 4 * p2 - p3 + t * (3 * (p1 - p2) + p3 - p0)));
                    break;
                }
                default: v = C.s0; break;
            }
            stepVal = v - C.held; C.held = v; stepNow = true;
        }

        // band-limited hold (polyBLEP, one oversampled sample of delay)
        double y = C.outPrev;                       // sample n-1 (old value at that time)
        if (stepNow)
        {
            const double sigma = 1.0 - tau;          // time from n-1 to the event
            y += stepVal * (1.0 - sigma) * (1.0 - sigma) * 0.5;
        }
        if (C.pending) { y += -C.pendingStep * (1.0 - C.pendingTau) * (1.0 - C.pendingTau) * 0.5; C.pending = false; }
        if (stepNow) { C.pending = true; C.pendingStep = stepVal; C.pendingTau = tau; }
        C.outPrev = out + (stepNow ? stepVal : 0.0);
        double raw = y;

        // reconstruction (images) control
        double filt = raw;
        for (auto& b : C.recon) filt = b.process (filt);
        double v = filt + (raw - filt) * images;
        // output analog low-pass
        v = C.outLp1.process (C.outLp2.process (v));
        return v;
    }

    Params p;
    const ModeDef* md = &kModes[1];
    bool prepared = false;
    double fs = 48000, fos = 192000; int os = 4;
    Resampler rs[2];
    Chan ch[2];
    std::vector<double> dry[2]; int dryLen = 4096, dryPos = 0;
    Rng rng[2];
    double R = 15625, D = 15625, incR = 0.1, incD = 0.1; int interp = 0;
    double inGain = 1, clipP = 1, clipN = 0.6, soft = 0;
    int aaN = 0; double aaGain = 1, alias = 0;
    double codecLv = 8; bool codecOn = true; double qStep = 0;
    double images = 1;
    double noiseLow = 0, noiseHi = 0, humAmp = 0, humInc = 0, humPhase = 0;
    double level = 1, outGain = 1, fade = 1;
    int latency = 0;
};
} // namespace grade2
