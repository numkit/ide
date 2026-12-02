#include <numkit/ide/views/widgets/figure/tick_engine.hpp>

#include <keel/format.h>
#include <keel/math.h>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::f64 chooseNiceStep(keel::f64 span, keel::i32 target_ticks) noexcept {
    if (!(span > 0.0) || !keel::is_finite(span)) {
        return 1.0;
    }
    const keel::f64 raw = span / keel::as<keel::f64>(keel::max<keel::i32>(2, target_ticks));
    const keel::f64 exp10 = keel::floor(keel::log10(raw));
    const keel::f64 base = keel::pow(10.0, exp10);
    const keel::f64 frac = raw / base;
    keel::f64 mult = 10.0;
    if (frac <= 1.5) mult = 1.0;
    else if (frac <= 3.0) mult = 2.0;
    else if (frac <= 7.0) mult = 5.0;
    return mult * base;
}

} // namespace

keel::String TickEngine::formatValueCompact(keel::f64 v) {
    if (!keel::is_finite(v)) {
        return keel::is_nan(v) ? keel::String::from("NaN") : keel::String::from(v > 0.0 ? "Inf" : "-Inf");
    }
    if (keel::abs(v) < 1e-13) {
        return keel::String::from("0");
    }
    const keel::f64 av = keel::abs(v);
    if (av >= 1e-3 && av < 1e6) {
        const keel::i64 iv = keel::round_i64(v);
        if (keel::abs(v - keel::as<keel::f64>(iv)) <= 1e-9 * keel::max(1.0, av)) {
            return keel::format("{}", iv);
        }
    }
    return keel::format("{:.5g}", v);
}

ComputedAxisTicks TickEngine::computeLinear(
    keel::f64 lo,
    keel::f64 hi,
    keel::f32 span_px,
    bool is_horizontal,
    keel::ArrayRef<keel::f64> manual_ticks,
    keel::ArrayRef<keel::String> manual_labels
) {
    ComputedAxisTicks out;
    if (!(hi > lo) || !keel::is_finite(lo) || !keel::is_finite(hi)) {
        return out;
    }

    if (!manual_ticks.empty()) {
        for (keel::usize i = 0u; i < manual_ticks.size(); ++i) {
            const keel::f64 tv = manual_ticks[i];
            if (tv < lo - (hi - lo) * 1e-6 || tv > hi + (hi - lo) * 1e-6) continue;
            out.major_values.push_back(tv);
            if (!manual_labels.empty()) {
                out.major_labels.push_back(manual_labels[i % manual_labels.size()].clone());
            } else {
                out.major_labels.push_back(formatValueCompact(tv));
            }
        }
        return out;
    }

    const keel::f32 px_per_tick = is_horizontal ? 72.0f : 44.0f;
    const keel::i32 target = keel::clamp<keel::i32>(
        keel::as<keel::i32>(span_px / px_per_tick),
        2,
        12
    );
    const keel::f64 span = hi - lo;
    const keel::f64 step = chooseNiceStep(span, target);
    if (!(step > 0.0)) return out;

    // Extract MATLAB-style scientific scale factor ×10^k when numbers are very large or tiny
    const keel::f64 max_abs = keel::max(keel::abs(lo), keel::abs(hi));
    keel::f64 scale_inv = 1.0;
    if (manual_labels.empty() && max_abs > 0.0 && (max_abs >= 1.0e5 || max_abs < 1.0e-3)) {
        const keel::i32 exp_k = keel::as<keel::i32>(keel::floor(keel::log10(max_abs)));
        if (exp_k != 0) {
            out.sci_exponent = exp_k;
            scale_inv = keel::pow(10.0, -keel::as<keel::f64>(exp_k));
        }
    }

    const keel::f64 first = keel::ceil(lo / step - 1e-9) * step;
    for (keel::i32 k = 0; k < 64; ++k) {
        keel::f64 tv = first + keel::as<keel::f64>(k) * step;
        if (tv > hi + step * 1e-9) break;
        if (keel::abs(tv) < step * 1e-10) tv = 0.0;
        out.major_values.push_back(tv);
        if (!manual_labels.empty()) {
            out.major_labels.push_back(manual_labels[keel::as<keel::usize>(k) % manual_labels.size()].clone());
        } else {
            out.major_labels.push_back(formatValueCompact(tv * scale_inv));
        }
    }

    // 5 minor subdivisions per major interval (or 4 when step is 2 * 10^k)
    const keel::f64 minor_step = step / 5.0;
    if (minor_step > 0.0) {
        const keel::f64 m_first = keel::ceil(lo / minor_step - 1e-9) * minor_step;
        for (keel::i32 k = 0; k < 320; ++k) {
            const keel::f64 mv = m_first + keel::as<keel::f64>(k) * minor_step;
            if (mv > hi + minor_step * 1e-9) break;
            bool on_major = false;
            for (keel::usize j = 0u; j < out.major_values.size(); ++j) {
                if (keel::abs(mv - out.major_values[j]) <= minor_step * 0.08) {
                    on_major = true;
                    break;
                }
            }
            if (!on_major) {
                out.minor_values.push_back(mv);
            }
        }
    }

    return out;
}

