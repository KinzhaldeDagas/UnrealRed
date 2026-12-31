#pragma once
// Adaptive Geometric Reconstruction, algorithm core. Standard C++ only, so the
// same code runs inside Unreal and in Tools/agr_cli.cpp for tests against scans.
// Heights are millimetres, positive outwards. Images are row major, v down.
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>
#ifdef AGRCORE_API
#include "HAL/Platform.h" // Unreal's build tool defines the export macro through this
#else
#define AGRCORE_API
#endif

namespace agr
{
constexpr int NumBands = 10; // octaves [4,8) [8,16) ... [2048,4096) mm
constexpr int Version = 1;   // part of every asset identity, raise when results change

struct Field
{
	int W = 0, H = 0;
	std::vector<float> V;
	Field() = default;
	Field(int InW, int InH, float Value = 0) : W(InW), H(InH), V(size_t(InW) * InH, Value) {}
	float& At(int X, int Y) { return V[size_t(Y) * W + X]; }
	float At(int X, int Y) const { return V[size_t(Y) * W + X]; }
	size_t Num() const { return V.size(); }
	bool Empty() const { return V.empty(); }
};

struct Image // sRGB encoded colour, 0..1
{
	int W = 0, H = 0;
	std::vector<std::array<float, 4>> V;
};

struct Reference
{
	std::string Source, Id, Material, License, Kind;
	std::array<float, NumBands> Rms{};
	std::array<float, 5> Look{};
};

struct ClassPrior
{
	std::string Name;
	float Roughness = .7f, RoughnessStd = .04f, Metal = 0, Skew = 0, Grain = 0, F0 = .04f, Confidence = .2f, DepthMm = 10, CheckMm = 0;
	std::array<float, NumBands> Rms{}, Follows{};
};

struct Priors
{
	float MatchWeight = .75f;
	std::vector<std::array<std::string, 4>> Sources; // key, name, url, licence
	std::vector<ClassPrior> Classes;
	std::vector<Reference> References;
	AGRCORE_API const ClassPrior* Find(const std::string& Name) const;
	AGRCORE_API static bool Parse(const std::string& Text, Priors& Out, std::string& Error);
};

enum class ELayout : uint8_t { Rough, Blocks, Planks, Sheet, Weave };
enum class ERegion : uint8_t { Body, Joint, Crack, Fixture, Rust };

// How a class is built. Depths are factors of the class's own measured relief.
struct Profile
{
	std::string Name;
	std::string Prior;      // class whose scans describe it
	ELayout Layout = ELayout::Rough;
	float JointDepth = 2.5f; // times whole measured relief
	float ShoulderMm = 12;   // width over which an element rises from its joint
	float Dome = .3f;        // rounding of elements, share of joint depth
	float Offset = .2f;      // height differences between elements, share of joint depth
	float CrackDepth = 1;    // times whole measured relief
	float Grain = 0;         // stretch of fine relief along the grain, 0..1
	float Undercut = 0;      // sideways push over the joint, share of shoulder
	float MaxDepthMm = 40;   // hard limit of the whole range
	float Metal = 0;
};
AGRCORE_API const std::vector<Profile>& Profiles();
AGRCORE_API const Profile* FindProfile(const std::string& Name);

struct Settings
{
	std::string Name;       // file or asset name, evidence for the class
	std::string Material;   // explicit class, wins over everything
	float TileMmU = 0, TileMmV = 0; // real size of one repeat, 0 when unknown
	bool bTile = true;
	int MaxSize = 1024;
	float TargetTexelMm = 4;
	float Macro = 1, Meso = 1, Micro = 1;
	float DepthScale = 1;   // 1 is physical
	float MaxDepthMm = 0;   // 0 takes the profile's
	float PlaneQuantile = .75f; // this share of the surface lies below the original mesh surface
	float SplitMm = 0;      // wavelengths above this go to Base, the rest to Residual
	const Image* NormalMap = nullptr; // optional tangent space, DirectX green
	float NormalMapWeight = .8f;
	uint32_t Seed = 1;
};

struct Evidence
{
	float Class = 0, Reference = 0, Scale = 0, Structure = 0, Resolution = 0, Total = 0;
};

struct Metrics
{
	float NormalErrorDeg = 0;     // stored normals against the slopes of the 16 bit height
	float SeamRatio = 0;          // step across the wrap over the usual step inside
	float SpectrumErrorFactor = 1; // typical factor between our octaves and the references
	std::array<float, NumBands> Rms{}, Target{};
	float MacroRms = 0, MesoRms = 0, MicroRms = 0;
};

struct Result
{
	std::string Material, Reason;
	Evidence Confidence;
	Metrics Measured;
	std::vector<std::pair<std::string, float>> References;
	float TexelMmU = 0, TexelMmV = 0, MinMm = 0, MaxMm = 0, JointWidthMm = 0;
	bool bScaleKnown = false;
	int Elements = 0, Fixtures = 0;
	bool bDarkJoints = true;
	float JointShare = 0, GrainAngle = 0, Coherence = 0;
	Field Macro, Meso, Micro;      // independent layers, already scaled
	Field Height, Base, Residual;  // Height == Base + Residual
	Field LateralU, LateralV;      // mm along +u and +v, for vector displacement of Base
	std::vector<std::array<float, 3>> Normal, ResidualNormal;
	Field Occlusion, Cavity, Roughness, Metal, ConfidenceMap;
	std::vector<uint8_t> Region;
	std::vector<int> Element;
};

// False with Reason set when the picture cannot be used at all.
AGRCORE_API bool Reconstruct(const Image& Source, const Settings& Options, const Priors& Data, Result& Out);

struct Plate // repeating relief finer than any legacy texel, for shading
{
	int Size = 0;
	float SizeMm = 0;
	std::vector<std::array<float, 3>> Normal;
	Field Height, Roughness; // roughness as a deviation around 0
};
AGRCORE_API Plate MakePlate(const std::string& Material, const Priors& Data, int Size, float SizeMm);

// Shared numerics, public for tests.
AGRCORE_API void Integrate(const Field& Dx, const Field& Dy, float MmU, float MmV, Field& Out); // periodic, power of two
AGRCORE_API void Slopes(const Field& Height, float MmU, float MmV, Field& Dx, Field& Dy, bool bWrap = true);
AGRCORE_API std::array<float, NumBands> BandRms(const Field& Height, float MmU, float MmV);
AGRCORE_API Field DistanceTo(const std::vector<uint8_t>& Set, int W, int H, float MmU, float MmV); // periodic
AGRCORE_API std::pair<std::string, float> ClassFromName(const std::string& Name, bool& bObject);
} // namespace agr
