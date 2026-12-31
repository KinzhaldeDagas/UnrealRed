#include "AGRNumerics.h"

namespace agr
{
static void Fft(Cplx* A, int N, bool bInverse, const std::vector<Cplx>& Twiddle)
{
	for (int I = 1, J = 0; I < N; I++)
	{
		int Bit = N >> 1;
		for (; J & Bit; Bit >>= 1) J ^= Bit;
		J ^= Bit;
		if (I < J) std::swap(A[I], A[J]);
	}
	for (int Len = 2; Len <= N; Len <<= 1)
	{
		const int Half = Len / 2, Step = N / Len;
		for (int I = 0; I < N; I += Len)
		{
			for (int K = 0; K < Half; K++)
			{
				const Cplx T = Twiddle[size_t(K) * Step];
				const float Wr = T.real(), Wi = bInverse ? -T.imag() : T.imag();
				const Cplx B = A[I + K + Half], C = A[I + K];
				const Cplx P(B.real() * Wr - B.imag() * Wi, B.real() * Wi + B.imag() * Wr);
				A[I + K] = C + P;
				A[I + K + Half] = C - P;
			}
		}
	}
}

static std::vector<Cplx> Twiddles(int N)
{
	std::vector<Cplx> T(size_t(std::max(N / 2, 1)));
	for (int I = 0; I < N / 2; I++)
	{
		const double Angle = -2 * 3.14159265358979323846 * I / N;
		T[I] = Cplx(float(std::cos(Angle)), float(std::sin(Angle)));
	}
	return T;
}

static void Fft2(Spectrum& S, bool bInverse)
{
	const auto Tw = Twiddles(S.W);
	for (int Y = 0; Y < S.H; Y++) Fft(&S.V[size_t(Y) * S.W], S.W, bInverse, Tw);
	const auto Th = Twiddles(S.H);
	constexpr int Block = 16; // columns at once, for the cache
	std::vector<Cplx> Columns(size_t(S.H) * Block);
	for (int X = 0; X < S.W; X += Block)
	{
		const int N = std::min(Block, S.W - X);
		for (int Y = 0; Y < S.H; Y++)
			for (int I = 0; I < N; I++) Columns[size_t(I) * S.H + Y] = S.V[size_t(Y) * S.W + X + I];
		for (int I = 0; I < N; I++) Fft(&Columns[size_t(I) * S.H], S.H, bInverse, Th);
		for (int Y = 0; Y < S.H; Y++)
			for (int I = 0; I < N; I++) S.V[size_t(Y) * S.W + X + I] = Columns[size_t(I) * S.H + Y];
	}
	if (bInverse)
	{
		const float Scale = 1.f / (float(S.W) * float(S.H));
		for (Cplx& C : S.V) C *= Scale;
	}
}

Spectrum Forward(const Field& In)
{
	Spectrum S{In.W, In.H, std::vector<Cplx>(In.V.begin(), In.V.end())};
	Fft2(S, false);
	return S;
}

Field Inverse(Spectrum In)
{
	Fft2(In, true);
	Field Out(In.W, In.H);
	for (size_t I = 0; I < Out.V.size(); I++) Out.V[I] = In.V[I].real();
	return Out;
}

Field Filter(const Spectrum& In, float StepU, float StepV, const std::function<Cplx(float, float)>& Gain)
{
	Spectrum S{In.W, In.H, std::vector<Cplx>(In.V.size())};
	for (int Y = 0; Y < S.H; Y++)
	{
		const float Fy = float(Y < S.H / 2 ? Y : Y - S.H) / (S.H * StepV);
		for (int X = 0; X < S.W; X++)
		{
			const float Fx = float(X < S.W / 2 ? X : X - S.W) / (S.W * StepU);
			S.V[size_t(Y) * S.W + X] = In.V[size_t(Y) * S.W + X] * Gain(Fx, Fy);
		}
	}
	return Inverse(std::move(S));
}

Field Blur(const Field& In, float Sigma)
{
	if (Sigma <= 0) return In;
	const float K = -.5f * Tau * Tau * Sigma * Sigma;
	return Filter(Forward(In), 1, 1, [K](float X, float Y) { return Cplx(std::exp(K * (X * X + Y * Y)), 0); });
}

float Mean(const Field& F)
{
	double Sum = 0;
	for (float X : F.V) Sum += X;
	return float(Sum / std::max<size_t>(F.V.size(), 1));
}

float Deviation(const Field& F)
{
	const double M = Mean(F);
	double Sum = 0;
	for (float X : F.V) Sum += (X - M) * (X - M);
	return float(std::sqrt(Sum / std::max<size_t>(F.V.size(), 1)));
}

float Quantile(std::vector<float> Values, float Q)
{
	if (Values.empty()) return 0;
	const size_t I = size_t(Clamp01(Q) * float(Values.size() - 1));
	std::nth_element(Values.begin(), Values.begin() + std::ptrdiff_t(I), Values.end());
	return Values[I];
}

float Correlation(const Field& A, const Field& B)
{
	const double Ma = Mean(A), Mb = Mean(B);
	double Ab = 0, Aa = 0, Bb = 0;
	for (size_t I = 0; I < A.V.size(); I++)
	{
		const double X = A.V[I] - Ma, Y = B.V[I] - Mb;
		Ab += X * Y; Aa += X * X; Bb += Y * Y;
	}
	return float(Ab / std::sqrt(std::max(Aa * Bb, 1e-20)));
}

float Octave(float Length, float LowMm)
{
	if (Length <= 0) return 0;
	const float At = std::clamp(-std::log2(Length * LowMm * 1.4142135f), -1.f, 1.f);
	const float C = std::cos(At * Tau / 4);
	return C * C;
}

Field Resample(const Field& In, int W, int H)
{
	if (W == In.W && H == In.H) return In;
	auto Pass = [](const Field& Src, int N, bool bRows)
	{
		const int From = bRows ? Src.W : Src.H, Other = bRows ? Src.H : Src.W;
		Field Out = bRows ? Field(N, Other) : Field(Other, N);
		const float Ratio = float(From) / N, Wide = std::max(1.f, Ratio);
		auto Cubic = [](float X)
		{
			X = std::fabs(X);
			return X < 1 ? 1.5f * X * X * X - 2.5f * X * X + 1 : X < 2 ? -.5f * X * X * X + 2.5f * X * X - 4 * X + 2 : 0.f;
		};
		for (int I = 0; I < N; I++)
		{
			const float C = (I + .5f) * Ratio - .5f;
			const int Lo = int(std::floor(C - 2 * Wide)), Hi = int(std::ceil(C + 2 * Wide));
			std::vector<std::pair<int, float>> Taps;
			float Sum = 0;
			for (int K = Lo; K <= Hi; K++)
				if (const float T = Cubic((K - C) / Wide); T != 0)
				{
					Taps.push_back({Wrap(K, From), T});
					Sum += T;
				}
			for (int J = 0; J < Other; J++)
			{
				float Value = 0;
				for (const auto& [K, T] : Taps) Value += T * (bRows ? Src.At(K, J) : Src.At(J, K));
				(bRows ? Out.At(I, J) : Out.At(J, I)) = Value / Sum;
			}
		}
		return Out;
	};
	return Pass(Pass(In, W, true), H, false);
}

float SampleWrap(const Field& In, float X, float Y)
{
	const float Fx = std::floor(X), Fy = std::floor(Y);
	const int X0 = Wrap(int(Fx), In.W), Y0 = Wrap(int(Fy), In.H), X1 = Wrap(X0 + 1, In.W), Y1 = Wrap(Y0 + 1, In.H);
	const float U = X - Fx, V = Y - Fy;
	return (In.At(X0, Y0) * (1 - U) + In.At(X1, Y0) * U) * (1 - V) + (In.At(X0, Y1) * (1 - U) + In.At(X1, Y1) * U) * V;
}

void Slopes(const Field& Height, float MmU, float MmV, Field& Dx, Field& Dy, bool bWrap)
{
	const int W = Height.W, H = Height.H;
	Dx = Field(W, H);
	Dy = Field(W, H);
	for (int Y = 0; Y < H; Y++)
		for (int X = 0; X < W; X++)
		{
			const int L = bWrap ? Wrap(X - 1, W) : std::max(X - 1, 0), R = bWrap ? Wrap(X + 1, W) : std::min(X + 1, W - 1);
			const int T = bWrap ? Wrap(Y - 1, H) : std::max(Y - 1, 0), B = bWrap ? Wrap(Y + 1, H) : std::min(Y + 1, H - 1);
			Dx.At(X, Y) = (Height.At(R, Y) - Height.At(L, Y)) / ((bWrap ? 2 : std::max(R - L, 1)) * MmU);
			Dy.At(X, Y) = (Height.At(X, B) - Height.At(X, T)) / ((bWrap ? 2 : std::max(B - T, 1)) * MmV);
		}
}

// Frankot and Chellappa 1988, with the exact response of the difference used by Slopes().
void Integrate(const Field& Dx, const Field& Dy, float MmU, float MmV, Field& Out)
{
	const Spectrum A = Forward(Dx), B = Forward(Dy);
	Spectrum S{Dx.W, Dx.H, std::vector<Cplx>(A.V.size())};
	const float Ku = 1 / MmU, Kv = 1 / MmV;
	for (int Y = 0; Y < S.H; Y++)
	{
		const float Wy = std::sin(Tau * Y / S.H) * Kv;
		for (int X = 0; X < S.W; X++)
		{
			const float Wx = std::sin(Tau * X / S.W) * Ku, Power = Wx * Wx + Wy * Wy;
			const size_t I = size_t(Y) * S.W + X;
			if (Power > 1e-6f * (Ku * Ku + Kv * Kv)) S.V[I] = Cplx(0, -1) * (Wx * A.V[I] + Wy * B.V[I]) / Power;
		}
	}
	Out = Inverse(std::move(S));
}

std::array<float, NumBands> BandRms(const Field& Height, float MmU, float MmV)
{
	const Spectrum S = Forward(Height);
	std::array<double, NumBands> Sum{};
	for (int Y = 0; Y < S.H; Y++)
		for (int X = 0; X < S.W; X++)
		{
			const float Fx = float(X < S.W / 2 ? X : X - S.W) / (S.W * MmU), Fy = float(Y < S.H / 2 ? Y : Y - S.H) / (S.H * MmV);
			const float Length = std::hypot(Fx, Fy);
			const double Power = std::norm(S.V[size_t(Y) * S.W + X]);
			for (int B = 0; B < NumBands; B++)
				if (const float O = Octave(Length, float(4 << B)); O > 0) Sum[B] += Power * O * O;
		}
	std::array<float, NumBands> Out{};
	const double N = double(S.W) * S.H;
	for (int B = 0; B < NumBands; B++) Out[B] = float(std::sqrt(Sum[B]) / N);
	return Out;
}

// Exact Euclidean distance (Felzenszwalb and Huttenlocher), periodic by half a turn on each side.
Field DistanceTo(const std::vector<uint8_t>& Set, int W, int H, float MmU, float MmV)
{
	constexpr float Far = 1e12f;
	Field D(W, H, Far);
	for (size_t I = 0; I < Set.size(); I++)
		if (Set[I]) D.V[I] = 0;
	auto Line = [Far](const std::vector<float>& F, std::vector<float>& Out, float Step)
	{
		const int N = int(F.size());
		std::vector<int> P(N);
		std::vector<float> Z(size_t(N) + 1);
		int K = -1;
		const float S2 = Step * Step;
		for (int Q = 0; Q < N; Q++)
		{
			if (F[Q] >= Far) continue;
			float At = -Far;
			while (K >= 0)
			{
				At = ((F[Q] + S2 * Q * Q) - (F[P[K]] + S2 * P[K] * P[K])) / (2 * S2 * (Q - P[K]));
				if (At > Z[K]) break;
				K--;
			}
			if (K < 0) At = -Far;
			P[++K] = Q;
			Z[K] = At;
		}
		if (K < 0) { std::fill(Out.begin(), Out.end(), Far); return; }
		const int Last = K;
		K = 0;
		for (int Q = 0; Q < N; Q++)
		{
			while (K < Last && Z[K + 1] < float(Q)) K++;
			const float X = Step * (Q - P[K]);
			Out[Q] = X * X + F[P[K]];
		}
	};
	auto Pass = [&](int N, int Count, bool bColumns, float Step)
	{
		std::vector<float> In(size_t(N) * 2), Out(size_t(N) * 2);
		for (int J = 0; J < Count; J++)
		{
			for (int I = 0; I < 2 * N; I++)
			{
				const int K = Wrap(I - N / 2, N);
				In[I] = bColumns ? D.At(J, K) : D.At(K, J);
			}
			Line(In, Out, Step);
			for (int I = 0; I < N; I++) (bColumns ? D.At(J, I) : D.At(I, J)) = Out[I + N / 2];
		}
	};
	Pass(H, W, true, MmV);
	Pass(W, H, false, MmU);
	for (float& X : D.V) X = std::sqrt(std::min(X, 1e10f));
	return D;
}
} // namespace agr
