// Runs the reconstruction core without Unreal. Build and use through Tools/evaluate.py.
// Reads "W H tileU tileV tile name [material]" lines, each followed by W*H*3 bytes; writes one JSON line and raw maps.
#include "../Source/AGRCore/Private/AGRNumerics.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>

int main(int Argc, char** Argv)
{
	if (Argc < 3) { std::fprintf(stderr, "agr_cli priors.tsv outdir [key=value ...] < pictures\n"); return 2; }
	std::ifstream In(Argv[1]);
	std::stringstream Text;
	Text << In.rdbuf();
	agr::Priors Data;
	std::string Error;
	if (!agr::Priors::Parse(Text.str(), Data, Error)) { std::fprintf(stderr, "%s\n", Error.c_str()); return 2; }
	agr::Settings Base;
	for (int I = 3; I < Argc; I++)
	{
		const std::string A = Argv[I];
		const size_t Eq = A.find('=');
		if (Eq == std::string::npos) return 2;
		const std::string K = A.substr(0, Eq);
		const float V = std::strtof(A.c_str() + Eq + 1, nullptr);
		if (K == "size") Base.MaxSize = int(V);
		else if (K == "texel") Base.TargetTexelMm = V;
		else if (K == "macro") Base.Macro = V;
		else if (K == "meso") Base.Meso = V;
		else if (K == "micro") Base.Micro = V;
		else if (K == "split") Base.SplitMm = V;
		else return 2;
	}
	std::string Line;
	while (std::getline(std::cin, Line))
	{
		std::istringstream S(Line);
		agr::Image P;
		agr::Settings O = Base;
		int Tile = 1;
		S >> P.W >> P.H >> O.TileMmU >> O.TileMmV >> Tile >> O.Name >> O.Material;
		O.bTile = Tile != 0;
		std::vector<unsigned char> Raw(size_t(P.W) * P.H * 3);
		if (!std::cin.read(reinterpret_cast<char*>(Raw.data()), std::streamsize(Raw.size()))) return 2;
		P.V.resize(size_t(P.W) * P.H);
		for (size_t I = 0; I < P.V.size(); I++) P.V[I] = {Raw[3 * I] / 255.f, Raw[3 * I + 1] / 255.f, Raw[3 * I + 2] / 255.f, 1};
		agr::Result R;
		const bool bGood = agr::Reconstruct(P, O, Data, R);
		if (bGood)
		{
			std::ofstream Out(std::string(Argv[2]) + "/" + O.Name + ".raw", std::ios::binary);
			for (const agr::Field* F : {&R.Height, &R.Macro, &R.Meso, &R.Micro, &R.Occlusion})
				Out.write(reinterpret_cast<const char*>(F->V.data()), std::streamsize(F->V.size() * 4));
			std::vector<float> Extra(R.Region.begin(), R.Region.end());
			Out.write(reinterpret_cast<const char*>(Extra.data()), std::streamsize(Extra.size() * 4));
			Extra.assign(R.Element.begin(), R.Element.end());
			Out.write(reinterpret_cast<const char*>(Extra.data()), std::streamsize(Extra.size() * 4));
		}
		const auto& C = R.Confidence;
		std::printf("{\"name\":\"%s\",\"ok\":%s,\"reason\":\"%s\",\"class\":\"%s\",\"w\":%d,\"h\":%d,\"texel\":%g,\"min\":%g,\"max\":%g,"
			"\"elements\":%d,\"fixtures\":%d,\"dark\":%s,\"joint_mm\":%g,\"joint_share\":%g,\"coherence\":%g,\"confidence\":%g,\"c_class\":%g,\"c_structure\":%g,"
			"\"macro\":%g,\"meso\":%g,\"micro\":%g,\"normal_error\":%g,\"seam\":%g,\"spectrum\":%g}\n",
			O.Name.c_str(), bGood ? "true" : "false", R.Reason.c_str(), R.Material.c_str(), R.Height.W, R.Height.H, R.TexelMmU, R.MinMm, R.MaxMm,
			R.Elements, R.Fixtures, R.bDarkJoints ? "true" : "false", R.JointWidthMm, R.JointShare, R.Coherence, C.Total, C.Class, C.Structure,
			R.Measured.MacroRms, R.Measured.MesoRms, R.Measured.MicroRms, R.Measured.NormalErrorDeg, R.Measured.SeamRatio, R.Measured.SpectrumErrorFactor);
		std::fflush(stdout);
	}
}
