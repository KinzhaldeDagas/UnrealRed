#include "LegacySurface.h"
#include "Engine/Texture.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"

UMaterialInterface* ULegacyLibrary::Resolve(const FString& Name, const FString& Hash, FIntPoint Size, const bool bLightmapped)
{
    static const FString Path = [] {
        FString Value;
        FParse::Value(FCommandLine::Get(), TEXT("LegacyPBRLibrary="), Value);
        return Value;
    }();
    if (!Path.StartsWith(TEXT("/Game/LegacyPBR/")) || Hash.Len()!=64 || !IsInGameThread())
        return nullptr;
    // The game owns this switch, so ordinary UE projects work without it.
    static const IConsoleVariable* Enabled = IConsoleManager::Get().FindConsoleVariable(TEXT("r.LegacyPBR.Enable"));
    if (Enabled && !Enabled->GetInt()) return nullptr;
    static TStrongObjectPtr<ULegacyLibrary> Library(LoadObject<ULegacyLibrary>(nullptr,*Path));
    if (!Library.IsValid() || (bLightmapped && !Library->SupportsLightmaps())) return nullptr;
    static auto* Substrate = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Substrate"));
    if (Library->bNeedsSubstrate && (!Substrate || !Substrate->GetInt())) return nullptr;
    const FLegacyBinding* Entry = Library->Entries.Find(FPaths::GetCleanFilename(Name).ToLower());
    if (!Entry || Entry->Size!=Size || !Entry->SourceHash.Equals(Hash, ESearchCase::IgnoreCase))
        return nullptr;
    auto* Result = Entry->Material.LoadSynchronous();
    return Result && Result->GetBlendMode()==BLEND_Opaque && !Result->IsTwoSided() ? Result : nullptr;
}

ULegacyWeather::ULegacyWeather()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickInterval = .25f;
}

void ULegacyWeather::TickComponent(float Dt, ELevelTick Type, FActorComponentTickFunction* Function)
{
    Super::TickComponent(Dt, Type, Function);
    Advance(Dt*TimeScale);
}

void ULegacyWeather::Advance(float Seconds)
{
    const auto Sat = [](float X) { return FMath::Clamp(X,0.f,1.f); };
    const float Liquid = Sat((TemperatureC+1)*.5f);
    const float Rain = Sat(Precipitation)*Liquid;
    const float Dry = (.1f+Sat(TemperatureC/35))*(1-Sat(Humidity));
    // Integrate in bounded steps so accumulated rain can run off or freeze.
    for (float Left=FMath::Clamp(Seconds,0.f,3600.f); Left>0; Left-=1)
    {
        const float Dt = FMath::Min(Left,1.f);
        const float Melt = Liquid*FMath::Min(Water.B,.003f+.03f*Dry);
        const float Thaw = Liquid*FMath::Min(Water.A,.01f);
        const float Freeze = (1-Liquid)*Water.G*.04f;
        Water.B = Sat(Water.B+Dt*((Sat(Precipitation)-Rain)*.03f-Melt));
        Water.A = Sat(Water.A+Dt*(Freeze-Thaw));
        Water.R = Sat(Water.R+Dt*((Rain*.17f+Melt)*(1-Water.R)-Dry*.041f*Water.R));
        Water.G = Sat(Water.G+Dt*(Rain*Sat((Water.R-.6f)*2.5f)*.055f+Melt+Thaw-Freeze-(.009f+Dry*.03f)*Water.G));
        Deposits.R = Sat(Deposits.R+Dt*(Sat(DustFlux)*.02f*(1-Water.R)-Rain*.09f*Deposits.R));
        Deposits.G = Sat(Deposits.G+Dt*(Water.R*Deposits.R*.06f-(Dry+Rain)*Deposits.G*.012f));
        Deposits.B = Sat(Deposits.B+Dt*(Water.R*Liquid*.0006f-Dry*.0003f));
        Deposits.A = Sat(Deposits.A+Dt*Water.R*Liquid*.00035f);
        Wood.R = Sat(Wood.R+Dt*(Water.R-Wood.R)*.018f);
        Wood.G = Sat(Wood.G+Dt*Wood.R*Liquid*.00025f);
        Wood.B = Sat(Wood.B+Dt*((1-Liquid)*Sat(Humidity)*.01f-Liquid*.04f));
        Wood.A = Sat((TemperatureC+40)/100);
    }
    if (Collection && GetWorld())
    {
        UKismetMaterialLibrary::SetVectorParameterValue(this,Collection,TEXT("Water"),Water);
        UKismetMaterialLibrary::SetVectorParameterValue(this,Collection,TEXT("Deposits"),Deposits);
        UKismetMaterialLibrary::SetVectorParameterValue(this,Collection,TEXT("Wood"),Wood);
    }
}

void ULegacyWeather::SetLocalState(UMaterialInstanceDynamic* Target,UTexture* StateMask,float Damage)
{
    if (!Target) return;
    if (StateMask) Target->SetTextureParameterValue(TEXT("StateMask"),StateMask);
    Target->SetScalarParameterValue(TEXT("Damage"),FMath::Clamp(Damage,0.f,1.f));
}
