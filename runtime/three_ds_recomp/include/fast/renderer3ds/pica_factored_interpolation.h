#pragma once

#include "pica_affine_uniform_layout.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#elif defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace Fast::Renderer3ds {
namespace PicaFactoredDetail {
using Vec = std::array<double, 3>;
using Rows = std::array<std::array<double, 4>, 3>;
inline double Dot(const Vec& a, const Vec& b) {
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}
inline Vec Cross(const Vec& a, const Vec& b) {
    return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
}
inline Rows Product(const Rows& a, const Rows& b) {
    Rows out;
#if defined(__SSE2__) && !defined(__FMA__)
    const __m128d b0Lo = _mm_loadu_pd(&b[0][0]);
    const __m128d b0Hi = _mm_loadu_pd(&b[0][2]);
    const __m128d b1Lo = _mm_loadu_pd(&b[1][0]);
    const __m128d b1Hi = _mm_loadu_pd(&b[1][2]);
    const __m128d b2Lo = _mm_loadu_pd(&b[2][0]);
    const __m128d b2Hi = _mm_loadu_pd(&b[2][2]);
    const __m128d zero = _mm_setzero_pd();
    for (size_t i = 0; i < 3; ++i) {
        const __m128d a0 = _mm_set1_pd(a[i][0]);
        const __m128d a1 = _mm_set1_pd(a[i][1]);
        const __m128d a2 = _mm_set1_pd(a[i][2]);
        const __m128d initHi = _mm_set_pd(a[i][3], 0.0);
        __m128d lo = _mm_add_pd(zero, _mm_mul_pd(a0, b0Lo));
        lo = _mm_add_pd(lo, _mm_mul_pd(a1, b1Lo));
        lo = _mm_add_pd(lo, _mm_mul_pd(a2, b2Lo));
        __m128d hi = _mm_add_pd(initHi, _mm_mul_pd(a0, b0Hi));
        hi = _mm_add_pd(hi, _mm_mul_pd(a1, b1Hi));
        hi = _mm_add_pd(hi, _mm_mul_pd(a2, b2Hi));
        _mm_storeu_pd(&out[i][0], lo);
        _mm_storeu_pd(&out[i][2], hi);
    }
#elif defined(__aarch64__) && defined(__ARM_NEON)
    const float64x2_t b0Lo = vld1q_f64(&b[0][0]);
    const float64x2_t b0Hi = vld1q_f64(&b[0][2]);
    const float64x2_t b1Lo = vld1q_f64(&b[1][0]);
    const float64x2_t b1Hi = vld1q_f64(&b[1][2]);
    const float64x2_t b2Lo = vld1q_f64(&b[2][0]);
    const float64x2_t b2Hi = vld1q_f64(&b[2][2]);
    const float64x2_t zero = vdupq_n_f64(0.0);
    for (size_t i = 0; i < 3; ++i) {
        const float64x2_t a0 = vdupq_n_f64(a[i][0]);
        const float64x2_t a1 = vdupq_n_f64(a[i][1]);
        const float64x2_t a2 = vdupq_n_f64(a[i][2]);
        const double initArr[2] = {0.0, a[i][3]};
        const float64x2_t initHi = vld1q_f64(initArr);
        float64x2_t lo = zero + a0 * b0Lo;
        lo = lo + a1 * b1Lo;
        lo = lo + a2 * b2Lo;
        float64x2_t hi = initHi + a0 * b0Hi;
        hi = hi + a1 * b1Hi;
        hi = hi + a2 * b2Hi;
        vst1q_f64(&out[i][0], lo);
        vst1q_f64(&out[i][2], hi);
    }
#else
    for (size_t i = 0; i < 3; ++i) {
        const double a0 = a[i][0], a1 = a[i][1], a2 = a[i][2];
        for (size_t j = 0; j < 3; ++j) {
            double s = 0.0;
            s += a0 * b[0][j];
            s += a1 * b[1][j];
            s += a2 * b[2][j];
            out[i][j] = s;
        }
        double s = a[i][3];
        s += a0 * b[0][3];
        s += a1 * b[1][3];
        s += a2 * b[2][3];
        out[i][3] = s;
    }
#endif
    return out;
}
inline Rows InverseRigid(const Rows& a) {
    Rows out;
    for (size_t i = 0; i < 3; ++i) {
        double t = 0.0;
        for (size_t j = 0; j < 3; ++j) {
            out[i][j] = a[j][i];
            t -= a[j][i]*a[j][3];
        }
        out[i][3] = t;
    }
    return out;
}
// References use the producer's R * positive diagonal scale convention.
// Residual matrices need only be finite, so shear/scale on another bone does
// not remove that bone from the shared group and break its joint constraint.
inline std::optional<Rows> RigidPart(const Rows& a) {
    if (!std::isfinite(a[0][3]) || !std::isfinite(a[1][3]) || !std::isfinite(a[2][3])) return {};
    Vec col[3];
    for (size_t j = 0; j < 3; ++j) {
        const double c0 = a[0][j], c1 = a[1][j], c2 = a[2][j];
        if (!std::isfinite(c0) || !std::isfinite(c1) || !std::isfinite(c2)) return {};
        col[j] = {c0, c1, c2};
        const double length = std::sqrt(Dot(col[j], col[j]));
        if (!(length > 1e-12)) return {};
        for (double& x : col[j]) x /= length;
    }
    constexpr double tolerance = 1e-3; // allow float24 rotation quantization
    if (std::abs(Dot(col[0],col[1])) > tolerance ||
        std::abs(Dot(col[0],col[2])) > tolerance ||
        std::abs(Dot(col[1],col[2])) > tolerance ||
        Dot(Cross(col[0],col[1]),col[2]) < 1.0-tolerance) return {};
    // Project the accepted reference to a proper rotation before using R^T
    // as its inverse. Original scale/rounding stays in the linear residual.
    const double dot = Dot(col[0],col[1]);
    for (size_t i = 0; i < 3; ++i) col[1][i] -= dot*col[0][i];
    const double length = std::sqrt(Dot(col[1],col[1]));
    for (double& x : col[1]) x /= length;
    col[2] = Cross(col[0],col[1]);
    Rows out;
    for (size_t i = 0; i < 3; ++i) {
        for (size_t j = 0; j < 3; ++j) out[i][j] = col[j][i];
        out[i][3] = a[i][3];
    }
    return out;
}
// Principal SO(3) logarithm via a largest-component quaternion. Unlike
// division by sin(theta), this is well conditioned at a half turn.
inline Vec RotationLog(const Rows& r) {
    std::array<double, 4> q{};
    const double trace = r[0][0]+r[1][1]+r[2][2];
    if (trace > 0.0) {
        const double s = 2.0*std::sqrt(1.0+trace);
        q = {(r[2][1]-r[1][2])/s, (r[0][2]-r[2][0])/s, (r[1][0]-r[0][1])/s, s/4.0};
    } else {
        size_t i = 0;
        if (r[1][1] > r[i][i]) i = 1;
        if (r[2][2] > r[i][i]) i = 2;
        const size_t j = (i+1)%3, k = (i+2)%3;
        const double s = 2.0*std::sqrt(std::max(0.0, 1.0+r[i][i]-r[j][j]-r[k][k]));
        q[i] = s/4.0;
        q[j] = (r[j][i]+r[i][j])/s;
        q[k] = (r[k][i]+r[i][k])/s;
        q[3] = (r[k][j]-r[j][k])/s;
    }
    if (q[3] < 0.0) for (double& x : q) x = -x;
    const double length = std::sqrt(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]);
    const double factor = length > 1e-15 ? 2.0*std::atan2(length,q[3])/length : 2.0;
    return {q[0]*factor,q[1]*factor,q[2]*factor};
}
// Exp(alpha * Log(D)) in SE(3): translation uses the same twist as rotation.
// J^-1 and J use Taylor coefficients near zero (including pure translation).
inline Rows Screw(const Rows& d, double alpha) {
    const Vec omega = RotationLog(d), t{d[0][3],d[1][3],d[2][3]};
    const double theta2 = Dot(omega,omega), theta = std::sqrt(theta2);
    const double inverseJ = theta < 1e-4 ? 1.0/12.0+theta2/720.0+theta2*theta2/30240.0
        : (1.0-0.5*theta/std::tan(0.5*theta))/theta2;
    const Vec wt = Cross(omega,t), wwt = Cross(omega,wt);
    Vec v{};
    for (size_t i = 0; i < 3; ++i) v[i] = t[i]-0.5*wt[i]+inverseJ*wwt[i];
    const double a2 = alpha*alpha;
    const double b = theta < 1e-4 ? a2/2.0-a2*a2*theta2/24.0+a2*a2*a2*theta2*theta2/720.0
        : (1.0-std::cos(alpha*theta))/theta2;
    const double c = theta < 1e-4 ? alpha*a2/6.0-alpha*a2*a2*theta2/120.0+alpha*a2*a2*a2*theta2*theta2/5040.0
        : (alpha*theta-std::sin(alpha*theta))/(theta2*theta);
    const double sine = theta < 1e-4 ? alpha-alpha*a2*theta2/6.0+alpha*a2*a2*theta2*theta2/120.0
        : std::sin(alpha*theta)/theta;
    const Vec wv = Cross(omega,v), wwv = Cross(omega,wv);
    Rows out{};
    for (size_t j = 0; j < 3; ++j) {
        Vec unit{}; unit[j] = 1.0;
        const Vec w = Cross(omega,unit), ww = Cross(omega,w);
        for (size_t i = 0; i < 3; ++i) out[i][j] = unit[i]+sine*w[i]+b*ww[i];
    }
    for (size_t i = 0; i < 3; ++i) out[i][3] = alpha*v[i]+b*wv[i]+c*wwv[i];
    return out;
}
inline bool ValidFactoredGroup(std::span<const std::array<float, 4>> previous,
                               std::span<const std::array<float, 4>> current,
                               PicaAffineUniformGroup group, uint32_t selected) {
    return group.Valid() && group.MatrixCount <= 32U && selected &&
           (group.MatrixCount == 32U || !(selected >> group.MatrixCount)) &&
           previous.size() >= unsigned(group.FirstUniform)+3U*group.MatrixCount &&
           current.size() >= previous.size();
}
inline Rows GroupMatrix(std::span<const std::array<float, 4>> uniforms,
                        PicaAffineUniformGroup group, size_t slot) {
    Rows rows;
    const size_t base = group.FirstUniform + 3U * slot;
    for (size_t i = 0; i < 3; ++i) {
        const auto& src = uniforms[base + i];
        rows[i][0] = src[0];
        rows[i][1] = src[1];
        rows[i][2] = src[2];
        rows[i][3] = src[3];
    }
    return rows;
}
inline bool GroupRowsFinite(const std::array<float, 4>* rows) noexcept {
    uint64_t nonFinite = 0ULL;
    const auto* bytes = reinterpret_cast<const uint8_t*>(rows);
    for (size_t w = 0; w < 6U; ++w) {
        uint64_t word = 0ULL;
        std::memcpy(&word, bytes + w * 8U, 8U);
        nonFinite |= (word & 0x7F8000007F800000ULL) + 0x0080000000800000ULL;
    }
    return (nonFinite & 0x8000000080000000ULL) == 0ULL;
}

