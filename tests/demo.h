// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// A four-bar input for listening. Keep the diagnostic source in host.h unchanged:
// timing, level and regression checks still compare against that signal.
#pragma once

#include "host.h"

namespace
{
struct Demo
{
    static constexpr int bpm = 128, rate = 44100, frames = rate * 60 * 16 / bpm;
    Audio loop;

    Demo()
    {
        loop.l.resize(frames);
        loop.r.resize(frames);
        Rng noise{0x61e4b329u};
        const auto hit = [&](int step, double lateMs, double duration, double level, double pan, auto sound) {
            const int begin = static_cast<int>(std::lround(step * frames / 64.0 + lateMs * rate / 1000.0));
            const int length = static_cast<int>(rate * duration);
            for (int i = 0; i < length; ++i)
            {
                const double edge = std::min({1.0, i / 28.0, (length - i) / 300.0});
                const double v = level * edge * sound(i / double(rate));
                const auto at = static_cast<size_t>((frames + begin + i) % frames);
                loop.l[at] += static_cast<float>(v * (1.0 - pan));
                loop.r[at] += static_cast<float>(v * (1.0 + pan));
            }
        };
        const auto sine = [](double turns) { return std::sin(2 * kPi * turns); };
        // A short pitch drop into G, then a low, breathing offbeat. Let the last beat fall away.
        for (int beat = 0; beat < 15; ++beat)
        {
            const double accent = beat % 4 == 0 ? 1.0 : beat % 2 == 0 ? 0.96 : 0.91;
            hit(beat * 4, 0, 0.39, 0.52 * accent, 0, [&](double t) {
                const double phase = 49 * t + 1.33 * (1 - std::exp(-82 * t)) + 0.63 * (1 - std::exp(-20 * t));
                const double body = sine(phase) + 0.18 * sine(2 * phase + 0.08) + 0.07 * sine(3 * phase);
                return std::tanh(1.68 * body * std::exp(-11.8 * t)) + 0.22 * noise.bipolar() * std::exp(-710 * t);
            });
            hit(beat * 4 + 1, 10, 0.34, 0.125 * accent, 0, [&](double t) {
                const double phase = 49 * t + beat * 0.19;
                return std::sin(kPi * t / 0.34) * (sine(phase) + 0.38 * sine(2 * phase) + 0.28 * sine(73.42 * t));
            });
        }
        // Short closed hats with gaps and quieter pickups, and a dry rim on the back of the beat.
        for (int step : {2, 6, 10, 14, 18, 22, 25, 26, 34, 38, 42, 45, 46, 50, 54, 58, 63})
        {
            const bool ghost = step % 2;
            double prev = 0.0;
            hit(step, ghost ? 15 : 3 + noise.bipolar() * 3, 0.14, ghost ? 0.031 : step % 8 == 2 ? 0.083 : 0.059,
                ghost ? -0.32 : 0.18, [&](double t) {
                    const double sample = noise.bipolar(), bright = sample - prev;
                    prev = sample;
                    return (bright + 0.24 * sine(6173 * t) * sine(2371 * t)) * std::exp(-(step == 46 ? 33 : 80) * t);
                });
        }
        for (int step : {4, 12, 20, 36, 44, 52, 60})
            hit(step, 8 + noise.bipolar() * 2, 0.14, step == 44 ? 0.069 : 0.093, -0.12, [&](double t) {
                return (sine(406 * t) + 0.61 * sine(713 * t)) * std::exp(-57 * t) + 0.75 * noise.bipolar() * std::exp(-110 * t);
            });
        // A low FM strike and its answer. The velocity also opens the upper partials.
        struct Strike { int step; double hz, velocity, pan; };
        for (const Strike s : {Strike{3, 196, 0.95, -0.13}, {9, 146.83, 0.59, 0.19}, {15, 196, 0.38, 0.09},
                               {19, 196, 0.86, -0.09}, {26, 207.65, 0.53, 0.12}, {31, 98, 0.87, -0.05},
                               {35, 196, 1.0, -0.13}, {41, 146.83, 0.58, 0.12}, {51, 196, 0.84, -0.08}, {57, 98, 0.88, 0.02}})
            hit(s.step, s.step % 2 ? 11 : -2, 0.76, 0.173 * s.velocity, s.pan, [&](double t) {
                const double p = s.hz * t, fm = 0.56 * s.velocity * sine(1.497 * p) * std::exp(-28 * t);
                const double body = (sine(p + fm) + 0.33 * sine(2.004 * p + 0.41 * fm) + 0.11 * sine(4.91 * p)) *
                                    std::exp(-t * (17 - 8 * s.velocity));
                const double ring = (0.21 * sine(1.498 * p + fm) + 0.13 * sine(2.017 * p) + 0.08 * sine(3.51 * p)) *
                                    (1 - std::exp(-33 * t)) * std::exp(-4.8 * t);
                return (1 - std::exp(-800 * t)) * (body + ring);
            });
    }
    void operator()(int64_t frame, float& left, float& right) const
    {
        const size_t i = static_cast<size_t>(frame % frames);
        left = loop.l[i];
        right = loop.r[i];
    }
};
} // namespace
