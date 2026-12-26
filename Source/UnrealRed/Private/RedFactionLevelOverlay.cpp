#include "RedFactionLevelOverlay.h"

#include "RedFactionBlood.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionImportedLevelActor.h"
#include "Components/DecalComponent.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogRedFactionLevelOverlay, Log, All);

namespace RedFactionLevelOverlayPrivate
{
    struct FCorner
    {
        FVector Position;
        FVector2D UV1 = FVector2D::ZeroVector;
        FLinearColor Color = FLinearColor::White;
    };

    FCorner Mix(const FCorner& A, const FCorner& B, const double T)
    {
        return {FMath::Lerp(A.Position, B.Position, T), FMath::Lerp(A.UV1, B.UV1, T),
            FMath::Lerp(A.Color, B.Color, static_cast<float>(T))};
    }

    bool CanCarry(const FRedFactionMeshSection& Section)
    {
        return Section.bRfSurfaceRenderable && !Section.bShowSky && !Section.bSourceSkyRoom &&
            !Section.bTransparent && !Section.bAdditive && !Section.bSkinned && Section.Indices.Num() >= 3;
    }

    // A section that takes the same light as the face it lies on.
    FRedFactionMeshSection LikeReceiver(const FRedFactionMeshSection& Receiver)
    {
        FRedFactionMeshSection Section;
        Section.MaterialIndex = 0;
        Section.LightmapIndex = Receiver.LightmapIndex;
        Section.SourceLightmapTexture = Receiver.SourceLightmapTexture;
        Section.SourceLightmapCacheKey = Receiver.SourceLightmapCacheKey;
        Section.SourceRoomIndex = Receiver.SourceRoomIndex;
        Section.SourceRoomId = Receiver.SourceRoomId;
        Section.bSourceOutsideRoom = Receiver.bSourceOutsideRoom;
        Section.bUseVertexColorsAsSurfaceShading = Receiver.bUseVertexColorsAsSurfaceShading;
        return Section;
    }

    FCorner ReadCorner(const FRedFactionMeshSection& Section, const int32 Vertex)
    {
        return {Section.Positions[Vertex],
            Section.UV1.IsValidIndex(Vertex) ? Section.UV1[Vertex] : FVector2D::ZeroVector,
            Section.VertexColors.IsValidIndex(Vertex) ? Section.VertexColors[Vertex] : FLinearColor::White};
    }

    void ClipAgainst(TArray<FCorner>& Polygon, const FVector& Axis, const double Limit)
    {
        TArray<FCorner> Kept;
        for (int32 Index = 0; Index < Polygon.Num(); ++Index)
        {
            const FCorner& A = Polygon[Index];
            const FCorner& B = Polygon[(Index + 1) % Polygon.Num()];
            const double DA = Limit - (A.Position | Axis), DB = Limit - (B.Position | Axis);
            if (DA >= 0.0) Kept.Add(A);
            if ((DA >= 0.0) != (DB >= 0.0)) Kept.Add(Mix(A, B, DA / (DA - DB)));
        }
        Polygon = MoveTemp(Kept);
    }

    bool ReadTriangle(const FRedFactionMeshSection& Section, const int32 First, FIntVector& OutVertices, FVector& OutNormal)
    {
        OutVertices = FIntVector(Section.Indices[First], Section.Indices[First + 1], Section.Indices[First + 2]);
        if (!Section.Positions.IsValidIndex(OutVertices.X) || !Section.Positions.IsValidIndex(OutVertices.Y) ||
            !Section.Positions.IsValidIndex(OutVertices.Z)) return false;
        const FVector& A = Section.Positions[OutVertices.X];
        OutNormal = FVector::CrossProduct(
            Section.Positions[OutVertices.Z] - A, Section.Positions[OutVertices.Y] - A).GetSafeNormal();
        // The decoded face knows its front even where the winding does not.
        if (Section.Normals.IsValidIndex(OutVertices.X) && (OutNormal | Section.Normals[OutVertices.X]) < 0.0) OutNormal *= -1.0;
        return !OutNormal.IsNearlyZero();
    }
}

bool IsRedFactionBloodTextureName(const FString& TextureName)
{
    return TextureName.Contains(TEXT("bloodsmear")) || TextureName.Contains(TEXT("somenewblood"));
}

bool IsRedFactionSandbagTextureName(const FString& TextureName)
{
    return FPaths::GetBaseFilename(TextureName).StartsWith(TEXT("snd_sandbag"), ESearchCase::IgnoreCase);
}

