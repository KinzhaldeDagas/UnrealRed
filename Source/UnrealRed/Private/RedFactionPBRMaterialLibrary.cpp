#include "RedFactionPBRMaterialLibrary.h"

FString FRedFactionPBRMaterialLibraryEntry::BuildIdentity() const
{
    return FString::Printf(
        TEXT("surface=%d:%s:%s:%s:%s:%s:%s:%s:%s:%s:%s:source=%dx%d:generated=%dx%d:height=%.6f:parallax=%.6f:normal=%.6f:appearance=%d:detailuv=%.6f"),
        URedFactionPBRMaterialLibrary::CurrentSchemaVersion,
        *MaterialId,
        *MaterialType,
        *GenerationProfile,
        *SourceSha256,
        *BaseColorSha256,
        *NormalSha256,
        *PropertiesSha256,
        *PipelineSha256,
        *RecipeVersion,
        *ModelRevision,
        SourceWidth,
        SourceHeight,
        Width,
        Height,
        HeightStrength,
        ParallaxHeightRatio,
        NormalStrength,
        static_cast<int32>(AppearancePolicy),
        DetailUVScale);
}

const FRedFactionPBRMaterialLibraryEntry* URedFactionPBRMaterialLibrary::FindEntry(
    const FString& LogicalName) const
{
    return Entries.FindByPredicate([&LogicalName](const FRedFactionPBRMaterialLibraryEntry& Entry)
    {
        return Entry.LogicalName.Equals(LogicalName, ESearchCase::IgnoreCase);
    });
}
