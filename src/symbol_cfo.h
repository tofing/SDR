#pragma once

#include "freq_sync.h"
#include <cmath>
#include <complex>
#include <cstddef>
#include <vector>

namespace sdr {

struct SymbolOffset {
    std::size_t start = 0;
    double score = 0;
    double radians = 0;  // сдвиг фазы на один символ
    bool found() const { return score >= 0.60; }
};

// Сравниваем соседние блоки по L символов после стробирования.
// Общая энергия двух половин ограничивает метрику диапазоном [0, 1].
inline SymbolOffset scanRepeats(const std::vector<std::complex<double>>& symbols) {
    constexpr std::size_t length = PREAMBLE_HALF_SYMS;
    double bestMatch = 0;
    SymbolOffset best;
    if (length > symbols.size() / 2) return best;
    for (std::size_t d = 0; d <= symbols.size() - 2 * length; ++d) {
        double energy = 0;
        std::complex<double> cross{};
        for (std::size_t k = d; k < d + length; ++k) {
            const auto a = symbols[k], b = symbols[k + length];
            energy += std::norm(a) + std::norm(b);
            cross += std::conj(a) * b;
        }
        if (energy <= 0) continue;
        const double score = 4 * std::norm(cross) / (energy * energy);
        if (score < 0.60) continue;
        // Повтор иногда продолжается в начале текста. Уточняем границу
        // по известным знакам преамбулы с учётом найденного сдвига.
        const double step = std::arg(cross) / length;
        std::complex<double> pilot{};
        for (std::size_t k = 0; k < 2 * length; ++k)
            pilot += symbols[d + k] * std::polar(1.0, -step * k)
                     * double(PREAMBLE_HALF_BITS[k % length]);
        const double match = std::norm(pilot) / (2 * length * energy);
        if (match >= 0.60 && match > bestMatch) {
            bestMatch = match;
            best = {d, score, step};
        }
    }
    return best;
}

inline void correctSymbols(std::vector<std::complex<double>>& symbols,
                           const SymbolOffset& offset) {
    if (!offset.found()) return;
    for (std::size_t i = offset.start; i < symbols.size(); ++i)
        symbols[i] *= std::polar(1.0, -offset.radians * (i - offset.start));
}

}  // namespace sdr