void BuildRedFactionLevelDecalSections(
    const TArray<FRedFactionLevelDecal>& Decals,
    const TArray<FRedFactionMeshSection>& LevelSections,
    const TFunctionRef<bool(const FRedFactionLevelDecal&)> IsWanted,
    TArray<FRedFactionMeshSection>& OutSections,
    TArray<FRedFactionPlacedDecal>& OutPlaced)
{
    using namespace RedFactionLevelOverlayPrivate;
    OutSections.Reset();
    OutPlaced.Reset();
    TArray<FBox> Bounds;
    for (const FRedFactionMeshSection& Section : LevelSections)
        Bounds.Add(CanCarry(Section) ? FBox(Section.Positions) : FBox(ForceInit));

    TMap<FString, int32> SectionByKey;
    for (int32 DecalIndex = 0; DecalIndex < Decals.Num(); ++DecalIndex)
    {
        const FRedFactionLevelDecal& Decal = Decals[DecalIndex];
        if (Decal.TextureName.IsEmpty() || Decal.Position.ContainsNaN() || Decal.Size.ContainsNaN() ||
            Decal.Size.GetMin() <= 0.0 || Decal.Alpha <= 0) continue;
        const bool bWanted = IsWanted(Decal);
        const FVector Into = Decal.Orientation.Forward, Right = Decal.Orientation.Right, Up = Decal.Orientation.Up;
        const FVector Half = Decal.Size * 0.5;
        const FVector Reach = Into.GetAbs() * Half.Z + Right.GetAbs() * Half.X + Up.GetAbs() * Half.Y;
        const FBox Box(Decal.Position - Reach, Decal.Position + Reach);
        // A tiled picture keeps its shape and repeats along the longer side.
        const double Tile = FMath::Max(FMath::Min(Decal.Size.X, Decal.Size.Y) * FMath::Max(Decal.Scale, 0.01f), 1.0);
        const FVector2D Repeats = Decal.Tiling != 0
            ? FVector2D(Decal.Size.X / Tile, Decal.Size.Y / Tile) : FVector2D(1.0, 1.0);

        struct FWall { FVector Normal; FVector Sum = FVector::ZeroVector; double Area = 0.0; };
        TArray<FWall> Walls;
        for (int32 LevelIndex = 0; LevelIndex < LevelSections.Num(); ++LevelIndex)
        {
            if (!Bounds[LevelIndex].IsValid || !Bounds[LevelIndex].Intersect(Box)) continue;
            const FRedFactionMeshSection& Receiver = LevelSections[LevelIndex];
            FRedFactionMeshSection* Target = nullptr;
            for (int32 First = 0; First + 2 < Receiver.Indices.Num(); First += 3)
            {
                FIntVector Vertices;
                FVector Normal;
                if (!ReadTriangle(Receiver, First, Vertices, Normal) || (Normal | Into) > -0.2) continue;
                TArray<FCorner> Polygon{ReadCorner(Receiver, Vertices.X), ReadCorner(Receiver, Vertices.Y),
                    ReadCorner(Receiver, Vertices.Z)};
                const FVector Axes[] = {Right, -Right, Up, -Up, Into, -Into};
                const double Sizes[] = {Half.X, Half.X, Half.Y, Half.Y, Half.Z, Half.Z};
                for (int32 Side = 0; Side < 6 && Polygon.Num() >= 3; ++Side)
                    ClipAgainst(Polygon, Axes[Side], (Decal.Position | Axes[Side]) + Sizes[Side]);
                if (Polygon.Num() < 3) continue;

                FWall* Wall = Walls.FindByPredicate([&](const FWall& Other) { return (Other.Normal | Normal) > 0.98; });
                if (!Wall) Wall = &Walls.Emplace_GetRef(FWall{Normal});
                for (int32 Corner = 1; Corner + 1 < Polygon.Num(); ++Corner)
                {
                    const double Area = 0.5 * FVector::CrossProduct(Polygon[Corner].Position - Polygon[0].Position,
                        Polygon[Corner + 1].Position - Polygon[0].Position).Size();
                    Wall->Sum += Area * (Polygon[0].Position + Polygon[Corner].Position + Polygon[Corner + 1].Position) / 3.0;
                    Wall->Area += Area;
                }
                if (!bWanted) continue;

                if (!Target)
                {
                    const FString Key = FString::Printf(TEXT("%s|%d|%d|%d|%d|%s|%d"), *Decal.TextureName.ToLower(), Decal.Alpha,
                        Decal.bSelfIlluminated, Receiver.LightmapIndex, Receiver.SourceRoomIndex, *Receiver.SourceLightmapCacheKey,
                        Receiver.bUseVertexColorsAsSurfaceShading);
                    const int32* Known = SectionByKey.Find(Key);
                    if (!Known)
                    {
                        Known = &SectionByKey.Add(Key, OutSections.Num());
                        FRedFactionMeshSection& Section = OutSections.Add_GetRef(LikeReceiver(Receiver));
                        Section.TextureName = Decal.TextureName;
                        Section.bTransparent = true;
                        Section.bFullBright = Decal.bSelfIlluminated;
                        if (Decal.Alpha < 255) Section.PreviewMaterialAlphaKeys = {FMath::Clamp(Decal.Alpha / 255.0f, 0.0f, 1.0f)};
                    }
                    Target = &OutSections[*Known];
                }
                const int32 Base = Target->Positions.Num();
                for (const FCorner& Corner : Polygon)
                {
                    const FVector Local = Corner.Position - Decal.Position;
                    // A hair in front of the wall, and later pictures over earlier ones.
                    Target->Positions.Add(Corner.Position + Normal * (0.35 + 0.02 * (DecalIndex % 16)));
                    Target->Normals.Add(Normal);
                    Target->UV0.Add(FVector2D((Local | Right) / Decal.Size.X + 0.5, 0.5 - (Local | Up) / Decal.Size.Y) * Repeats);
                    Target->UV1.Add(Corner.UV1);
                    Target->VertexColors.Add(Corner.Color);
                }
                // UE front faces satisfy (C-A)x(B-A) along the normal.
                const bool bTurn = (FVector::CrossProduct(Polygon[2].Position - Polygon[0].Position,
                    Polygon[1].Position - Polygon[0].Position) | Normal) < 0.0;
                for (int32 Corner = 1; Corner + 1 < Polygon.Num(); ++Corner)
                {
                    Target->Indices.Append({Base, Base + Corner + (bTurn ? 1 : 0), Base + Corner + (bTurn ? 0 : 1)});
                    Target->TriangleFlags.Add(0);
                }
            }
        }
        const FWall* Largest = nullptr;
        for (const FWall& Wall : Walls) if (!Largest || Wall.Area > Largest->Area) Largest = &Wall;
        if (Largest && Largest->Area > 1.0)
        {
            FRedFactionPlacedDecal& Placed = OutPlaced.AddDefaulted_GetRef();
            Placed.DecalIndex = DecalIndex;
            Placed.Normal = Largest->Normal;
            // The picture stays centred on its own axis.
            const FVector OnWall = Largest->Sum / Largest->Area;
            Placed.Center = Decal.Position + Into * (((OnWall - Decal.Position) | Largest->Normal) /
                FMath::Min(Into | Largest->Normal, -0.2));
            Placed.Area = Largest->Area;
        }
    }
}

