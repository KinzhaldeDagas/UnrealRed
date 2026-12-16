#pragma once

#include "CoreMinimal.h"
#include "RedFactionVirtualFileTypes.generated.h"

UENUM(BlueprintType)
enum class ERedFactionStreamedAssetKind : uint8
{
    Unknown UMETA(DisplayName="Unknown"),
    Level UMETA(DisplayName="Level"),
    StaticMesh UMETA(DisplayName="Static Mesh"),
    CharacterMesh UMETA(DisplayName="Character Mesh"),
    Animation UMETA(DisplayName="Animation"),
    Table UMETA(DisplayName="Table"),
    Texture UMETA(DisplayName="Texture"),
    Audio UMETA(DisplayName="Audio"),
    Movie UMETA(DisplayName="Movie")
};

USTRUCT(BlueprintType)
struct FRedFactionVirtualFileLocation
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LogicalFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString SourceArchivePath;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 Offset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 Size = 0;

    // RF's unified VFile resolver checks registered loose files before VPP
    // members. This flag identifies a location whose physical source is that
    // winning loose file rather than a slice of an archive.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bLooseFileOverride = false;

    // RF looks up a loose file by the complete lowercased request, but strips
    // directories for its later VPP fallback. A qualified request therefore
    // cannot select a bare loose entry even when the basenames match.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bPathQualifiedLookup = false;

    // Monotonic identity of the selected root/mod snapshot that produced this
    // location. Cache commits reject retained locations from an older epoch,
    // even when a refreshed archive keeps the same path and byte layout.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 SourceGeneration = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionRflSectionInfo
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Type = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString TypeName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 Offset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 Size = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionRflSummary
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LogicalFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 Version = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 Timestamp = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 PlayerStartOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 LevelInfoOffset = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 SectionCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LevelName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString ModName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionRflSectionInfo> Sections;
};

USTRUCT(BlueprintType)
struct FRedFactionAssetScanResults
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString InstallRoot;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 InstallFileCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FString> ArchivePaths;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 VirtualFileCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 OtherVirtualFileCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FString> LevelFiles;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FString> MeshFiles;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FString> TableFiles;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FString> TextureFiles;
};

USTRUCT(BlueprintType)
struct FRedFactionAssetStreamManifestEntry
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LogicalFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString Extension;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    ERedFactionStreamedAssetKind AssetKind = ERedFactionStreamedAssetKind::Unknown;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionVirtualFileLocation Location;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bPrimaryPreviewAsset = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 StreamingPriority = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionAssetStreamManifest
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString InstallRoot;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 EntryCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 TotalBytes = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 LevelCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 MeshCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 AnimationCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 TableCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 TextureCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 AudioCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 MovieCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 OtherCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FString> ArchivePaths;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<FRedFactionAssetStreamManifestEntry> Entries;
};

USTRUCT(BlueprintType)
struct FRedFactionAssetStreamCacheStats
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 CacheBudgetBytes = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 CachedBytes = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 CachedFileCount = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 CacheSerial = 0;
};

USTRUCT(BlueprintType)
struct FRedFactionAssetStreamBatchSummary
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString RequestId;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 RequestedFiles = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 CompletedFiles = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 SuccessfulFiles = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 FailedFiles = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int32 CacheHits = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 RequestedBytes = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    int64 CompletedBytes = 0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float ElapsedSeconds = 0.0f;
};

USTRUCT(BlueprintType)
struct FRedFactionAssetStreamResult
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString RequestId;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString LogicalFileName;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    ERedFactionStreamedAssetKind AssetKind = ERedFactionStreamedAssetKind::Unknown;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FRedFactionVirtualFileLocation Location;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bSuccess = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    bool bFromCache = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    FString Error;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    TArray<uint8> Bytes;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Red Faction")
    float ReadSeconds = 0.0f;
};