inline double MatrixCarriedSquaredError(const Rows& inverse, const Rows& m0, const Rows& m1) noexcept {
    double squared = 0.0;
#if defined(__SSE2__) && !defined(__FMA__)
    const __m128d b0Lo = _mm_loadu_pd(&m1[0][0]);
    const __m128d b0Hi = _mm_loadu_pd(&m1[0][2]);
    const __m128d b1Lo = _mm_loadu_pd(&m1[1][0]);
    const __m128d b1Hi = _mm_loadu_pd(&m1[1][2]);
    const __m128d b2Lo = _mm_loadu_pd(&m1[2][0]);
    const __m128d b2Hi = _mm_loadu_pd(&m1[2][2]);
    const __m128d zero = _mm_setzero_pd();
    for (size_t i = 0; i < 3; ++i) {
        const __m128d a0 = _mm_set1_pd(inverse[i][0]);
        const __m128d a1 = _mm_set1_pd(inverse[i][1]);
        const __m128d a2 = _mm_set1_pd(inverse[i][2]);
        const __m128d initHi = _mm_set_pd(inverse[i][3], 0.0);
        __m128d lo = _mm_add_pd(zero, _mm_mul_pd(a0, b0Lo));
        lo = _mm_add_pd(lo, _mm_mul_pd(a1, b1Lo));
        lo = _mm_add_pd(lo, _mm_mul_pd(a2, b2Lo));
        __m128d hi = _mm_add_pd(initHi, _mm_mul_pd(a0, b0Hi));
        hi = _mm_add_pd(hi, _mm_mul_pd(a1, b1Hi));
        hi = _mm_add_pd(hi, _mm_mul_pd(a2, b2Hi));
        const __m128d dLo = _mm_sub_pd(lo, _mm_loadu_pd(&m0[i][0]));
        const __m128d dHi = _mm_sub_pd(hi, _mm_loadu_pd(&m0[i][2]));
        const __m128d sqLo = _mm_mul_pd(dLo, dLo);
        const __m128d sqHi = _mm_mul_pd(dHi, dHi);
        squared += _mm_cvtsd_f64(sqLo);
        squared += _mm_cvtsd_f64(_mm_unpackhi_pd(sqLo, sqLo));
        squared += _mm_cvtsd_f64(sqHi);
        squared += _mm_cvtsd_f64(_mm_unpackhi_pd(sqHi, sqHi));
    }
#elif defined(__aarch64__) && defined(__ARM_NEON)
    const float64x2_t b0Lo = vld1q_f64(&m1[0][0]);
    const float64x2_t b0Hi = vld1q_f64(&m1[0][2]);
    const float64x2_t b1Lo = vld1q_f64(&m1[1][0]);
    const float64x2_t b1Hi = vld1q_f64(&m1[1][2]);
    const float64x2_t b2Lo = vld1q_f64(&m1[2][0]);
    const float64x2_t b2Hi = vld1q_f64(&m1[2][2]);
    const float64x2_t zero = vdupq_n_f64(0.0);
    for (size_t i = 0; i < 3; ++i) {
        const float64x2_t a0 = vdupq_n_f64(inverse[i][0]);
        const float64x2_t a1 = vdupq_n_f64(inverse[i][1]);
        const float64x2_t a2 = vdupq_n_f64(inverse[i][2]);
        const double initArr[2] = {0.0, inverse[i][3]};
        const float64x2_t initHi = vld1q_f64(initArr);
        float64x2_t lo = zero + a0 * b0Lo;
        lo = lo + a1 * b1Lo;
        lo = lo + a2 * b2Lo;
        float64x2_t hi = initHi + a0 * b0Hi;
        hi = hi + a1 * b1Hi;
        hi = hi + a2 * b2Hi;
        const float64x2_t dLo = lo - vld1q_f64(&m0[i][0]);
        const float64x2_t dHi = hi - vld1q_f64(&m0[i][2]);
        const float64x2_t sqLo = dLo * dLo;
        const float64x2_t sqHi = dHi * dHi;
        squared += vgetq_lane_f64(sqLo, 0);
        squared += vgetq_lane_f64(sqLo, 1);
        squared += vgetq_lane_f64(sqHi, 0);
        squared += vgetq_lane_f64(sqHi, 1);
    }
#else
    const Rows carried = Product(inverse, m1);
    for (size_t i = 0; i < 3; ++i) {
        const double d0 = carried[i][0] - m0[i][0];
        const double d1 = carried[i][1] - m0[i][1];
        const double d2 = carried[i][2] - m0[i][2];
        const double d3 = carried[i][3] - m0[i][3];
        squared += d0 * d0;
        squared += d1 * d1;
        squared += d2 * d2;
        squared += d3 * d3;
    }
#endif
    return squared;
}

