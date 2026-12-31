#include "RedFactionBrowserCharacter.h"

#include "RedFactionGameSettings.h"
#include "Sound/SoundClass.h"
#include "AudioDevice.h"
#include "Components/AudioComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "RedFactionBurnWorldSubsystem.h"
#include "RedFactionEntitySpeechResources.h"
#include "RedFactionEntitySpeechReference.h"
#include "RedFactionGlobalSoundRuntime.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSubsystem.h"
#include "RedFactionOriginalSpeechRuntime.h"
#include "RedFactionOriginalPhysicalSpheres.h"
#include "RedFactionOriginalWeaponDropNodes.h"
#include "Sound/SoundWaveProcedural.h"
#include "Sound/SoundAttenuation.h"
#include "UObject/StrongObjectPtr.h"

struct FRedFactionCharacterClassPose
{
    FRedFactionVirtualFileSourceIdentity Source;
    FString NativeClass;
    int32 NativeModelKind=0;
    FRedFactionSharedMeshAsset Mesh;
    FRedFactionSharedAnimationAsset StandingAnimation;
    FRedFactionSharedAnimationAsset CrouchedAnimation;
    FRedFactionEntitySpeechEyeOffsets Offsets;
    RedFactionEntitySpeechReference::FOneStatePhase StandingPhase;
    RedFactionEntitySpeechReference::FOneStatePhase CrouchedPhase;
    float FirstBodyDeltaSeconds=0.0f;
    int32 NativeEyeNode=INDEX_NONE;
    bool bNativeEyeNodeResolved=false;
    bool bInputsCaptured=false;
    bool bOffsetsReady=false;
    bool bPrepareCrouch=false;
    bool bHumanoid=false;
    bool bStandingFramesReady=false;
    bool bCrouchFramesReady=false;
    bool bPreparingStanding=false;
    bool bPreparingCrouch=false;
    FString InputError;
    FString CrouchInputError;
    FString EyeInputError;
    FRedFactionFaithfulBoneSystem BoneSystem;
    FRedFactionFaithfulAnimationPlaybackSettings Settings;
    TArray<FRedFactionSelectedWeaponDropFrame> StandingFrames;
    TArray<FRedFactionSelectedWeaponDropFrame> CrouchFrames;
    RedFactionOriginalPhysicalSpheres::FClassInputs PhysicalInputs;
    RedFactionOriginalPhysicalSpheres::FClassCache Physical;
    bool bPhysicalInputsReady=false;
    FString PhysicalInputError;
};

struct FRedFactionCharacterPhysicalSphereOwner
{
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    FRedFactionVirtualFileSourceIdentity Source;
    int64 SourceUid=0;
    bool bImportedSource=false;
    int64 LevelGeneration=0;
    uint64 PublicationEpoch=0;
    uint64 CommonIdentity=0;
    uint64 Revision=0;
    bool bStanceUnavailable=false;
    bool bCoverCrouched=false;
    bool bReady=false;
    bool bActiveSprings=false;
    TSharedPtr<FRedFactionCharacterClassPose> Class;
    TArray<RedFactionOriginalPhysicalSpheres::FBodySphere> Body;
    // Immutable constructor copy, before any later stance XYZ transition.
    TSharedPtr<const TArray<RedFactionOriginalPhysicalSpheres::FBodySphere>> ConstructorStandingBody;
};

namespace RedFactionCharacterSpeechPrivate
{
    enum class EWaveHeader { Pcm, NativeLoadFailed, Unsupported };

    uint16 Read16(const uint8* P)
    {
        return static_cast<uint16>(P[0]) | static_cast<uint16>(static_cast<uint16>(P[1])<<8);
    }

    uint32 Read32(const uint8* P)
    {
        return static_cast<uint32>(P[0]) | (static_cast<uint32>(P[1])<<8) |
            (static_cast<uint32>(P[2])<<16) | (static_cast<uint32>(P[3])<<24);
    }

    EWaveHeader ReadNativeDuration(const TArray<uint8>& Bytes, float& OutDuration, FString& Error)
    {
        OutDuration=0.0f;
        if (Bytes.Num()<12 || Read32(Bytes.GetData())!=0x46464952u || Read32(Bytes.GetData()+8)!=0x45564157u)
        {
            Error=TEXT("Entity speech resource is not a RIFF WAVE file.");
            return EWaveHeader::NativeLoadFailed;
        }
        const uint32 ParentSize=Read32(Bytes.GetData()+4);
        if (ParentSize<4 || static_cast<uint64>(ParentSize)+8u>static_cast<uint64>(Bytes.Num()))
        {
            Error=TEXT("Entity speech WAVE has an incomplete parent RIFF chunk.");
            return EWaveHeader::NativeLoadFailed;
        }
        const int64 ParentEnd=static_cast<int64>(ParentSize)+8;
        for (int64 Offset=12;Offset+8<=ParentEnd;)
        {
            const uint8* Header=Bytes.GetData()+Offset;
            const uint32 Size=Read32(Header+4);
            const int64 End=Offset+8+static_cast<int64>(Size);
            if (End>ParentEnd)
            {
                Error=TEXT("Entity speech WAVE contains a truncated chunk.");
                return EWaveHeader::NativeLoadFailed;
            }
            if (Read32(Header)==0x20746D66u)
            {
                if (Size<16)
                {
                    Error=TEXT("Entity speech WAVE has no complete format record.");
                    return EWaveHeader::NativeLoadFailed;
                }
                const uint8* Format=Header+8;
                const uint16 Tag=Read16(Format);
                const uint16 Bits=Read16(Format+14);
                const uint32 Rate=Read32(Format+4);
                if (Tag!=1)
                {
                    Error=TEXT("Native entity speech duration for this compressed output format is not decoded.");
                    return EWaveHeader::Unsupported;
                }
                if ((Bits!=8 && Bits!=16) || Rate==0)
                {
                    Error=TEXT("Entity speech PCM format is outside the supported native PCM8/16 domain.");
                    return EWaveHeader::Unsupported;
                }
                // 5916E0 uses parent RIFF cksize and output format, omitting
                // channels. This is intentionally separate from UE's actual
                // PCM playback duration below.
                OutDuration=static_cast<float>(static_cast<double>(ParentSize)/
                    (static_cast<double>(Bits)/8.0)/static_cast<double>(Rate));
                return EWaveHeader::Pcm;
            }
            Offset=End+(Size&1u);
        }
        Error=TEXT("Entity speech WAVE has no format chunk.");
        return EWaveHeader::NativeLoadFailed;
    }

    struct FPreparedPcm
    {
        FRedFactionEntitySpeechDefinition Definition;
        TArray<uint8> Samples;
        int32 Channels=0;
        int32 Rate=0;
        float NativeDuration=0.0f;
        float PlaybackDuration=0.0f;
        bool bNativeLoadFailed=false;
        bool bUnsupported=false;
        FString Diagnostic;
    };

    using FClassEyeOffsets = FRedFactionCharacterClassPose;

    // 42F670's class bit40000000 retains the first body's offsets. Later
    // bodies reuse them rather than advancing their own phase and resampling.
    TArray<TSharedPtr<FClassEyeOffsets>> ClassEyeOffsets;

    int32 CanonicalStateIndex(const FString& Name)
    {
        static const TCHAR* Names[]={TEXT("stand"),TEXT("attack_stand"),TEXT("walk"),TEXT("attack_walk"),
            TEXT("run"),TEXT("attack_run"),TEXT("flee_run"),TEXT("flail_run"),TEXT("crouch"),
            TEXT("attack_crouch"),TEXT("attack_crouch_walk"),TEXT("attack_lean_left"),TEXT("attack_lean_right"),
            TEXT("cower"),TEXT("freefall"),TEXT("on_turret"),TEXT("corpse_carry_stand"),TEXT("corpse_carry_walk"),
            TEXT("swim_stand"),TEXT("swim_walk"),TEXT("jeep_drive"),TEXT("jeep_gun"),TEXT("custom")};
        for (int32 Index=0;Index<static_cast<int32>(UE_ARRAY_COUNT(Names));++Index)
            if (Name.Equals(Names[Index],ESearchCase::IgnoreCase)) return Index;
        return INDEX_NONE;
    }

    bool SameDefinition(const FRedFactionEntitySpeechDefinition& A, const FRedFactionEntitySpeechDefinition& B)
    {
        return A.FileName==B.FileName && A.MinimumDistance==B.MinimumDistance &&
            A.Volume==B.Volume && A.Rolloff==B.Rolloff;
    }

    FVector3f ToRawDirection(const FVector& Value)
    {
        return FVector3f(static_cast<float>(Value.X),static_cast<float>(Value.Z),static_cast<float>(-Value.Y));
    }

    bool ReadHostFrame(const FTransform& Frame,const FTransform& Parent,
        FRedFactionSelectedWeaponDropFrame& Out)
    {
        if (Frame.ContainsNaN() || Parent.ContainsNaN() || !Frame.GetRotation().IsNormalized() ||
            !Parent.GetRotation().IsNormalized() ||
            !Frame.GetScale3D().Equals(Parent.GetScale3D(),UE_KINDA_SMALL_NUMBER)) return false;
        Out.Position=ToRawDirection(Parent.InverseTransformPosition(Frame.GetLocation())/100.0);
        const FVector Axes[]={FVector(1,0,0),FVector(0,0,1),FVector(0,-1,0)};
        for (int32 Index=0;Index<3;++Index)
            Out.Rows[Index]=ToRawDirection(Parent.InverseTransformVectorNoScale(Frame.TransformVectorNoScale(Axes[Index])));
        return FMath::IsFinite(Out.Position.X) && FMath::IsFinite(Out.Position.Y) && FMath::IsFinite(Out.Position.Z);
    }

    FRedFactionSpeechResult Unavailable()
    {
        return FRedFactionSpeechResult();
    }
}

struct ARedFactionBrowserCharacter::FDecodedEntitySpeechOwner
{
    TWeakObjectPtr<ARedFactionBrowserCharacter> Owner;
    TWeakObjectPtr<ARedFactionImportedLevelActor> Level;
    FRedFactionVirtualFileSourceIdentity Source;
    int64 SourceUid=0;
    bool bImportedSource=false;
    int64 LevelGeneration=0;
    uint64 PublicationEpoch=0;
    uint64 Life=0;
    uint64 ChannelRevision=0;
    bool bRetired=false;
    FRedFactionEntitySpeechState Native;
    FRedFactionEntitySpeechResourceSnapshot PersonaResources;
    FRedFactionEntitySpeechResourceSnapshot VoiceResources;
    FString PersonaName;
    FRedFactionSharedMeshAsset ReferenceMesh;
    TSharedPtr<RedFactionCharacterSpeechPrivate::FClassEyeOffsets> ReferenceClassEyeOffsets;
    int32 ReferenceEyeNode=INDEX_NONE;
    bool bReferenceNodeResolved=false;
    bool bReferencePointAvailable=false;
    FVector3f RetainedReferencePointRF=FVector3f::ZeroVector;
    float BirthDeltaSeconds=0.0f;
    bool bBirthDeltaCaptured=false;
    TMap<int32,TSharedPtr<RedFactionCharacterSpeechPrivate::FPreparedPcm>> Pcm;
    TMap<int64,FRedFactionSharedAnimationAsset> ActionAssets;
    int64 NextAction=0;
    int64 NextVoice=0;
    int64 BackendVoice=-1;
    bool bBackendPlaying=false;
    TStrongObjectPtr<UAudioComponent> Audio;
    TStrongObjectPtr<USoundWaveProcedural> Wave;
    FDelegateHandle Finished;
    FString Diagnostic;

    bool IsCurrent() const
    {
        const auto* Body=Owner.Get();
        const auto* SourceLevel=Level.Get();
        return !bRetired && IsValid(Body) && !Body->IsActorBeingDestroyed() && !Body->bRuntimeMemoryReleased &&
            !Body->bMultiplayerCorpsePresentation && Body->DecodedEntitySpeechOwner.Get()==this &&
            Body->DecodedEntitySpeechLifeSerial==Life && Body->PreviewEnemySourceEntityUid==SourceUid &&
            Body->bPreviewEnemyHasOriginalSourceEntity==bImportedSource &&
            Body->IsDecodedEntitySpeechSourceCurrent(Source) && IsValid(SourceLevel) &&
            SourceLevel->GetWorld()==Body->GetWorld() && SourceLevel->IsImportedRuntimeGeometryPublished() &&
            SourceLevel->GetImportedLevelGeneration()==LevelGeneration &&
            SourceLevel->GetImportedRuntimeGeometryPublicationEpoch()==PublicationEpoch &&
            Body->GetDecodedBurnLevelActor()==SourceLevel &&
            (!bImportedSource || SourceLevel->ResolveRuntimeCharacterForImportedEntity(SourceUid)==Body);
    }