ComputedAxisTicks TickEngine::computeLog10(
    keel::f64 lo,
    keel::f64 hi,
    keel::f32 span_px,
    keel::ArrayRef<keel::f64> manual_ticks,
    keel::ArrayRef<keel::String> manual_labels
) {
    ComputedAxisTicks out;
    if (lo <= 0.0 || hi <= lo || !keel::is_finite(lo) || !keel::is_finite(hi)) {
        return computeLinear(lo, hi, span_px, true, manual_ticks, manual_labels);
    }

    if (!manual_ticks.empty()) {
        for (keel::usize i = 0u; i < manual_ticks.size(); ++i) {
            const keel::f64 tv = manual_ticks[i];
            if (tv <= 0.0 || tv < lo * 0.999999 || tv > hi * 1.000001) continue;
            out.major_values.push_back(tv);
            out.major_labels.push_back(!manual_labels.empty()
                ? manual_labels[i % manual_labels.size()].clone()
                : formatValueCompact(tv));
        }
        return out;
    }

    const keel::i32 e_min = keel::as<keel::i32>(keel::floor(keel::log10(lo)));
    const keel::i32 e_max = keel::as<keel::i32>(keel::ceil(keel::log10(hi)));
    const keel::i32 n_decades = keel::max<keel::i32>(1, e_max - e_min);
    const keel::i32 max_ticks = keel::max<keel::i32>(2, keel::as<keel::i32>(span_px / 54.0f));
    const keel::i32 dec_stride = keel::max<keel::i32>(1, (n_decades + max_ticks - 1) / max_ticks);

    for (keel::i32 e = e_min; e <= e_max; e += dec_stride) {
        const keel::f64 v = keel::pow(10.0, keel::as<keel::f64>(e));
        if (v >= lo * 0.999999 && v <= hi * 1.000001) {
            out.major_values.push_back(v);
            out.major_labels.push_back(keel::format("10^{}", e));
        }
    }

    if (out.major_values.size() < 2u) {
        return computeLinear(lo, hi, span_px, true, manual_ticks, manual_labels);
    }

    // Decade 2..9 minor grid lines when decades aren't overly compressed
    if (n_decades <= 14) {
        for (keel::i32 e = e_min; e <= e_max; ++e) {
            const keel::f64 base = keel::pow(10.0, keel::as<keel::f64>(e));
            for (keel::i32 m = 2; m <= 9; ++m) {
                const keel::f64 mv = base * keel::as<keel::f64>(m);
                if (mv >= lo && mv <= hi) {
                    out.minor_values.push_back(mv);
                }
            }
        }
    }

    return out;
}

ComputedPolarTicks TickEngine::computePolar(
    keel::f64 r_lo,
    keel::f64 r_hi,
    keel::f32 radius_px,
    keel::ArrayRef<keel::f64> manual_r,
    keel::ArrayRef<keel::f64> manual_theta_deg,
    keel::ArrayRef<keel::String> manual_theta_labels
) {
    ComputedPolarTicks out;
    const ComputedAxisTicks rt = computeLinear(r_lo, r_hi, keel::max(60.0f, radius_px), false, manual_r, {});
    for (keel::usize i = 0u; i < rt.major_values.size(); ++i) {
        if (rt.major_values[i] > r_lo + (r_hi - r_lo) * 0.04) {
            out.r_values.push_back(rt.major_values[i]);
            out.r_labels.push_back(formatValueCompact(rt.major_values[i]));
        }
    }

    if (!manual_theta_deg.empty()) {
        for (keel::usize i = 0u; i < manual_theta_deg.size(); ++i) {
            out.theta_deg.push_back(manual_theta_deg[i]);
            out.theta_labels.push_back(!manual_theta_labels.empty()
                ? manual_theta_labels[i % manual_theta_labels.size()].clone()
                : keel::format("{}°", formatValueCompact(manual_theta_deg[i])));
        }
    } else {
        for (keel::i32 deg = 0; deg < 360; deg += 30) {
            out.theta_deg.push_back(keel::as<keel::f64>(deg));
            out.theta_labels.push_back(keel::format("{}°", deg));
        }
    }
    return out;
}