inline bool BlendPreparedSlot(
    const std::array<float, 4>* beforeRows,
    const std::array<float, 4>* afterRows,
    const Rows& inverse,
    const Rows& motion,
    double oneMinusAlpha,
    double alphaD,
    std::array<std::array<float, 4>, 3>& outFloats) noexcept {
    if (!GroupRowsFinite(beforeRows) || !GroupRowsFinite(afterRows)) return false;
    constexpr double kMaxFloat = static_cast<double>(std::numeric_limits<float>::max());
#if defined(__SSE2__) && !defined(__FMA__)
    const __m128 af0 = _mm_loadu_ps(afterRows[0].data());
    const __m128 af1 = _mm_loadu_ps(afterRows[1].data());
    const __m128 af2 = _mm_loadu_ps(afterRows[2].data());
    const __m128d a0Lo = _mm_cvtps_pd(af0);
    const __m128d a0Hi = _mm_cvtps_pd(_mm_movehl_ps(af0, af0));
    const __m128d a1Lo = _mm_cvtps_pd(af1);
    const __m128d a1Hi = _mm_cvtps_pd(_mm_movehl_ps(af1, af1));
    const __m128d a2Lo = _mm_cvtps_pd(af2);
    const __m128d a2Hi = _mm_cvtps_pd(_mm_movehl_ps(af2, af2));
    const __m128d zero = _mm_setzero_pd();
    const __m128d vOneMinus = _mm_set1_pd(oneMinusAlpha);
    const __m128d vAlpha = _mm_set1_pd(alphaD);

    __m128d resLo[3];
    __m128d resHi[3];
    for (size_t i = 0; i < 3; ++i) {
        const __m128d inv0 = _mm_set1_pd(inverse[i][0]);
        const __m128d inv1 = _mm_set1_pd(inverse[i][1]);
        const __m128d inv2 = _mm_set1_pd(inverse[i][2]);
        const __m128d initHi = _mm_set_pd(inverse[i][3], 0.0);
        __m128d lo = _mm_add_pd(zero, _mm_mul_pd(inv0, a0Lo));
        lo = _mm_add_pd(lo, _mm_mul_pd(inv1, a1Lo));
        lo = _mm_add_pd(lo, _mm_mul_pd(inv2, a2Lo));
        __m128d hi = _mm_add_pd(initHi, _mm_mul_pd(inv0, a0Hi));
        hi = _mm_add_pd(hi, _mm_mul_pd(inv1, a1Hi));
        hi = _mm_add_pd(hi, _mm_mul_pd(inv2, a2Hi));
        const __m128 bf = _mm_loadu_ps(beforeRows[i].data());
        const __m128d bLo = _mm_cvtps_pd(bf);
        const __m128d bHi = _mm_cvtps_pd(_mm_movehl_ps(bf, bf));
        resLo[i] = _mm_add_pd(_mm_mul_pd(vOneMinus, bLo), _mm_mul_pd(vAlpha, lo));
        resHi[i] = _mm_add_pd(_mm_mul_pd(vOneMinus, bHi), _mm_mul_pd(vAlpha, hi));
    }

    const __m128d absMask = _mm_castsi128_pd(_mm_set1_epi64x(0x7FFFFFFFFFFFFFFFLL));
    const __m128d vMaxFloat = _mm_set1_pd(kMaxFloat);
    __m128d okMask = _mm_cmpeq_pd(zero, zero);
    for (size_t i = 0; i < 3; ++i) {
        const __m128d m0 = _mm_set1_pd(motion[i][0]);
        const __m128d m1 = _mm_set1_pd(motion[i][1]);
        const __m128d m2 = _mm_set1_pd(motion[i][2]);
        const __m128d initHi = _mm_set_pd(motion[i][3], 0.0);
        __m128d lo = _mm_add_pd(zero, _mm_mul_pd(m0, resLo[0]));
        lo = _mm_add_pd(lo, _mm_mul_pd(m1, resLo[1]));
        lo = _mm_add_pd(lo, _mm_mul_pd(m2, resLo[2]));
        __m128d hi = _mm_add_pd(initHi, _mm_mul_pd(m0, resHi[0]));
        hi = _mm_add_pd(hi, _mm_mul_pd(m1, resHi[1]));
        hi = _mm_add_pd(hi, _mm_mul_pd(m2, resHi[2]));
        okMask = _mm_and_pd(okMask, _mm_cmple_pd(_mm_and_pd(lo, absMask), vMaxFloat));
        okMask = _mm_and_pd(okMask, _mm_cmple_pd(_mm_and_pd(hi, absMask), vMaxFloat));
        _mm_storeu_ps(outFloats[i].data(), _mm_movelh_ps(_mm_cvtpd_ps(lo), _mm_cvtpd_ps(hi)));
    }
    return _mm_movemask_pd(okMask) == 3;
#elif defined(__aarch64__) && defined(__ARM_NEON)
    const float32x4_t af0 = vld1q_f32(afterRows[0].data());
    const float32x4_t af1 = vld1q_f32(afterRows[1].data());
    const float32x4_t af2 = vld1q_f32(afterRows[2].data());
    const float64x2_t a0Lo = vcvt_f64_f32(vget_low_f32(af0));
    const float64x2_t a0Hi = vcvt_high_f64_f32(af0);
    const float64x2_t a1Lo = vcvt_f64_f32(vget_low_f32(af1));
    const float64x2_t a1Hi = vcvt_high_f64_f32(af1);
    const float64x2_t a2Lo = vcvt_f64_f32(vget_low_f32(af2));
    const float64x2_t a2Hi = vcvt_high_f64_f32(af2);
    const float64x2_t zero = vdupq_n_f64(0.0);
    const float64x2_t vOneMinus = vdupq_n_f64(oneMinusAlpha);
    const float64x2_t vAlpha = vdupq_n_f64(alphaD);

    float64x2_t resLo[3];
    float64x2_t resHi[3];
    for (size_t i = 0; i < 3; ++i) {
        const float64x2_t inv0 = vdupq_n_f64(inverse[i][0]);
        const float64x2_t inv1 = vdupq_n_f64(inverse[i][1]);
        const float64x2_t inv2 = vdupq_n_f64(inverse[i][2]);
        const double initArr[2] = {0.0, inverse[i][3]};
        const float64x2_t initHi = vld1q_f64(initArr);
        float64x2_t lo = zero + inv0 * a0Lo;
        lo = lo + inv1 * a1Lo;
        lo = lo + inv2 * a2Lo;
        float64x2_t hi = initHi + inv0 * a0Hi;
        hi = hi + inv1 * a1Hi;
        hi = hi + inv2 * a2Hi;
        const float32x4_t bf = vld1q_f32(beforeRows[i].data());
        const float64x2_t bLo = vcvt_f64_f32(vget_low_f32(bf));
        const float64x2_t bHi = vcvt_high_f64_f32(bf);
        resLo[i] = vOneMinus * bLo + vAlpha * lo;
        resHi[i] = vOneMinus * bHi + vAlpha * hi;
    }

    const float64x2_t vMaxFloat = vdupq_n_f64(kMaxFloat);
    uint64x2_t okMask = vdupq_n_u64(~uint64_t{0});
    for (size_t i = 0; i < 3; ++i) {
        const float64x2_t m0 = vdupq_n_f64(motion[i][0]);
        const float64x2_t m1 = vdupq_n_f64(motion[i][1]);
        const float64x2_t m2 = vdupq_n_f64(motion[i][2]);
        const double initArr[2] = {0.0, motion[i][3]};
        const float64x2_t initHi = vld1q_f64(initArr);
        float64x2_t lo = zero + m0 * resLo[0];
        lo = lo + m1 * resLo[1];
        lo = lo + m2 * resLo[2];
        float64x2_t hi = initHi + m0 * resHi[0];
        hi = hi + m1 * resHi[1];
        hi = hi + m2 * resHi[2];
        okMask = vandq_u64(okMask, vcleq_f64(vabsq_f64(lo), vMaxFloat));
        okMask = vandq_u64(okMask, vcleq_f64(vabsq_f64(hi), vMaxFloat));
        vst1q_f32(outFloats[i].data(), vcvt_high_f32_f64(vcvt_f32_f64(lo), hi));
    }
    return (vgetq_lane_u64(okMask, 0) & vgetq_lane_u64(okMask, 1)) != 0ULL;
#else
    Rows beforeSlot, afterSlot;
    for (size_t i = 0; i < 3; ++i) {
        for (size_t j = 0; j < 4; ++j) {
            beforeSlot[i][j] = beforeRows[i][j];
            afterSlot[i][j] = afterRows[i][j];
        }
    }
    Rows residual = Product(inverse, afterSlot);
    for (size_t i = 0; i < 3; ++i)
        for (size_t j = 0; j < 4; ++j)
            residual[i][j] = oneMinusAlpha * beforeSlot[i][j] + alphaD * residual[i][j];
    const Rows blended = Product(motion, residual);
    for (size_t i = 0; i < 3; ++i) {
        for (size_t j = 0; j < 4; ++j) {
            const double x = blended[i][j];
            if (!(std::abs(x) <= kMaxFloat)) return false;
            outFloats[i][j] = static_cast<float>(x);
        }
    }
    return true;
#endif
}

