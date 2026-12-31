#pragma once
#include "AGRCore.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <functional>

namespace agr
{
using Cplx = std::complex<float>;
constexpr float Tau = 6.283185307179586f;

inline float Clamp01(float X) { return X < 0 ? 0.f : X > 1 ? 1.f : X; }
inline float Smooth(float Lo, float Hi, float X)
{
	const float T = Clamp01((X - Lo) / std::max(Hi - Lo, 1e-9f));
	return T * T * (3 - 2 * T);
}
inline int Wrap(int X, int N)
{
	X %= N;
	return X < 0 ? X + N : X;
}
inline uint32_t Hash(uint32_t X)
{
	X ^= X >> 16; X *= 0x7feb352du; X ^= X >> 15; X *= 0x846ca68bu; X ^= X >> 16;
	return X;
}
inline float Unit(uint32_t X) { return float(Hash(X) >> 8) / 16777216.f; }
inline int CeilPow2(int X)
{
	int P = 1;
	while (P < X) P <<= 1;
	return P;
}

struct Spectrum
{
	int W = 0, H = 0;
	std::vector<Cplx> V;
};
Spectrum Forward(const Field& In);
Field Inverse(Spectrum In); // real part
// Multiplies by Gain(fx, fy) with frequencies in cycles per unit of the given steps.
Field Filter(const Spectrum& In, float StepU, float StepV, const std::function<Cplx(float, float)>& Gain);
Field Blur(const Field& In, float Sigma); // texels, periodic, power of two

float Mean(const Field& F);
float Deviation(const Field& F);
float Quantile(std::vector<float> Values, float Q);
float Correlation(const Field& A, const Field& B);
float Octave(float Length, float LowMm);        // share of a frequency in an octave, neighbours add up to 1
Field Resample(const Field& In, int W, int H);  // periodic cubic
float SampleWrap(const Field& In, float X, float Y); // bilinear, texel centres at integers
} // namespace agr
