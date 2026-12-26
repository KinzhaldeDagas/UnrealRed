#include "RedFactionVRLink.h"

#include "HAL/PlatformProcess.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include <atomic>
#if PLATFORM_MAC
#include <fcntl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#endif
#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#endif

// The layout GameLink.swift reads.
struct FRedFactionVRLink::FShared
{
    struct FEntry { double Time; float Q[4]; float W[3]; uint32 Pad[3]; };
    struct FPicture { uint32 Stamp; float Q[4]; float TanX, TanY; uint32 Pad; };
    uint32 Magic, Version;
    float ContentWidth, ContentHeight;
    std::atomic<uint32> Recenters;
    std::atomic<uint32> Latest;
    uint32 Process;
    uint32 Pad[25];
    FEntry Poses[64];
    FPicture Pictures[256];
};

struct FRedFactionVRLink::FBridge
{
    void* Library = nullptr;
    int (*Start)() = nullptr;
    void (*Pose)(float*, float*) = nullptr;
    void (*Stop)() = nullptr;
    bool bPretend = false;

    FPose Read() const
    {
        FPose Result;
        Result.Time = Now();
        if (bPretend)
        {
            // Twenty degrees to each side every six seconds, or still for measuring.
            static const bool bStill = FParse::Param(FCommandLine::Get(), TEXT("RFVRStill"));
            if (bStill) return Result;
            constexpr double Swing = 0.35, Seconds = 6.0;
            const double Phase = FMath::Fmod(Result.Time, Seconds) / Seconds * UE_DOUBLE_TWO_PI;
            Result.Head = FQuat4f(FVector3f(0, 1, 0), static_cast<float>(-Swing * FMath::Sin(Phase)));
            Result.Turning = FVector3f(0, static_cast<float>(-Swing * FMath::Cos(Phase) * UE_DOUBLE_TWO_PI / Seconds), 0);
        }
        else if (Pose)
        {
            float Q[4] = {0, 0, 0, 1}, W[3] = {0, 0, 0};
            Pose(Q, W);
            const FQuat4f Head(Q[0], Q[1], Q[2], Q[3]);
            if (!Head.ContainsNaN() && Head.SizeSquared() > 0.5f) Result.Head = Head.GetNormalized();
            Result.Turning = FVector3f(W[0], W[1], W[2]);
            if (Result.Turning.ContainsNaN()) Result.Turning = FVector3f::ZeroVector;
        }
        return Result;
    }
};

// Tells the player a thousand times a second where the head is.
class FRedFactionVRLink::FPublisher final : public FRunnable
{
public:
    FPublisher(FShared& InShared, const FBridge& InBridge) : Shared(InShared), Bridge(InBridge)
    {
        Thread.Reset(FRunnableThread::Create(this, TEXT("RedFactionVRLink"), 64 * 1024, TPri_TimeCritical));
    }
    virtual ~FPublisher() override { bStop = true; if (Thread) Thread->WaitForCompletion(); }
    virtual uint32 Run() override
    {
        for (uint32 Next = 1; !bStop; ++Next)
        {
            const FPose Pose = Bridge.Read();
            FShared::FEntry& Entry = Shared.Poses[Next % UE_ARRAY_COUNT(Shared.Poses)];
            Entry.Time = Pose.Time;
            Entry.Q[0] = Pose.Head.X; Entry.Q[1] = Pose.Head.Y; Entry.Q[2] = Pose.Head.Z; Entry.Q[3] = Pose.Head.W;
            Entry.W[0] = Pose.Turning.X; Entry.W[1] = Pose.Turning.Y; Entry.W[2] = Pose.Turning.Z;
            Shared.Latest.store(Next % UE_ARRAY_COUNT(Shared.Poses), std::memory_order_release);
            FPlatformProcess::SleepNoStats(0.001f);
        }
        return 0;
    }
private:
    FShared& Shared;
    const FBridge& Bridge;
    std::atomic<bool> bStop = false;
    TUniquePtr<FRunnableThread> Thread;
};

FRedFactionVRLink::FRedFactionVRLink() = default;
FRedFactionVRLink::~FRedFactionVRLink() { Close(); }

double FRedFactionVRLink::Now()
{
#if PLATFORM_MAC
    return static_cast<double>(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)) * 1e-9;
#else
    return FPlatformTime::Seconds();
#endif
}