inline bool RowsBoundedForSquaredNorm(const Rows& m) noexcept {
    for (size_t i = 0; i < 3; ++i) {
        for (size_t j = 0; j < 4; ++j) {
            if (!(std::abs(m[i][j]) < 1e100)) return false;
        }
    }
    return true;
}
} // namespace PicaFactoredDetail

using PicaRigidMotionRows = PicaFactoredDetail::Rows;
using PicaAffineEndpoints = std::array<PicaFactoredDetail::Rows, 2>;

// The common left motion of a set of matrices that share an output space.
// Any common motion keeps shared joints (see InterpolatePicaFactoredUniformGroup),
// but the residual each matrix keeps is blended linearly: a reference that is
// a limb swinging against the body would carry the whole body along that
// limb's arc on the synthetic samples. The candidates are the matrices' own
// rigid motions D = T1 * inverse(T0); the one leaving the least residual
// sum ||inverse(D) N1 - N0|| is the motion of the body. A common whole-body
// motion leaves none and is found exactly. Ties keep the first candidate.
inline std::optional<PicaRigidMotionRows> PicaLeastResidualMotion(
    std::span<const PicaAffineEndpoints> matrices) {
    using namespace PicaFactoredDetail;
    if (matrices.empty()) return {};
    if (matrices.size() == 1U) {
        const auto& candidate = matrices[0];
        const auto a = RigidPart(candidate[0]);
        if (!a) return {};
        const auto b = (candidate[0][0][3] == candidate[1][0][3] &&
                        candidate[0][0][0] == candidate[1][0][0] &&
                        std::memcmp(&candidate[0], &candidate[1], sizeof(Rows)) == 0)
                           ? a
                           : RigidPart(candidate[1]);
        if (!b) return {};
        const Rows motion = Product(*b, InverseRigid(*a));
        // For bounded inputs (including all finite float uniforms), the residual
        // is guaranteed finite and therefore strictly less than +infinity.
        if (RowsBoundedForSquaredNorm(candidate[0]) &&
            RowsBoundedForSquaredNorm(candidate[1]) &&
            RowsBoundedForSquaredNorm(motion)) {
            return motion;
        }
        const Rows inverse = InverseRigid(motion);
        const double squared = MatrixCarriedSquaredError(inverse, candidate[0], candidate[1]);
        if (std::sqrt(squared) < std::numeric_limits<double>::infinity()) {
            return motion;
        }
        return {};
    }
    std::optional<Rows> best;
    double bestResidual = std::numeric_limits<double>::infinity();
    std::array<Rows, 32> seenMotions;
    size_t seenCount = 0;
    for (const auto& candidate : matrices) {
        const auto a = RigidPart(candidate[0]);
        if (!a) continue;
        const auto b = (candidate[0][0][3] == candidate[1][0][3] &&
                        candidate[0][0][0] == candidate[1][0][0] &&
                        std::memcmp(&candidate[0], &candidate[1], sizeof(Rows)) == 0)
                           ? a
                           : RigidPart(candidate[1]);
        if (!b) continue;
        const Rows motion = Product(*b, InverseRigid(*a));
        bool duplicate = false;
        for (size_t m = 0; m < seenCount; ++m) {
            if (seenMotions[m][0][3] == motion[0][3] &&
                seenMotions[m][0][0] == motion[0][0] &&
                std::memcmp(&seenMotions[m], &motion, sizeof(Rows)) == 0) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) continue;
        if (seenCount < seenMotions.size()) {
            seenMotions[seenCount++] = motion;
        }
        const Rows inverse = InverseRigid(motion);
        double residual = 0.0;
        for (const auto& matrix : matrices) {
            residual += std::sqrt(MatrixCarriedSquaredError(inverse, matrix[0], matrix[1]));
            if (!(residual < bestResidual)) break;
        }
        if (residual < bestResidual) {
            bestResidual = residual;
            best = motion;
            if (bestResidual == 0.0) break;
        }
    }
    return best;
}

