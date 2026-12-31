#include "AGRReconstructCommandlet.h"
#include "AGRBuilder.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogAGR, Log, All);

static bool Apply(const TSharedPtr<FJsonObject>& Json, FAGROptions& Out, FString& Error)
{
	for (const auto& Pair : Json->Values)
	{
		const FProperty* P = nullptr;
		for (TFieldIterator<FProperty> It(FAGROptions::StaticStruct()); It; ++It)
			if (It->GetName().Equals(FString(Pair.Key), ESearchCase::IgnoreCase) || FJsonObjectConverter::StandardizeCase(It->GetName()) == FString(Pair.Key)) P = *It;
		if (!P) { Error = TEXT("unknown option ") + FString(Pair.Key); return false; }
	}
	FText Why;
	if (!FJsonObjectConverter::JsonObjectToUStruct(Json.ToSharedRef(), &Out, 0, 0, false, &Why)) { Error = Why.ToString(); return false; }
	return true;
}

bool FAGRBatchConfig::Parse(const FString& Text, const FAGROptions& Start, FAGRBatchConfig& Out, FString& Error)
{
	Out.Defaults = Start;
	Out.Assets.Reset();
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root) { Error = TEXT("not valid JSON"); return false; }
	for (const auto& Pair : Root->Values)
	{
		const FString Key(Pair.Key);
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!Pair.Value->TryGetObject(Object) || (Key != TEXT("defaults") && Key != TEXT("assets"))) { Error = TEXT("unexpected ") + Key; return false; }
		if (Key == TEXT("defaults")) { if (!Apply(*Object, Out.Defaults, Error)) return false; continue; }
		for (const auto& Asset : (*Object)->Values)
		{
			const TSharedPtr<FJsonObject>* Options = nullptr;
			FAGROptions Probe;
			if (!Asset.Value->TryGetObject(Options)) { Error = FString(Asset.Key) + TEXT(" is not an object"); return false; }
			if (!Apply(*Options, Probe, Error)) { Error = FString(Asset.Key) + TEXT(": ") + Error; return false; }
			Out.Assets.Add(FString(Asset.Key), *Options);
		}
	}
	return true;
}

bool FAGRBatchConfig::For(const FString& Path, FAGROptions& Out, FString& Error) const
{
	Out = Defaults;
	for (const FString& Key : {FPaths::GetBaseFilename(Path), Path})
		if (const auto* Json = Assets.Find(Key); Json && !Apply(*Json, Out, Error)) return false;
	return true;
}

