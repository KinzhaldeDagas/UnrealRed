#pragma once

#include "CoreMinimal.h"

class UTextureRenderTargetCube;

/** Surface maps worked out from an original picture, one BGRA8 texel per source texel. */
struct FRedFactionSurfaceDetail
{
    // Tangent space normal.
    TArray<uint8> Normal;
    // R roughness, G metal, B height with 0.5 as the surface.
    TArray<uint8> Properties;
    // The picture itself with age added. Empty when it stays as it was.
    TArray<uint8> Color;
    // Size of the maps when they are finer than the picture.
    FIntPoint Size = FIntPoint::ZeroValue;
};

// Floors and walls laid from tiles, slabs or bricks.
bool IsRedFactionTileTextureName(const FString& TextureName);
// Guns, magazines and cartridges, but not the hands that hold them.
bool IsRedFactionWeaponMetalTextureName(const FString& TextureName);

// Rocket launchers and grenades: old, dull and dirty. All of them are weapon metal too.
bool IsRedFactionWornWeaponTextureName(const FString& TextureName);

// Sinks the joints between tiles, whether they are painted darker or lighter.
bool BuildRedFactionTileDetail(int32 Width, int32 Height, TConstArrayView<uint8> Bgra, FRedFactionSurfaceDetail& OutDetail);
// Bare steel where the picture is grey, paint where it has a colour.
bool BuildRedFactionMetalDetail(int32 Width, int32 Height, TConstArrayView<uint8> Bgra, FRedFactionSurfaceDetail& OutDetail);

// What a wall, floor or door is made of, going by the name of its picture.
enum class ERedFactionWorldSurface : uint8 { None, Metal, Concrete, Panel };
ERedFactionWorldSurface ClassifyRedFactionWorldSurface(const FString& TextureName);
// Seams, dents, dirt, rust and bare steel exactly where the picture shows them.
bool BuildRedFactionWorldDetail(ERedFactionWorldSurface Surface, int32 Width, int32 Height, TConstArrayView<uint8> Bgra,
    FRedFactionSurfaceDetail& OutDetail);

// Boulders, ledges and grit where the picture is lit and dark. Pale pictures get as much shape as bold ones.
bool BuildRedFactionRockDetail(int32 Width, int32 Height, TConstArrayView<uint8> Bgra, FRedFactionSurfaceDetail& OutDetail);

// Dull paint with dust, grime in the corners and bare edges.
bool BuildRedFactionWornDetail(int32 Width, int32 Height, TConstArrayView<uint8> Bgra, FRedFactionSurfaceDetail& OutDetail);

// Woven sacks, sewn shut and dusty, laid out like the shapes that carry them.
bool BuildRedFactionSandbagDetail(bool bTop, int32 Width, int32 Height, TConstArrayView<uint8> Bgra,
    FRedFactionSurfaceDetail& OutDetail);

// Shows or hides the metal of every gun after the PBR switch changed.
void ApplyRedFactionWeaponMetalToggle();

// A small picture of the room around the player for metal to reflect.
UTextureRenderTargetCube* GetRedFactionRoomReflection();