// The common left motion of one group's selected matrices.
inline std::optional<PicaRigidMotionRows> PicaFactoredReferenceMotion(
    std::span<const std::array<float, 4>> previous,
    std::span<const std::array<float, 4>> current,
    PicaAffineUniformGroup group, uint32_t selected) {
    using namespace PicaFactoredDetail;
    if (!ValidFactoredGroup(previous, current, group, selected)) return {};
    std::array<PicaAffineEndpoints, 32> matrices;
    size_t count = 0;
    for (uint32_t mask = selected; mask != 0U; mask &= mask - 1U) {
        const size_t slot = static_cast<size_t>(std::countr_zero(mask));
        matrices[count++] = {GroupMatrix(previous, group, slot), GroupMatrix(current, group, slot)};
    }
    return PicaLeastResidualMotion({matrices.data(), count});
}

// Factored group interpolation with a precomputed inverse(D) and Screw(D, alpha).
// Preserves the exact IEEE-754 operations and no-partial-writes-on-failure
// contract of InterpolatePicaFactoredUniformGroup.
inline bool InterpolatePicaFactoredUniformGroupPrepared(
    std::span<const std::array<float, 4>> previous,
    std::span<const std::array<float, 4>> current,
    PicaAffineUniformGroup group, uint32_t selected, float alpha,
    std::span<std::array<float, 4>> output,
    const PicaRigidMotionRows& inverse,
    const PicaRigidMotionRows& motion) {
    using namespace PicaFactoredDetail;
    if (!ValidFactoredGroup(previous, current, group, selected) || output.size() < previous.size() ||
        !std::isfinite(alpha) || alpha < 0.0F || alpha > 1.0F) return false;
    const double alphaD = double(alpha);
    const double oneMinusAlpha = 1.0 - alphaD;
    const bool atStart = alpha == 0.0F;
    const bool atEnd = alpha == 1.0F;
    if ((selected & (selected - 1U)) == 0U) {
        const size_t slot = static_cast<size_t>(std::countr_zero(selected));
        const size_t base = group.FirstUniform + 3U * slot;
        std::array<std::array<float, 4>, 3> outSlot;
        if (!BlendPreparedSlot(&previous[base], &current[base], inverse, motion, oneMinusAlpha, alphaD, outSlot)) {
            return false;
        }
        if (atStart) {
            std::memcpy(&output[base], &previous[base], 3U * sizeof(output[0]));
        } else if (atEnd) {
            std::memcpy(&output[base], &current[base], 3U * sizeof(output[0]));
        } else {
            std::memcpy(&output[base], outSlot.data(), sizeof(outSlot));
        }
        return true;
    }
    std::array<std::array<std::array<float, 4>, 3>, 32> blended;
    std::array<uint8_t, 32> slots;
    size_t count = 0;
    for (uint32_t mask = selected; mask != 0U; mask &= mask - 1U) {
        const size_t slot = static_cast<size_t>(std::countr_zero(mask));
        const size_t base = group.FirstUniform + 3U * slot;
        if (!BlendPreparedSlot(&previous[base], &current[base], inverse, motion, oneMinusAlpha, alphaD,
                               blended[count])) {
            return false;
        }
        slots[count] = static_cast<uint8_t>(slot);
        ++count;
    }
    if (atStart) {
        for (size_t k = 0; k < count; ++k) {
            const size_t base = group.FirstUniform + 3U * slots[k];
            std::memcpy(&output[base], &previous[base], 3U * sizeof(output[0]));
        }
    } else if (atEnd) {
        for (size_t k = 0; k < count; ++k) {
            const size_t base = group.FirstUniform + 3U * slots[k];
            std::memcpy(&output[base], &current[base], 3U * sizeof(output[0]));
        }
    } else {
        for (size_t k = 0; k < count; ++k) {
            const size_t base = group.FirstUniform + 3U * slots[k];
            std::memcpy(&output[base], blended[k].data(), sizeof(blended[k]));
        }
    }
    return true;
}

