#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundWaveProcedural.h"
#include "RedFactionFinitePcmSoundWave.generated.h"

class FRedFactionFinitePcm16Data;

UCLASS(Transient)
class URedFactionFinitePcmSoundWave final : public USoundWaveProcedural
{
    GENERATED_BODY()

public:
    using USoundWaveProcedural::CreateSoundGenerator;
    URedFactionFinitePcmSoundWave(const FObjectInitializer& ObjectInitializer);
    bool InitializePcm16(const TArray<uint8>& Pcm16,int32 Channels,int32 Rate,FString& OutError);
    virtual ISoundGeneratorPtr CreateSoundGenerator(const FSoundGeneratorInitParams& InParams) override;

private:
    TSharedPtr<const FRedFactionFinitePcm16Data,ESPMode::ThreadSafe> Data;
};
