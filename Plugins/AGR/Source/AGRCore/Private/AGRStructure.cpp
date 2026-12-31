#include "AGRStructure.h"
#include <map>
#include <numeric>

namespace agr
{
namespace
{
// Strongest dark and bright line response over 12 directions and the given widths.
void Lines(const Field& L, float Along, std::initializer_list<float> Across, Field& Dark, Field& Bright, bool bAxes = false)
{
	const Spectrum S = Forward(L);
	Dark = Bright = Field(L.W, L.H);
	for (int K = 0; K < 12; K += bAxes ? 6 : 1)
	{
		const float C = std::cos(Tau * K / 24), Sn = std::sin(Tau * K / 24);
		for (const float A : Across)
		{
			const Field R = Filter(S, 1, 1, [=](float X, float Y)
			{
				const float P = Tau * Along * (C * X + Sn * Y), Q = Tau * A * (C * Y - Sn * X);
				return Cplx(-Q * Q * std::exp(-.5f * (P * P + Q * Q)), 0); // second derivative across the line
			});
			for (size_t I = 0; I < R.V.size(); I++)
			{
				Dark.V[I] = std::max(Dark.V[I], R.V[I]);
				Bright.V[I] = std::max(Bright.V[I], -R.V[I]);
			}
		}
	}
}

Field LineEvidence(const Field& Response, float Floor)
{
	const float Strong = std::max(Quantile(Response.V, .955f), Floor);
	Field J = Response;
	for (float& X : J.V) X = Smooth(.25f, .8f, X / Strong);
	return J;
}

struct Sets
{
	std::vector<int> Parent;
	int Add() { Parent.push_back(int(Parent.size())); return Parent.back(); }
	int Root(int X)
	{
		while (Parent[X] != X) X = Parent[X] = Parent[Parent[X]];
		return X;
	}
};

// Regions of a line map: flood from the middles, then drop borders nobody painted.
Network Segment(const Field& J, float Scale)
{
	const int W = J.W, H = J.H;
	const size_t N = J.Num();
	Network Out;
	Out.Joint = J;
	std::vector<uint8_t> Mask(N);
	for (size_t I = 0; I < N; I++) Mask[I] = J.V[I] > .4f;
	const Field D = DistanceTo(Mask, W, H, 1, 1), Soft = Blur(J, .8f * Scale);
	std::vector<float> Key(N);
	for (size_t I = 0; I < N; I++) Key[I] = D.V[I] > 0 ? std::min(D.V[I], 1e4f) : -Soft.V[I];
	std::vector<uint32_t> Order(N);
	std::iota(Order.begin(), Order.end(), 0u);
	std::sort(Order.begin(), Order.end(), [&](uint32_t A, uint32_t B) { return Key[A] != Key[B] ? Key[A] > Key[B] : A < B; });
	std::vector<int> Label(N, -1);
	Sets S;
	std::vector<float> Peak;
	for (const uint32_t P : Order)
	{
		const int X = int(P % W), Y = int(P / W);
		int Best = -1, Uphill = -1;
		float Top = -1e9f;
		for (int Dy = -1; Dy <= 1; Dy++)
			for (int Dx = -1; Dx <= 1; Dx++)
			{
				const size_t Q = size_t(Wrap(Y + Dy, H)) * W + Wrap(X + Dx, W);
				const int L = Label[Q];
				if (L < 0) continue;
				if (Key[Q] > Top) { Top = Key[Q]; Uphill = L; }
				const int R = S.Root(L);
				if (Best < 0 || R == Best) { Best = R; continue; }
				const int Low = Peak[R] < Peak[Best] ? R : Best, High = Low == R ? Best : R;
				if (Peak[Low] - Key[P] < std::max(1.5f * Scale, .3f * Peak[Low])) S.Parent[Low] = High;
				Best = High;
			}
		if (Best < 0)
		{
			Uphill = S.Add();
			Peak.push_back(Key[P]);
		}
		Label[P] = S.Root(Uphill); // steepest way up, so no region creeps along another's edge
	}
	// Merge across weak borders, weakest first, then slivers into their weakest neighbour.
	const float Sliver = 20 * Scale * Scale;
	for (int Pass = 0; Pass < 24; Pass++)
	{
		std::map<std::pair<int, int>, std::pair<float, int>> Border;
		std::map<int, int> Area;
		for (size_t I = 0; I < N; I++) Area[Label[I] = S.Root(Label[I])]++;
		for (int Y = 0; Y < H; Y++)
			for (int X = 0; X < W; X++)
				for (int K = 0; K < 2; K++)
				{
					const size_t A = size_t(Y) * W + X, B = K ? size_t(Wrap(Y + 1, H)) * W + X : size_t(Y) * W + Wrap(X + 1, W);
					if (Label[A] == Label[B]) continue;
					auto& E = Border[std::minmax(Label[A], Label[B])];
					E.first += std::max(J.V[A], J.V[B]);
					E.second++;
				}
		std::vector<std::pair<float, std::pair<int, int>>> Weak;
		for (const auto& [Pair, E] : Border)
		{
			const float M = E.first / E.second;
			const bool bSliver = std::min(Area[Pair.first], Area[Pair.second]) < Sliver;
			if (M < .42f || bSliver) Weak.push_back({M, Pair});
		}
		if (Weak.empty()) break;
		std::sort(Weak.begin(), Weak.end());
		std::vector<uint8_t> Touched(S.Parent.size());
		for (const auto& [M, Pair] : Weak)
		{
			// Whoever's best partner is taken waits a pass, or it would join the far side of a joint.
			const bool bTaken = Touched[Pair.first] || Touched[Pair.second];
			Touched[Pair.first] = Touched[Pair.second] = 1;
			if (!bTaken) S.Parent[Pair.first] = Pair.second;
		}
	}
	std::map<int, int> Compact;
	std::vector<int> Area;
	for (size_t I = 0; I < N; I++)
	{
		const auto [It, bNew] = Compact.insert({S.Root(Label[I]), int(Compact.size())});
		if (bNew) Area.push_back(0);
		Label[I] = It->second;
		Area[It->second]++;
	}
	Out.Seam.assign(N, 0);
	double Sum = 0;
	int Length = 0, Kept = 0;
	for (int Y = 0; Y < H; Y++)
		for (int X = 0; X < W; X++)
		{
			const size_t A = size_t(Y) * W + X;
			const size_t B = size_t(Y) * W + Wrap(X + 1, W), C = size_t(Wrap(Y + 1, H)) * W + X;
			if (Label[A] == Label[B] && Label[A] == Label[C]) continue;
			const float E = std::max({J.V[A], J.V[B], J.V[C]});
			Sum += E;
			Length++;
			if (E > .1f) { Out.Seam[A] = 1; Kept++; }
		}
	Out.Label = std::move(Label);
	Out.Elements = int(Area.size());
	Out.Largest = float(*std::max_element(Area.begin(), Area.end())) / N;
	Out.SeamShare = float(Kept) / N;
	if (Length)
	{
		Out.Evidence = float(Sum / Length);
		const Field Near = DistanceTo(Out.Seam, W, H, 1, 1);
		int Wide = 0;
		for (size_t I = 0; I < N; I++) Wide += J.V[I] > .5f && Near.V[I] < 4 * Scale;
		Out.HalfWidth = std::clamp(.5f * Wide / std::max(Kept, 1), .5f * Scale, 3 * Scale);
	}
	// Lines inside the elements speak against a wall: noise draws them everywhere.
	double Clutter = 0;
	int Interior = 0;
	if (Length)
	{
		const Field Near = DistanceTo(Out.Seam, W, H, 1, 1);
		for (size_t I = 0; I < N; I++)
			if (Near.V[I] > 3 * Scale) { Clutter += J.V[I]; Interior++; }
	}
	const float Clean = Interior ? 1 - Smooth(.06f, .3f, float(Clutter / Interior)) : 0;
	const float Count = Smooth(1.5f, 4, float(Out.Elements));
	Out.Confidence = Smooth(.35f, .85f, Out.Evidence) * Count * Clean * (1 - Smooth(.55f, .95f, Out.Largest));
	return Out;
}
} // namespace

Network FindNetwork(const Field& LogLuma, const Field& Hue, float Scale, bool bAnyPaint)
{
	// Joints are sunk whether they were painted dark, light or in another colour.
	const float Floor = .035f;
	Field Dark, Bright;
	Lines(LogLuma, 6 * Scale, {.9f * Scale, 1.7f * Scale}, Dark, Bright);
	Network Best = Segment(LineEvidence(Dark, Floor), Scale);
	const auto Try = [&](const Field& Response, float Handicap, bool bDark)
	{
		Network Other = Segment(LineEvidence(Response, Floor), Scale);
		// A few strong courses are not a wall. Prefer what explains more of the picture.
		const auto Score = [](const Network& N) { return N.Confidence * (.35f + .65f * Smooth(0, .1f, N.SeamShare * N.Evidence)); };
		if (Score(Other) * Handicap <= Score(Best) + .01f) return;
		Best = std::move(Other);
		Best.bDark = bDark;
	};
	if (!bAnyPaint) return Best;
	// A dark line has weak bright flanks, which are not joints.
	const auto Stronger = [](const Field& X, const Field& Than) { return Quantile(X.V, .98f) > .8f * Quantile(Than.V, .98f); };
	if (Stronger(Bright, Dark)) Try(Bright, .9f, false);
	Field A, B;
	// Small bricks: joints only a few texels long.
	Lines(LogLuma, 3 * Scale, {.7f * Scale, 1.1f * Scale}, A, B);
	Try(A, .85f, true);
	if (Stronger(B, A) && Stronger(B, Dark)) Try(B, .8f, false); // wide dark joints have strong flanks at this width
	Lines(Hue, 6 * Scale, {.9f * Scale, 1.7f * Scale}, A, B);
	if (Stronger(A, B)) Try(A, .85f, false);
	if (Stronger(B, A)) Try(B, .85f, false);
	// Courses of blocks: long level and upright lines survive grain that hides short ones.
	Lines(LogLuma, 11 * Scale, {1.1f * Scale, 1.9f * Scale}, Dark, Bright, true);
	Try(Dark, .8f, true);
	if (Stronger(Bright, Dark)) Try(Bright, .7f, false);
	return Best;
}

Field FindCracks(const Field& LogLuma, float Scale)
{
	Field Dark, Bright;
	Lines(LogLuma, 2.5f * Scale, {.8f * Scale}, Dark, Bright);
	const float Strong = std::max(Quantile(Dark.V, .985f), .06f);
	for (float& X : Dark.V) X = Smooth(.55f, 1.3f, X / Strong);
	return Dark;
}

std::vector<Fixture> FindFixtures(const Field& L, float Scale)
{
	const float Sigmas[] = {1.1f * Scale, 1.6f * Scale, 2.3f * Scale, 3.2f * Scale};
	const int W = L.W, H = L.H;
	const Spectrum S = Forward(L);
	std::vector<Field> Smoothed, Response;
	for (const float Sigma : Sigmas)
	{
		const float K = -.5f * Tau * Tau * Sigma * Sigma;
		Smoothed.push_back(Filter(S, 1, 1, [=](float X, float Y) { return Cplx(std::exp(K * (X * X + Y * Y)), 0); }));
		Response.push_back(Filter(S, 1, 1, [=](float X, float Y)
		{
			const float P = Tau * Tau * (X * X + Y * Y) * Sigma * Sigma;
			return Cplx(P * std::exp(-.5f * P), 0);
		}));
	}
	struct Blob { int X, Y, Level; float Contrast; };
	std::vector<Blob> Blobs;
	for (int K = 0; K < 4; K++)
	{
		const float Least = std::max(.12f, 3.2f * Deviation(Response[K])); // above the dirt
		for (int Y = 0; Y < H; Y++)
			for (int X = 0; X < W; X++)
			{
				const float R = std::fabs(Response[K].At(X, Y));
				if (R < Least) continue;
				bool bPeak = true;
				for (int Dk = -1; Dk <= 1 && bPeak; Dk++)
					for (int Dy = -1; Dy <= 1 && bPeak; Dy++)
						for (int Dx = -1; Dx <= 1 && bPeak; Dx++)
							if ((Dk || Dy || Dx) && K + Dk >= 0 && K + Dk < 4)
								bPeak = R > std::fabs(Response[K + Dk].At(Wrap(X + Dx, W), Wrap(Y + Dy, H)));
				if (!bPeak) continue;
				const Field& G = Smoothed[K];
				const int Xl = Wrap(X - 1, W), Xr = Wrap(X + 1, W), Yt = Wrap(Y - 1, H), Yb = Wrap(Y + 1, H);
				const float Xx = G.At(Xl, Y) + G.At(Xr, Y) - 2 * G.At(X, Y), Yy = G.At(X, Yt) + G.At(X, Yb) - 2 * G.At(X, Y);
				const float Xy = .25f * (G.At(Xr, Yb) + G.At(Xl, Yt) - G.At(Xl, Yb) - G.At(Xr, Yt));
				const float Mid = .5f * (Xx + Yy), Half = std::sqrt(.25f * (Xx - Yy) * (Xx - Yy) + Xy * Xy);
				if (std::fabs(Mid) > 2.5f * Half) Blobs.push_back({X, Y, K, R}); // round, not a line
			}
	}
	std::sort(Blobs.begin(), Blobs.end(), [](const Blob& A, const Blob& B) { return A.Contrast > B.Contrast; });
	if (Blobs.size() > 500) Blobs.resize(500);
	// Dirt is round too. Rivets stand in evenly spaced rows.
	std::vector<Fixture> Out;
	const float Tolerance = 1.3f * Scale;
	auto Delta = [](float D, int N) { return D - N * std::round(D / N); };
	for (const Blob& C : Blobs)
	{
		int Rows = 0;
		for (const Blob& A : Blobs)
		{
			const float Dx = Delta(float(A.X - C.X), W), Dy = Delta(float(A.Y - C.Y), H), Gap = std::hypot(Dx, Dy);
			if (Gap < 4 * Sigmas[C.Level] || Gap > 48 * Scale || std::abs(A.Level - C.Level) > 1) continue;
			for (const Blob& B : Blobs)
				if (std::abs(B.Level - C.Level) <= 1 && std::fabs(Delta(float(B.X - C.X) + Dx, W)) < Tolerance && std::fabs(Delta(float(B.Y - C.Y) + Dy, H)) < Tolerance)
				{
					// The next one along the row must be there as well.
					for (const Blob& E : Blobs)
						if (std::fabs(Delta(float(E.X - C.X) - 2 * Dx, W)) < 2 * Tolerance && std::fabs(Delta(float(E.Y - C.Y) - 2 * Dy, H)) < 2 * Tolerance)
						{
							Rows++;
							break;
						}
					break;
				}
			if (Rows) break;
		}
		bool bClear = Rows > 0;
		for (const Fixture& F : Out) bClear &= std::hypot(Delta(F.X - C.X, W), Delta(F.Y - C.Y, H)) > 2 * Sigmas[C.Level];
		if (bClear) Out.push_back({float(C.X), float(C.Y), 1.5f * Sigmas[C.Level], C.Contrast});
	}
	if (Out.size() < 4) Out.clear();
	return Out;
}

Grain FindGrain(const Field& L, float Scale)
{
	Field Dx, Dy;
	Slopes(Blur(L, .8f * Scale), 1, 1, Dx, Dy);
	double Xx = 0, Yy = 0, Xy = 0;
	for (size_t I = 0; I < Dx.V.size(); I++)
	{
		// Capped, so a few joints do not outvote the fibres.
		const float X = Dx.V[I], Y = Dy.V[I], M = 1 / (.05f + std::hypot(X, Y));
		Xx += X * X * M; Yy += Y * Y * M; Xy += X * Y * M;
	}
	Grain G;
	G.Angle = float(.5 * std::atan2(2 * Xy, Xx - Yy)) + Tau / 4;
	G.Coherence = float(std::sqrt((Xx - Yy) * (Xx - Yy) + 4 * Xy * Xy) / std::max(Xx + Yy, 1e-12));
	return G;
}
} // namespace agr