FRedFactionSandbagPlace ResolveRedFactionSandbag(const FVector2D& UV, const bool bTop)
{
    FRedFactionSandbagPlace Place;
    // The picture shows two staggered rows; the top looks down on one row.
    // Rows sag, and everything repeats with the picture that covers it.
    const double Rows = bTop ? 1.0 : 2.0;
    const double Turn = UE_DOUBLE_TWO_PI * UV.X;
    const double Down = (UV.Y + 0.020 * FMath::Sin(2.0 * Turn + 1.0) + 0.011 * FMath::Sin(5.0 * Turn + 0.4)) * Rows;
    const double RowAt = FMath::FloorToDouble(Down);
    Place.Row = bTop ? 0 : static_cast<int32>(RowAt - 2.0 * FMath::FloorToDouble(RowAt * 0.5));
    Place.Across = 2.0 * (Down - RowAt) - 1.0;

    // No two bags are filled alike, so their ends do not line up.
    static constexpr double Ends[2][2] = {{0.06, -0.08}, {-0.05, 0.09}};
    // Ends lean a little, as bags slump against each other.
    const double Along = UV.X * 2.0 + (Place.Row == 0 ? 0.0 : 0.5) + 0.035 * Place.Across * (Place.Row == 0 ? 1.0 : -1.0);
    const auto EndOf = [&](const double Bag) { return Bag + Ends[Place.Row][static_cast<int32>(Bag - 2.0 * FMath::FloorToDouble(Bag * 0.5))]; };
    double Bag = FMath::FloorToDouble(Along);
    if (Along < EndOf(Bag)) Bag -= 1.0;
    else if (Along >= EndOf(Bag + 1.0)) Bag += 1.0;
    Place.Bag = static_cast<int32>(Bag);
    Place.Along = 2.0 * (Along - EndOf(Bag)) / (EndOf(Bag + 1.0) - EndOf(Bag)) - 1.0;

    // A stuffed pillow: round corners, a belly that hangs below the middle.
    const double S = FMath::Abs(Place.Along);
    const double T = FMath::Abs(Place.Across - 0.12 * (1.0 - Place.Across * Place.Across));
    const double Pillow = FMath::Sqrt(FMath::Max(1.0 - FMath::Pow(S, 4.5) - FMath::Pow(T, 2.8), 0.0));
    const uint32 Hash = (static_cast<uint32>(Place.Bag) * 374761393u + static_cast<uint32>(static_cast<int32>(RowAt)) * 668265263u) * 1274126177u;
    const double Own = ((Hash >> 12) & 1023) / 1023.0;
    const double Lumps = 0.07 * FMath::Sin(S * 5.0 + Own * 20.0) * FMath::Cos(T * 3.0 + Own * 9.0);
    Place.Height = FMath::Clamp(Pillow * (0.76 + 0.24 * Own + Lumps), 0.0, 1.0);
    return Place;
}