bool FRedFactionVRLink::Open(const FString& BridgeLibrary, const FString& File, const bool bPretend, FString& OutError)
{
    Close();
#if PLATFORM_MAC
    static_assert(sizeof(FShared::FEntry) == 48 && sizeof(FShared::FPicture) == 32 &&
        STRUCT_OFFSET(FShared, Poses) == 128 && sizeof(FShared) == 11392);
    Bridge = MakeUnique<FBridge>();
    Bridge->bPretend = bPretend;
    if (!bPretend)
    {
        Bridge->Library = FPlatformProcess::GetDllHandle(*BridgeLibrary);
        if (Bridge->Library)
        {
            Bridge->Start = reinterpret_cast<int (*)()>(FPlatformProcess::GetDllExport(Bridge->Library, TEXT("dk2_tracking_start")));
            Bridge->Pose = reinterpret_cast<void (*)(float*, float*)>(FPlatformProcess::GetDllExport(Bridge->Library, TEXT("dk2_pose")));
            Bridge->Stop = reinterpret_cast<void (*)()>(FPlatformProcess::GetDllExport(Bridge->Library, TEXT("dk2_tracking_stop")));
        }
        if (!Bridge->Start || !Bridge->Pose || !Bridge->Stop)
        {
            // Swift libraries do not unload; the handle stays.
            Bridge.Reset();
            OutError = TEXT("The headset's tracking library could not be loaded. Rebuild the DK2 player.");
            return false;
        }
        if (Bridge->Start() != 1)
        {
            Bridge.Reset();
            OutError = TEXT("The DK2 headset was not found on USB. Connect and switch it on, then turn VR on again.");
            return false;
        }
    }
    const int Descriptor = open(TCHAR_TO_UTF8(*File), O_RDWR | O_CREAT | O_TRUNC, 0600);
    void* Memory = MAP_FAILED;
    if (Descriptor >= 0 && ftruncate(Descriptor, sizeof(FShared)) == 0)
        Memory = mmap(nullptr, sizeof(FShared), PROT_READ | PROT_WRITE, MAP_SHARED, Descriptor, 0);
    if (Descriptor >= 0) close(Descriptor);
    Path = File;
    if (Memory == MAP_FAILED)
    {
        Close();
        OutError = TEXT("The head's direction could not be shared with the DK2 player.");
        return false;
    }
    Shared = static_cast<FShared*>(Memory);
    Shared->Version = 1;
    Shared->Process = static_cast<uint32>(getpid());
    Shared->Magic = 0x52325652;
    SeenRecenters = 0;
    Publisher = MakeUnique<FPublisher>(*Shared, *Bridge);
    return true;
#else
    OutError = TEXT("VR is available on macOS.");
    return false;
#endif
}

void FRedFactionVRLink::Close()
{
    Publisher.Reset();
#if PLATFORM_MAC
    if (Shared) munmap(Shared, sizeof(FShared));
    Shared = nullptr;
    // Puts the headset's panel settings back.
    if (Bridge && Bridge->Stop && !Bridge->bPretend) Bridge->Stop();
    if (!Path.IsEmpty()) unlink(TCHAR_TO_UTF8(*Path));
#endif
    Bridge.Reset();
    Path.Reset();
}

void FRedFactionVRLink::SetContentSize(const FVector2f Size)
{
    if (Shared) { Shared->ContentWidth = Size.X; Shared->ContentHeight = Size.Y; }
}

FQuat4f FRedFactionVRLink::Predict(const FPose& Pose, const double Time)
{
    const float Ahead = static_cast<float>(FMath::Clamp(Time - Pose.Time, 0.0, 0.05));
    const float Speed = Pose.Turning.Size();
    return Speed > 1e-4f ? (Pose.Head * FQuat4f(Pose.Turning / Speed, Speed * Ahead)).GetNormalized() : Pose.Head;
}

FRedFactionVRLink::FPose FRedFactionVRLink::Sample(const double AheadSeconds) const
{
    FPose Pose;
    if (Bridge)
    {
        Pose = Bridge->Read();
        const double Then = Pose.Time + AheadSeconds;
        Pose.Head = Predict(Pose, Then);
        Pose.Time = Then;
    }
    return Pose;
}

