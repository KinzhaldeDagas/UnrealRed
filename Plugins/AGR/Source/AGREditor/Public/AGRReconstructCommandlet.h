#pragma once
#include "AGRAssets.h"
#include "Commandlets/Commandlet.h"
#include "AGRReconstructCommandlet.generated.h"

/**
 * -run=AGRReconstruct, in batches and without a window.
 *  -Meshes=/Game/A,/Game/Folder    static meshes or whole folders
 *  -Textures=/abs/a.tga,/Game/T    pictures or folders of pictures, each put on a wall panel
 *  -Config=/abs/file.json          {"defaults": {...}, "assets": {"name or path": {...}}}
 *  -Mode= -TileMm= -Output= -Report=/abs/folder -Rebuild
 * Ends with 1 when any asset failed. The others are still made.
 */
UCLASS()
class UAGRReconstructCommandlet : public UCommandlet
{
	GENERATED_BODY()
public:
	virtual int32 Main(const FString& Params) override;
};

struct FAGRBatchConfig
{
	FAGROptions Defaults;
	TMap<FString, TSharedPtr<FJsonObject>> Assets;
	// Unknown keys and values are errors: a typo must not quietly give the default.
	AGREDITOR_API static bool Parse(const FString& Text, const FAGROptions& Start, FAGRBatchConfig& Out, FString& Error);
	AGREDITOR_API bool For(const FString& Path, FAGROptions& Out, FString& Error) const;
};
