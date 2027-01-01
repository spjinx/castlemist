/// @file
/// @brief mul() (detail/math.h) four numbers at a time, for the thousands of matrices of a picture: the same sums in
///        the same order, so the same bits.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include "math.h"

#include <xmmintrin.h>

namespace castlemist::render {

inline Mat4 mul4(const Mat4& a, const Mat4& b) {
    Mat4 r;
    const __m128 row[4] = {_mm_loadu_ps(b.m), _mm_loadu_ps(b.m + 4), _mm_loadu_ps(b.m + 8), _mm_loadu_ps(b.m + 12)};
    for (int i = 0; i < 4; ++i) {
        __m128 s = _mm_setzero_ps();
        for (int k = 0; k < 4; ++k) s = _mm_add_ps(s, _mm_mul_ps(_mm_set1_ps(a.m[i * 4 + k]), row[k]));
        _mm_storeu_ps(r.m + i * 4, s);
    }
    return r;
}

/// @p m by columns, as the game's shaders have their matrices.
inline void put_turned(float* out, const Mat4& m) {
    __m128 r0 = _mm_loadu_ps(m.m), r1 = _mm_loadu_ps(m.m + 4), r2 = _mm_loadu_ps(m.m + 8), r3 = _mm_loadu_ps(m.m + 12);
    _MM_TRANSPOSE4_PS(r0, r1, r2, r3);
    _mm_storeu_ps(out, r0);
    _mm_storeu_ps(out + 4, r1);
    _mm_storeu_ps(out + 8, r2);
    _mm_storeu_ps(out + 12, r3);
}

} // namespace castlemist::render