// All selected matrices share one output space and one left motion. The
// caller supplies the proven span and referenced slots; no sliding scan.
// Matrices of several draws that share joints must also share the motion:
// the owner passes one sharedMotion to each of them. Without it the group's
// own reference is used. No partial writes on failure. Endpoints copy
// exactly, including signed zero.
inline bool InterpolatePicaFactoredUniformGroup(
    std::span<const std::array<float, 4>> previous,
    std::span<const std::array<float, 4>> current,
    PicaAffineUniformGroup group, uint32_t selected, float alpha,
    std::span<std::array<float, 4>> output,
    const PicaRigidMotionRows* sharedMotion = nullptr) {
    using namespace PicaFactoredDetail;
    if (!ValidFactoredGroup(previous, current, group, selected) || output.size() < previous.size() ||
        !std::isfinite(alpha) || alpha < 0.0F || alpha > 1.0F) return false;
    std::optional<Rows> delta;
    if (sharedMotion) {
        for (const auto& row : *sharedMotion) for (double x : row) if (!std::isfinite(x)) return false;
        delta = *sharedMotion;
    } else if ((selected & (selected - 1U)) == 0U) {
        const size_t slot = static_cast<size_t>(std::countr_zero(selected));
        const PicaAffineEndpoints single{GroupMatrix(previous, group, slot), GroupMatrix(current, group, slot)};
        for (size_t i = 0; i < 3; ++i) for (size_t j = 0; j < 4; ++j)
            if (!std::isfinite(single[0][i][j]) || !std::isfinite(single[1][i][j])) return false;
        delta = PicaLeastResidualMotion({&single, 1U});
    } else {
        std::array<PicaAffineEndpoints, 32> matrices;
        size_t count = 0;
        for (uint32_t mask = selected; mask != 0U; mask &= mask - 1U) {
            const size_t slot = static_cast<size_t>(std::countr_zero(mask));
            const Rows beforeSlot = GroupMatrix(previous, group, slot);
            const Rows afterSlot = GroupMatrix(current, group, slot);
            for (size_t i = 0; i < 3; ++i) for (size_t j = 0; j < 4; ++j)
                if (!std::isfinite(beforeSlot[i][j]) || !std::isfinite(afterSlot[i][j])) return false;
            matrices[count++] = {beforeSlot, afterSlot};
        }
        delta = PicaLeastResidualMotion({matrices.data(), count});
    }
    if (!delta) return false;
    const auto inverse = InverseRigid(*delta), motion = Screw(*delta, alpha);
    return InterpolatePicaFactoredUniformGroupPrepared(
        previous, current, group, selected, alpha, output, inverse, motion);
}

} // namespace Fast::Renderer3ds