void BuildRedFactionSandbagSections(
    const TArray<FRedFactionMeshSection>& LevelSections, TArray<FRedFactionMeshSection>& OutSections)
{
    using namespace RedFactionLevelOverlayPrivate;
    constexpr double Bulge = 9.0, EdgeRound = 8.0, GridStep = 3.2;
    constexpr int32 MaximumTriangles = 160000;
    OutSections.Reset();

    // Bags flatten towards an edge unless the same wall carries on behind it.
    const auto PointKey = [](const FVector& Point) { return FIntVector(
        FMath::RoundToInt32(Point.X * 4.0), FMath::RoundToInt32(Point.Y * 4.0), FMath::RoundToInt32(Point.Z * 4.0)); };
    using FEdge = TPair<FIntVector, FIntVector>;
    TMap<FEdge, TArray<FVector, TInlineAllocator<2>>> Neighbours;
    const auto EdgeKey = [&](const FVector& A, const FVector& B)
    {
        const FIntVector KA = PointKey(A), KB = PointKey(B);
        const bool bOrder = KA.X != KB.X ? KA.X < KB.X : (KA.Y != KB.Y ? KA.Y < KB.Y : KA.Z < KB.Z);
        return bOrder ? FEdge(KA, KB) : FEdge(KB, KA);
    };
    struct FFace { int32 Section; FIntVector Vertices; FVector Normal; };
    TArray<FFace> Faces;
    for (int32 Index = 0; Index < LevelSections.Num(); ++Index)
    {
        const FRedFactionMeshSection& Section = LevelSections[Index];
        if (!CanCarry(Section) || !IsRedFactionSandbagTextureName(Section.TextureName) ||
            Section.UV0.Num() != Section.Positions.Num()) continue;
        for (int32 First = 0; First + 2 < Section.Indices.Num(); First += 3)
        {
            FFace Face{Index};
            if (!ReadTriangle(Section, First, Face.Vertices, Face.Normal)) continue;
            Faces.Add(Face);
            for (int32 Side = 0; Side < 3; ++Side)
                Neighbours.FindOrAdd(EdgeKey(Section.Positions[Face.Vertices[Side]],
                    Section.Positions[Face.Vertices[(Side + 1) % 3]])).Add(Face.Normal);
        }
    }

    TMap<int32, int32> OutputBySection;
    int32 Triangles = 0;
    for (const FFace& Face : Faces)
    {
        const FRedFactionMeshSection& Source = LevelSections[Face.Section];
        const FVector P[3] = {Source.Positions[Face.Vertices.X], Source.Positions[Face.Vertices.Y], Source.Positions[Face.Vertices.Z]};
        const FVector2D T[3] = {Source.UV0[Face.Vertices.X], Source.UV0[Face.Vertices.Y], Source.UV0[Face.Vertices.Z]};
        const double Longest = FMath::Max3(FVector::Dist(P[0], P[1]), FVector::Dist(P[1], P[2]), FVector::Dist(P[2], P[0]));
        const int32 Steps = FMath::Clamp(FMath::CeilToInt32(Longest / GridStep), 1, 96);
        if (Triangles + Steps * Steps > MaximumTriangles) break;
        Triangles += Steps * Steps;
        const bool bTop = FPaths::GetBaseFilename(Source.TextureName).Contains(TEXT("top"));

        bool bOpenEdge[3];
        for (int32 Side = 0; Side < 3; ++Side)
        {
            const auto& Known = Neighbours[EdgeKey(P[Side], P[(Side + 1) % 3])];
            int32 Same = 0;
            for (const FVector& Normal : Known) Same += (Normal | Face.Normal) > 0.995;
            bOpenEdge[Side] = Same < 2;
        }
        int32* Known = OutputBySection.Find(Face.Section);
        if (!Known)
        {
            Known = &OutputBySection.Add(Face.Section, OutSections.Num());
            FRedFactionMeshSection& Section = OutSections.Add_GetRef(LikeReceiver(Source));
            Section.TextureName = Source.TextureName;
        }
        FRedFactionMeshSection& Out = OutSections[*Known];

        const auto Raise = [&](const FVector& Weights)
        {
            const FVector Flat = P[0] * Weights.X + P[1] * Weights.Y + P[2] * Weights.Z;
            double Round = 1.0;
            for (int32 Side = 0; Side < 3; ++Side)
            {
                if (!bOpenEdge[Side]) continue;
                const double Distance = FMath::PointDistToSegment(Flat, P[Side], P[(Side + 1) % 3]);
                Round *= FMath::Sqrt(FMath::Max(1.0 - FMath::Square(1.0 - FMath::Min(Distance / EdgeRound, 1.0)), 0.0));
            }
            const FVector2D UV = T[0] * Weights.X + T[1] * Weights.Y + T[2] * Weights.Z;
            return Flat + Face.Normal * (0.3 + Bulge * Round * ResolveRedFactionSandbag(UV, bTop).Height);
        };
        const int32 Base = Out.Positions.Num();
        const FCorner Corners[3] = {ReadCorner(Source, Face.Vertices.X), ReadCorner(Source, Face.Vertices.Y),
            ReadCorner(Source, Face.Vertices.Z)};
        const FVector SideA = (P[1] - P[0]).GetSafeNormal(), SideB = FVector::CrossProduct(Face.Normal, SideA);
        const auto WeightsOf = [&](const FVector& Point)
        {
            return FMath::ComputeBaryCentric2D(Point, P[0], P[1], P[2]);
        };
        for (int32 Row = 0; Row <= Steps; ++Row)
            for (int32 Column = 0; Column <= Steps - Row; ++Column)
            {
                const FVector Weights(1.0 - static_cast<double>(Row + Column) / Steps,
                    static_cast<double>(Column) / Steps, static_cast<double>(Row) / Steps);
                const FVector Flat = P[0] * Weights.X + P[1] * Weights.Y + P[2] * Weights.Z;
                // The slope comes from the shape itself, so shared edges shade alike.
                constexpr double Step = 1.0;
                const FVector AcrossA = Raise(WeightsOf(Flat + SideA * Step)) - Raise(WeightsOf(Flat - SideA * Step));
                const FVector AcrossB = Raise(WeightsOf(Flat + SideB * Step)) - Raise(WeightsOf(Flat - SideB * Step));
                FVector Normal = FVector::CrossProduct(AcrossA, AcrossB).GetSafeNormal();
                if ((Normal | Face.Normal) < 0.0) Normal *= -1.0;
                if ((Normal | Face.Normal) < 0.25) Normal = (Normal + Face.Normal * 0.5).GetSafeNormal();
                Out.Positions.Add(Raise(Weights));
                Out.Normals.Add(Normal);
                Out.UV0.Add(T[0] * Weights.X + T[1] * Weights.Y + T[2] * Weights.Z);
                Out.UV1.Add(Corners[0].UV1 * Weights.X + Corners[1].UV1 * Weights.Y + Corners[2].UV1 * Weights.Z);
                Out.VertexColors.Add(Corners[0].Color * static_cast<float>(Weights.X) +
                    Corners[1].Color * static_cast<float>(Weights.Y) + Corners[2].Color * static_cast<float>(Weights.Z));
            }
        const auto At = [&](const int32 Row, const int32 Column)
        {
            return Base + Row * (Steps + 1) - Row * (Row - 1) / 2 + Column;
        };
        const bool bTurn = (FVector::CrossProduct(P[2] - P[0], P[1] - P[0]) | Face.Normal) < 0.0;
        const auto AddTriangle = [&](const int32 A, const int32 B, const int32 C)
        {
            Out.Indices.Append({A, bTurn ? C : B, bTurn ? B : C});
            Out.TriangleFlags.Add(0);
        };
        for (int32 Row = 0; Row < Steps; ++Row)
            for (int32 Column = 0; Column < Steps - Row; ++Column)
            {
                AddTriangle(At(Row, Column), At(Row, Column + 1), At(Row + 1, Column));
                if (Column + 1 < Steps - Row) AddTriangle(At(Row, Column + 1), At(Row + 1, Column + 1), At(Row + 1, Column));
            }
    }
}

