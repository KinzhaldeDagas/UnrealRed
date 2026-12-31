#include "AGRCore.h"
#include "AGRStructure.h"
#include <limits>

namespace agr
{
namespace
{
constexpr float AssumedTexelMm = 15.625f; // 64 texels to the metre when nobody knows better
constexpr float UsualContrast = .06f;     // log contrast at which an octave earns its full measured depth

Field BandPass(const Spectrum& S, float Mu, float Mv, float Low)
{
	return Filter(S, Mu, Mv, [Low](float X, float Y) { return Cplx(Octave(std::hypot(X, Y), Low), 0); });
}

// Log contrast per octave from 32 to 512 mm, NaN where the picture cannot show it.
std::array<float, 5> Describe(const Field& Luma, float Mu, float Mv, float SourceMm)
{
	std::array<float, 5> Out;
	const Spectrum S = Forward(Luma);
	for (int I = 0; I < 5; I++)
	{
		const float Low = float(32 << I);
		const bool bHolds = Low >= 1.95f * SourceMm && Low * 1.4142f <= std::max(Mu * Luma.W, Mv * Luma.H);
		Out[I] = bHolds ? std::log(Deviation(BandPass(S, Mu, Mv, Low)) + 1e-4f) : std::numeric_limits<float>::quiet_NaN();
	}
	return Out;
}

// Relief per octave, leaning towards the scans whose contrast is spread alike.
std::array<float, NumBands> Match(const Priors& Data, const ClassPrior& C, const std::array<float, 5>& Look,
                                  std::vector<std::pair<std::string, float>>& Near, bool& bMatched)
{
	std::array<float, NumBands> Out = C.Rms;
	std::vector<std::pair<const Reference*, float>> Rows;
	std::vector<float> Gaps;
	for (const Reference& R : Data.References)
	{
		if (R.Material != C.Name) continue;
		float Sum = 0, Square = 0;
		int N = 0;
		for (int I = 0; I < 5; I++)
			if (const float D = R.Look[I] - Look[I]; !std::isnan(D)) { Sum += D; Square += D * D; N++; }
		if (N < 2) continue;
		Rows.push_back({&R, std::sqrt(std::max(Square / N - Sum / N * Sum / N, 0.f))});
		Gaps.push_back(Rows.back().second);
	}
	bMatched = Rows.size() >= 3;
	if (!bMatched) return Out;
	const float Usual = std::max(Quantile(Gaps, .5f), 1e-6f);
	float Total = 0;
	for (auto& [R, G] : Rows) Total += G = std::exp(-2 * (G / Usual) * (G / Usual));
	for (int B = 0; B < NumBands; B++)
	{
		float Sum = 0, Weight = 0;
		for (const auto& [R, G] : Rows)
			if (!std::isnan(R->Rms[B])) { Sum += G * std::log(std::max(R->Rms[B], 1e-4f)); Weight += G; }
		if (Weight > 0) Out[B] = std::exp(Data.MatchWeight * Sum / Weight + (1 - Data.MatchWeight) * std::log(std::max(Out[B], 1e-4f)));
	}
	std::sort(Rows.begin(), Rows.end(), [](const auto& A, const auto& B) { return A.second > B.second; });
	for (size_t I = 0; I < 3; I++) Near.push_back({Rows[I].first->Source + ":" + Rows[I].first->Id, Rows[I].second / Total});
	return Out;
}

// Orange-brown texels. Yellow and red paint fall outside the range.
float RustAt(float R, float G, float B)
{
	const auto Ramp = [](float X, float Lo, float Hi) { return Clamp01((X - Lo) / (Hi - Lo)); };
	const float Rg = R / std::max(G, .02f), Gb = G / std::max(B, .02f);
	return Ramp(Rg, 1.25f, 1.45f) * Ramp(2.9f - Rg, 0, .4f) * Ramp(Gb, 1.05f, 1.25f) * Ramp((R - B) / std::max(R, .2f), .3f, .5f) * Ramp(.75f - R, 0, .15f);
}

// Without a name the picture alone gives a weak guess, never metal or glass.
std::pair<std::string, float> ClassFromLook(float R, float G, float B, const Network& Net, const Grain& Fibre)
{
	const float Warm = (R - B) / std::max(R, .05f), Green = G - std::max(R, B);
	if (Green > .05f) return {"vegetation", .45f};
	if (Net.Confidence > .5f && Fibre.Coherence > .45f && Warm > .2f) return {"wood", .45f};
	if (Net.Confidence > .55f) return {Warm > .45f ? "brick" : "masonry", .48f};
	if (Fibre.Coherence > .55f && Warm > .3f) return {"wood", .42f};
	return {Warm > .4f ? "dirt" : "stone", .34f};
}

void ToNormals(const Field& Height, float Mu, float Mv, bool bWrap, std::vector<std::array<float, 3>>& Out)
{
	Field Dx, Dy;
	Slopes(Height, Mu, Mv, Dx, Dy, bWrap);
	Out.resize(Height.Num());
	for (size_t I = 0; I < Out.size(); I++)
	{
		// v runs down and so does Unreal's bitangent, so both signs match.
		const float X = -Dx.V[I], Y = -Dy.V[I], K = 1 / std::sqrt(X * X + Y * Y + 1);
		Out[I] = {X * K, Y * K, K};
	}
}

Field Occlude(const Field& Height, float Mu, float Mv)
{
	const int W = Height.W, H = Height.H;
	Field Out(W, H, 1);
	constexpr int Directions = 12;
	for (int K = 0; K < Directions; K++)
	{
		const float C = std::cos(Tau * K / Directions), S = std::sin(Tau * K / Directions);
		Field Rise(W, H);
		int Px = 0, Py = 0;
		for (const float D : {1.f, 2.f, 4.f, 8.f, 16.f, 32.f})
		{
			const int Dx = int(std::lround(C * D)), Dy = int(std::lround(S * D));
			if (Dx == Px && Dy == Py) continue;
			Px = Dx; Py = Dy;
			const float Inv = 1 / std::hypot(Dx * Mu, Dy * Mv);
			for (int Y = 0; Y < H; Y++)
			{
				const float* Row = &Height.V[size_t(Wrap(Y + Dy, H)) * W];
				for (int X = 0; X < W; X++)
				{
					float& R = Rise.At(X, Y);
					R = std::max(R, (Row[Wrap(X + Dx, W)] - Height.At(X, Y)) * Inv);
				}
			}
		}
		for (size_t I = 0; I < Out.V.size(); I++) Out.V[I] -= Rise.V[I] * Rise.V[I] / (1 + Rise.V[I] * Rise.V[I]) / Directions;
	}
	return Out;
}

// Noise with the measured depth per octave, stretched along the grain.
Field Grit(int W, int H, float Mu, float Mv, const std::array<float, NumBands + 2>& Rms, int First, int Last, float Angle, float Stretch, uint32_t Seed)
{
	Field White(W, H), Out(W, H);
	for (size_t I = 0; I < White.V.size(); I++)
	{
		const float U = std::max(Unit(Seed + uint32_t(2 * I)), 1e-7f), V = Unit(Seed + uint32_t(2 * I + 1));
		White.V[I] = std::sqrt(-2 * std::log(U)) * std::cos(Tau * V);
	}
	const Spectrum S = Forward(White);
	const float C = std::cos(Angle), Sn = std::sin(Angle), Long = 1 + 5 * Stretch;
	for (int B = First; B <= Last; B++)
	{
		const float Low = std::ldexp(1.f, B); // octave 0 starts at 1 mm
		if (Rms[B] <= 0 || Low < 1.95f * std::max(Mu, Mv)) continue;
		const Field P = Filter(S, Mu, Mv, [=](float X, float Y) { return Cplx(Octave(std::hypot((C * X + Sn * Y) * Long, C * Y - Sn * X), Low), 0); });
		const float K = Rms[B] / std::max(Deviation(P), 1e-9f);
		for (size_t I = 0; I < Out.V.size(); I++) Out.V[I] += P.V[I] * K;
	}
	return Out;
}

// Octaves from 1 mm. Below 4 mm no scan is sharp enough, so depth keeps falling as it did.
std::array<float, NumBands + 2> Fine(const std::array<float, NumBands>& Rms)
{
	std::array<float, NumBands + 2> Out{};
	for (int B = 0; B < NumBands; B++) Out[B + 2] = Rms[B];
	Out[2] = std::min(Rms[0] > 0 ? Rms[0] : .6f * Rms[1], .8f * Rms[1]); // the finest octave carries picture compression
	const float Fall = std::clamp(Out[2] / std::max(Rms[1], 1e-6f), .3f, .55f);
	Out[1] = Out[2] * Fall;
	Out[0] = Out[1] * Fall;
	return Out;
}

template <class T> void Crop(std::vector<T>& V, int From, int W, int H)
{
	std::vector<T> Out(size_t(W) * H);
	for (int Y = 0; Y < H; Y++) std::copy_n(V.begin() + std::ptrdiff_t(size_t(Y) * From), W, Out.begin() + std::ptrdiff_t(size_t(Y) * W));
	V = std::move(Out);
}
} // namespace

bool Reconstruct(const Image& Source, const Settings& Options, const Priors& Data, Result& Out)
{
	Out = Result();
	const auto Fail = [&](const char* Why) { Out.Reason = Why; return false; };
	if (Source.W < 8 || Source.H < 8 || Source.W > 8192 || Source.H > 8192) return Fail("picture must be 8 to 8192 texels wide and high");
	if (Source.V.size() != size_t(Source.W) * Source.H) return Fail("picture size does not match its texels");
	if (Options.MaxSize < 64 || Options.MaxSize > 4096) return Fail("MaxSize must be 64 to 4096");
	const Image* const Slope = Options.NormalMap;
	if (Slope && Slope->V.size() != size_t(Slope->W) * Slope->H) return Fail("normal map size does not match its texels");
	Out.bScaleKnown = Options.TileMmU > 0 && Options.TileMmV > 0;
	const bool bTile = Options.bTile;
	const int Turns = bTile ? 1 : 2; // a picture that does not repeat is mirrored for the transforms
	const float TileU = (Out.bScaleKnown ? Options.TileMmU : Source.W * AssumedTexelMm) * Turns;
	const float TileV = (Out.bScaleKnown ? Options.TileMmV : Source.H * AssumedTexelMm) * Turns;
	const float SourceMm = std::sqrt(TileU / Turns / Source.W * TileV / Turns / Source.H);

	// The picture as periodic planes.
	Field Planes[3];
	const int Mw = Source.W * Turns, Mh = Source.H * Turns;
	for (int C = 0; C < 3; C++)
	{
		Planes[C] = Field(Mw, Mh);
		for (int Y = 0; Y < Mh; Y++)
			for (int X = 0; X < Mw; X++)
				Planes[C].At(X, Y) = Source.V[size_t(Y < Source.H ? Y : Mh - 1 - Y) * Source.W + (X < Source.W ? X : Mw - 1 - X)][C];
	}
	double Opaque = 0;
	for (const auto& P : Source.V) Opaque += P[3] > .99f;
	if (Opaque < .5 * double(Source.V.size())) return Fail("mostly transparent");

	// Analysis grid near the source's own texels.
	const auto Analysis = [&](int N) { return std::clamp(CeilPow2(N), 128 * Turns, 512 * Turns); };
	const int Aw = Analysis(Mw), Ah = Analysis(Mh);
	const float Am = TileU / Aw, An = TileV / Ah;
	const float Scale = std::max(1.f, std::sqrt(float(Aw) / Mw * Ah / Mh));
	Field Rgb[3], Luma(Aw, Ah), Log(Aw, Ah), Tint(Aw, Ah);
	for (int C = 0; C < 3; C++)
	{
		Rgb[C] = Resample(Planes[C], Aw, Ah);
		for (float& X : Rgb[C].V) X = Clamp01(X);
	}
	for (size_t I = 0; I < Luma.V.size(); I++)
	{
		Luma.V[I] = .2126f * Rgb[0].V[I] + .7152f * Rgb[1].V[I] + .0722f * Rgb[2].V[I];
		Log.V[I] = std::log(Luma.V[I] + .08f);
		Tint.V[I] = std::log((Rgb[0].V[I] + .08f) / (.5f * (Rgb[1].V[I] + Rgb[2].V[I]) + .08f));
	}
	const Grain Fibre = FindGrain(Log, Scale);
	Out.GrainAngle = Fibre.Angle;
	Out.Coherence = Fibre.Coherence;

	// What it is made of.
	bool bObject = false;
	auto [Name, ClassConfidence] = ClassFromName(Options.Name, bObject);
	if (!Options.Material.empty())
	{
		if (!FindProfile(Options.Material)) return Fail("unknown material class");
		Name = Options.Material;
		ClassConfidence = 1;
		bObject = false;
	}
	const Profile* Build = Name.empty() ? nullptr : FindProfile(Name);
	Network Net;
	const bool bWantsNetwork = !Build || Build->Layout == ELayout::Blocks || Build->Layout == ELayout::Planks || Build->Layout == ELayout::Sheet;
	if (bWantsNetwork) Net = FindNetwork(Log, Tint, Scale, !Build || Build->Layout == ELayout::Blocks);
	if (!Build)
	{
		std::tie(Name, ClassConfidence) = ClassFromLook(Mean(Rgb[0]), Mean(Rgb[1]), Mean(Rgb[2]), Net, Fibre);
		Build = FindProfile(Name);
	}
	if (bObject) ClassConfidence *= .35f; // a picture of a thing, not a surface
	Out.Material = Name;
	const ClassPrior* Known = Data.Find(Build->Prior);

	// Output grid.
	int Fw = Aw, Fh = Ah;
	while (std::max(TileU / Fw, TileV / Fh) > Options.TargetTexelMm && 2 * std::max(Fw, Fh) <= Options.MaxSize * Turns) { Fw *= 2; Fh *= 2; }
	while (std::max(Fw, Fh) > Options.MaxSize * Turns && std::min(Fw, Fh) > 32) { Fw /= 2; Fh /= 2; }
	const float Mu = TileU / Fw, Mv = TileV / Fh;
	const size_t N = size_t(Fw) * Fh;
	Out.TexelMmU = Mu;
	Out.TexelMmV = Mv;
	const auto ToFine = [&](const Field& F) { return Resample(F, Fw, Fh); };
	const auto Coarse = [&](int X, int Y) { return size_t(std::min(Y * Ah / Fh, Ah - 1)) * Aw + std::min(X * Aw / Fw, Aw - 1); };

	std::array<float, NumBands> Real{};
	bool bMatched = false;
	if (Known) Real = Match(Data, *Known, Describe(Luma, Am, An, SourceMm), Out.References, bMatched);
	float Whole = 0;
	for (const float R : Real) Whole += R * R;
	Whole = std::sqrt(Whole);

	const bool bElements = Net.Confidence > .2f && Build->JointDepth > 0 && bWantsNetwork;
	Evidence& Sure = Out.Confidence;
	Sure.Class = ClassConfidence;
	Sure.Reference = Known ? .4f + .5f * std::min(1.f, Known->Confidence / .5f) + (bMatched ? .1f : 0) : 0;
	Sure.Scale = Out.bScaleKnown ? 1 : .6f;
	// Measured on 31 scans of laid surfaces: 12 of 14 came out right at a full score, 4 of 17 below.
	const bool bLaid = Build->Layout == ELayout::Blocks || Build->Layout == ELayout::Planks;
	Sure.Structure = bLaid ? .25f + .6f * Smooth(.85f, 1, Net.Confidence) : .6f;
	if (Name == "roof_tile") Sure.Reference *= .5f; // no scan shows curved tiles, their depth is an assumption
	Sure.Resolution = Smooth(8, 128, float(std::min(Source.W, Source.H)));
	Sure.Total = Known ? std::pow(Sure.Class, .4f) * std::pow(Sure.Reference, .15f) * std::pow(Sure.Scale, .15f) * std::pow(Sure.Structure, .2f) * std::pow(Sure.Resolution, .1f) : 0;
	Sure.Total = std::min(Sure.Total, Sure.Structure + .2f); // no name makes up for a layout that was not found

	Field Macro(Fw, Fh), Meso(Fw, Fh), Micro(Fw, Fh), Joint(Fw, Fh);
	Out.LateralU = Out.LateralV = Field(Fw, Fh);
	Out.Region.assign(N, uint8_t(ERegion::Body));
	Out.Element.assign(N, 0);
	const float Limit = Options.MaxDepthMm > 0 ? Options.MaxDepthMm : Build->MaxDepthMm;

	// Macro: the elements, their joints and fixtures.
	Field Away; // mm to the nearest joint
	float Half = 0;
	if (bElements)
	{
		Out.Elements = Net.Elements;
		Out.bDarkJoints = Net.bDark;
		Field Coarsely = DistanceTo(Net.Seam, Aw, Ah, Am, An);
		std::vector<float> Radius(Net.Elements, 0), Tone(Net.Elements, 0);
		std::vector<int> Area(Net.Elements, 0);
		for (size_t I = 0; I < Net.Label.size(); I++)
		{
			const int E = Net.Label[I];
			Radius[E] = std::max(Radius[E], Coarsely.V[I]);
			Tone[E] += Log.V[I];
			Area[E]++;
		}
		float ToneMean = 0, ToneSpread = 0;
		for (int E = 0; E < Net.Elements; E++) ToneMean += (Tone[E] /= Area[E]) / Net.Elements;
		for (int E = 0; E < Net.Elements; E++) ToneSpread += (Tone[E] - ToneMean) * (Tone[E] - ToneMean) / Net.Elements;
		ToneSpread = std::sqrt(ToneSpread) + .03f;
		// How clearly each stretch of joint is painted.
		Field Weight(Aw, Ah), Painted(Aw, Ah);
		for (size_t I = 0; I < Weight.V.size(); I++)
			if (Net.Seam[I]) { Weight.V[I] = 1; Painted.V[I] = Net.Joint.V[I]; }
		Weight = Blur(Weight, 4 * Scale);
		Painted = Blur(Painted, 4 * Scale);
		for (size_t I = 0; I < Weight.V.size(); I++) Painted.V[I] = Clamp01(Painted.V[I] / std::max(Weight.V[I], 1e-3f));
		Painted = ToFine(Painted);
		Away = ToFine(Blur(Coarsely, .6f * Scale));
		Half = Net.HalfWidth * std::sqrt(Am * An);
		Out.JointWidthMm = 2 * Half;
		const float Depth = std::min(Build->JointDepth * Whole, .65f * Limit);
		Field Ax, Ay;
		Slopes(Away, Mu, Mv, Ax, Ay);
		double Joints = 0;
		for (int Y = 0; Y < Fh; Y++)
			for (int X = 0; X < Fw; X++)
			{
				const size_t I = size_t(Y) * Fw + X;
				const int E = Net.Label[Coarse(X, Y)];
				const float R = std::max(Radius[E], 1.f), D = std::max(Away.V[I], 0.f);
				const float Shoulder = std::min(Build->ShoulderMm, .6f * R);
				const float T = Smooth(.4f * Half, .4f * Half + Shoulder, D), U = Clamp01(D / R), Sure1 = Smooth(0, .6f, Painted.V[I]);
				const float Lift = (.5f * std::tanh((Tone[E] - ToneMean) / ToneSpread) + Unit(Options.Seed * 7919u + uint32_t(E)) - .5f) * Build->Offset * Depth;
				Macro.V[I] = Sure1 * (-(1 - T) * Depth - T * Build->Dome * Depth * (1 - U) * (1 - U)) + T * Lift;
				Joint.V[I] = 1 - Smooth(.7f * Half, 1.3f * Half + .5f * Shoulder, D);
				if (D < Half) { Out.Region[I] = uint8_t(ERegion::Joint); Joints++; }
				Out.Element[I] = E;
				if (Build->Undercut > 0)
				{
					// The upper shoulder leans over the joint. Only a mesh can show it.
					const float Lean = Build->Undercut * Shoulder * Sure1 * Smooth(.35f, .75f, T) * (1 - Smooth(.85f, 1, T));
					Out.LateralU.V[I] = -Ax.V[I] * Lean;
					Out.LateralV.V[I] = -Ay.V[I] * Lean;
				}
			}
		Out.JointShare = float(Joints / double(N));
	}
	if (Build->Layout == ELayout::Sheet)
	{
		const auto Rivets = FindFixtures(Log, Scale);
		Out.Fixtures = int(Rivets.size());
		for (const Fixture& F : Rivets)
		{
			const float R = F.Radius * std::sqrt(Am * An), Tall = std::min({.45f * R, 6.f, .5f * Limit});
			const int Rx = int(R / Mu) + 2, Ry = int(R / Mv) + 2, Cx = int((F.X + .5f) * Fw / Aw), Cy = int((F.Y + .5f) * Fh / Ah);
			for (int Dy = -Ry; Dy <= Ry; Dy++)
				for (int Dx = -Rx; Dx <= Rx; Dx++)
				{
					const float D = std::hypot(Dx * Mu, Dy * Mv) / R;
					if (D >= 1) continue;
					const size_t I = size_t(Wrap(Cy + Dy, Fh)) * Fw + Wrap(Cx + Dx, Fw);
					Macro.V[I] = std::max(Macro.V[I], Tall * std::sqrt(1 - D * D));
					Out.Region[I] = uint8_t(ERegion::Fixture);
				}
		}
	}

	// Meso: octaves the picture shows, as deep as the scans are there.
	Field Trust(Aw, Ah, 1);
	if (Known)
	{
		// A colour change without shape is paint. Its brightness step is not relief.
		Field Hue[2] = {Field(Aw, Ah), Field(Aw, Ah)}, Hx, Hy, Lx, Ly;
		for (size_t I = 0; I < Luma.V.size(); I++)
		{
			const float Sum = Rgb[0].V[I] + Rgb[1].V[I] + Rgb[2].V[I] + .15f;
			Hue[0].V[I] = Rgb[0].V[I] / Sum;
			Hue[1].V[I] = Rgb[1].V[I] / Sum;
		}
		Slopes(Blur(Log, 1.2f * Scale), 1, 1, Lx, Ly);
		Field Change(Aw, Ah);
		for (Field& C : Hue)
		{
			Slopes(Blur(C, 1.2f * Scale), 1, 1, Hx, Hy);
			for (size_t I = 0; I < Change.V.size(); I++) Change.V[I] += Hx.V[I] * Hx.V[I] + Hy.V[I] * Hy.V[I];
		}
		for (size_t I = 0; I < Trust.V.size(); I++)
		{
			const float K = 5 * std::sqrt(Change.V[I]) / (std::hypot(Lx.V[I], Ly.V[I]) + .01f / Scale);
			Trust.V[I] = 1 / (1 + K * K);
		}
		Field Plain = Log;
		if (bElements)
		{
			// Paint of whole stones and of the mortar is not shape: take each stone's
			// own tone away and carry its surface on under the joint.
			std::vector<float> Sum(Net.Elements, 0), Weight(Net.Elements, 1e-6f);
			for (size_t I = 0; I < Plain.V.size(); I++)
			{
				const float K = 1 - Net.Joint.V[I];
				Sum[Net.Label[I]] += K * Plain.V[I];
				Weight[Net.Label[I]] += K;
			}
			Field Held(Aw, Ah), Free(Aw, Ah);
			const Field Mortar = Resample(Joint, Aw, Ah);
			for (size_t I = 0; I < Plain.V.size(); I++)
			{
				Plain.V[I] -= Sum[Net.Label[I]] / Weight[Net.Label[I]];
				Free.V[I] = 1 - std::max(Clamp01(Mortar.V[I]), Net.Joint.V[I]);
				Held.V[I] = Free.V[I] * Plain.V[I];
			}
			const Field Near = Blur(Held, 3 * Scale), Much = Blur(Free, 3 * Scale);
			for (size_t I = 0; I < Plain.V.size(); I++)
				Plain.V[I] = Held.V[I] + (1 - Free.V[I]) * Near.V[I] / std::max(Much.V[I], .02f);
		}
		Field Tones = ToFine(Plain);
		if (Build->Grain > .5f && Fibre.Coherence > .15f)
		{
			// Fibres run on past a texel. Smooth along them only.
			const float C = std::cos(Fibre.Angle), S = std::sin(Fibre.Angle), K = -.5f * Tau * Tau * 9 * SourceMm * SourceMm;
			Tones = Filter(Forward(Tones), Mu, Mv, [=](float X, float Y) { const float A = C * X + S * Y; return Cplx(std::exp(K * A * A), 0); });
		}
		const Spectrum S = Forward(Tones);
		const auto Built = BandRms(Macro, Mu, Mv);
		const bool bOneSubstance = Name == "stone" || Name == "masonry" || Name == "brick" || Name == "dirt" || Name == "mud" || Name == "sand" || Name == "bark" || Name == "snow";
		for (int B = 0; B < NumBands; B++)
		{
			const float Low = float(4 << B);
			if (Low < 1.95f * SourceMm || Low > std::max(TileU, TileV) || Real[B] <= 0) continue;
			Field P = BandPass(S, Mu, Mv, Low);
			const float Spread = std::max(Deviation(P), 1e-6f);
			// Joints and stones already hold part of this octave's measured depth.
			const float Left = std::max(std::sqrt(std::max(Real[B] * Real[B] - Built[B] * Built[B], 0.f)), .35f * Real[B]);
			// Broad light and dark is mostly paint, unless the thing is all one substance.
			const float Counts = Low < 128 || bOneSubstance ? 1 : std::clamp(Known->Follows[B] / .3f, .4f, 1.f);
			const float K = Left * std::min(1.f, Spread / UsualContrast) * Counts;
			for (size_t I = 0; I < N; I++) Meso.V[I] += K * 2.5f * std::tanh(P.V[I] / Spread / 2.5f);
		}
		// Weigh slopes, not heights, then find the surface closest to them.
		Field Dx, Dy;
		Slopes(Meso, Mu, Mv, Dx, Dy);
		const Field Fine1 = ToFine(Trust);
		Field Nx, Ny;
		if (Slope)
		{
			Nx = Ny = Field(Slope->W, Slope->H);
			for (size_t I = 0; I < Slope->V.size(); I++)
			{
				const auto& P = Slope->V[I];
				const float X = 2 * P[0] - 1, Y = 2 * P[1] - 1, Z = std::sqrt(std::max(1 - X * X - Y * Y, .01f));
				Nx.V[I] = -X / Z;
				Ny.V[I] = -Y / Z;
			}
		}
		for (int Y = 0; Y < Fh; Y++)
			for (int X = 0; X < Fw; X++)
			{
				const size_t I = size_t(Y) * Fw + X;
				const float K = Clamp01(Fine1.V[I]) * (1 - .8f * Joint.V[I]);
				Dx.V[I] *= K;
				Dy.V[I] *= K;
				if (Slope)
				{
					float Px = (X + .5f) * Turns / Fw, Py = (Y + .5f) * Turns / Fh;
					const float Sx = Px > 1 ? -1.f : 1.f, Sy = Py > 1 ? -1.f : 1.f;
					if (Px > 1) Px = 2 - Px;
					if (Py > 1) Py = 2 - Py;
					const float A = Clamp01(Options.NormalMapWeight);
					Dx.V[I] += A * (Sx * SampleWrap(Nx, Px * Slope->W - .5f, Py * Slope->H - .5f) - Dx.V[I]);
					Dy.V[I] += A * (Sy * SampleWrap(Ny, Px * Slope->W - .5f, Py * Slope->H - .5f) - Dy.V[I]);
				}
			}
		Integrate(Dx, Dy, Mu, Mv, Meso);
		if (Build->CrackDepth > 0)
		{
			const Field Cracks = ToFine(FindCracks(Log, Scale));
			for (size_t I = 0; I < N; I++)
			{
				const float C = Clamp01(Cracks.V[I]) * (1 - Joint.V[I]);
				Meso.V[I] -= C * std::min(Build->CrackDepth * Whole, .4f * Limit);
				if (C > .6f && Out.Region[I] == uint8_t(ERegion::Body)) Out.Region[I] = uint8_t(ERegion::Crack);
			}
		}
		// Micro: octaves finer than a source texel exist only in the scans.
		const auto Small = Fine(Real);
		const int Last = std::min(NumBands + 1, int(std::ceil(std::log2(1.95f * SourceMm))) - 1);
		Micro = Grit(Fw, Fh, Mu, Mv, Small, 0, Last, Fibre.Angle, Fibre.Coherence > .15f ? Build->Grain : 0, Options.Seed);
		for (size_t I = 0; I < N; I++) Micro.V[I] *= 1 + .4f * Joint.V[I];
	}

	// Doubt makes things flatter, never wrong and deep.
	const float Gate = Smooth(.2f, .55f, Sure.Total) * std::max(Options.DepthScale, 0.f);
	const float Shape = Build->Layout == ELayout::Sheet ? Smooth(.3f, .7f, Net.Confidence) : Smooth(.2f, .5f, Net.Confidence);
	Field Total(Fw, Fh);
	for (size_t I = 0; I < N; I++)
	{
		const bool bFixture = Out.Region[I] == uint8_t(ERegion::Fixture);
		Macro.V[I] *= Gate * Options.Macro * (bFixture ? 1 : Shape);
		Meso.V[I] *= Gate * Options.Meso;
		Micro.V[I] *= Gate * Options.Micro;
		Out.LateralU.V[I] *= Gate * Options.Macro * Shape;
		Out.LateralV.V[I] *= Gate * Options.Macro * Shape;
		Total.V[I] = Macro.V[I] + Meso.V[I] + Micro.V[I];
	}
	// Most of the surface stays where the old polygon was, so sizes and collision still fit.
	const float Plane = Quantile(Total.V, Options.PlaneQuantile), Under = std::max(.75f * Limit, .01f), Over = std::max(.25f * Limit, .01f);
	for (size_t I = 0; I < N; I++)
	{
		const float X = Total.V[I] - Plane, Y = X < 0 ? -Under * std::tanh(-X / Under) : Over * std::tanh(X / Over);
		const float K = std::fabs(X) > 1e-6f ? Y / X : 1;
		Macro.V[I] = (Macro.V[I] - Plane) * K;
		Meso.V[I] *= K;
		Micro.V[I] *= K;
		Total.V[I] = Macro.V[I] + Meso.V[I] + Micro.V[I];
	}
	Out.Height = std::move(Total);
	if (Options.SplitMm > 0)
	{
		const float Split = Options.SplitMm;
		Out.Base = Filter(Forward(Out.Height), Mu, Mv, [=](float X, float Y)
		{
			const float F = std::hypot(X, Y);
			return Cplx(F <= 0 ? 1.f : Smooth(-.5f, .5f, -std::log2(F * Split)), 0);
		});
	}
	else Out.Base = Out.Height;

	// Everything shading needs, from the same height.
	Out.Occlusion = Occlude(Out.Height, Mu, Mv);
	const Field Around = Blur(Out.Height, std::max(24 / std::sqrt(Mu * Mv), 2.f));
	const float Usual = std::max(Deviation(Out.Height), 1e-4f);
	Out.Cavity = Out.Roughness = Out.Metal = Out.ConfidenceMap = Field(Fw, Fh);
	const Field FineTrust = ToFine(Trust);
	const float Rough = Known ? Known->Roughness : .7f, RoughStd = Known ? Known->RoughnessStd : 0;
	for (int Y = 0; Y < Fh; Y++)
		for (int X = 0; X < Fw; X++)
		{
			const size_t I = size_t(Y) * Fw + X, A = Coarse(X, Y);
			Out.Cavity.V[I] = Clamp01(.5f + .25f * (Around.V[I] - Out.Height.V[I]) / Usual);
			float Rust = 0;
			if (Build->Layout == ELayout::Sheet) Rust = Smooth(.3f, .7f, RustAt(Rgb[0].V[A], Rgb[1].V[A], Rgb[2].V[A]));
			if (Rust > .5f && Out.Region[I] == uint8_t(ERegion::Body)) Out.Region[I] = uint8_t(ERegion::Rust);
			Out.Roughness.V[I] = std::clamp(Rough + 3 * RoughStd * (2 * Out.Cavity.V[I] - 1) + .1f * Rust, .07f, .98f);
			Out.Metal.V[I] = Build->Metal * (1 - Rust);
			Out.ConfidenceMap.V[I] = Sure.Total * (.5f + .5f * Clamp01(FineTrust.V[I]));
		}

	if (!bTile)
	{
		const int Cw = Fw / 2, Ch = Fh / 2;
		for (Field* F : {&Macro, &Meso, &Micro, &Out.Height, &Out.Base, &Out.LateralU, &Out.LateralV, &Out.Occlusion, &Out.Cavity, &Out.Roughness, &Out.Metal, &Out.ConfidenceMap})
		{
			Crop(F->V, Fw, Cw, Ch);
			F->W = Cw;
			F->H = Ch;
		}
		Crop(Out.Region, Fw, Cw, Ch);
		Crop(Out.Element, Fw, Cw, Ch);
	}
	Out.Residual = Out.Height;
	for (size_t I = 0; I < Out.Residual.V.size(); I++) Out.Residual.V[I] -= Out.Base.V[I];
	ToNormals(Out.Height, Mu, Mv, bTile, Out.Normal);
	ToNormals(Out.Residual, Mu, Mv, bTile, Out.ResidualNormal);
	const auto [Low, High] = std::minmax_element(Out.Height.V.begin(), Out.Height.V.end());
	Out.MinMm = *Low;
	Out.MaxMm = *High;

	// Checks on what was made, not on what was meant.
	Metrics& M = Out.Measured;
	M.MacroRms = Deviation(Macro);
	M.MesoRms = Deviation(Meso);
	M.MicroRms = Deviation(Micro);
	Field Stored = Out.Height;
	const float Range = std::max(Out.MaxMm - Out.MinMm, 1e-4f);
	for (float& X : Stored.V) X = std::round((X - Out.MinMm) / Range * 65535) / 65535 * Range;
	std::vector<std::array<float, 3>> Again;
	ToNormals(Stored, Mu, Mv, bTile, Again);
	double Error = 0;
	for (size_t I = 0; I < Again.size(); I++)
	{
		std::array<float, 3> P = Out.Normal[I];
		for (int C = 0; C < 2; C++) P[C] = std::round((.5f + .5f * P[C]) * 255) / 255 * 2 - 1;
		P[2] = std::sqrt(std::max(1 - P[0] * P[0] - P[1] * P[1], 0.f));
		Error += std::acos(std::min(1.f, P[0] * Again[I][0] + P[1] * Again[I][1] + P[2] * Again[I][2]));
	}
	M.NormalErrorDeg = float(Error / double(Again.size()) * 360 / Tau);
	if (bTile)
	{
		// The step across the wrap against the steepest line inside the picture.
		std::vector<double> Columns(Fw, 0), Rows(Fh, 0);
		for (int Y = 0; Y < Fh; Y++)
			for (int X = 0; X < Fw; X++)
			{
				Columns[X] += std::fabs(Out.Height.At(X, Y) - Out.Height.At(Wrap(X - 1, Fw), Y));
				Rows[Y] += std::fabs(Out.Height.At(X, Y) - Out.Height.At(X, Wrap(Y - 1, Fh)));
			}
		M.SeamRatio = float(std::max(Columns[0] / std::max(*std::max_element(Columns.begin() + 1, Columns.end()), 1e-9),
			Rows[0] / std::max(*std::max_element(Rows.begin() + 1, Rows.end()), 1e-9)));
		M.Rms = BandRms(Out.Height, Mu, Mv);
		double Logs = 0;
		int Count = 0;
		for (int B = 0; B < NumBands; B++)
		{
			M.Target[B] = Real[B] * Gate;
			if (float(4 << B) < 1.95f * std::max(Mu, Mv) || float(4 << B) * 1.42f > std::max(TileU, TileV) || M.Target[B] < 1e-3f) continue;
			Logs += std::fabs(std::log(std::max(M.Rms[B], 1e-5f) / M.Target[B]));
			Count++;
		}
		M.SpectrumErrorFactor = Count ? float(std::exp(Logs / Count)) : 1;
	}
	Out.Macro = std::move(Macro);
	Out.Meso = std::move(Meso);
	Out.Micro = std::move(Micro);
	if (!Known) Out.Reason = "no relief is known for this class";
	return true;
}

Plate MakePlate(const std::string& Material, const Priors& Data, int Size, float SizeMm)
{
	Plate Out;
	Out.Size = Size;
	Out.SizeMm = SizeMm;
	const Profile* Build = FindProfile(Material);
	const ClassPrior* Known = Build ? Data.Find(Build->Prior) : nullptr;
	const float Step = SizeMm / Size;
	Out.Height = Out.Roughness = Field(Size, Size);
	if (Known)
	{
		uint32_t Seed = 2166136261u;
		for (const char C : Material) Seed = (Seed ^ uint32_t(C)) * 16777619u;
		Out.Height = Grit(Size, Size, Step, Step, Fine(Known->Rms), 0, 4, 0, Build->Grain, Seed);
		if (Build->Layout == ELayout::Weave)
		{
			// Plain weave: warp and weft pass over each other on a checkerboard.
			const int Threads = std::max(2, int(std::lround(SizeMm / 2.5f / 2)) * 2);
			for (int Y = 0; Y < Size; Y++)
				for (int X = 0; X < Size; X++)
				{
					const float U = float(X) / Size * Threads, V = float(Y) / Size * Threads;
					const float Over = std::sin(Tau / 2 * U) * std::sin(Tau / 2 * V); // changes sign with every crossing
					const float Warp = std::fabs(std::cos(Tau / 2 * U)) + .5f * Over, Weft = std::fabs(std::cos(Tau / 2 * V)) - .5f * Over;
					Out.Height.At(X, Y) += .35f * std::max(Warp, Weft);
				}
		}
		const float M = Mean(Out.Height), D = std::max(Deviation(Out.Height), 1e-6f);
		for (size_t I = 0; I < Out.Height.V.size(); I++)
		{
			Out.Height.V[I] -= M;
			Out.Roughness.V[I] = std::clamp(-Out.Height.V[I] / D / 3, -1.f, 1.f) * Known->RoughnessStd;
		}
	}
	ToNormals(Out.Height, Step, Step, true, Out.Normal);
	return Out;
}
} // namespace agr
