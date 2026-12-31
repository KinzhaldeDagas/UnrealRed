#pragma once
#include "AGRNumerics.h"

namespace agr
{
// Closed elements such as stones, tiles or planks, and the joints between them.
struct Network
{
	std::vector<int> Label;       // element per texel
	std::vector<uint8_t> Seam;    // texels on an evidenced boundary
	Field Joint;                  // line evidence 0..1
	int Elements = 0;
	float Evidence = 0, Largest = 1, Confidence = 0;
	float HalfWidth = 0;          // texels
	float SeamShare = 0;
	bool bDark = true;
};
// Scale: analysis texels per source texel.
Network FindNetwork(const Field& LogLuma, const Field& Hue, float Scale, bool bAnyPaint);
Field FindCracks(const Field& LogLuma, float Scale); // short dark lines, 0..1

struct Fixture { float X, Y, Radius, Contrast; };
std::vector<Fixture> FindFixtures(const Field& LogLuma, float Scale); // rivets and bolts standing in rows

struct Grain { float Angle = 0, Coherence = 0; };
Grain FindGrain(const Field& LogLuma, float Scale); // Angle of the fibres, radians, v down
} // namespace agr