keel::f32 TickEngine::dataToScreenX(
    keel::f64 x,
    keel::f64 x_lo,
    keel::f64 x_hi,
    bool x_log,
    bool x_reverse,
    guikit::Rect plot_rect
) noexcept {
    keel::f64 t = 0.0;
    if (x_log && x > 0.0 && x_lo > 0.0 && x_hi > x_lo) {
        t = (keel::log10(x) - keel::log10(x_lo)) / (keel::log10(x_hi) - keel::log10(x_lo));
    } else {
        const keel::f64 span = (x_hi > x_lo) ? (x_hi - x_lo) : 1.0;
        t = (x - x_lo) / span;
    }
    if (x_reverse) {
        t = 1.0 - t;
    }
    return plot_rect.x + keel::as<keel::f32>(t) * plot_rect.w;
}

keel::f32 TickEngine::dataToScreenY(
    keel::f64 y,
    keel::f64 y_lo,
    keel::f64 y_hi,
    bool y_log,
    bool y_reverse,
    guikit::Rect plot_rect
) noexcept {
    keel::f64 t = 0.0;
    if (y_log && y > 0.0 && y_lo > 0.0 && y_hi > y_lo) {
        t = (keel::log10(y) - keel::log10(y_lo)) / (keel::log10(y_hi) - keel::log10(y_lo));
    } else {
        const keel::f64 span = (y_hi > y_lo) ? (y_hi - y_lo) : 1.0;
        t = (y - y_lo) / span;
    }
    if (!y_reverse) {
        t = 1.0 - t;
    }
    return plot_rect.y + keel::as<keel::f32>(t) * plot_rect.h;
}

keel::f64 TickEngine::screenToDataX(
    keel::f32 sx,
    keel::f64 x_lo,
    keel::f64 x_hi,
    bool x_log,
    bool x_reverse,
    guikit::Rect plot_rect
) noexcept {
    keel::f64 t = (plot_rect.w > 1.0f) ? keel::as<keel::f64>((sx - plot_rect.x) / plot_rect.w) : 0.0;
    if (x_reverse) t = 1.0 - t;
    if (x_log && x_lo > 0.0 && x_hi > x_lo) {
        const keel::f64 l0 = keel::log10(x_lo);
        const keel::f64 l1 = keel::log10(x_hi);
        return keel::pow(10.0, l0 + t * (l1 - l0));
    }
    return x_lo + t * (x_hi - x_lo);
}

keel::f64 TickEngine::screenToDataY(
    keel::f32 sy,
    keel::f64 y_lo,
    keel::f64 y_hi,
    bool y_log,
    bool y_reverse,
    guikit::Rect plot_rect
) noexcept {
    keel::f64 t = (plot_rect.h > 1.0f) ? keel::as<keel::f64>((sy - plot_rect.y) / plot_rect.h) : 0.0;
    if (!y_reverse) t = 1.0 - t;
    if (y_log && y_lo > 0.0 && y_hi > y_lo) {
        const keel::f64 l0 = keel::log10(y_lo);
        const keel::f64 l1 = keel::log10(y_hi);
        return keel::pow(10.0, l0 + t * (l1 - l0));
    }
    return y_lo + t * (y_hi - y_lo);
}

void TickEngine::zoomInterval(
    keel::f64& lo,
    keel::f64& hi,
    keel::f64 anchor_norm,
    keel::f64 factor,
    bool is_log,
    bool is_reverse
) noexcept {
    if (!(hi > lo) || !(factor > 0.0)) return;
    const keel::f64 a = is_reverse ? (1.0 - anchor_norm) : anchor_norm;
    if (is_log && lo > 0.0) {
        const keel::f64 l0 = keel::log10(lo);
        const keel::f64 l1 = keel::log10(hi);
        const keel::f64 span = keel::clamp((l1 - l0) * factor, 1e-8, 300.0);
        const keel::f64 pivot = l0 + a * (l1 - l0);
        lo = keel::pow(10.0, pivot - a * span);
        hi = keel::pow(10.0, pivot + (1.0 - a) * span);
    } else {
        const keel::f64 span = keel::clamp((hi - lo) * factor, 1e-12, 1e200);
        const keel::f64 pivot = lo + a * (hi - lo);
        lo = pivot - a * span;
        hi = pivot + (1.0 - a) * span;
    }
}

void TickEngine::panInterval(
    keel::f64& lo,
    keel::f64& hi,
    keel::f64 delta_norm,
    bool is_log,
    bool is_reverse
) noexcept {
    if (!(hi > lo)) return;
    const keel::f64 dn = is_reverse ? -delta_norm : delta_norm;
    if (is_log && lo > 0.0) {
        const keel::f64 l0 = keel::log10(lo);
        const keel::f64 l1 = keel::log10(hi);
        const keel::f64 shift = dn * (l1 - l0);
        lo = keel::pow(10.0, l0 + shift);
        hi = keel::pow(10.0, l1 + shift);
    } else {
        const keel::f64 shift = dn * (hi - lo);
        lo += shift;
        hi += shift;
    }
}

} // namespace numkit::ide