    FRedFactionSpeechEntityToken Token() const { return {Life,Source.Generation}; }

    void Report(const FString& Error)
    {
        if (!Error.IsEmpty() && Diagnostic!=Error)
        {
            Diagnostic=Error;
            UE_LOG(LogTemp,Warning,TEXT("Entity speech unavailable for %s: %s"),*GetNameSafe(Owner.Get()),*Error);
        }
    }

    void ReleaseAudio()
    {
        // Caller retires the owner before any callback-capable operation.
        TStrongObjectPtr<UAudioComponent> OldAudio(Audio.Get());
        TStrongObjectPtr<USoundWaveProcedural> OldWave(Wave.Get());
        Audio.Reset();
        Wave.Reset();
        BackendVoice=-1;
        bBackendPlaying=false;
        if (OldAudio.IsValid())
        {
            OldAudio->OnAudioFinishedNative.Remove(Finished);
            OldAudio->Stop();
            OldAudio->SetSound(nullptr);
            if (auto* Body=Owner.Get()) Body->RemoveInstanceComponent(OldAudio.Get());
            OldAudio->DestroyComponent();
        }
        Finished.Reset();
        if (OldWave.IsValid())
        {
            OldWave->OnSoundWaveProceduralUnderflow.Unbind();
            OldWave->ResetAudio();
        }
    }
};

struct ARedFactionBrowserCharacter::FDecodedEntitySpeechBackend final : IRedFactionOriginalSpeechBackend
{
    TSharedPtr<FDecodedEntitySpeechOwner> State;
    uint64 ChannelRevision=0;
    bool bCadence=false;
    FRedFactionSpeechCadenceRequest Cadence;
    const void* ExpectedAIOwner=nullptr;
    uint64 ExpectedAILife=0;
    FRedFactionEntitySpeechResourceSnapshot Resources;
    FString FirstUnavailableError;

    explicit FDecodedEntitySpeechBackend(const TSharedPtr<FDecodedEntitySpeechOwner>& InState)
        : State(InState),ChannelRevision(InState->ChannelRevision) {}

    void Report(const FString& Error)
    {
        // The value runtime can continue known outer phases after a nested
        // unavailable provider. Keep that first cause through later phases.
        if (FirstUnavailableError.IsEmpty() && !Error.IsEmpty())
        {
            FirstUnavailableError=Error;
            State->Report(Error);
        }
    }

    bool Current() const
    {
        if (!State || !State->IsCurrent() || State->ChannelRevision!=ChannelRevision) return false;
        const auto* Body=State->Owner.Get();
        return !bCadence || (Body->OriginalAIPanicState.Get()==ExpectedAIOwner &&
            Body->OriginalAIPanicLifeSerial==ExpectedAILife &&
            Body->PreviewEnemyOriginalDirectiveRevision==Cadence.Token.Directive &&
            Body->PreviewEnemyOriginalNumericAIMode==Cadence.Token.NativeMode);
    }

    bool HasDevice() const
    {
        const auto* Body=State->Owner.Get();
        const UWorld* World=Body ? Body->GetWorld() : nullptr;
        return World && World->GetNetMode()!=NM_DedicatedServer && World->GetAudioDevice().IsValid();
    }

    virtual ERedFactionSpeechAccess CaptureEntityToken(FRedFactionSpeechEntityToken& Out) override
    {
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        Out=State->Token();
        return ERedFactionSpeechAccess::Ready;
    }
    virtual bool IsEntityCurrent(const FRedFactionSpeechEntityToken& Token) const override
    { return Current() && Token==State->Token(); }
    virtual ERedFactionSpeechAccess ReadCadenceRequest(FRedFactionSpeechCadenceRequest& Out) override
    {
        if (!bCadence || !Current()) return ERedFactionSpeechAccess::Unavailable;
        Out=Cadence;
        Out.Token.Entity=State->Token();
        Out.NativePersonaIndex=State->Owner->CharacterMetadata.NativePersonaIndex;
        return ERedFactionSpeechAccess::Ready;
    }
    virtual bool IsCadenceCurrent(const FRedFactionSpeechCadenceToken& Token) const override
    {
        return bCadence && IsEntityCurrent(Token.Entity) && Token.Directive==Cadence.Token.Directive &&
            Token.NativeMode==Cadence.Token.NativeMode;
    }
    virtual ERedFactionSpeechAccess ReadReplacementRequest(FRedFactionSpeechReplacementRequest& Out) override
    {
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        const auto* Body=State->Owner.Get();
        Out.Entity=State->Token();
        Out.bDead=Body->bCombatDead;
        Out.bAdmitsBodyActions=Body->CharacterMetadata.NativeEntityModelKind==2 &&
            Body->bCharacterVisualLoaded && Body->LoadedVisualMeshAsset.IsValid();
        const UGameInstance* Instance=Body->GetGameInstance();
        Out.bSplitScreen=Instance && Instance->GetLocalPlayers().Num()>1;
        return ERedFactionSpeechAccess::Ready;
    }
    virtual ERedFactionSpeechAccess ReadNowMilliseconds(int32& Out) override
    {
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        const auto* Clock=URedFactionBurnWorldSubsystem::Find(State->Owner.Get());
        return Clock && Clock->GetNativeSimulationMilliseconds(Out) && Current()
            ? ERedFactionSpeechAccess::Ready : ERedFactionSpeechAccess::Unavailable;
    }
    virtual ERedFactionSpeechAccess ReadPersonaSoundSet(const FRedFactionSpeechCadenceRequest& Request,
        FRedFactionSpeechSoundSet& Out) override
    {
        Out=FRedFactionSpeechSoundSet();
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        auto* Body=State->Owner.Get();
        const auto& Metadata=Body->CharacterMetadata;
        if (!Metadata.bNativePersonaResolved)
        {
            Report(TEXT("The current entity persona has no resolved source identity."));
            return ERedFactionSpeechAccess::Unavailable;
        }
        const bool bHeld=State->PersonaResources.bPersonaResolved &&
            State->PersonaName==Metadata.NativePersonaName &&
            State->PersonaResources.PersonaIndex==Metadata.NativePersonaIndex;
        if (!bHeld)
        {
            FString Error;
            FRedFactionEntitySpeechResourceSnapshot Captured;
            if (!Body->CaptureDecodedEntitySpeechResources(Captured,Error) ||
                !Captured.SourceIdentity.Matches(State->Source) || !Current())
            {
                Report(Error);
                return ERedFactionSpeechAccess::Unavailable;
            }
            State->PersonaResources=MoveTemp(Captured);
            State->PersonaName=Metadata.NativePersonaName;
        }
        Resources=State->PersonaResources;
        State->VoiceResources=Resources;
        if (!Resources.bPersonaResolved) return ERedFactionSpeechAccess::Unavailable;
        if (Resources.PersonaIndex<0)
        {
            Out.bNativeMissing=true;
            return ERedFactionSpeechAccess::Ready;
        }
        if (!Resources.Payload.IsValid()) return ERedFactionSpeechAccess::Unavailable;
        const int32 Foley=Resources.Payload->GetPersonaFoley(Resources.PersonaIndex,Request.Token.NativeMode==17);
        if (Foley<0)
        {
            Out.bNativeMissing=true;
            return ERedFactionSpeechAccess::Ready;
        }
        if (!Resources.Payload->Foley.IsValidIndex(Foley)) return ERedFactionSpeechAccess::Unavailable;
        Out.DeclaredVariantCount=Resources.Payload->GetFoleyVariantCount(Foley);
        Out.NativeSoundLogicalEvents=Resources.Payload->Foley[Foley].LogicalEvents;
        return ERedFactionSpeechAccess::Ready;
    }
    virtual uint32 RawRandom() override { return static_cast<uint32>(FMath::Rand()); }

    virtual ERedFactionSpeechAccess IsVoicePlaying(const int64 Expected, bool& Out) override
    {
        Out=false;
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        if (!HasDevice()) return ERedFactionSpeechAccess::Ready;
        if (Expected!=-1 && Expected==State->BackendVoice && State->Audio.IsValid())
            Out=State->bBackendPlaying && State->Audio->IsPlaying();
        return Current() ? ERedFactionSpeechAccess::Ready : ERedFactionSpeechAccess::Unavailable;
    }
    virtual ERedFactionSpeechAccess StopVoice(const int64 Expected) override
    {
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        if (Expected!=State->BackendVoice || Expected==-1) return ERedFactionSpeechAccess::Ready;
        TStrongObjectPtr<UAudioComponent> Audio(State->Audio.Get());
        TStrongObjectPtr<USoundWaveProcedural> Wave(State->Wave.Get());
        State->Wave.Reset();
        State->BackendVoice=-1;
        State->bBackendPlaying=false;
        if (Audio.IsValid())
        {
            Audio->OnAudioFinishedNative.Remove(State->Finished);
            State->Finished.Reset();
            Audio->Stop();
            if (!Current()) return ERedFactionSpeechAccess::Unavailable;
            Audio->SetSound(nullptr);
            if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        }
        if (Wave.IsValid())
        {
            Wave->OnSoundWaveProceduralUnderflow.Unbind();
            Wave->ResetAudio();
        }
        return Current() ? ERedFactionSpeechAccess::Ready : ERedFactionSpeechAccess::Unavailable;
    }

    ERedFactionSpeechAccess PreparePcm(const int32 Event,
        TSharedPtr<RedFactionCharacterSpeechPrivate::FPreparedPcm>& Out)
    {
        Out.Reset();
        if (!Resources.Payload.IsValid()) Resources=State->VoiceResources;
        if (!Current() || !Resources.SourceIdentity.Matches(State->Source) || !Resources.Payload.IsValid())
            return ERedFactionSpeechAccess::Unavailable;
        const auto* Definition=Resources.Payload->GetEvent(Event);
        if (!Definition) return ERedFactionSpeechAccess::Unavailable;
        if (const auto* Found=State->Pcm.Find(Event))
        {
            if (!RedFactionCharacterSpeechPrivate::SameDefinition((*Found)->Definition,*Definition))
                return ERedFactionSpeechAccess::Unavailable;
            Out=*Found;
            return Out->bUnsupported ? ERedFactionSpeechAccess::Unavailable : ERedFactionSpeechAccess::Ready;
        }
        auto Prepared=MakeShared<RedFactionCharacterSpeechPrivate::FPreparedPcm>();
        Prepared->Definition=*Definition;
        auto* Body=State->Owner.Get();
        auto* Instance=Body->GetGameInstance();
        auto* Install=Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
        if (!Install) return ERedFactionSpeechAccess::Unavailable;
        TArray<uint8> Bytes;
        FString Error;
        const bool bRead=Install->ReadVirtualFileBytesCached(Definition->FileName,true,Bytes,Error);
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        if (!bRead)
        {
            Prepared->bNativeLoadFailed=true;
            Prepared->Diagnostic=Error;
        }
        else
        {
            const auto Header=RedFactionCharacterSpeechPrivate::ReadNativeDuration(Bytes,Prepared->NativeDuration,Error);
            if (Header==RedFactionCharacterSpeechPrivate::EWaveHeader::Unsupported) Prepared->bUnsupported=true;
            else if (Header==RedFactionCharacterSpeechPrivate::EWaveHeader::NativeLoadFailed) Prepared->bNativeLoadFailed=true;
            else if (!FRedFactionGlobalSoundRuntime::DecodeWaveToPcm16(Bytes,Prepared->Samples,
                    Prepared->Channels,Prepared->Rate,Error)) Prepared->bNativeLoadFailed=true;
            if (!Current()) return ERedFactionSpeechAccess::Unavailable;
            Prepared->Diagnostic=Error;
            if (!Prepared->bNativeLoadFailed && !Prepared->bUnsupported)
            {
                const double FramesPerSecond=static_cast<double>(Prepared->Channels)*sizeof(int16)*Prepared->Rate;
                if (FramesPerSecond<=0.0 || Prepared->Samples.IsEmpty()) Prepared->bNativeLoadFailed=true;
                else Prepared->PlaybackDuration=static_cast<float>(Prepared->Samples.Num()/FramesPerSecond);
            }
        }
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        // 5C1840 retries5C04C0 whenever the native sample handle is still
        // negative. Retain successful decoded bytes only; a load/decode
        // failure must be retried at the next native duration/play phase.
        if (!Prepared->bNativeLoadFailed && !Prepared->bUnsupported) State->Pcm.Add(Event,Prepared);
        Report(Prepared->Diagnostic);
        Out=Prepared;
        return Prepared->bUnsupported ? ERedFactionSpeechAccess::Unavailable : ERedFactionSpeechAccess::Ready;
    }

