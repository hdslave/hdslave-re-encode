// SPDX-License-Identifier: MIT
//
// Measuring pitches in what the plug-in plays. It calls sin() and cos() rarely, or the tests would take long on the
// SP-16's processor in QEMU.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace measure
{

constexpr double kTwoPi = 6.28318530717958647693;

// How much of a frequency there is, 0 .. 1 of a full sine. `w` is in radians per frame.
inline double strength(const std::vector<double>& x, double w)
{
    const double turn = 2.0 * std::cos(w);
    double a = 0.0, b = 0.0;
    for (const double v : x)
    {
        const double c = v + turn * a - b;
        b = a;
        a = c;
    }
    return 2.0 * std::sqrt(std::max(a * a + b * b - turn * a * b, 0.0)) / static_cast<double>(x.size());
}

inline double tone(const std::vector<float>& x, size_t from, size_t to, double hertz, double rate = 44100.0)
{
    return strength(std::vector<double>(x.begin() + static_cast<std::ptrdiff_t>(from), x.begin() + static_cast<std::ptrdiff_t>(to)),
                    kTwoPi * hertz / rate);
}

// The strongest of the pitches base * 2^(k * step / 1200) for k = first .. last, as k. A transform finds the place, and
// only the pitches there are measured one by one.
inline int strongest(const std::vector<float>& x, size_t from, size_t to, double base, double step, int first, int last, double rate = 44100.0)
{
    const size_t n = to - from;
    std::vector<double> y(n);
    double c = 1.0, s = 0.0;
    const double dc = std::cos(kTwoPi / static_cast<double>(n)), ds = std::sin(kTwoPi / static_cast<double>(n));
    for (size_t i = 0; i < n; ++i)
    {
        y[i] = x[from + i] * (0.5 - 0.5 * c);
        const double next = c * dc - s * ds;
        s = s * dc + c * ds;
        c = next;
    }
    size_t size = 1;
    while (size < 2 * n)
        size *= 2;
    std::vector<double> re(size, 0.0), im(size, 0.0);
    std::copy(y.begin(), y.end(), re.begin());
    for (size_t i = 1, j = 0; i < size; ++i)
    {
        size_t bit = size / 2;
        for (; j & bit; bit /= 2)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(re[i], re[j]);
    }
    for (size_t half = 1; half < size; half *= 2)
    {
        const double wc = std::cos(kTwoPi / static_cast<double>(2 * half)), ws = std::sin(kTwoPi / static_cast<double>(2 * half));
        double tc = 1.0, ts = 0.0;
        for (size_t k = 0; k < half; ++k)
        {
            for (size_t i = k; i < size; i += 2 * half)
            {
                const double a = re[i + half] * tc - im[i + half] * ts, b = re[i + half] * ts + im[i + half] * tc;
                re[i + half] = re[i] - a;
                im[i + half] = im[i] - b;
                re[i] += a;
                im[i] += b;
            }
            const double next = tc * wc - ts * ws;
            ts = ts * wc + tc * ws;
            tc = next;
        }
    }
    const auto hertz = [&](int k) { return base * std::pow(2.0, k * step / 1200.0); };
    const double bins = static_cast<double>(size) / rate;
    size_t top = static_cast<size_t>(hertz(first) * bins);
    double most = -1.0;
    for (size_t i = top; i <= static_cast<size_t>(hertz(last) * bins) + 1; ++i)
        if (const double power = re[i] * re[i] + im[i] * im[i]; power > most)
        {
            most = power;
            top = i;
        }
    const auto place = [&](double at) { return static_cast<int>(std::floor(1200.0 * std::log2(std::max(at, 0.5) / bins / base) / step)); };
    const int low = std::min(std::max(place(static_cast<double>(top) - 1.0) - 1, first), last);
    const int high = std::max(std::min(place(static_cast<double>(top) + 1.0) + 2, last), first);
    int at = low;
    most = -1.0;
    for (int k = low; k <= high; ++k)
        if (const double t = strength(y, kTwoPi * hertz(k) / rate); t > most)
        {
            most = t;
            at = k;
        }
    return at;
}

} // namespace measure