int32 UAGRReconstructCommandlet::Main(const FString& Params)
{
	FString Meshes, Textures, Config, Report, Mode, Output = GetDefault<UAGRSettings>()->OutputRoot, Error;
	FParse::Value(*Params, TEXT("Meshes="), Meshes, false);
	FParse::Value(*Params, TEXT("Textures="), Textures, false);
	FParse::Value(*Params, TEXT("Config="), Config);
	FParse::Value(*Params, TEXT("Report="), Report);
	FParse::Value(*Params, TEXT("Output="), Output);
	const bool bRebuild = FParse::Param(*Params, TEXT("Rebuild"));
	FAGRBatchConfig Batch;
	Batch.Defaults = GetDefault<UAGRSettings>()->Defaults;
	if (!Config.IsEmpty())
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Config) || !FAGRBatchConfig::Parse(Text, Batch.Defaults, Batch, Error))
		{
			UE_LOG(LogAGR, Error, TEXT("%s: %s"), *Config, Error.IsEmpty() ? TEXT("cannot read") : *Error);
			return 2;
		}
	}
	if (FParse::Value(*Params, TEXT("Mode="), Mode))
	{
		const int64 V = StaticEnum<EAGRMode>()->GetValueByNameString(Mode);
		if (V == INDEX_NONE) { UE_LOG(LogAGR, Error, TEXT("unknown mode %s"), *Mode); return 2; }
		Batch.Defaults.Mode = EAGRMode(V);
	}
	FParse::Value(*Params, TEXT("TileMm="), Batch.Defaults.TileMm);

	auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
	Registry.SearchAllAssets(true);
	TArray<TPair<FString, bool>> Jobs; // path, is a picture
	const auto Collect = [&](const FString& List, UClass* Class)
	{
		TArray<FString> Parts;
		List.ParseIntoArray(Parts, TEXT(","));
		for (const FString& Part : Parts)
		{
			const bool bPicture = Class == UTexture2D::StaticClass();
			if (bPicture && IFileManager::Get().DirectoryExists(*Part))
			{
				TArray<FString> Files;
				IFileManager::Get().FindFiles(Files, *(Part / TEXT("*.*")), true, false);
				Files.Sort();
				for (const FString& F : Files)
					if (TArray<FString>{TEXT("tga"), TEXT("png"), TEXT("bmp"), TEXT("jpg"), TEXT("jpeg")}.Contains(FPaths::GetExtension(F).ToLower())) Jobs.Add({Part / F, true});
				continue;
			}
			if ((bPicture && IFileManager::Get().FileExists(*Part)) || FPackageName::DoesPackageExist(Part)) { Jobs.Add({Part, bPicture}); continue; }
			FARFilter Filter;
			Filter.PackagePaths.Add(*Part);
			Filter.bRecursivePaths = true;
			Filter.ClassPaths.Add(Class->GetClassPathName());
			TArray<FAssetData> Found;
			Registry.GetAssets(Filter, Found);
			Found.Sort();
			for (const FAssetData& A : Found)
				if (!A.PackageName.ToString().StartsWith(Output + TEXT("/"))) Jobs.Add({A.PackageName.ToString(), bPicture});
			if (Found.IsEmpty()) Jobs.Add({Part, bPicture}); // fails below with its name
		}
	};
	Collect(Meshes, UStaticMesh::StaticClass());
	Collect(Textures, UTexture2D::StaticClass());
	if (Jobs.IsEmpty()) { UE_LOG(LogAGR, Error, TEXT("nothing to do, pass -Meshes= or -Textures=")); return 2; }

	if (!Report.IsEmpty()) IFileManager::Get().MakeDirectory(*Report, true);
	TArray<TSharedPtr<FJsonValue>> Rows;
	int32 Failed = 0;
	for (int32 I = 0; I < Jobs.Num(); I++)
	{
		const auto& [Path, bPicture] = Jobs[I];
		FAGRBuildResult R;
		FAGROptions Options;
		UStaticMesh* Mesh = nullptr;
		if (Batch.For(Path, Options, R.Error))
		{
			if (bPicture)
			{
				UTexture2D* Texture = FPackageName::IsValidLongPackageName(Path) ? LoadObject<UTexture2D>(nullptr, *Path) : AGRBuilder::ImportPicture(Output, Path, R.Error);
				if (Texture)
				{
					// Without any mesh the size of old wall textures has to be assumed: 64 pixels a metre.
					const float Tile = Options.TileMm > 0 ? Options.TileMm : Texture->Source.GetSizeX() * 15.625f;
					Mesh = AGRBuilder::MakePanel(Output, Texture, Tile, R.Error);
				}
			}
			else Mesh = LoadObject<UStaticMesh>(nullptr, *Path);
			if (Mesh) R = AGRBuilder::Build(Mesh, Options, Output, Report, bRebuild);
			else if (R.Error.IsEmpty()) R.Error = TEXT("cannot load");
		}
		auto Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("input"), Path);
		Row->SetBoolField(TEXT("ok"), R.Asset != nullptr);
		Row->SetStringField(TEXT("error"), R.Error);
		Row->SetBoolField(TEXT("reused"), R.bReused);
		Row->SetNumberField(TEXT("seconds"), R.Seconds);
		Row->SetNumberField(TEXT("surface_seconds"), R.SurfaceSeconds);
		Row->SetNumberField(TEXT("mesh_seconds"), R.MeshSeconds);
		Row->SetNumberField(TEXT("asset_seconds"), R.AssetSeconds);
		if (R.Asset)
		{
			Row->SetStringField(TEXT("asset"), R.Asset->GetPathName());
			Row->SetNumberField(TEXT("nanite_triangles"), R.Asset->Mesh->GetNumNaniteTriangles());
			auto Details = MakeShared<FJsonObject>();
			FJsonObjectConverter::UStructToJsonObject(UAGRReconstruction::StaticClass(), R.Asset, Details);
			Row->SetObjectField(TEXT("reconstruction"), Details);
			UE_LOG(LogAGR, Display, TEXT("[%d/%d] %s: %s, %d -> %d triangles, %.1f MB textures, %.1f s%s"), I + 1, Jobs.Num(), *Path, *StaticEnum<EAGRMode>()->GetNameStringByValue(int64(R.Asset->Mode)),
				R.Asset->SourceTriangles, R.Asset->Triangles, R.Asset->TextureBytes / 1048576., R.Seconds, R.bReused ? TEXT(", reused") : TEXT(""));
			for (const FAGRSurface& S : R.Asset->Surfaces)
				UE_LOG(LogAGR, Display, TEXT("    %s: %s, confidence %.2f, %.1f to %.1f mm, %d elements%s%s"), *S.Slot, *S.Class, S.Confidence, S.MinMm, S.MaxMm, S.Elements, S.Note.IsEmpty() ? TEXT("") : TEXT(", "), *S.Note);
		}
		else
		{
			Failed++;
			UE_LOG(LogAGR, Error, TEXT("[%d/%d] %s: %s"), I + 1, Jobs.Num(), *Path, *R.Error);
		}
		Rows.Add(MakeShared<FJsonValueObject>(Row));
		if (I % 8 == 7) CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}
	if (!Report.IsEmpty())
	{
		auto Root = MakeShared<FJsonObject>();
		Root->SetNumberField(TEXT("algorithm"), agr::Version);
		Root->SetNumberField(TEXT("failed"), Failed);
		Root->SetArrayField(TEXT("assets"), Rows);
		FString Text;
		FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text));
		if (!FFileHelper::SaveStringToFile(Text, *(Report / TEXT("report.json")))) { UE_LOG(LogAGR, Error, TEXT("cannot write the report")); return 2; }
	}
	UE_LOG(LogAGR, Display, TEXT("AGR batch: %d made, %d failed"), Jobs.Num() - Failed, Failed);
	return Failed ? 1 : 0;
}
