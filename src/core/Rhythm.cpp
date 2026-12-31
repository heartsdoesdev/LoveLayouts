#include "Rhythm.hpp"
#include <algorithm>
#include <cmath>

namespace love {
namespace {
constexpr int kHop = 256;

// How well a beat grid of this tempo lines up with the onset envelope.
double combScore(std::vector<float> const& env, double period, double* bestPhase) {
    constexpr int kPhases = 48;
    double best = -1;
    for (int p = 0; p < kPhases; ++p) {
        double phase = period * p / kPhases, sum = 0;
        int n = 0;
        for (double pos = phase; pos + 2 < env.size(); pos += period, ++n) {
            size_t i = static_cast<size_t>(pos);
            double f = pos - i;
            sum += env[i] * (1 - f) + env[i + 1] * f;
        }
        if (n) sum /= n;
        if (sum > best) { best = sum; if (bestPhase) *bestPhase = phase; }
    }
    return best;
}
}

Analysis analyze(std::vector<float> const& mono, int sr) {
    Analysis out;
    if (sr <= 0) return out;
    out.length = double(mono.size()) / sr;
    size_t const frames = mono.size() / kHop;
    if (frames < 64) return out;
    double const fps = double(sr) / kHop;

    // Loudness rises in three bands (kick / body / hats) make up the onset envelope.
    float const aLow = 1.f - std::exp(-2.f * 3.14159265f * 160.f / sr);
    float const aMid = 1.f - std::exp(-2.f * 3.14159265f * 2500.f / sr);
    float low = 0, mid = 0, prev[3] = {0, 0, 0};
    std::vector<float> flux(frames), loud(frames);
    for (size_t f = 0; f < frames; ++f) {
        float e[3] = {0, 0, 0}, total = 0;
        for (int i = 0; i < kHop; ++i) {
            float s = mono[f * kHop + i];
            low += aLow * (s - low);
            mid += aMid * (s - mid);
            float b[3] = {low, mid - low, s - mid};
            for (int k = 0; k < 3; ++k) e[k] += b[k] * b[k];
            total += s * s;
        }
        for (int k = 0; k < 3; ++k) {
            float l = std::log1p(1000.f * e[k] / kHop);
            flux[f] += std::max(0.f, l - prev[k]) * (k == 0 ? 1.5f : 1.f);
            prev[k] = l;
        }
        loud[f] = std::sqrt(total / kHop);
    }

    // Remove the slow-moving average so only peaks are left.
    std::vector<double> pre(frames + 1, 0);
    for (size_t i = 0; i < frames; ++i) pre[i + 1] = pre[i] + flux[i];
    int const w = int(fps * 0.2);
    std::vector<float> env(frames);
    double mean = pre[frames] / frames;
    for (size_t i = 0; i < frames; ++i) {
        size_t a = i > size_t(w) ? i - w : 0, b = std::min(frames, i + w + 1);
        env[i] = std::max(0.0, flux[i] - (pre[b] - pre[a]) / (b - a));
    }
    // Slight blur, so live-played songs still line up with a fixed grid.
    std::vector<float> soft(frames);
    for (size_t i = 0; i < frames; ++i)
        soft[i] = 0.5f * env[i] + 0.25f * (env[i ? i - 1 : 0] + env[std::min(frames - 1, i + 1)]);

    // Coarse tempo by autocorrelation, leaning towards ordinary tempos.
    double bestBpm = 120, best = -1;
    for (double bpm = 70; bpm <= 200; bpm += 0.5) {
        double score = 0;
        for (int mult : {1, 2, 4}) {
            double lag = fps * 60 / bpm * mult, s = 0;
            size_t L = size_t(lag);
            double fr = lag - L;
            if (L + 1 >= frames) continue;
            size_t n = frames - L - 1;
            for (size_t i = 0; i < n; ++i)
                s += soft[i] * (soft[i + L] * (1 - fr) + soft[i + L + 1] * fr);
            score += s / n;
        }
        double o = std::log2(bpm / 135.0);
        score *= std::exp(-0.5 * o * o / 0.36);
        if (score > best) { best = score; bestBpm = bpm; }
    }
    // Fine tempo and beat position.
    double phase = 0, fineBest = -1, fine = bestBpm;
    for (double bpm = bestBpm - 1.5; bpm <= bestBpm + 1.5; bpm += 0.02) {
        double p, s = combScore(soft, fps * 60 / bpm, &p);
        if (s > fineBest) { fineBest = s; fine = bpm; phase = p; }
    }
    double whole = std::round(fine), p;
    double s = combScore(soft, fps * 60 / whole, &p);
    if (std::abs(whole - fine) < 0.25 && s > fineBest * 0.93) { fine = whole; phase = p; }
    out.bpm = fine;
    out.firstBeat = phase / fps;

    int const reach = std::max(1, int(fps * 0.05));
    float const thresh = float(mean * 0.6 + 0.15);
    for (size_t i = reach; i + reach < frames; ++i) {
        if (env[i] < thresh) continue;
        if (*std::max_element(env.begin() + (i - reach), env.begin() + (i + reach + 1)) == env[i]) {
            out.onsets.push_back(i / fps);
            i += reach;
        }
    }

    size_t const step = std::max<size_t>(1, size_t(fps * Analysis::kEnergyStep));
    for (size_t i = 0; i < frames; i += step) {
        float sum = 0; size_t n = 0;
        for (; n < step && i + n < frames; ++n) sum += loud[i + n];
        out.energy.push_back(sum / n);
    }
    float top = *std::max_element(out.energy.begin(), out.energy.end());
    if (top > 0) for (auto& e : out.energy) e /= top;
    return out;
}
}
