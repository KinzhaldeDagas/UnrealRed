#pragma once

// The cutter meshes are extracted from a user's own RF.exe and are not distributed.
// Generate them with tools/GenerateUnrealGeoRfCutters.py. Without them the project
// still compiles, and no RF cutter shapes are available.
#if __has_include("Generated/RedFactionGeomodCutterFixtures.h")
#include "Generated/RedFactionGeomodCutterFixtures.h"
#else
namespace RedFactionGeomodCutterFixtures
{
struct FVertex
{
    float X;
    float Y;
    float Z;
};

struct FFixture
{
    int32 CutterId;
    const ANSICHAR* Name;
    const FVertex* Vertices;
    int32 VertexCount;
    const int32* Indices;
    int32 IndexCount;
};

inline const FFixture* Resolve(const int32)
{
    return nullptr;
}
}
#endif
