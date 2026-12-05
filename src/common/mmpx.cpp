// Copyright 2026 AzaharVR contributors
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

#include <algorithm>
#include "common/mmpx.h"

namespace Common {

namespace {

/// Each channel the average of `a` and `b` (the shader's mix(a, b, 0.5)).
constexpr uint32_t Mix(uint32_t a, uint32_t b) {
    return ((a & 0xFEFEFEFEu) >> 1) + ((b & 0xFEFEFEFEu) >> 1) + (a & b & 0x01010101u);
}

/// The shader's luma, brightness times (1 - alpha), in whole numbers (only ever compared).
constexpr uint32_t Luma(uint32_t c) {
    return (54 * (c & 0xFF) + 183 * ((c >> 8) & 0xFF) + 19 * ((c >> 16) & 0xFF)) *
           (255 - (c >> 24));
}

constexpr int kPad = 3; ///< the farthest neighbour a rule reads

} // namespace

void Mmpx2x(const uint32_t* src, uint32_t w, uint32_t h, std::vector<uint32_t>& dst) {
    const std::size_t ow = static_cast<std::size_t>(w) * 2;
    dst.resize(ow * h * 2);
    if (w == 0 || h == 0) {
        return;
    }
    const int iw = static_cast<int>(w);
    const int ih = static_cast<int>(h);
    // the picture with its edge pixels repeated kPad deep: no bounds checks below
    const int pw = iw + 2 * kPad;
    thread_local std::vector<uint32_t> padded;
    padded.resize(static_cast<std::size_t>(pw) * (ih + 2 * kPad));
    for (int y = -kPad; y < ih + kPad; ++y) {
        const uint32_t* row = src + static_cast<std::size_t>(std::clamp(y, 0, ih - 1)) * w;
        uint32_t* prow = padded.data() + static_cast<std::size_t>(y + kPad) * pw;
        for (int x = -kPad; x < iw + kPad; ++x) {
            prow[x + kPad] = row[std::clamp(x, 0, iw - 1)];
        }
    }
    for (int y = 0; y < ih; ++y) {
        for (int x = 0; x < iw; ++x) {
            const uint32_t* here =
                padded.data() + static_cast<std::size_t>(y + kPad) * pw + (x + kPad);
            const auto at = [here, pw](int dx, int dy) { return here[dy * pw + dx]; };
            const uint32_t E = at(0, 0);
            uint32_t J = E, K = E, L = E, M = E;
            const uint32_t A = at(-1, -1), B = at(0, -1), C = at(1, -1);
            const uint32_t D = at(-1, 0), F = at(1, 0);
            const uint32_t G = at(-1, 1), H = at(0, 1), I = at(1, 1);
            if (!(E == A && E == B && E == C && E == D && E == F && E == G && E == H && E == I)) {
                const uint32_t P = at(0, -2), Q = at(-2, 0), R = at(2, 0), S = at(0, 2);
                const uint32_t Bl = Luma(B), Dl = Luma(D), El = Luma(E), Fl = Luma(F),
                               Hl = Luma(H);
                const auto all2 = [](uint32_t b, uint32_t a0, uint32_t a1) {
                    return b == a0 && b == a1;
                };
                const auto all3 = [](uint32_t b, uint32_t a0, uint32_t a1, uint32_t a2) {
                    return b == a0 && b == a1 && b == a2;
                };
                const auto all4 = [](uint32_t b, uint32_t a0, uint32_t a1, uint32_t a2,
                                     uint32_t a3) {
                    return b == a0 && b == a1 && b == a2 && b == a3;
                };
                const auto any3 = [](uint32_t b, uint32_t a0, uint32_t a1, uint32_t a2) {
                    return b == a0 || b == a1 || b == a2;
                };
                const auto none2 = [](uint32_t b, uint32_t a0, uint32_t a1) {
                    return b != a0 && b != a1;
                };
                const auto none4 = [](uint32_t b, uint32_t a0, uint32_t a1, uint32_t a2,
                                      uint32_t a3) {
                    return b != a0 && b != a1 && b != a2 && b != a3;
                };

                // 1:1 slope rules
                if (D == B && D != H && D != F && (El >= Dl || E == A) && any3(E, A, C, G) &&
                    (El < Dl || A != D || E != P || E != Q)) {
                    J = Mix(D, J);
                }
                if (B == F && B != D && B != H && (El >= Bl || E == C) && any3(E, A, C, I) &&
                    (El < Bl || C != B || E != P || E != R)) {
                    K = Mix(B, K);
                }
                if (H == D && H != F && H != B && (El >= Hl || E == G) && any3(E, A, G, I) &&
                    (El < Hl || G != H || E != S || E != Q)) {
                    L = Mix(H, L);
                }
                if (F == H && F != B && F != D && (El >= Fl || E == I) && any3(E, C, G, I) &&
                    (El < Fl || I != H || E != R || E != S)) {
                    M = Mix(F, M);
                }
                // intersection rules
                if (E != F && all4(E, C, I, D, Q) && all2(F, B, H) && F != at(3, 0)) {
                    M = Mix(M, F);
                    K = Mix(K, M);
                }
                if (E != D && all4(E, A, G, F, R) && all2(D, B, H) && D != at(-3, 0)) {
                    L = Mix(L, D);
                    J = Mix(J, L);
                }
                if (E != H && all4(E, G, I, B, P) && all2(H, D, F) && H != at(0, 3)) {
                    M = Mix(M, H);
                    L = Mix(L, M);
                }
                if (E != B && all4(E, A, C, H, S) && all2(B, D, F) && B != at(0, -3)) {
                    K = Mix(K, B);
                    J = Mix(J, K);
                }
                // triangle tips
                if (Bl < El && all4(E, G, H, I, S) && none4(E, A, D, C, F)) {
                    K = Mix(K, B);
                    J = Mix(J, K);
                }
                if (Hl < El && all4(E, A, B, C, P) && none4(E, D, G, I, F)) {
                    M = Mix(M, H);
                    L = Mix(L, M);
                }
                if (Fl < El && all4(E, A, D, G, Q) && none4(E, B, C, I, H)) {
                    M = Mix(M, F);
                    K = Mix(K, M);
                }
                if (Dl < El && all4(E, C, F, I, R) && none4(E, B, A, G, H)) {
                    L = Mix(L, D);
                    J = Mix(J, L);
                }
                // 2:1 slope rules
                if (H != B) {
                    if (H != A && H != E && H != C) {
                        if (all3(H, G, F, R) && none2(H, D, at(2, -1))) {
                            L = Mix(M, L);
                        }
                        if (all3(H, I, D, Q) && none2(H, F, at(-2, -1))) {
                            M = Mix(L, M);
                        }
                    }
                    if (B != I && B != G && B != E) {
                        if (all3(B, A, F, R) && none2(B, D, at(2, 1))) {
                            J = Mix(K, J);
                        }
                        if (all3(B, C, D, Q) && none2(B, F, at(-2, 1))) {
                            K = Mix(J, K);
                        }
                    }
                }
                if (F != D) {
                    if (D != I && D != E && D != C) {
                        if (all3(D, A, H, S) && none2(D, B, at(1, 2))) {
                            J = Mix(L, J);
                        }
                        if (all3(D, G, B, P) && none2(D, H, at(1, -2))) {
                            L = Mix(J, L);
                        }
                    }
                    if (F != E && F != A && F != G) {
                        if (all3(F, C, H, S) && none2(F, B, at(-1, 2))) {
                            K = Mix(M, K);
                        }
                        if (all3(F, I, B, P) && none2(F, H, at(-1, -2))) {
                            M = Mix(K, M);
                        }
                    }
                }
            }
            uint32_t* out = dst.data() + static_cast<std::size_t>(y) * 2 * ow +
                            static_cast<std::size_t>(x) * 2;
            out[0] = J;
            out[1] = K;
            out[ow] = L;
            out[ow + 1] = M;
        }
    }
}

} // namespace Common
