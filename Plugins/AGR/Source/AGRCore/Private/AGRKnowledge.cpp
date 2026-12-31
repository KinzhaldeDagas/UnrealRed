// What is known about materials: the measured priors, how each class is built, and names.
#include "AGRNumerics.h"
#include <cctype>
#include <cstdlib>
#include <limits>
#include <map>
#include <set>
#include <sstream>

namespace agr
{
const ClassPrior* Priors::Find(const std::string& Name) const
{
	for (const ClassPrior& C : Classes)
		if (C.Name == Name) return &C;
	return nullptr;
}

bool Priors::Parse(const std::string& Text, Priors& Out, std::string& Error)
{
	Out = Priors();
	std::istringstream Lines(Text);
	std::string Line;
	int Row = 0;
	auto Number = [](const std::string& S) { return S == "nan" ? std::numeric_limits<float>::quiet_NaN() : std::strtof(S.c_str(), nullptr); };
	auto Or = [](float X, float Default) { return std::isnan(X) ? Default : X; };
	while (std::getline(Lines, Line))
	{
		Row++;
		if (!Line.empty() && Line.back() == '\r') Line.pop_back();
		if (Line.empty() || Line[0] == '#') continue;
		std::vector<std::string> F;
		std::string Item;
		std::istringstream Items(Line);
		while (std::getline(Items, Item, '\t')) F.push_back(Item);
		bool bGood = false;
		if (F[0] == "W" && F.size() == 2)
		{
			Out.MatchWeight = Number(F[1]);
			bGood = Out.MatchWeight >= 0 && Out.MatchWeight <= 1;
		}
		else if (F[0] == "S" && F.size() == 5)
		{
			Out.Sources.push_back({F[1], F[2], F[3], F[4]});
			bGood = true;
		}
		else if (F[0] == "C" && F.size() == 11 + 2 * NumBands)
		{
			ClassPrior C;
			C.Name = F[1];
			C.Roughness = Or(Number(F[2]), .7f);
			C.RoughnessStd = Or(Number(F[3]), .04f);
			C.Metal = Or(Number(F[4]), 0);
			C.Skew = Or(Number(F[5]), 0);
			C.Grain = Or(Number(F[6]), 0);
			C.F0 = Or(Number(F[7]), .04f);
			C.Confidence = Or(Number(F[8]), .1f);
			C.DepthMm = Or(Number(F[9]), 0);
			C.CheckMm = Or(Number(F[10]), 0);
			bGood = true;
			for (int B = 0; B < NumBands; B++)
			{
				C.Rms[B] = Or(Number(F[11 + B]), 0);
				C.Follows[B] = Or(Number(F[11 + NumBands + B]), 0);
				bGood &= C.Rms[B] >= 0 && C.Rms[B] < 200;
			}
			Out.Classes.push_back(C);
		}
		else if (F[0] == "E" && F.size() == 6 + NumBands + 5)
		{
			Reference R;
			R.Source = F[1]; R.Id = F[2]; R.Material = F[3]; R.License = F[4]; R.Kind = F[5];
			for (int B = 0; B < NumBands; B++) R.Rms[B] = Number(F[6 + B]);
			for (int I = 0; I < 5; I++) R.Look[I] = Number(F[6 + NumBands + I]);
			Out.References.push_back(R);
			bGood = true;
		}
		if (!bGood)
		{
			Error = "priors line " + std::to_string(Row) + " is malformed";
			return false;
		}
	}
	if (Out.Classes.empty())
	{
		Error = "priors hold no classes";
		return false;
	}
	return true;
}

const std::vector<Profile>& Profiles()
{
	using L = ELayout;
	// name, prior, layout, joint x relief, shoulder mm, dome, offset, crack, grain, undercut, max mm, metal
	static const std::vector<Profile> Table = {
		{"unknown", "constructed_solid", L::Rough, 1, 8, 0, 0, .5f, 0, 0, 6, 0},
		{"stone", "stone", L::Blocks, 2.2f, 45, .5f, .3f, 1, 0, .1f, 80, 0},
		{"masonry", "masonry", L::Blocks, 3, 30, .35f, .3f, 1, 0, .2f, 60, 0},
		{"brick", "brick", L::Blocks, 3, 10, .12f, .2f, .8f, 0, .1f, 30, 0},
		{"ceramic", "ceramic", L::Blocks, 6, 4, .05f, .05f, .5f, 0, 0, 6, 0},
		{"roof_tile", "brick", L::Blocks, 7, 45, .8f, .05f, .5f, 0, .1f, 30, 0}, // curved, about 13 mm by assumption
		{"polished_stone", "polished_stone", L::Blocks, 3, 4, .03f, .04f, .5f, 0, 0, 5, 0},
		{"concrete", "concrete", L::Blocks, 6, 10, .04f, .05f, 1.5f, 0, 0, 16, 0},
		{"constructed_solid", "constructed_solid", L::Blocks, 8, 10, .04f, .04f, 1.5f, 0, 0, 12, 0},
		{"plaster", "plaster", L::Rough, 4, 8, 0, 0, 2, 0, 0, 8, 0},
		{"asphalt", "asphalt", L::Rough, 1, 8, 0, 0, 2, 0, 0, 15, 0},
		{"dirt", "dirt", L::Rough, 1, 30, .2f, .2f, .6f, 0, 0, 60, 0},
		{"mud", "dirt", L::Rough, 1, 30, .2f, .2f, .8f, 0, 0, 40, 0},
		{"sand", "sand", L::Rough, 1, 30, 0, 0, .2f, 0, 0, 30, 0},
		{"snow", "snow", L::Rough, 1, 60, 0, 0, .2f, 0, 0, 50, 0},
		{"wood", "wood", L::Planks, 4, 5, .08f, .15f, 6, .85f, 0, 12, 0},
		{"bark", "bark", L::Rough, 1, 12, 0, 0, 1.5f, .75f, .1f, 45, 0},
		{"roots", "bark", L::Rough, 1, 12, 0, 0, 1, .7f, 0, 40, 0},
		{"painted_metal", "painted_metal", L::Sheet, 1.5f, 4, 0, .1f, 0, 0, 0, 12, 0},
		{"rusted_metal", "rusted_metal", L::Sheet, 1.5f, 4, 0, .1f, .4f, 0, 0, 12, 0},
		{"metal", "painted_metal", L::Sheet, 1.5f, 4, 0, .1f, 0, .3f, 0, 10, 1},
		{"iron", "painted_metal", L::Sheet, 1.5f, 4, 0, .1f, 0, 0, 0, 12, 1},
		{"steel", "painted_metal", L::Sheet, 1.5f, 3, 0, .1f, 0, .6f, 0, 10, 1},
		{"copper", "painted_metal", L::Sheet, 1.5f, 4, 0, .1f, 0, 0, 0, 10, 1},
		{"bronze", "painted_metal", L::Sheet, 1.5f, 4, 0, .1f, 0, 0, 0, 10, 1},
		{"gold", "painted_metal", L::Sheet, 1.5f, 4, 0, .1f, 0, 0, 0, 10, 1},
		{"fabric", "fabric", L::Weave, 1, 10, 0, 0, 0, .2f, 0, 8, 0},
		{"leather", "leather", L::Rough, 1, 4, 0, 0, 1, 0, 0, 4, 0},
		{"glass", "", L::Rough, 0, 1, 0, 0, 0, 0, 0, 0, 0},
		{"vegetation", "", L::Rough, 0, 1, 0, 0, 0, 0, 0, 0, 0},
	};
	return Table;
}

const Profile* FindProfile(const std::string& Name)
{
	for (const Profile& P : Profiles())
		if (P.Name == Name) return &P;
	return nullptr;
}

std::pair<std::string, float> ClassFromName(const std::string& Name, bool& bObject)
{
	static const std::map<std::string, std::string> Words = {
		{"rock", "stone"}, {"granite", "stone"}, {"boulder", "stone"}, {"cliff", "stone"}, {"cobble", "masonry"}, {"cinderblock", "masonry"},
		{"castlebrick", "masonry"}, {"flagstone", "masonry"}, {"cement", "concrete"}, {"timber", "wood"}, {"plank", "wood"}, {"root", "roots"},
		{"leaf", "vegetation"}, {"grass", "vegetation"}, {"plant", "vegetation"}, {"brass", "bronze"}, {"silver", "metal"},
		{"aluminum", "metal"}, {"chrome", "metal"}, {"carpet", "fabric"}, {"rug", "fabric"}, {"cloth", "fabric"}, {"sandbag", "fabric"},
		{"tile", "ceramic"}, {"tiles", "ceramic"}, {"pottery", "ceramic"}, {"soil", "dirt"}, {"marble", "polished_stone"},
		{"stucco", "plaster"}, {"drywall", "plaster"}, {"rust", "rusted_metal"}, {"rusted", "rusted_metal"}, {"rusty", "rusted_metal"},
		{"road", "asphalt"}, {"metal", "painted_metal"}, {"brownstone", "stone"}};
	// Weaker: common prefixes of early 2000s texture sets.
	static const std::map<std::string, std::string> Prefixes = {{"mtl", "painted_metal"}, {"metal", "painted_metal"}, {"rck", "stone"},
		{"cem", "concrete"}, {"gls", "glass"}, {"sld", "constructed_solid"}, {"pls", "plaster"}, {"wd", "wood"}, {"brk", "brick"}};
	static const char* Things[] = {"sign", "logo", "arrow", "poster", "screen", "monitor", "keypad", "button", "switch", "computer", "console",
		"hazard", "warning", "light", "lite", "lamp", "neon", "icon", "hud", "gauge", "label", "number", "keyboard", "window", "imaging", "font"};
	std::vector<std::string> Tokens;
	std::string Token;
	for (char C : Name + " ")
	{
		if (std::isalpha(static_cast<unsigned char>(C))) Token += char(std::tolower(static_cast<unsigned char>(C)));
		else if (!Token.empty()) { Tokens.push_back(Token); Token.clear(); }
	}
	if (Tokens.size() > 1 && Tokens[0] == "t") Tokens.erase(Tokens.begin()); // Unreal's own prefix for textures
	bObject = false;
	std::map<std::string, size_t> Found; // class -> length of the word that named it
	for (const std::string& T : Tokens)
	{
		for (const char* W : Things) bObject |= T.find(W) != std::string::npos;
		// The longest known word inside a compound wins: "castlebrick" over "brick".
		std::string Best;
		size_t Length = 0;
		auto Try = [&](const std::string& Word, const std::string& Class)
		{
			const bool bHit = T == Word || (Word.size() > 3 && T.find(Word) != std::string::npos);
			if (bHit && Word.size() > Length) { Best = Class; Length = Word.size(); }
		};
		for (const auto& [Word, Class] : Words) Try(Word, Class);
		for (const Profile& P : Profiles())
			if (P.Name != "unknown") Try(P.Name, P.Name);
		if (Length) Found[Best] = std::max(Found[Best], Length);
	}
	const std::string Prefix = !Tokens.empty() && Prefixes.count(Tokens[0]) ? Prefixes.at(Tokens[0]) : "";
	if (Found.count("rusted_metal"))
		for (const char* M : {"painted_metal", "metal", "iron", "steel"}) Found.erase(M);
	if (Found.count("ceramic") && std::find(Tokens.begin(), Tokens.end(), "roof") != Tokens.end()) return {"roof_tile", .9f};
	if (Found.size() > 1) Found.erase("painted_metal"); // the generic word says what is underneath
	if (Found.count("masonry") || Found.count("brick")) Found.erase("stone");
	if (Found.size() == 1) return {Found.begin()->first, .86f};
	if (Found.size() > 1) return {"", 0.f};
	if (!Prefix.empty()) return {Prefix, .72f};
	return {"", 0.f};
}
} // namespace agr