    virtual ERedFactionSpeechAccess QuerySoundDuration(const int32 Event, float& Out) override
    {
        Out=0.0f;
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        if (Event==INDEX_NONE || !HasDevice()) return ERedFactionSpeechAccess::Ready;
        TSharedPtr<RedFactionCharacterSpeechPrivate::FPreparedPcm> Prepared;
        const auto Access=PreparePcm(Event,Prepared);
        if (Access!=ERedFactionSpeechAccess::Ready) return Access;
        if (!Prepared->bNativeLoadFailed) Out=Prepared->NativeDuration;
        return ERedFactionSpeechAccess::Ready;
    }

    bool ReadPosition(FVector& Out, float& OutScale)
    {
        if (!Current()) return false;
        FString Error;
        const auto* SourceLevel=State->Level.Get();
        const FVector Scale=SourceLevel->GetActorScale3D();
        if (Scale.ContainsNaN() || Scale.X<=0.0 || !Scale.Equals(FVector(Scale.X),UE_KINDA_SMALL_NUMBER))
        {
            Report(TEXT("Entity speech requires a positive uniform imported Level scale."));
            return false;
        }
        if (!State->Owner->CaptureDecodedEntitySpeechReferencePoint(Out,Error))
        {
            Report(Error);
            return false;
        }
        OutScale=static_cast<float>(Scale.X);
        return !Out.ContainsNaN() && Current();
    }

    virtual ERedFactionSpeechAccess StartPositionalVoice(const int32 Event, int64& Out) override
    {
        Out=-1;
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        if (Event==INDEX_NONE || !HasDevice()) return ERedFactionSpeechAccess::Ready;
        TSharedPtr<RedFactionCharacterSpeechPrivate::FPreparedPcm> Prepared;
        const auto Access=PreparePcm(Event,Prepared);
        if (Access!=ERedFactionSpeechAccess::Ready) return Access;
        if (Prepared->bNativeLoadFailed) return ERedFactionSpeechAccess::Ready;
        FVector Position;
        float Scale=0.0f;
        if (!ReadPosition(Position,Scale)) return ERedFactionSpeechAccess::Unavailable;
        auto* Body=State->Owner.Get();
        USoundWaveProcedural* FiniteWave=nullptr;
        FString WaveError;
        if (!FRedFactionGlobalSoundRuntime::CreateFinitePcm16SoundWave(Body,Prepared->Samples,
            Prepared->Channels,Prepared->Rate,FiniteWave,WaveError))
        {
            Report(WaveError);
            return ERedFactionSpeechAccess::Unavailable;
        }
        TStrongObjectPtr<USoundWaveProcedural> Candidate(FiniteWave);
        if (FiniteWave) FiniteWave->SoundClassObject = FRedFactionGameSettings::GetSoundClass(ERedFactionSoundGroup::Messages);
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        if (!Candidate.IsValid()) return ERedFactionSpeechAccess::Ready;
        if (!State->Audio.IsValid())
        {
            TStrongObjectPtr<UAudioComponent> Created(NewObject<UAudioComponent>(Body));
            if (!Current()) return ERedFactionSpeechAccess::Unavailable;
            if (!Created.IsValid()) return ERedFactionSpeechAccess::Ready;
            Created->bAutoActivate=false;
            Created->bAutoDestroy=false;
            Created->bAllowSpatialization=true;
            Created->SetupAttachment(Body->GetRootComponent());
            Body->AddInstanceComponent(Created.Get());
            Created->RegisterComponent();
            if (!Current())
            {
                Body->RemoveInstanceComponent(Created.Get());
                Created->DestroyComponent();
                return ERedFactionSpeechAccess::Unavailable;
            }
            State->Audio.Reset(Created.Get());
        }
        if (State->NextVoice==MAX_int64) return ERedFactionSpeechAccess::Unavailable;
        const int64 Voice=++State->NextVoice;
        auto* Audio=State->Audio.Get();
        Audio->SetWorldLocation(Position);
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        FRedFactionGlobalSoundRuntime::ConfigureRetailPositionedAudioComponent(Audio,
            Prepared->Definition.MinimumDistance*Scale,Prepared->Definition.Volume,Prepared->Definition.Rolloff);
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        Audio->SetVolumeMultiplier(Prepared->Definition.Volume);
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        Audio->OnAudioFinishedNative.Remove(State->Finished);
        const TWeakPtr<FDecodedEntitySpeechOwner> WeakState(State);
        State->Finished=Audio->OnAudioFinishedNative.AddWeakLambda(Body,[WeakState,Voice](UAudioComponent* FinishedAudio)
        {
            const auto Held=WeakState.Pin();
            if (Held && Held->IsCurrent() && Held->BackendVoice==Voice && Held->Audio.Get()==FinishedAudio)
                Held->bBackendPlaying=false; // Native retained handle remains.
        });
        State->BackendVoice=Voice;
        State->bBackendPlaying=true;
        State->Wave.Reset(Candidate.Get());
        Audio->SetSound(Candidate.Get());
        if (!Current())
        {
            DiscardUnpublishedVoice(Voice);
            return ERedFactionSpeechAccess::Unavailable;
        }
        Audio->Play();
        if (!Current())
        {
            DiscardUnpublishedVoice(Voice);
            return ERedFactionSpeechAccess::Unavailable;
        }
        Out=Voice;
        return ERedFactionSpeechAccess::Ready;
    }

    virtual void DiscardUnpublishedVoice(const int64 Exact) override
    {
        // Cleanup is exact-token scoped and independent of old cadence
        // admission; it must never stop a voice installed by a callback.
        if (!State || State->BackendVoice!=Exact) return;
        const uint64 Revision=State->ChannelRevision;
        TStrongObjectPtr<UAudioComponent> OldAudio(State->Audio.Get());
        TStrongObjectPtr<USoundWaveProcedural> OldWave(State->Wave.Get());
        State->Wave.Reset();
        State->BackendVoice=-1;
        State->bBackendPlaying=false;
        if (OldAudio.IsValid())
        {
            OldAudio->OnAudioFinishedNative.Remove(State->Finished);
            State->Finished.Reset();
            OldAudio->Stop();
            if (State->ChannelRevision==Revision && State->BackendVoice==-1 && State->Audio.Get()==OldAudio.Get())
                OldAudio->SetSound(nullptr);
        }
        if (OldWave.IsValid())
        {
            OldWave->OnSoundWaveProceduralUnderflow.Unbind();
            OldWave->ResetAudio();
        }
    }

    int64 ActionHandle(const int32 NativeAction)
    {
        const TCHAR* Key=NativeAction==41 ? TEXT("speak") : NativeAction==42 ? TEXT("speak_short") : nullptr;
        if (!Key) return -1;
        const auto* Asset=State->Owner->FindActionAnimationAsset(Key);
        if (!Asset || !Asset->IsValid()) return -1;
        for (const auto& Entry:State->ActionAssets)
            if (Entry.Value.Get()==Asset->Get()) return Entry.Key;
        if (State->NextAction==MAX_int64) return -1;
        const int64 Handle=++State->NextAction;
        State->ActionAssets.Add(Handle,*Asset);
        return Handle;
    }
    virtual ERedFactionSpeechAccess ReadSpeechActionHandles(FRedFactionSpeechActionHandles& Out) override
    {
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        Out.Long41=ActionHandle(41);
        Out.Short42=ActionHandle(42);
        return ERedFactionSpeechAccess::Ready;
    }
    virtual ERedFactionSpeechAccess QueryActionDuration(const int64 Handle, float& Out) override
    {
        Out=0.0f;
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        const auto* Asset=State->ActionAssets.Find(Handle);
        if (!Asset || !Asset->IsValid())
            return ERedFactionSpeechAccess::Unavailable;
        if (State->Owner->CharacterMetadata.NativeEntityModelKind!=2)
        {
            Report(TEXT("Entity speech action duration requires the decoded kind2 RFA clip owner."));
            return ERedFactionSpeechAccess::Unavailable;
        }
        const int64 TickSpan=static_cast<int64>((*Asset)->EndTimeTicks)-(*Asset)->StartTimeTicks;
        if (TickSpan<MIN_int32 || TickSpan>MAX_int32)
        {
            Report(TEXT("Entity speech RFA tick subtraction exceeds the supported signed native domain."));
            return ERedFactionSpeechAccess::Unavailable;
        }
        // 564FE0->562CF0(kind2)->587720 subtracts authored signed ticks,
        // clamps the span to zero, divides sequentially in double, then
        // rounds once through float. DurationSeconds is a host import field.
        Out=static_cast<float>(static_cast<double>(FMath::Max<int64>(0,TickSpan))/160.0/30.0);
        return ERedFactionSpeechAccess::Ready;
    }
    virtual ERedFactionSpeechAccess RequestBodyAction(const int32 NativeAction, const float Mix,
        const int32 Arg3, const int32 Arg4) override
    {
        if (!Current() || (NativeAction!=41 && NativeAction!=42) || Mix!=1.0f || Arg3!=0 || Arg4!=1)
            return ERedFactionSpeechAccess::Unavailable;
        const TCHAR* Key=NativeAction==41 ? TEXT("speak") : TEXT("speak_short");
        const auto* Slot=State->Owner->FindActionAnimationAsset(Key);
        if (!Slot || !Slot->IsValid()) return ERedFactionSpeechAccess::Ready;
        // Native436490 ignores564F90's result before its independent Foley
        // phase. Avoid the generic helper's early allocation-failure return
        // and do not select or play authored Foley twice.
        State->Owner->TryPlayActionAnimation(Key,Mix,false,false);
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        return PlayActionFoley(Key);
    }

    ERedFactionSpeechAccess PlayActionFoley(const TCHAR* Key)
    {
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        auto* Body=State->Owner.Get();
        const FString Name=Body->ActionSoundSetNames.FindRef(Key);
        if (Name.IsEmpty() || !HasDevice()) return ERedFactionSpeechAccess::Ready;
        if (!Resources.Payload.IsValid()) Resources=State->VoiceResources;
        if (!Resources.Payload.IsValid() || !Resources.SourceIdentity.Matches(State->Source))
            return ERedFactionSpeechAccess::Unavailable;
        const int32 Foley=Resources.Payload->FindFoley(Name);
        if (Foley<0) return ERedFactionSpeechAccess::Ready;
        const int32 Count=Resources.Payload->GetFoleyVariantCount(Foley);
        if (Count<=0) return ERedFactionSpeechAccess::Unavailable;
        const uint32 Random=Count>1 ? RawRandom() : 0u;
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        const int32 Event=Resources.Payload->SelectFoleyEvent(Foley,Random);
        if (Event==INDEX_NONE) return ERedFactionSpeechAccess::Ready;
        TSharedPtr<RedFactionCharacterSpeechPrivate::FPreparedPcm> Prepared;
        const auto Access=PreparePcm(Event,Prepared);
        if (Access!=ERedFactionSpeechAccess::Ready) return Access;
        if (Prepared->bNativeLoadFailed) return ERedFactionSpeechAccess::Ready;
        FTransform CommonFrame;
        const FVector Scale=State->Level->GetActorScale3D();
        if (!Body->LoadedVisualMeshSourceIdentity.IsValid() ||
            !Body->LoadedVisualMeshSourceIdentity->Matches(State->Source) ||
            !Body->GetDecodedBurnModelWorldFrame(CommonFrame) || CommonFrame.GetLocation().ContainsNaN() ||
            Scale.ContainsNaN() || Scale.X<=0.0 || !Scale.Equals(FVector(Scale.X),UE_KINDA_SMALL_NUMBER))
            return ERedFactionSpeechAccess::Unavailable;
        USoundWaveProcedural* FiniteWave=nullptr;
        FString WaveError;
        if (!FRedFactionGlobalSoundRuntime::CreateFinitePcm16SoundWave(Body,Prepared->Samples,
            Prepared->Channels,Prepared->Rate,FiniteWave,WaveError))
        {
            Report(WaveError);
            return ERedFactionSpeechAccess::Unavailable;
        }
        TStrongObjectPtr<USoundWaveProcedural> Candidate(FiniteWave);
        if (FiniteWave) FiniteWave->SoundClassObject = FRedFactionGameSettings::GetSoundClass(ERedFactionSoundGroup::Messages);
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        if (!Candidate.IsValid()) return ERedFactionSpeechAccess::Ready;
        TStrongObjectPtr<USoundAttenuation> Attenuation(NewObject<USoundAttenuation>(Candidate.Get()));
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        if (!Attenuation.IsValid()) return ERedFactionSpeechAccess::Ready;
        Attenuation->Attenuation=FRedFactionGlobalSoundRuntime::BuildRetailPositionedAttenuation(
            Prepared->Definition.MinimumDistance*static_cast<float>(Scale.X),
            Prepared->Definition.Volume,Prepared->Definition.Rolloff);
        UAudioComponent* Played=UGameplayStatics::SpawnSoundAtLocation(Body,Candidate.Get(),
            CommonFrame.GetLocation(),FRotator::ZeroRotator,Prepared->Definition.Volume,1.0f,0.0f,
            Attenuation.Get(),nullptr,true);
        if (!Current())
        {
            if (IsValid(Played)) { Played->Stop(); Played->SetSound(nullptr); }
            Candidate->ResetAudio();
            return ERedFactionSpeechAccess::Unavailable;
        }
        return ERedFactionSpeechAccess::Ready;
    }
    virtual ERedFactionSpeechAccess ReadSelectedActionHandle(const int32 Action, int64& Out) override
    {
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        Out=ActionHandle(Action);
        return ERedFactionSpeechAccess::Ready;
    }
    virtual ERedFactionSpeechAccess UpdateVoicePose(const int64 Expected) override
    {
        if (!Current()) return ERedFactionSpeechAccess::Unavailable;
        if (State->BackendVoice!=Expected || !State->Audio.IsValid()) return ERedFactionSpeechAccess::Ready;
        FVector Position;
        float Scale=0.0f;
        if (!ReadPosition(Position,Scale)) return ERedFactionSpeechAccess::Unavailable;
        State->Audio->SetWorldLocation(Position);
        return Current() ? ERedFactionSpeechAccess::Ready : ERedFactionSpeechAccess::Unavailable;
    }
};