uint16 FRedFactionVRLink::AddPicture(const FQuat4f& Head, const float TanHalfWidth, const float TanHalfHeight)
{
    if (++LastStamp == 0) ++LastStamp;
    if (Shared)
    {
        FShared::FPicture& Picture = Shared->Pictures[LastStamp % UE_ARRAY_COUNT(Shared->Pictures)];
        Picture.Q[0] = Head.X; Picture.Q[1] = Head.Y; Picture.Q[2] = Head.Z; Picture.Q[3] = Head.W;
        Picture.TanX = TanHalfWidth;
        Picture.TanY = TanHalfHeight;
        std::atomic_thread_fence(std::memory_order_release);
        Picture.Stamp = LastStamp;
    }
    return LastStamp;
}

bool FRedFactionVRLink::ConsumeRecenter()
{
    if (!Shared) return false;
    const uint32 Asked = Shared->Recenters.load(std::memory_order_acquire);
    const bool bAsked = Asked != SeenRecenters;
    SeenRecenters = Asked;
    return bAsked;
}

uint32 FRedFactionVRLink::StampBits(const uint16 Stamp)
{
    const uint8 Check = static_cast<uint8>(~static_cast<uint8>((Stamp >> 8) + (Stamp & 0xFF)));
    return 0xB2u << 24 | static_cast<uint32>(Stamp) << 8 | Check;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionVRLinkTest, "UnrealRed.VR.Link",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionVRLinkTest::RunTest(const FString&)
{
    // Worked out by hand from the player's reader.
    TestEqual(TEXT("A stamp starts with its mark and ends with its check"), FRedFactionVRLink::StampBits(0x0102), 0xB20102FCu);
    TestEqual(TEXT("The check wraps round"), FRedFactionVRLink::StampBits(0xFFFF), 0xB2FFFF01u);
#if PLATFORM_MAC
    const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("vrlink-test"));
    FRedFactionVRLink Link;
    FString Error;
    if (!TestTrue(TEXT("The link opens without a headset when pretending"), Link.Open(FString(), File, true, Error))) return false;
    Link.SetContentSize(FVector2f(960, 540));
    const uint16 First = Link.AddPicture(FQuat4f(0, 0.6f, 0, 0.8f), 1.1f, 1.2f);
    const uint16 Second = Link.AddPicture(FQuat4f::Identity, 1.0f, 1.0f);
    TestTrue(TEXT("Every picture has its own stamp"), First != 0 && Second == First + 1);
    FPlatformProcess::Sleep(0.05f);
    TArray<uint8> Bytes;
    if (!TestTrue(TEXT("The player finds the file"), FFileHelper::LoadFileToArray(Bytes, *File)) ||
        !TestEqual(TEXT("in the size it expects"), Bytes.Num(), 11392)) return false;
    const auto Number = [&Bytes](const int32 At) { uint32 Value; FMemory::Memcpy(&Value, Bytes.GetData() + At, 4); return Value; };
    const auto Real = [&Bytes](const int32 At) { float Value; FMemory::Memcpy(&Value, Bytes.GetData() + At, 4); return Value; };
    TestEqual(TEXT("with its mark"), Number(0), 0x52325652u);
    TestEqual(TEXT("its version"), Number(4), 1u);
    TestEqual(TEXT("the window's size"), Real(12), 540.0f);
    TestEqual(TEXT("and this process"), Number(24), static_cast<uint32>(FPlatformProcess::GetCurrentProcessId()));
    TestEqual(TEXT("The picture is found by its stamp"), Number(3200 + First * 32), static_cast<uint32>(First));
    TestEqual(TEXT("with its direction"), Real(3200 + First * 32 + 8), 0.6f);
    TestEqual(TEXT("and its field"), Real(3200 + First * 32 + 24), 1.2f);
    TestTrue(TEXT("The live direction runs"), Number(20) < 64 && Real(128 + Number(20) * 48 + 20) > 0.9f);
    TestFalse(TEXT("Nobody asked to recenter"), Link.ConsumeRecenter());
    // Predicting forward along the measured turn meets where the head then is.
    const FRedFactionVRLink::FPose Soon = Link.Sample(0.03);
    while (FRedFactionVRLink::Now() < Soon.Time) FPlatformProcess::SleepNoStats(0.0005f);
    TestTrue(TEXT("Prediction meets the head"), Soon.Head.AngularDistance(Link.Sample(0.0).Head) < 0.01f);
    Link.Close();
    TestFalse(TEXT("Closing takes the file away"), FPaths::FileExists(File));
#endif
    return !HasAnyErrors();
}
#endif