void ARedFactionImportedLevelActor::UpdateLevelOverlays()
{
    const bool bWanted = GetNetMode() != NM_DedicatedServer && IsImportedRuntimeGeometryPublished();
    const bool bUnreal = GraphicsPipeline == ERedFactionGraphicsPipeline::Unreal;
    const bool bBags = bUnreal && URedFactionGraphicsPipelineSubsystem::IsPBREnabledFor(GraphicsPipeline);
    // Rebuild for a new level, a change of looks or a hole in a wall.
    const uint64 Look = bUnreal ? (bBags ? 3ull : 2ull) : 1ull;
    const uint64 Key = bWanted
        ? (Look << 32) | HashCombineFast(GetTypeHash(GetImportedRuntimeGeometryPublicationEpoch()),
            GetTypeHash(UnrealGeoTopologySnapshot.TopologyHash))
        : 0ull;
    if (Key == LevelOverlayKey) return;
    LevelOverlayKey = Key;
    if (LevelDecalMeshComponent) LevelDecalMeshComponent->ClearAllMeshSections();
    if (SandbagMeshComponent) SandbagMeshComponent->ClearAllMeshSections();
    for (UDecalComponent* Decal : LevelBloodDecals) if (Decal) Decal->DestroyComponent();
    LevelBloodDecals.Reset();
    if (!bWanted) return;

    const auto Show = [&](TObjectPtr<UProceduralMeshComponent>& Component, const TArray<FRedFactionMeshSection>& Sections)
    {
        if (Sections.IsEmpty()) return;
        if (!Component)
        {
            Component = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
            Component->SetupAttachment(GetRootComponent());
            Component->RegisterComponent();
        }
        FString Error;
        if (!URedFactionImportLibrary::BuildProceduralMeshFromSections(this, Component, Sections, false, Error, GraphicsPipeline))
        {
            UE_LOG(LogRedFactionLevelOverlay, Warning, TEXT("Unable to draw level overlays: %s"), *Error);
        }
        Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Component->SetGenerateOverlapEvents(false);
        Component->SetCanEverAffectNavigation(false);
        Component->SetCastShadow(false);
        Component->SetCastHiddenShadow(false);
    };

    TArray<FRedFactionMeshSection> Sections;
    TArray<FRedFactionPlacedDecal> Placed;
    BuildRedFactionLevelDecalSections(ImportedLevel.Decals, ImportedMeshSections, [&](const FRedFactionLevelDecal& Decal)
    {
        return !bUnreal || !IsRedFactionBloodTextureName(Decal.TextureName);
    }, Sections, Placed);
    Show(LevelDecalMeshComponent, Sections);
    for (const FRedFactionPlacedDecal& Place : Placed)
    {
        const FRedFactionLevelDecal& Decal = ImportedLevel.Decals[Place.DecalIndex];
        if (!bUnreal || !IsRedFactionBloodTextureName(Decal.TextureName)) continue;
        if (UDecalComponent* Blood = URedFactionBloodSubsystem::CreateLevelBlood(this, Decal, Place.Center, Place.Normal))
        {
            LevelBloodDecals.Add(Blood);
        }
    }
    int32 BagSections = 0;
    if (bBags)
    {
        TArray<FRedFactionMeshSection> Bags;
        BuildRedFactionSandbagSections(ImportedMeshSections, Bags);
        BagSections = Bags.Num();
        Show(SandbagMeshComponent, Bags);
        if (SandbagMeshComponent) SandbagMeshComponent->SetReceivesDecals(true);
    }
    UE_LOG(LogRedFactionLevelOverlay, Log, TEXT("%s: %d of %d placed decals found a wall (%d sections, %d wet blood), %d sandbag sections."),
        *ImportedLevel.LogicalFileName, Placed.Num(), ImportedLevel.Decals.Num(), Sections.Num(), LevelBloodDecals.Num(), BagSections);
}