TSharedPtr<ARedFactionBrowserCharacter::FDecodedEntitySpeechOwner>
ARedFactionBrowserCharacter::AcquireDecodedEntitySpeechOwner(
    const FRedFactionVirtualFileSourceIdentity* ExplicitSource, FString& OutError)
{
    if (DecodedEntitySpeechOwner && DecodedEntitySpeechOwner->IsCurrent())
    {
        if (ExplicitSource && !ExplicitSource->Matches(DecodedEntitySpeechOwner->Source))
        {
            OutError=TEXT("The speech request and live entity voice belong to different sources.");
            return nullptr;
        }
        return DecodedEntitySpeechOwner;
    }
    if (DecodedEntitySpeechOwner)
    {
        uint64 ExpectedRetiredLife=DecodedEntitySpeechLifeSerial+1;
        if (ExpectedRetiredLife==0) ++ExpectedRetiredLife;
        ResetDecodedEntitySpeechOwner();
        // Audio stop/component destruction can reenter and install, or even
        // install then retire, another owner. Never overwrite that lifetime.
        if (DecodedEntitySpeechOwner || DecodedEntitySpeechLifeSerial!=ExpectedRetiredLife)
        {
            OutError=TEXT("The entity speech receiver changed during previous voice cleanup.");
            return nullptr;
        }
    }
    if (bRuntimeMemoryReleased || IsActorBeingDestroyed() || bMultiplayerCorpsePresentation)
    {
        OutError=TEXT("The entity speech receiver has retired.");
        return nullptr;
    }
    FRedFactionVirtualFileSourceIdentity Source;
    const bool bPairedSource=LoadedVisualMeshSourceIdentity.IsValid() && LoadedVisualMeshSourceIdentity->IsValid() &&
        LoadedVisualMeshAsset.IsValid() && LoadedVisualMeshSourceAsset.Get()==LoadedVisualMeshAsset.Get();
    if (bPairedSource)
    {
        Source=*LoadedVisualMeshSourceIdentity;
        if (ExplicitSource && !ExplicitSource->Matches(Source))
        {
            OutError=TEXT("The speech request cannot rebind an older loaded gameplay body source.");
            return nullptr;
        }
    }
    else if (ExplicitSource) Source=*ExplicitSource;
    if (!Source.IsValid() || !IsDecodedEntitySpeechSourceCurrent(Source))
    {
        OutError=TEXT("Entity speech requires a current explicit gameplay source lease.");
        return nullptr;
    }
    auto* Level=GetDecodedBurnLevelActor();
    if (!IsValid(Level) || Level->GetWorld()!=GetWorld() || !Level->IsImportedRuntimeGeometryPublished() ||
        (bPreviewEnemyHasOriginalSourceEntity && Level->ResolveRuntimeCharacterForImportedEntity(PreviewEnemySourceEntityUid)!=this))
    {
        OutError=TEXT("Entity speech has no current Level/body registration.");
        return nullptr;
    }
    auto Created=MakeShared<FDecodedEntitySpeechOwner>();
    Created->Owner=this;
    Created->Level=Level;
    Created->Source=Source;
    Created->SourceUid=PreviewEnemySourceEntityUid;
    Created->bImportedSource=bPreviewEnemyHasOriginalSourceEntity;
    Created->LevelGeneration=Level->GetImportedLevelGeneration();
    Created->PublicationEpoch=Level->GetImportedRuntimeGeometryPublicationEpoch();
    if (const UWorld* BirthWorld=GetWorld())
    {
        Created->BirthDeltaSeconds=BirthWorld->GetDeltaSeconds();
        Created->bBirthDeltaCaptured=true;
    }
    if (++DecodedEntitySpeechLifeSerial==0) ++DecodedEntitySpeechLifeSerial;
    Created->Life=DecodedEntitySpeechLifeSerial;
    DecodedEntitySpeechOwner=Created;
    FDecodedEntitySpeechBackend Backend(Created);
    const auto Result=FRedFactionOriginalSpeechRuntime::InitializeEntity(Created->Native,Backend);
    if (Result.Outcome!=ERedFactionSpeechOutcome::NativeCompleted || !Created->IsCurrent())
    {
        if (DecodedEntitySpeechOwner==Created) ResetDecodedEntitySpeechOwner();
        OutError=TEXT("Entity speech receiver changed during its lifetime initialization.");
        return nullptr;
    }
    // 42E649 initializes the retained reference by420870 during construction,
    // rather than assigning a generic capsule/common-position default. This
    // source-only owner still exists when its exact model provider is absent.
    FString ReferenceError;
    if (!RefreshDecodedEntitySpeechReferencePoint(ReferenceError,true)) Created->Report(ReferenceError);
    if (!Created->IsCurrent() || DecodedEntitySpeechOwner!=Created)
    {
        if (DecodedEntitySpeechOwner==Created) ResetDecodedEntitySpeechOwner();
        OutError=TEXT("The entity speech receiver changed during constructor reference preparation.");
        return nullptr;
    }
    OutError.Reset();
    return Created;
}

void ARedFactionBrowserCharacter::ResetDecodedEntitySpeechOwner()
{
    const auto Retired=DecodedEntitySpeechOwner;
    if (!Retired) return;
    Retired->bRetired=true;
    ++Retired->ChannelRevision;
    if (++DecodedEntitySpeechLifeSerial==0) ++DecodedEntitySpeechLifeSerial;
    DecodedEntitySpeechOwner.Reset();
    Retired->ReleaseAudio();
}

bool ARedFactionBrowserCharacter::CaptureDecodedEntitySpeechToken(
    FRedFactionSpeechEntityToken& OutToken, FString& OutError)
{
    OutToken=FRedFactionSpeechEntityToken();
    const auto State=AcquireDecodedEntitySpeechOwner(nullptr,OutError);
    if (!State) return false;
    OutToken=State->Native.Entity;
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserCharacter::InitializeDecodedEntitySpeechCadence(
    FRedFactionSpeechCadenceState& Cadence, const int32 NativeNow, FString& OutError)
{
    const auto State=AcquireDecodedEntitySpeechOwner(nullptr,OutError);
    if (!State) return false;
    const auto Result=FRedFactionOriginalSpeechRuntime::InitializeCadence(Cadence,State->Native,NativeNow);
    if (Result.Outcome!=ERedFactionSpeechOutcome::NativeCompleted && Result.Outcome!=ERedFactionSpeechOutcome::Skipped)
    {
        OutError=TEXT("Entity speech cadence could not bind the current AI body lifetime.");
        return false;
    }
    OutError.Reset();
    return true;
}

FRedFactionSpeechResult ARedFactionBrowserCharacter::TickDecodedEntitySpeechCadence(
    FRedFactionSpeechCadenceState& Cadence, const FRedFactionSpeechCadenceRequest& Request,
    const void* ExpectedAIOwner, const uint64 ExpectedAILife)
{
    FString Error;
    const auto State=AcquireDecodedEntitySpeechOwner(nullptr,Error);
    if (!State) return RedFactionCharacterSpeechPrivate::Unavailable();
    ++State->ChannelRevision;
    FDecodedEntitySpeechBackend Backend(State);
    Backend.bCadence=true;
    Backend.Cadence=Request;
    Backend.Cadence.Token.Entity=State->Token();
    Backend.ExpectedAIOwner=ExpectedAIOwner;
    Backend.ExpectedAILife=ExpectedAILife;
    const auto Result=FRedFactionOriginalSpeechRuntime::TickCadence(Cadence,State->Native,Backend);
    if (!State->IsCurrent() && DecodedEntitySpeechOwner==State) ResetDecodedEntitySpeechOwner();
    return Result;
}

FRedFactionSpeechResult ARedFactionBrowserCharacter::ReplaceDecodedEntitySpeechVoice(
    const FRedFactionEntitySpeechResourceSnapshot& Resources, const int32 LogicalEvent, const bool bNativeArg3)
{
    FString Error;
    const auto State=AcquireDecodedEntitySpeechOwner(&Resources.SourceIdentity,Error);
    if (!State) return RedFactionCharacterSpeechPrivate::Unavailable();
    ++State->ChannelRevision;
    FDecodedEntitySpeechBackend Backend(State);
    Backend.Resources=Resources;
    State->VoiceResources=Resources;
    const auto Result=FRedFactionOriginalSpeechRuntime::ReplaceVoice(State->Native,LogicalEvent,bNativeArg3,Backend);
    if (!State->IsCurrent() && DecodedEntitySpeechOwner==State) ResetDecodedEntitySpeechOwner();
    return Result;
}

FRedFactionSpeechResult ARedFactionBrowserCharacter::StopDecodedEntitySpeechVoice()
{
    const auto State=DecodedEntitySpeechOwner;
    if (!State)
    {
        FRedFactionSpeechResult Result;
        Result.Outcome=ERedFactionSpeechOutcome::NativeCompleted;
        return Result;
    }
    if (!State->IsCurrent())
    {
        ResetDecodedEntitySpeechOwner();
        return RedFactionCharacterSpeechPrivate::Unavailable();
    }
    ++State->ChannelRevision;
    FDecodedEntitySpeechBackend Backend(State);
    return FRedFactionOriginalSpeechRuntime::StopVoice(State->Native,Backend);
}

bool ARedFactionBrowserCharacter::PlayDecodedEntitySpeechEvent(const int32 NativeGlobalSoundIndex,
    const bool bNativeArg3, FString& OutError)
{
    if (NativeGlobalSoundIndex==INDEX_NONE)
    {
        OutError.Reset(); // 4376C0's invalid-sound gate precedes all receivers.
        return true;
    }
    FRedFactionEntitySpeechResourceSnapshot Snapshot;
    int32 LogicalEvent=INDEX_NONE;
    if (!CaptureDecodedEntitySpeechEvent(NativeGlobalSoundIndex,Snapshot,LogicalEvent,OutError)) return false;
    const auto Result=ReplaceDecodedEntitySpeechVoice(Snapshot,LogicalEvent,bNativeArg3);
    const bool bCompleted=Result.Outcome==ERedFactionSpeechOutcome::NativeCompleted ||
        Result.Outcome==ERedFactionSpeechOutcome::Skipped;
    if (bCompleted) OutError.Reset();
    else OutError=DecodedEntitySpeechOwner && !DecodedEntitySpeechOwner->Diagnostic.IsEmpty()
        ? DecodedEntitySpeechOwner->Diagnostic : TEXT("Entity speech receiver/source changed or is unavailable.");
    return bCompleted;
}

void ARedFactionBrowserCharacter::TickDecodedEntitySpeech(const float NativeDeltaSeconds)
{
    auto State=DecodedEntitySpeechOwner;
    if (!State)
    {
        if (bMissionInactive || bPreviewWorldPaused || bRuntimeMemoryReleased ||
            bMultiplayerCorpsePresentation || !bCharacterVisualLoaded || !LoadedVisualMeshAsset.IsValid()) return;
        FString Error;
        State=AcquireDecodedEntitySpeechOwner(nullptr,Error);
        if (!State) return;
    }
    if (!State->IsCurrent())
    {
        ResetDecodedEntitySpeechOwner();
        return;
    }
    if (bMissionInactive || bPreviewWorldPaused) return;
    if (bCombatDead)
    {
        StopDecodedEntitySpeechVoice();
        if (!State->IsCurrent()) return;
    }
    // Native4275B0 admits these entity phases only with a model handle.
    // This hook is outside render/animation LOD throttling.
    if (!bCharacterVisualLoaded || !LoadedVisualMeshAsset.IsValid()) return;
    FDecodedEntitySpeechBackend Backend(State);
    FRedFactionOriginalSpeechRuntime::TickBodyActions(State->Native,NativeDeltaSeconds,Backend);
    if (!Backend.Current()) return;
    FRedFactionOriginalSpeechRuntime::UpdateVoicePose(State->Native,Backend);
    if (!Backend.Current()) return;
    // Native427878 consumes the previously retained7D4 before420870 computes
    // the next reference. This update runs even when there is no voice.
    FString ReferenceError;
    if (!RefreshDecodedEntitySpeechReferencePoint(ReferenceError))
    {
        State->bReferencePointAvailable=false;
        State->Report(ReferenceError);
    }
}

bool ARedFactionBrowserCharacter::CaptureDecodedEntitySpeechReferencePoint(
    FVector& OutWorldPosition, FString& OutError) const
{
    OutWorldPosition=FVector::ZeroVector;
    const auto State=DecodedEntitySpeechOwner;
    if (!State || !State->IsCurrent() || !State->bReferencePointAvailable)
    {
        OutError=TEXT("The retained native entity speech referencepoint is unavailable for this body.");
        return false;
    }
    const FVector3f& Point=State->RetainedReferencePointRF;
    OutWorldPosition=State->Level->GetActorTransform().TransformPosition(FVector(Point.X,-Point.Z,Point.Y)*100.0);
    if (OutWorldPosition.ContainsNaN())
    {
        OutError=TEXT("The retained entity speech referencepoint has an invalid Level transform.");
        return false;
    }
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserCharacter::CaptureDecodedEntitySpeechReferencePointRF(
    FVector3f& OutPointRF, FString& OutError) const
{
    const auto State = DecodedEntitySpeechOwner;
    if (!State)
    { OutError = TEXT("The retained native Entity7D4 referencepoint has no owner."); return false; }
    const uint64 Life = DecodedEntitySpeechLifeSerial;
    const int64 SourceUid = PreviewEnemySourceEntityUid;
    const bool ImportedSource = bPreviewEnemyHasOriginalSourceEntity;
    const auto Level = State->Level;
    const auto Source = State->Source;
    const int64 Generation = State->LevelGeneration;
    const uint64 Publication = State->PublicationEpoch;
    //IsCurrent queries the external install source after some local checks.
    //Revalidate the captured local identity AFTER that query as well: retaining
    //the same shared owner object does not prove its old life is still current.
    const auto LocalCurrent = [&]()
    {
        return !State->bRetired && !bRuntimeMemoryReleased && !bMultiplayerCorpsePresentation &&
            !IsActorBeingDestroyed() && State->Owner.Get() == this && DecodedEntitySpeechOwner.Get() == State.Get() &&
            DecodedEntitySpeechLifeSerial == Life && State->Life == Life &&
            PreviewEnemySourceEntityUid == SourceUid && State->SourceUid == SourceUid &&
            bPreviewEnemyHasOriginalSourceEntity == ImportedSource && State->bImportedSource == ImportedSource &&
            State->Level == Level && State->LevelGeneration == Generation && State->PublicationEpoch == Publication &&
            State->Source.Matches(Source);
    };
    if (!LocalCurrent() || !State->IsCurrent() || !LocalCurrent() || !State->bReferencePointAvailable)
    {
        OutError = TEXT("The retained native Entity7D4 referencepoint is unavailable for this body.");
        return false;
    }
    //This is the SAME retained7D4 field produced by420870/4208D0. No second
    //eye owner, animation update, source load or world/cm round-trip is allowed.
    OutPointRF = State->RetainedReferencePointRF;
    OutError.Reset();
    return true;
}

void ARedFactionBrowserCharacter::InvalidateDecodedEntitySpeechReferenceResources()
{
    const auto State=DecodedEntitySpeechOwner;
    if (!State) return;
    State->ReferenceMesh.Reset();
    State->ReferenceClassEyeOffsets.Reset();
    State->ReferenceEyeNode=INDEX_NONE;
    State->bReferenceNodeResolved=false;
    // Neither the retained7D4 field nor voice/countdown/action lifetime is
    // retired by an ordinary mesh or animation resource refresh.
}

bool ARedFactionBrowserCharacter::IsDecodedCharacterClassPoseCurrent(
    const TSharedPtr<FRedFactionCharacterClassPose>& Expected) const
{
    const auto Held=Expected;
    const uint64 Life=NativeSelectedWeaponLifeSerial;
    const int64 Uid=PreviewEnemySourceEntityUid;
    const auto* Instance=GetGameInstance();
    const TWeakObjectPtr<URedFactionInstallSubsystem> Install=Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    const TWeakObjectPtr<UWorld> World=GetWorld();
    const auto LocalCurrent=[&]()
    {
        const UWorld* CurrentWorld=GetWorld();
        if (!Held || !Install.IsValid() || Held->Source.SubsystemIdentity!=reinterpret_cast<UPTRINT>(Install.Get()) ||
            Held->Source.Generation!=Install->GetVirtualFileSourceGeneration() ||
            !World.IsValid() || CurrentWorld!=World.Get() || World->bIsTearingDown ||
            NativeSelectedWeaponLifeSerial!=Life || PreviewEnemySourceEntityUid!=Uid ||
            bRuntimeMemoryReleased || IsActorBeingDestroyed() || !bCharacterVisualLoaded ||
            !LoadedVisualMeshAsset.IsValid() || !LoadedVisualMeshSourceIdentity.IsValid() ||
            LoadedVisualMeshSourceAsset.Get()!=LoadedVisualMeshAsset.Get() ||
            !Held->Source.Matches(*LoadedVisualMeshSourceIdentity) ||
            Held->NativeClass!=CharacterMetadata.NativeEntityClassName ||
            Held->NativeModelKind!=CharacterMetadata.NativeEntityModelKind || !Held->Mesh.IsValid()) return false;
        return Held->Mesh.Get()==LoadedVisualMeshAsset.Get() ||
            (!Held->Mesh->LogicalFileName.IsEmpty() && !LoadedVisualMeshAsset->LogicalFileName.IsEmpty() &&
             Held->Mesh->LogicalFileName.Equals(LoadedVisualMeshAsset->LogicalFileName,ESearchCase::IgnoreCase));
    };
    return LocalCurrent() && IsDecodedEntitySpeechSourceCurrent(Held->Source) && LocalCurrent();
}

TSharedPtr<FRedFactionCharacterClassPose>
ARedFactionBrowserCharacter::AcquireDecodedCharacterClassPose(FString& OutError)
{
    using namespace RedFactionCharacterSpeechPrivate;
    using EAccess=ERedFactionSelectedWeaponDropAccess;
    const auto Source=LoadedVisualMeshSourceIdentity;
    const auto Mesh=LoadedVisualMeshAsset;
    const FString NativeClass=CharacterMetadata.NativeEntityClassName;
    const uint64 Life=NativeSelectedWeaponLifeSerial;
    const int64 Uid=PreviewEnemySourceEntityUid;
    const TWeakObjectPtr<UWorld> World=GetWorld();
    const auto EntryCurrent=[&]()
    {
        const UWorld* CurrentWorld=GetWorld();
        return World.IsValid() && CurrentWorld==World.Get() && !World->bIsTearingDown &&
            NativeSelectedWeaponLifeSerial==Life && PreviewEnemySourceEntityUid==Uid &&
            LoadedVisualMeshAsset.Get()==Mesh.Get() && LoadedVisualMeshSourceIdentity.Get()==Source.Get() &&
            CharacterMetadata.NativeEntityClassName==NativeClass && !bRuntimeMemoryReleased && !IsActorBeingDestroyed();
    };
    if (!EntryCurrent() || !Source.IsValid() || !Mesh.IsValid() || LoadedVisualMeshSourceAsset.Get()!=Mesh.Get() || NativeClass.IsEmpty())
    { OutError=TEXT("The native class pose has no paired class/model source."); return nullptr; }
    const auto ExistingClasses=ClassEyeOffsets;
    for (const auto& Entry:ExistingClasses)
    {
        if (!Entry->Source.Matches(*Source) || !Entry->NativeClass.Equals(NativeClass,ESearchCase::IgnoreCase)) continue;
        if (!IsDecodedCharacterClassPoseCurrent(Entry) || !EntryCurrent())
        { OutError=TEXT("The native class pose cannot adopt an alternate class/model or retired source."); return nullptr; }
        OutError.Reset();
        return Entry;
    }

    //Only an actual entity-birth record may make the first phase claim. A
    //late physics query never samples a new World delta or creates audio.
    const auto Birth=DecodedEntitySpeechOwner;
    if (!Birth || !Birth->bBirthDeltaCaptured || !Birth->Source.Matches(*Source) || !Birth->IsCurrent())
    { OutError=TEXT("The first native class pose has no retained entity-birth frame clock."); return nullptr; }
    auto Prepared=MakeShared<FClassEyeOffsets>();
    Prepared->Source=*Source;
    Prepared->NativeClass=NativeClass;
    Prepared->NativeModelKind=CharacterMetadata.NativeEntityModelKind;
    Prepared->Mesh=Mesh;
    Prepared->FirstBodyDeltaSeconds=Birth->BirthDeltaSeconds;
    Prepared->StandingAnimation=StateAnimations.FindRef(TEXT("stand"));
    Prepared->CrouchedAnimation=StateAnimations.FindRef(TEXT("crouch"));
    Prepared->bPrepareCrouch=Prepared->CrouchedAnimation.IsValid() || StateAnimations.FindRef(TEXT("attack_crouch")).IsValid();
    Prepared->bHumanoid=CharacterMetadata.bHumanoidEntityClass;
    if (Prepared->NativeModelKind==2)
    {
        int32 Node=INDEX_NONE;
        const auto Access=RedFactionOriginalWeaponDropNodes::FindCharacterNodeByName(*Mesh,TEXT("eye"),Node,Prepared->EyeInputError);
        Prepared->bNativeEyeNodeResolved=Access!=EAccess::Unavailable;
        Prepared->NativeEyeNode=Access==EAccess::Ready ? Node : INDEX_NONE;
    }
    else Prepared->EyeInputError=TEXT("The first entity speech model-class eye-node owner is not represented.");
    auto& BoneSystem=Prepared->BoneSystem;
    BoneSystem.bIsValid=true;
    BoneSystem.BindModelTransforms=BindBoneTransforms;
    BoneSystem.BindLocalTransforms=BindBoneLocalTransforms;
    BoneSystem.InverseBindTransforms=InverseBindBoneTransforms;
    BoneSystem.RootBoneIndex=Mesh->RootBoneIndex;
    BoneSystem.BoneEvaluationOrder=BoneEvaluationOrder;
    for (const auto& Bone:Mesh->Bones)
    { BoneSystem.BoneNames.Add(Bone.Name); BoneSystem.ParentIndices.Add(Bone.ParentIndex); }
    auto& Settings=Prepared->Settings;
    Settings=URedFactionImportLibrary::MakeFaithfulRfaPlaybackSettings();
    Settings.bUseLocalSpace=bAnimationTracksUseLocalSpace;
    Settings.bUseAlternativePositionDecode=bAnimationPositionsUseAlternativeDecode;
    Settings.PositionInterpretation=AnimationPositionInterpretation;
    Settings.RotationInterpretation=AnimationRotationInterpretation;
    Settings.bApplyHeaderTotalMotionToRoot=false;
    Settings.bLooping=false;
    Settings.PerBonePositionInterpretations=PerBoneAnimationPositionInterpretations;
    Settings.PerBoneRotationInterpretations=PerBoneAnimationRotationInterpretations;
    const int32 BoneCount=Mesh->Bones.Num();
    if (!Prepared->StandingAnimation.IsValid())
        Prepared->InputError=TEXT("The first native class pose has no exact canonical stand clip.");
    else if (BoneCount<=0 || BoneSystem.BindModelTransforms.Num()!=BoneCount ||
        BoneSystem.BindLocalTransforms.Num()!=BoneCount || BoneSystem.InverseBindTransforms.Num()!=BoneCount ||
        BoneSystem.BoneEvaluationOrder.Num()!=BoneCount)
        Prepared->InputError=TEXT("The first native class pose has no complete gameplay bone resource.");
    else if (!RedFactionEntitySpeechReference::AdvanceOneState(Prepared->StandingAnimation->StartTimeTicks,
        Prepared->StandingAnimation->EndTimeTicks,Prepared->FirstBodyDeltaSeconds,0.0f,Prepared->StandingPhase))
        Prepared->InputError=TEXT("The first-class standing phase exceeds the supported native tick domain.");
    if (Prepared->bPrepareCrouch)
    {
        if (!Prepared->CrouchedAnimation.IsValid())
            Prepared->CrouchInputError=TEXT("Native crouch preparation with attack_crouch but no exact crouch clip is not represented.");
        else if (!Prepared->InputError.IsEmpty()) Prepared->CrouchInputError=Prepared->InputError;
        else if (!RedFactionEntitySpeechReference::AdvanceOneState(Prepared->CrouchedAnimation->StartTimeTicks,
            Prepared->CrouchedAnimation->EndTimeTicks,0.2f,Prepared->StandingPhase.Phase,Prepared->CrouchedPhase))
            Prepared->CrouchInputError=TEXT("The first-class crouched phase exceeds the supported native tick domain.");
    }
    if (!Birth->IsCurrent() || !IsDecodedCharacterClassPoseCurrent(Prepared) || !EntryCurrent() || DecodedEntitySpeechOwner.Get()!=Birth.Get())
    { OutError=TEXT("The first class-pose receiver changed before its phase claim."); return nullptr; }
    //The validation above can reenter and establish the same class first.
    //Keep that first claim; no callback lies between this search and Add.
    const auto ClaimedClasses=ClassEyeOffsets;
    for (const auto& Entry:ClaimedClasses)
    {
        if (!Entry->Source.Matches(*Source) || !Entry->NativeClass.Equals(NativeClass,ESearchCase::IgnoreCase)) continue;
        if (!IsDecodedCharacterClassPoseCurrent(Entry) || !EntryCurrent())
        { OutError=TEXT("The reentrant first class-pose claim is unavailable."); return nullptr; }
        OutError.Reset();
        return Entry;
    }
    Prepared->bInputsCaptured=true;
    ClassEyeOffsets.RemoveAll([&](const TSharedPtr<FClassEyeOffsets>& Entry)
    { return Entry->Source.SubsystemIdentity==Prepared->Source.SubsystemIdentity && !Entry->Source.Matches(Prepared->Source); });
    ClassEyeOffsets.Add(Prepared);
    RedFactionOriginalPhysicalSpheres::FClassInputs Inputs;
    const bool bPhysicalInputs=CaptureDecodedPhysicalSphereClassInputs(Inputs,Prepared->PhysicalInputError);
    if (!Birth->IsCurrent() || !IsDecodedCharacterClassPoseCurrent(Prepared) || !EntryCurrent() || DecodedEntitySpeechOwner.Get()!=Birth.Get())
    { OutError=TEXT("The first class-pose source changed while capturing physical inputs."); return nullptr; }
    if (bPhysicalInputs)
    {
        Inputs.bHasCrouch=Prepared->bPrepareCrouch;
        Prepared->PhysicalInputs=MoveTemp(Inputs);
        Prepared->bPhysicalInputsReady=true;
    }
    OutError.Reset();
    return Prepared;
}

bool ARedFactionBrowserCharacter::PrepareDecodedCharacterClassPoseFrames(
    const TSharedPtr<FRedFactionCharacterClassPose>& Expected, const bool bCrouched, FString& OutError)
{
    const auto Prepared=Expected;
    const uint64 Life=NativeSelectedWeaponLifeSerial;
    const int64 Uid=PreviewEnemySourceEntityUid;
    const TWeakObjectPtr<UWorld> World=GetWorld();
    const auto Current=[&]()
    {
        if (!IsDecodedCharacterClassPoseCurrent(Prepared)) return false;
        const UWorld* CurrentWorld=GetWorld();
        return NativeSelectedWeaponLifeSerial==Life && PreviewEnemySourceEntityUid==Uid &&
            World.IsValid() && CurrentWorld==World.Get() && !World->bIsTearingDown;
    };
    if (!Current() || !Prepared->bInputsCaptured)
    { OutError=TEXT("The retained first-class primary-frame owner is unavailable."); return false; }
    bool& Ready=bCrouched ? Prepared->bCrouchFramesReady : Prepared->bStandingFramesReady;
    if (Ready) { OutError.Reset(); return true; }
    bool& Preparing=bCrouched ? Prepared->bPreparingCrouch : Prepared->bPreparingStanding;
    if (Preparing) { OutError=TEXT("The first-class primary frames are already being prepared."); return false; }
    const FString& InputError=bCrouched ? Prepared->CrouchInputError : Prepared->InputError;
    if (!InputError.IsEmpty()) { OutError=InputError; return false; }
    const auto Animation=bCrouched ? Prepared->CrouchedAnimation : Prepared->StandingAnimation;
    if (!Animation.IsValid() || (bCrouched && !Prepared->bPrepareCrouch))
    { OutError=TEXT("The requested native class stance has no captured pose clip."); return false; }
    Preparing=true;
    struct FPreparationGuard { bool& Flag; ~FPreparationGuard() { Flag=false; } } Guard{Preparing};
    const int32 SampleTick=bCrouched ? Prepared->CrouchedPhase.SampleTick : Prepared->StandingPhase.SampleTick;
    const float SampleSeconds=static_cast<float>(static_cast<double>(SampleTick)/160.0/30.0);
    FRedFactionFaithfulAnimationPose Pose;
    //The native phase/tick is exact; the existing RFA interpolation is an
    //explicit host evaluator, shared by eye and physical class preparation.
    if (!URedFactionImportLibrary::SampleFaithfulRfaPose(Prepared->BoneSystem,*Animation,
        SampleSeconds,Prepared->Settings,Pose,OutError) || Pose.ModelBoneTransforms.Num()!=Prepared->Mesh->Bones.Num()) return false;
    if (!Current())
    { OutError=TEXT("The first-class primary-frame receiver changed during pose evaluation."); return false; }
    TArray<FRedFactionSelectedWeaponDropFrame> Frames;
    for (const auto& Bone:Pose.ModelBoneTransforms)
    {
        FRedFactionSelectedWeaponDropFrame Frame;
        if (!RedFactionCharacterSpeechPrivate::ReadHostFrame(Bone,FTransform::Identity,Frame))
        { OutError=TEXT("The first-class pose adapter has an unsupported primary transform."); return false; }
        Frames.Add(Frame);
    }
    if (!Current())
    { OutError=TEXT("The first-class primary-frame receiver changed before publication."); return false; }
    (bCrouched ? Prepared->CrouchFrames : Prepared->StandingFrames)=MoveTemp(Frames);
    Ready=true;
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserCharacter::BindDecodedEntitySpeechReferenceClass(FString& OutError)
{
    const auto State=DecodedEntitySpeechOwner;
    if (!State || !State->IsCurrent())
    { OutError=TEXT("The native eye cache has no current entity reference owner."); return false; }
    const auto Prepared=AcquireDecodedCharacterClassPose(OutError);
    if (!Prepared) return false;
    if (DecodedEntitySpeechOwner.Get()!=State.Get() || !State->IsCurrent() || !IsDecodedCharacterClassPoseCurrent(Prepared))
    { OutError=TEXT("The native eye receiver changed during shared class-pose binding."); return false; }
    State->ReferenceClassEyeOffsets=Prepared;
    State->ReferenceMesh=LoadedVisualMeshAsset;
    State->ReferenceEyeNode=Prepared->NativeEyeNode;
    State->bReferenceNodeResolved=Prepared->bNativeEyeNodeResolved;
    if (!Prepared->bNativeEyeNodeResolved && !CharacterMetadata.bNativeDroolsSlimeClass)
    { OutError=Prepared->EyeInputError; return false; }
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserCharacter::PrepareDecodedEntitySpeechEyeOffsets(FString& OutError)
{
    using EAccess=ERedFactionSelectedWeaponDropAccess;
    if (!BindDecodedEntitySpeechReferenceClass(OutError)) return false;
    const auto State=DecodedEntitySpeechOwner;
    const auto Prepared=State->ReferenceClassEyeOffsets;
    if (Prepared->bNativeEyeNodeResolved && Prepared->NativeEyeNode==INDEX_NONE)
    {
        //42F6C0 writes zero directly for a known missing eye. This consumes
        //no stand clip, primary frame or guessed bind-pose transform.
        if (!State->IsCurrent() || !IsDecodedCharacterClassPoseCurrent(Prepared) ||
            State->ReferenceClassEyeOffsets.Get()!=Prepared.Get()) return false;
        Prepared->Offsets.StandingRF=FVector3f::ZeroVector;
        Prepared->Offsets.bStandingAvailable=true;
        if (Prepared->bPrepareCrouch)
        {
            Prepared->Offsets.CrouchedRF=FVector3f::ZeroVector;
            Prepared->Offsets.bCrouchedAvailable=true;
        }
        Prepared->bOffsetsReady=true;
        OutError.Reset();
        return true;
    }
    const auto SampleOffset=[&](const bool bCrouched,FVector3f& OutOffset)->bool
    {
        if (!PrepareDecodedCharacterClassPoseFrames(Prepared,bCrouched,OutError)) return false;
        const auto& Frames=bCrouched ? Prepared->CrouchFrames : Prepared->StandingFrames;
        FRedFactionSelectedWeaponDropFrame Eye;
        if (RedFactionOriginalWeaponDropNodes::ResolveCharacterNodeFrame(*Prepared->Mesh,Prepared->NativeEyeNode,
            MakeArrayView(Frames),Eye,OutError)!=EAccess::Ready) return false;
        OutOffset=Eye.Position;
        if (Prepared->bHumanoid) { OutOffset.X=0.0f; OutOffset.Z=0.0f; }
        return true;
    };
    if (!Prepared->Offsets.bStandingAvailable)
    {
        FVector3f Standing;
        if (!SampleOffset(false,Standing)) return false;
        if (!State->IsCurrent() || State->ReferenceClassEyeOffsets.Get()!=Prepared.Get() || !IsDecodedCharacterClassPoseCurrent(Prepared))
        { OutError=TEXT("The native standing eye receiver changed before publication."); return false; }
        Prepared->Offsets.StandingRF=Standing;
        Prepared->Offsets.bStandingAvailable=true;
    }
    if (Prepared->bPrepareCrouch && !Prepared->Offsets.bCrouchedAvailable)
    {
        FVector3f Crouched;
        if (SampleOffset(true,Crouched))
        {
            if (!State->IsCurrent() || State->ReferenceClassEyeOffsets.Get()!=Prepared.Get() || !IsDecodedCharacterClassPoseCurrent(Prepared))
            { OutError=TEXT("The native crouched eye receiver changed before publication."); return false; }
            Prepared->Offsets.CrouchedRF=Crouched;
            Prepared->Offsets.bCrouchedAvailable=true;
        }
        //An unavailable alternate output must not erase known standing data.
        //ComposeCached independently requires the offsets its actual state uses.
    }
    if (!State->IsCurrent() || State->ReferenceClassEyeOffsets.Get()!=Prepared.Get() || !IsDecodedCharacterClassPoseCurrent(Prepared))
    { OutError=TEXT("The native eye receiver changed after class preparation."); return false; }
    Prepared->bOffsetsReady=Prepared->Offsets.bStandingAvailable &&
        (!Prepared->bPrepareCrouch || Prepared->Offsets.bCrouchedAvailable);
    OutError.Reset();
    return Prepared->Offsets.bStandingAvailable;
}

bool ARedFactionBrowserCharacter::IsDecodedPhysicalSphereOwnerCurrent(
    const TSharedPtr<FRedFactionCharacterPhysicalSphereOwner>& Expected) const
{
    const auto Held=Expected;
    if (!Held) return false;
    const uint64 Revision=Held->Revision;
    const auto Class=Held->Class;
    const auto* Instance=GetGameInstance();
    const TWeakObjectPtr<URedFactionInstallSubsystem> Install=Instance ? Instance->GetSubsystem<URedFactionInstallSubsystem>() : nullptr;
    const auto PureCurrent=[&]()
    {
        const auto* Level=Held->Level.Get();
        return Install.IsValid() && Held->Source.SubsystemIdentity==reinterpret_cast<UPTRINT>(Install.Get()) &&
            Held->Source.Generation==Install->GetVirtualFileSourceGeneration() &&
            DecodedPhysicalSphereOwner.Get()==Held.Get() && Held->Revision==Revision && Held->Class.Get()==Class.Get() && Held->CommonIdentity!=0 &&
            Held->World.IsValid() && !Held->World->bIsTearingDown && IsValid(Level) && !Level->IsActorBeingDestroyed() &&
            Level->IsImportedRuntimeGeometryPublished() && Level->GetImportedLevelGeneration()==Held->LevelGeneration &&
            Level->GetImportedRuntimeGeometryPublicationEpoch()==Held->PublicationEpoch &&
            PreviewEnemySourceEntityUid==Held->SourceUid && bPreviewEnemyHasOriginalSourceEntity==Held->bImportedSource &&
            !bRuntimeMemoryReleased && !IsActorBeingDestroyed() &&
            (!Held->Class || (Held->Class->Source.Matches(Held->Source) &&
              Held->Class->NativeClass==CharacterMetadata.NativeEntityClassName &&
              Held->Class->NativeModelKind==CharacterMetadata.NativeEntityModelKind));
    };
    const auto LocalCurrent=[&]()
    {
        const UWorld* CurrentWorld=GetWorld();
        const auto* Level=Held->Level.Get();
        const UWorld* LevelWorld=IsValid(Level) ? Level->GetWorld() : nullptr;
        const auto* CurrentLevel=GetDecodedBurnLevelActor();
        const bool bAuthority=HasAuthority();
        const ENetMode NetMode=GetNetMode();
        const auto* Registered=IsValid(Level) && Held->bImportedSource
            ? Level->ResolveRuntimeCharacterForImportedEntity(Held->SourceUid) : this;
        const UWorld* FinalWorld=GetWorld();
        return Install.IsValid() && Held->Source.SubsystemIdentity==reinterpret_cast<UPTRINT>(Install.Get()) &&
            Held->Source.Generation==Install->GetVirtualFileSourceGeneration() &&
            DecodedPhysicalSphereOwner.Get()==Held.Get() && Held->Revision==Revision &&
            Held->CommonIdentity!=0 && Held->World.IsValid() && CurrentWorld==Held->World.Get() && FinalWorld==CurrentWorld &&
            !Held->World->bIsTearingDown && IsValid(Level) && !Level->IsActorBeingDestroyed() &&
            LevelWorld==CurrentWorld && CurrentLevel==Level &&
            Level->IsImportedRuntimeGeometryPublished() && Level->GetImportedLevelGeneration()==Held->LevelGeneration &&
            Level->GetImportedRuntimeGeometryPublicationEpoch()==Held->PublicationEpoch &&
            PreviewEnemySourceEntityUid==Held->SourceUid &&
            bPreviewEnemyHasOriginalSourceEntity==Held->bImportedSource &&
            Registered==this &&
            !bRuntimeMemoryReleased && !IsActorBeingDestroyed() && bAuthority && NetMode!=NM_Client &&
            (!Held->Class || (Held->Class->Source.Matches(Held->Source) &&
              Held->Class->NativeClass==CharacterMetadata.NativeEntityClassName &&
              Held->Class->NativeModelKind==CharacterMetadata.NativeEntityModelKind));
    };
    if (!LocalCurrent()) return false;
    auto* Registry=URedFactionBurnWorldSubsystem::Find(this);
    if (!Registry || !LocalCurrent()) return false;
    uint64 Identity=0;
    if (!Registry->CaptureCommonBodyIdentity(this,Identity) || Identity!=Held->CommonIdentity || !LocalCurrent()) return false;
    if (!IsDecodedEntitySpeechSourceCurrent(Held->Source) || !LocalCurrent()) return false;
    if (Class && (!IsDecodedCharacterClassPoseCurrent(Class) || !LocalCurrent())) return false;
    uint64 FinalIdentity=0;
    //The registry query itself validates the body World. No further virtual
    //World/source query may retire that identity after this final check.
    return Registry->CaptureCommonBodyIdentity(this,FinalIdentity) && FinalIdentity==Held->CommonIdentity && PureCurrent();
}

void ARedFactionBrowserCharacter::ResetDecodedPhysicalSphereOwner()
{
    //This channel owns only native physical parts. Audio/AI policy and an
    //ordinary inventory reset do not retire it.
    DecodedPhysicalSphereOwner.Reset();
}

void ARedFactionBrowserCharacter::InvalidateDecodedPhysicalSphereStance()
{
    const auto Prior=DecodedPhysicalSphereOwner;
    const int64 Uid=PreviewEnemySourceEntityUid;
    const uint64 Life=NativeSelectedWeaponLifeSerial;
    const TWeakObjectPtr<UWorld> World=GetWorld();
    auto* Registry=URedFactionBurnWorldSubsystem::Find(this);
    uint64 Identity=0;
    if (Registry) Registry->CaptureCommonBodyIdentity(this,Identity);
    if (!World.IsValid() || World->bIsTearingDown || GetWorld()!=World.Get() ||
        PreviewEnemySourceEntityUid!=Uid || NativeSelectedWeaponLifeSerial!=Life || DecodedPhysicalSphereOwner.Get()!=Prior.Get()) return;
    auto Held=Prior;
    if (!Held || (Held->CommonIdentity!=0 && Identity!=0 && Held->CommonIdentity!=Identity))
    {
        Held=MakeShared<FRedFactionCharacterPhysicalSphereOwner>();
        Held->World=World;
        Held->Level=GetDecodedBurnLevelActor();
        Held->SourceUid=Uid;
        Held->bImportedSource=bPreviewEnemyHasOriginalSourceEntity;
        Held->CommonIdentity=Identity;
        if (LoadedVisualMeshSourceIdentity.IsValid()) Held->Source=*LoadedVisualMeshSourceIdentity;
        if (const auto* Level=Held->Level.Get())
        {
            Held->LevelGeneration=Level->GetImportedLevelGeneration();
            Held->PublicationEpoch=Level->GetImportedRuntimeGeometryPublicationEpoch();
        }
        if (GetWorld()!=World.Get() || PreviewEnemySourceEntityUid!=Uid || NativeSelectedWeaponLifeSerial!=Life ||
            DecodedPhysicalSphereOwner.Get()!=Prior.Get()) return;
        DecodedPhysicalSphereOwner=Held;
    }
    Held->bStanceUnavailable=true;
    if (++Held->Revision==0) ++Held->Revision;
    //A UE stance callback proves no436100/4361B0 admission. Keep the actual
    //body's parts unavailable until a native stance provider exists; never
    //switch cachedXYZ merely by reading bIsCrouched.
}

bool ARedFactionBrowserCharacter::CaptureDecodedPhysicalSphereBody(
    TArray<RedFactionOriginalPhysicalSpheres::FBodySphere>& OutBody, FString& OutError) const
{
    using namespace RedFactionOriginalPhysicalSpheres;
    OutBody.Reset();
    auto* Mutable=const_cast<ARedFactionBrowserCharacter*>(this);
    const auto Prior=DecodedPhysicalSphereOwner;
    const int64 Uid=PreviewEnemySourceEntityUid;
    const bool bImported=bPreviewEnemyHasOriginalSourceEntity;
    const uint64 Life=NativeSelectedWeaponLifeSerial;
    if (!HasAuthority() || GetNetMode()==NM_Client || bRuntimeMemoryReleased || IsActorBeingDestroyed() ||
        PreviewEnemySourceEntityUid!=Uid || NativeSelectedWeaponLifeSerial!=Life || DecodedPhysicalSphereOwner.Get()!=Prior.Get())
    { OutError=TEXT("The native physical sphere body has no authoritative live owner."); return false; }
    const TWeakObjectPtr<UWorld> World=GetWorld();
    const TWeakObjectPtr<ARedFactionImportedLevelActor> Level=GetDecodedBurnLevelActor();
    if (!World.IsValid() || World->bIsTearingDown || !Level.IsValid())
    { OutError=TEXT("The native physical sphere World/Level owner is unavailable."); return false; }
    const int64 Generation=Level->GetImportedLevelGeneration();
    const uint64 Publication=Level->GetImportedRuntimeGeometryPublicationEpoch();
    const auto InitialLocal=[&]()
    {
        const UWorld* CurrentWorld=GetWorld();
        const UWorld* LevelWorld=Level.IsValid() ? Level->GetWorld() : nullptr;
        const auto* CurrentLevel=GetDecodedBurnLevelActor();
        const UWorld* FinalWorld=GetWorld();
        return CurrentWorld==World.Get() && FinalWorld==CurrentWorld && World.IsValid() && !World->bIsTearingDown &&
            Level.IsValid() && LevelWorld==World.Get() && CurrentLevel==Level.Get() &&
            Level->GetImportedLevelGeneration()==Generation && Level->GetImportedRuntimeGeometryPublicationEpoch()==Publication &&
            Level->IsImportedRuntimeGeometryPublished() && PreviewEnemySourceEntityUid==Uid &&
            bPreviewEnemyHasOriginalSourceEntity==bImported && NativeSelectedWeaponLifeSerial==Life &&
            !bRuntimeMemoryReleased && !IsActorBeingDestroyed() && DecodedPhysicalSphereOwner.Get()==Prior.Get();
    };
    auto* Registry=URedFactionBurnWorldSubsystem::Find(this);
    uint64 Identity=0;
    if (!InitialLocal() || !Registry || !Registry->CaptureCommonBodyIdentity(this,Identity) || !InitialLocal() || Identity==0)
    { OutError=TEXT("The native physical sphere body has no existing common lifetime."); return false; }
    auto Held=Prior;
    if (Held && Held->bStanceUnavailable && (Held->CommonIdentity==0 || Held->CommonIdentity==Identity))
    {
        OutError=Held->CommonIdentity==0
            ? TEXT("The host stance changed before a provable common lifetime; a fresh physical birth cannot be inferred.")
            : TEXT("The host stance changed without represented native physical stance admission.");
        return false;
    }
    if (!Held || (Held->CommonIdentity!=0 && Held->CommonIdentity!=Identity))
    {
        const auto Source=LoadedVisualMeshSourceIdentity;
        if (!Source.IsValid() || !Source->IsValid())
        { OutError=TEXT("The native physical sphere constructor has no paired source."); return false; }
        Held=MakeShared<FRedFactionCharacterPhysicalSphereOwner>();
        Held->World=World; Held->Level=Level; Held->Source=*Source;
        Held->SourceUid=Uid; Held->bImportedSource=bImported;
        Held->LevelGeneration=Generation; Held->PublicationEpoch=Publication;
        Held->CommonIdentity=Identity;
        if (!InitialLocal()) { OutError=TEXT("The physical sphere constructor receiver changed."); return false; }
        DecodedPhysicalSphereOwner=Held;
    }
    uint64 ExpectedRevision=Held->Revision;
    const auto Current=[&]()
    {
        return Held->Revision==ExpectedRevision && !Held->bStanceUnavailable &&
            IsDecodedPhysicalSphereOwnerCurrent(Held) && Held->Revision==ExpectedRevision && !Held->bStanceUnavailable;
    };
    if (!Current()) { OutError=TEXT("The retained native physical sphere source/body lease is unavailable."); return false; }
    if (!Held->Class)
    {
        const auto Prepared=Mutable->AcquireDecodedCharacterClassPose(OutError);
        if (!Prepared || !Current()) return false;
        Held->Class=Prepared;
        if (++Held->Revision==0) ++Held->Revision;
        ExpectedRevision=Held->Revision;
    }
    const auto Prepared=Held->Class;
    const auto NeedsPrimaryFrames=[&]()
    {
        if (Prepared->NativeModelKind!=2) return false;
        const int32 Count=FMath::Min(Prepared->Mesh->CollisionSpheres.Num(),8);
        for (int32 Index=0;Index<Count;++Index)
            if (Prepared->Mesh->CollisionSpheres[Index].BoneIndex>=0) return true;
        return false;
    };
    if (!Held->bReady)
    {
        if (!Prepared->bPhysicalInputsReady)
        { OutError=Prepared->PhysicalInputError.IsEmpty() ? TEXT("The first class has no captured physical source inputs.") : Prepared->PhysicalInputError; return false; }
        if (!Prepared->Physical.bStandingReady)
        {
            if (NeedsPrimaryFrames() &&
                !Mutable->PrepareDecodedCharacterClassPoseFrames(Prepared,false,OutError)) return false;
            if (!Current()) return false;
            FClassCache Cache;
            if (!PrepareStanding(Prepared->PhysicalInputs,*Prepared->Mesh,Prepared->NativeModelKind,
                MakeArrayView(Prepared->StandingFrames),Cache,OutError)) return false;
            if (!Current() || !IsDecodedCharacterClassPoseCurrent(Prepared))
            { OutError=TEXT("The standing physical class source changed before publication."); return false; }
            Prepared->Physical=MoveTemp(Cache);
        }
        TArray<FBodySphere> Body;
        bool bSprings=false;
        if (!CopyBody(Prepared->Physical,false,Body,bSprings,OutError)) return false;
        if (!Current()) return false;
        Held->ConstructorStandingBody = MakeShared<const TArray<FBodySphere>>(Body);
        Held->Body=MoveTemp(Body);
        Held->bActiveSprings=bSprings;
        Held->bReady=true;
        if (++Held->Revision==0) ++Held->Revision;
        ExpectedRevision=Held->Revision;
    }
    //The constructor's standing body prefix is independent from optional
    //crouch preparation. Both use the same first-class raw primary frames.
    if (Prepared->bPhysicalInputsReady && Prepared->PhysicalInputs.bHasCrouch && !Prepared->Physical.bCrouchReady)
    {
        FString CrouchError;
        const bool bFrames=!NeedsPrimaryFrames() ||
            Mutable->PrepareDecodedCharacterClassPoseFrames(Prepared,true,CrouchError);
        if (!Current()) { OutError=TEXT("The physical body changed during alternate class preparation."); return false; }
        if (bFrames)
        {
            FClassCache Cache=Prepared->Physical;
            if (PrepareCrouch(Prepared->PhysicalInputs,*Prepared->Mesh,Prepared->NativeModelKind,
                MakeArrayView(Prepared->CrouchFrames),Cache,CrouchError))
            {
                if (!Current() || !IsDecodedCharacterClassPoseCurrent(Prepared))
                { OutError=TEXT("The crouched physical class source changed before publication."); return false; }
                Prepared->Physical=MoveTemp(Cache);
            }
        }
    }
    if (!Current()) { OutError=TEXT("The physical sphere body changed before capture."); return false; }
    TArray<FBodySphere> Body=Held->Body;
    if (!Current()) { OutError=TEXT("The physical sphere body changed during capture."); return false; }
    OutBody=MoveTemp(Body);
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserCharacter::IsDecodedPhysicalSphereBodyValueCurrent(
    const TSharedPtr<FRedFactionCharacterPhysicalSphereOwner>& Owner, const uint64 Revision) const
{
    return Owner && Revision && DecodedPhysicalSphereOwner.Get() == Owner.Get() &&
        Owner->Revision == Revision && Owner->bReady && !Owner->bStanceUnavailable;
}

bool ARedFactionBrowserCharacter::CaptureDecodedPhysicalSphereBodyFrame(
    TArray<RedFactionOriginalPhysicalSpheres::FBodySphere>& OutBody,
    TSharedPtr<FRedFactionCharacterPhysicalSphereOwner>& OutOwner, uint64& OutRevision, FString& OutError) const
{
    TArray<RedFactionOriginalPhysicalSpheres::FBodySphere> Pending;
    if (!CaptureDecodedPhysicalSphereBody(Pending, OutError)) return false;
    const auto Owner = DecodedPhysicalSphereOwner;
    const uint64 Revision = Owner ? Owner->Revision : 0;
    if (!IsDecodedPhysicalSphereBodyValueCurrent(Owner, Revision))
    { OutError = TEXT("The captured native BODY24 value frame changed before receipt publication."); return false; }
    OutBody = MoveTemp(Pending); OutOwner = Owner; OutRevision = Revision;
    OutError.Reset(); return true;
}

bool ARedFactionBrowserCharacter::CaptureDecodedPhysicalSphereConstructorStandingBody(
    TArray<RedFactionOriginalPhysicalSpheres::FBodySphere>& OutBody, FString& OutError) const
{
    using namespace RedFactionOriginalPhysicalSpheres;
    auto Held = DecodedPhysicalSphereOwner;
    if (!Held || !Held->ConstructorStandingBody)
    {
        // This runs the existing real class/pose/copy producer. A later optional
        // crouch preparation may be unavailable after the standing prefix commits.
        TArray<FBodySphere> Ignored;
        CaptureDecodedPhysicalSphereBody(Ignored, OutError);
        Held = DecodedPhysicalSphereOwner;
    }
    if (!Held || !Held->ConstructorStandingBody || !IsDecodedPhysicalSphereOwnerCurrent(Held))
    { OutError = TEXT("The native physical constructor has no retained standing body24 copy."); return false; }
    const auto Standing = Held->ConstructorStandingBody;
    const uint64 Revision = Held->Revision;
    TArray<FBodySphere> Pending = *Standing;
    if (!IsDecodedPhysicalSphereOwnerCurrent(Held) || DecodedPhysicalSphereOwner.Get() != Held.Get() ||
        Held->Revision != Revision || Held->ConstructorStandingBody.Get() != Standing.Get())
    { OutError = TEXT("The native standing constructor copy changed during capture."); return false; }
    OutBody = MoveTemp(Pending);
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserCharacter::RefreshDecodedEntitySpeechReferencePoint(
    FString& OutError,const bool bConstructorInitialization)
{
    using EAccess=ERedFactionSelectedWeaponDropAccess;
    const auto State=DecodedEntitySpeechOwner;
    if (!State || !State->IsCurrent() || !bCharacterVisualLoaded || !LoadedVisualMeshAsset.IsValid() ||
        !LoadedVisualMeshSourceIdentity.IsValid() || !LoadedVisualMeshSourceIdentity->Matches(State->Source) ||
        LoadedVisualMeshSourceAsset.Get()!=LoadedVisualMeshAsset.Get())
    {
        OutError=TEXT("Entity speech reference computation requires its current paired gameplay model source.");
        return false;
    }
    if (State->ReferenceMesh.Get()!=LoadedVisualMeshAsset.Get())
        InvalidateDecodedEntitySpeechReferenceResources();
    const FRedFactionSharedMeshAsset CurrentMesh=LoadedVisualMeshAsset;
    if (!BindDecodedEntitySpeechReferenceClass(OutError)) return false;
    const FRedFactionSharedMeshAsset Mesh=State->ReferenceClassEyeOffsets->Mesh;
    FTransform CommonWorld;
    const FTransform LevelWorld=State->Level->GetActorTransform();
    const FVector LevelScale=LevelWorld.GetScale3D();
    FRedFactionSelectedWeaponDropFrame CommonRF;
    if (LevelScale.ContainsNaN() || LevelScale.X<=0.0 ||
        !LevelScale.Equals(FVector(LevelScale.X),UE_KINDA_SMALL_NUMBER) ||
        !GetDecodedBurnModelWorldFrame(CommonWorld) ||
        !RedFactionCharacterSpeechPrivate::ReadHostFrame(CommonWorld,LevelWorld,CommonRF))
    {
        OutError=TEXT("Entity speech has no represented common body frame or supported Level scale.");
        return false;
    }
    FVector3f NextPointRF;
    if (State->ReferenceEyeNode==INDEX_NONE || CharacterMetadata.bNativeDroolsSlimeClass)
    {
        // 420B13 is a proved common-position branch, not a guessed eye tag.
        NextPointRF=CommonRF.Position;
    }
    else if (CharacterMetadata.bNativeAILinkedEyeClass)
    {
        if (CurrentBoneTransforms.Num()!=Mesh->Bones.Num())
        {
            OutError=TEXT("The linked-eye speech reference has no current evaluated primary pose.");
            return false;
        }
        TArray<FRedFactionSelectedWeaponDropFrame> PrimaryFrames;
        for (const FTransform& Bone:CurrentBoneTransforms)
        {
            FRedFactionSelectedWeaponDropFrame Frame;
            if (!RedFactionCharacterSpeechPrivate::ReadHostFrame(Bone,FTransform::Identity,Frame))
            {
                OutError=TEXT("The linked-eye speech primary pose has an unsupported transform.");
                return false;
            }
            PrimaryFrames.Add(Frame);
        }
        FRedFactionSelectedWeaponDropFrame EyeModel;
        if (RedFactionOriginalWeaponDropNodes::ResolveCharacterNodeFrame(*Mesh,State->ReferenceEyeNode,
            MakeArrayView(PrimaryFrames),EyeModel,OutError)!=EAccess::Ready) return false;
        NextPointRF=RedFactionOriginalWeaponDropNodes::Compose(EyeModel,CommonRF).Position;
    }
    else
    {
        if (!PrepareDecodedEntitySpeechEyeOffsets(OutError)) return false;
        int32 Current=INDEX_NONE,Pending=INDEX_NONE;
        if (ActiveStateAnimationKey.IsEmpty() && PreviousStateAnimationKey.IsEmpty())
        {
            // Native constructor initializes current0/pending-1 before its
            // body planner. No host state has been published at this boundary,
            // which for a freshly spawned bot can also be the first refresh.
            Current=0;
        }
        else if (PreviousStateAnimationKey.IsEmpty())
        {
            Current=RedFactionCharacterSpeechPrivate::CanonicalStateIndex(ActiveStateAnimationKey);
            if (StateTransitionTotalSeconds>0.0f)
            {
                OutError=TEXT("The host speech state transition has no represented current state owner.");
                return false;
            }
        }
        else
        {
            Current=RedFactionCharacterSpeechPrivate::CanonicalStateIndex(PreviousStateAnimationKey);
            Pending=RedFactionCharacterSpeechPrivate::CanonicalStateIndex(ActiveStateAnimationKey);
            if (Pending==INDEX_NONE)
            {
                OutError=TEXT("The host speech pending state is outside the native canonical state registry.");
                return false;
            }
        }
        if (Current==INDEX_NONE)
        {
            OutError=FString::Printf(TEXT("The host speech current state '%s' (before it '%s') is outside the native canonical state registry."),
                *ActiveStateAnimationKey,*PreviousStateAnimationKey);
            return false;
        }
        FRedFactionEntitySpeechReferenceFrame CommonFrame;
        CommonFrame.PositionRF=CommonRF.Position;
        for (int32 Index=0;Index<3;++Index) CommonFrame.Rows[Index]=CommonRF.Rows[Index];
        if (!RedFactionEntitySpeechReference::ComposeCached(State->ReferenceClassEyeOffsets->Offsets,
            Current,Pending,StateTransitionTotalSeconds,StateTransitionElapsedSeconds,CommonFrame,NextPointRF))
        {
            OutError=TEXT("The native cached eye transition requires an unavailable offset or unsupported value.");
            return false;
        }
    }
    if (!State->IsCurrent() || LoadedVisualMeshAsset.Get()!=CurrentMesh.Get() ||
        !FMath::IsFinite(NextPointRF.X) || !FMath::IsFinite(NextPointRF.Y) || !FMath::IsFinite(NextPointRF.Z))
    {
        OutError=TEXT("The entity speech reference owner changed or produced an unsupported value.");
        return false;
    }
    State->RetainedReferencePointRF=NextPointRF;
    State->bReferencePointAvailable=true;
    OutError.Reset();
    return true;
}

bool ARedFactionBrowserCharacter::ResolveOriginalCoverStance(bool Apply, bool& HasRecords,
    float& LowerBy, bool& Crouched, FString& Error)
{
    using namespace RedFactionOriginalPhysicalSpheres;
    TArray<FBodySphere> Body;
    TSharedPtr<FRedFactionCharacterPhysicalSphereOwner> Held;
    uint64 Revision = 0;
    if (!CaptureDecodedPhysicalSphereBodyFrame(Body, Held, Revision, Error) || !Held || !Held->Class)
        return false;
    const auto Prepared = Held->Class;
    if (!Prepared->bPhysicalInputsReady || !IsDecodedCharacterClassPoseCurrent(Prepared) ||
        !IsDecodedPhysicalSphereBodyValueCurrent(Held, Revision)) return false;
    // 4354D0 uses active slots 9/8. The first pose cache may outlive animation rebinding.
    HasRecords = StateAnimations.FindRef(TEXT("attack_crouch")).IsValid() ||
        StateAnimations.FindRef(TEXT("crouch")).IsValid();
    Crouched = Held->bCoverCrouched;
    if (!HasRecords) return !Apply;
    const auto& Cache = Prepared->Physical;
    if (!PhysicalGameplayClassName.Equals(Prepared->NativeClass, ESearchCase::IgnoreCase) ||
        !Cache.bHasCrouch || !Cache.bCrouchReady || !Cache.bStandClearanceKnown ||
        !FMath::IsFinite(Cache.StandClearanceRF))
    {
        Error = TEXT("Mode12 requires matching gameplay/model F74 and a prepared crouch pose.");
        return false;
    }
    LowerBy = Cache.StandClearanceRF;
    if (!Apply) return true;
    if (!UpdateBodyCenters(Cache, true, Body, Error) ||
        !IsDecodedPhysicalSphereBodyValueCurrent(Held, Revision)) return false;
    // 436100 physical24 prefix. Keep standing radii, spring values and the birth copy.
    Held->bCoverCrouched = true;
    Held->Body = MoveTemp(Body);
    if (++Held->Revision == 0) ++Held->Revision;
    Crouched = true;
    return true;
}
