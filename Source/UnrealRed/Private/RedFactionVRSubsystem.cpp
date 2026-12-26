#include "RedFactionVRSubsystem.h"

#include "DynamicRHI.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Engine/GameViewportClient.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/Base64.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include "String/LexFromString.h"
#include "RedFactionBrowserPlayerController.h"
#include "RedFactionGraphicsPipeline.h"
#include "RedFactionVRGovernor.h"
#include "RedFactionVRLink.h"
#include "UnrealClient.h"
#include "Widgets/SWindow.h"
#if PLATFORM_MAC
#include "UnrealRedDK2Bridge.h"
#include "RedFactionVRSocket.h"
#endif

namespace
{
    TWeakObjectPtr<URedFactionVRSubsystem> ActiveVRInstance;
    bool OtherVRInstance(const URedFactionVRSubsystem* Self) { return ActiveVRInstance.IsValid() && ActiveVRInstance.Get() != Self; }
    void ClaimVRInstance(URedFactionVRSubsystem* Self) { ActiveVRInstance = Self; }
    void ReleaseVRInstance(URedFactionVRSubsystem* Self) { if (ActiveVRInstance.Get() == Self) ActiveVRInstance.Reset(); }
    bool AnotherDK2VRIsRunning()
    {
#if PLATFORM_MAC
        for (FPlatformProcess::FProcEnumerator It; It.MoveNext();)
        {
            const FString Name = It.GetCurrent().GetName();
            if (Name.Equals(TEXT("DK2VR"), ESearchCase::IgnoreCase) ||
                Name.Equals(TEXT("dk2player"), ESearchCase::IgnoreCase)) return true;
        }
#endif
        return false;
    }
    TAutoConsoleVariable<FString> CVarDK2VRApp(TEXT("rf.VR.DK2VRApp"), TEXT(""),
        TEXT("DK2VR.app bundle or DK2VR executable. Empty searches standard app and local DK2 project locations."));

    TAutoConsoleVariable<FString> CVarDK2Player(TEXT("rf.VR.DK2Player"), TEXT(""),
        TEXT("Folder with dk2player and libDK2Bridge.dylib. Empty searches the local DK2 project."));

    // Twenty degrees to each side without a headset, in a window on the Mac.
    bool IsPretending() { return FParse::Param(FCommandLine::Get(), TEXT("RFVRPretend")); }

    bool FindDK2Player(FString& OutPlayer, FString& OutBridge)
    {
        FString Folder;
        FParse::Value(FCommandLine::Get(), TEXT("RFDK2Player="), Folder);
        if (Folder.IsEmpty()) Folder = CVarDK2Player.GetValueOnGameThread();
        const FString Home = FPlatformMisc::GetEnvironmentVariable(TEXT("HOME"));
        TArray<FString> Folders;
        if (!Folder.IsEmpty()) Folders.Add(Folder);
        else if (!Home.IsEmpty()) Folders.Add(Home / TEXT("Documents/ChatGPT/DK2/psvr-mac/.build/release"));
        for (const FString& Place : Folders)
        {
            OutPlayer = FPaths::ConvertRelativePathToFull(Place / TEXT("dk2player"));
            OutBridge = FPaths::ConvertRelativePathToFull(Place / TEXT("libDK2Bridge.dylib"));
            if (IFileManager::Get().FileExists(*OutPlayer) && IFileManager::Get().FileExists(*OutBridge)) return true;
        }
        return false;
    }

    // A little more than the headset's 85 degrees, for the turn between
    // drawing a picture and seeing it.
    const float EyeTanHalfWidth = FMath::Tan(FMath::DegreesToRadians(95.0f / 2.0f));
    constexpr double PictureAheadSeconds = 0.03;

    FString FindDK2VR()
    {
        FString Override;
        FParse::Value(FCommandLine::Get(), TEXT("RFDK2VRApp="), Override);
        if (Override.IsEmpty()) Override = CVarDK2VRApp.GetValueOnGameThread();
        const FString Home = FPlatformMisc::GetEnvironmentVariable(TEXT("HOME"));
        TArray<FString> Candidates;
        if (!Override.IsEmpty()) Candidates.Add(Override);
        else
        {
            Candidates.Add(TEXT("/Applications/DK2VR.app"));
            if (!Home.IsEmpty())
            {
                Candidates.Add(FPaths::Combine(Home, TEXT("Applications/DK2VR.app")));
                Candidates.Add(FPaths::Combine(Home, TEXT("Documents/ChatGPT/DK2/psvr-mac/build/DK2VR.app")));
            }
        }
        for (FString Candidate : Candidates)
        {
            Candidate = FPaths::ConvertRelativePathToFull(Candidate);
            if (Candidate.EndsWith(TEXT(".app"))) Candidate /= TEXT("Contents/MacOS/DK2VR");
            if (IFileManager::Get().FileExists(*Candidate)) return Candidate;
        }
        return FString();
    }
}

bool URedFactionVRSubsystem::StartLinkSession(FString& OutError)
{
#if PLATFORM_MAC
    FString Player, Bridge;
    if (!FindDK2Player(Player, Bridge))
    {
        if (!IsPretending()) return false;   // no such player: the older app may still do
        Player.Reset();
    }
    const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() /
        FString::Printf(TEXT("DK2Link-%u"), FPlatformProcess::GetCurrentProcessId()));
    Link = MakeShared<FRedFactionVRLink>();
    if (!Link->Open(Bridge, File, IsPretending(), OutError)) { Link.Reset(); return false; }
    if (!Player.IsEmpty() && !IsPretending())
    {
        if (!FPlatformProcess::CreatePipe(OutputRead, OutputWrite) || !FPlatformProcess::CreatePipe(InputRead, InputWrite, false))
        {
            CloseSession();
            OutError = TEXT("The DK2 player could not be reached.");
            return false;
        }
        Process = FPlatformProcess::CreateProc(*Player, *FString::Printf(TEXT("--game-link \"%s\""), *File), false, false, false,
            nullptr, 0, nullptr, OutputWrite, InputRead, OutputWrite);
        FPlatformProcess::ClosePipe(nullptr, OutputWrite); OutputWrite = nullptr;
        FPlatformProcess::ClosePipe(InputRead, nullptr); InputRead = nullptr;
        if (!Process.IsValid())
        {
            CloseSession();
            OutError = TEXT("The DK2 player could not be started.");
            return false;
        }
    }
    bLinkSession = true;
    ClaimVRInstance(this);
    UnrealRedDK2::RetireSession();
    bOwnsStereoSession = true;
    bStereoStarted = false;
    PoseSequence = 0;
    StampBits = 0;
    PlayerMessage.Reset();
    Governor = MakeShared<FRedFactionVRGovernor>();
    AppliedSaving = 0;
    URedFactionGraphicsPipelineSubsystem::SetHeadsetInUse(true, 0);
    BeginFrameHandle = FCoreDelegates::OnBeginFrame.AddUObject(this, &URedFactionVRSubsystem::BeginLinkFrame);
    StampWidget = MakeRedFactionVRStamp([this] { return StampBits; });
    if (UGameViewportClient* Viewport = GetGameInstance()->GetGameViewportClient())
        Viewport->AddViewportWidgetContent(StampWidget.ToSharedRef(), 100000);
    State = EState::Capturing;
    Status = TEXT("VR on. Allow Screen Recording if macOS asks for it.");
    return true;
#else
    return false;
#endif
}

bool URedFactionVRSubsystem::WantsFlatPicture() const
{
    // Menus, films and other cameras are shown on a screen that stands still,
    // which is easier to read and does not make one dizzy.
    const auto* Player = Cast<ARedFactionBrowserPlayerController>(GetGameInstance()->GetFirstLocalPlayerController());
    return !Player || !Player->GetPawn() || Player->GetViewTarget() != Player->GetPawn() || Player->IsAnyMenuVisible();
}

// The very start of a frame: one direction for the whole picture, so the
// player knows exactly where it was drawn for.
void URedFactionVRSubsystem::BeginLinkFrame()
{
#if PLATFORM_MAC
    if (!bLinkSession || !Link) return;
    UGameViewportClient* Client = GetGameInstance()->GetGameViewportClient();
    const FViewport* Viewport = Client ? Client->Viewport : nullptr;
    const FIntPoint Pixels = Viewport ? Viewport->GetSizeXY() : FIntPoint::ZeroValue;
    StampBits = 0;
    if (Pixels.X < 512 || Pixels.Y <= 0) return;
    const TSharedPtr<SWindow> Window = Client->GetWindow();
    const float Density = Window ? FMath::Max(Window->GetDPIScaleFactor(), 0.5f) : 1.0f;
    Link->SetContentSize(FVector2f(Pixels) / Density);
    if (Link->ConsumeRecenter()) UnrealRedDK2::Recenter();

    const FRedFactionVRLink::FPose Head = Link->Sample(PictureAheadSeconds);
    UnrealRedDK2::SubmitPose(++PoseSequence, FPlatformTime::Cycles64(), Head.Head.X, Head.Head.Y, Head.Head.Z, Head.Head.W);
    if (!bStereoStarted) bStereoStarted = UnrealRedDK2::EnableStereo(true);
    const bool bFlat = WantsFlatPicture();
    UnrealRedDK2::SetFlat(bFlat);
    const float EyeTanHalfHeight = EyeTanHalfWidth * Pixels.Y / (Pixels.X * 0.5f);
    UnrealRedDK2::SetEyeField(EyeTanHalfWidth, EyeTanHalfHeight);

    Governor->Tick(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()), static_cast<float>(FApp::GetDeltaTime() * 1000.0));
    UnrealRedDK2::SetPictureScale(FRedFactionVRGovernor::ResolveWindowShare(Pixels), Governor->GetScale(), 1.0f);
    if (Governor->GetSaving() != AppliedSaving)
    {
        AppliedSaving = Governor->GetSaving();
        URedFactionGraphicsPipelineSubsystem::SetHeadsetInUse(true, AppliedSaving);
    }
    if (!bFlat && bStereoStarted) StampBits = FRedFactionVRLink::StampBits(Link->AddPicture(Head.Head, EyeTanHalfWidth, EyeTanHalfHeight));
#endif
}

bool URedFactionVRSubsystem::IsEnabled() const
{
    return State == EState::Starting || State == EState::Capturing;
}

bool URedFactionVRSubsystem::CanToggle() const
{
#if PLATFORM_MAC
    return FApp::CanEverRender() && State != EState::Stopping;
#else
    return false;
#endif
}

FText URedFactionVRSubsystem::GetStatusText() const
{
#if PLATFORM_MAC
    return FText::FromString(Status);
#else
    return FText::FromString(TEXT("DK2VR is available on macOS."));
#endif
}

void URedFactionVRSubsystem::SetEnabled(const bool bEnabled)
{
    if (!bEnabled) { RequestStop(); return; }
    if (Process.IsValid() || BridgeSocket >= 0 || bLinkSession || !CanToggle()) return;
#if PLATFORM_MAC
    bSessionFailed = false;
    if (OtherVRInstance(this))
    {
        State = EState::Failed; Status = TEXT("Another local game instance already owns VR."); return;
    }
    if (!UnrealRedDK2::IsAvailable())
    {
        State = EState::Failed; Status = TEXT("The DK2VR stereo plugin is unavailable. Restart UnrealRed with UnrealRedDK2 enabled and without -nohmd/-noxrstereo."); return;
    }
    UGameViewportClient* Viewport = GetGameInstance() ? GetGameInstance()->GetGameViewportClient() : nullptr;
    const TSharedPtr<SWindow> Window = Viewport ? Viewport->GetWindow() : nullptr;
    if (!Window.IsValid())
    {
        State = EState::Failed; Status = TEXT("VR needs an open UnrealRed game window."); return;
    }
    if (!Viewport->Viewport || !Viewport->Viewport->IsStereoRenderingAllowed())
    {
        State = EState::Failed; Status = TEXT("This viewport does not allow stereo. Run UnrealRed in a standalone game window."); return;
    }
    FString LinkError;
    if (StartLinkSession(LinkError)) return;
    if (!LinkError.IsEmpty()) { State = EState::Failed; Status = LinkError; return; }
    const FString SocketPath = FPaths::Combine(FPlatformMisc::GetEnvironmentVariable(TEXT("HOME")),
        TEXT("Library/Caches/local.dk2.vr/unrealred.sock"));
    BridgeSocket = RedFactionVRSocket::Connect(TCHAR_TO_UTF8(*SocketPath));
    bBridgeDisconnected = false;
    FString Executable;
    if (BridgeSocket < 0)
    {
        // An older running player cannot acquire a listener by updating its
        // files on disk. Do not start a second app/USB/display session.
        if (AnotherDK2VRIsRunning())
        {
            State = EState::Failed;
            Status = TEXT("Restart the updated DK2VR app once to enable its local UnrealRed bridge, then toggle VR again."); return;
        }
        Executable = FindDK2VR();
        if (Executable.IsEmpty())
        {
            State = EState::Failed; Status = TEXT("DK2VR.app was not found. Set rf.VR.DK2VRApp to its location."); return;
        }
        FString Version;
        const FString VersionPath = FPaths::Combine(FPaths::GetPath(Executable), TEXT("../Resources/UnrealRedVRBridge.version"));
        if (!FFileHelper::LoadFileToString(Version, *VersionPath) || Version.TrimStartAndEnd() != TEXT("3"))
        {
            State = EState::Failed; Status = TEXT("DK2VR needs the current UnrealRed bridge. Rebuild DK2VR with scripts/build-app.sh."); return;
        }
        if (!FPlatformProcess::CreatePipe(OutputRead, OutputWrite))
        {
            State = EState::Failed; Status = TEXT("Could not open the DK2VR status channel."); return;
        }
        if (!FPlatformProcess::CreatePipe(InputRead, InputWrite, false))
        {
            CloseSession(); State = EState::Failed; Status = TEXT("Could not open the DK2VR control channel."); return;
        }
    }
    Token = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    CaptureWindowTitle = FString::Printf(TEXT("UnrealRed-DK2-%u-%s"), FPlatformProcess::GetCurrentProcessId(), *Token);
    PreviousWindowTitle = Window->GetTitle();
    CaptureWindow = Window;
    Window->SetTitle(FText::FromString(CaptureWindowTitle));
    // The capture target is a unique title generated here, never a broad app
    // name that could select another Editor/project window or the headset.
    PendingOutput.Reset();
    if (BridgeSocket >= 0)
    {
        if (!SendControl(FString::Printf(TEXT("UNREALRED_DK2VR %s attach %u %s\n"),
            *Token, FPlatformProcess::GetCurrentProcessId(), *CaptureWindowTitle)))
        {
            CloseSession(); State = EState::Failed; Status = TEXT("Could not connect the game to the running DK2VR app."); return;
        }
    }
    else
    {
        const FString Arguments = FString::Printf(
            TEXT("--integration-token %s --parent-pid %u --share-window %s --unreal-stereo"),
            *Token, FPlatformProcess::GetCurrentProcessId(), *CaptureWindowTitle);
        Process = FPlatformProcess::CreateProc(*Executable, *Arguments, false, false, false,
            nullptr, 0, nullptr, OutputWrite, InputRead, OutputWrite);
        if (!Process.IsValid())
        {
            CloseSession(); State = EState::Failed; Status = TEXT("DK2VR could not be started."); return;
        }
        FPlatformProcess::ClosePipe(nullptr, OutputWrite); OutputWrite = nullptr;
        FPlatformProcess::ClosePipe(InputRead, nullptr); InputRead = nullptr;
    }
    ClaimVRInstance(this);
    UnrealRedDK2::RetireSession();
    bOwnsStereoSession = true; bCaptureReady = bStereoStarted = bPresentSent = false;
    State = EState::Starting;
    Status = BridgeSocket >= 0 ? TEXT("Connecting UnrealRed to the running DK2VR headset…") :
        TEXT("Starting DK2VR… Allow Screen Recording for DK2VR if macOS requests it.");
    StartupDeadline = FPlatformTime::Seconds() + 90.0;
#endif
}

void URedFactionVRSubsystem::RestoreWindowTitle()
{
    if (const auto Window = CaptureWindow.Pin(); Window.IsValid() && Window->GetTitle().ToString() == CaptureWindowTitle)
        Window->SetTitle(PreviousWindowTitle);
    CaptureWindow.Reset(); CaptureWindowTitle.Reset();
}

void URedFactionVRSubsystem::RequestStop()
{
#if PLATFORM_MAC
    if (bOwnsStereoSession) UnrealRedDK2::RetireSession();
#endif
    if (!Process.IsValid() && BridgeSocket < 0)
    {
        if (bLinkSession) CloseSession();
        State = EState::Off; Status = TEXT("VR off"); return;
    }
    if (State == EState::Stopping) return;
    State = EState::Stopping;
    if (!bSessionFailed) Status = BridgeSocket >= 0 ? TEXT("Returning DK2VR to its previous view…") : TEXT("Stopping DK2VR…");
    if (BridgeSocket >= 0)
    {
        SendControl(TEXT("UNREALRED_DK2VR ") + Token + TEXT(" detach\n"));
        StopDeadline = FPlatformTime::Seconds() + 2.0;
        return;
    }
    // Mac TerminateProc sends SIGTERM. DK2VR's handler restores the USB panel
    // and releases capture. Never kill a process discovered by name or PID.
    if (FPlatformProcess::IsProcRunning(Process)) FPlatformProcess::TerminateProc(Process, false);
}

void URedFactionVRSubsystem::ConsumeOutput()
{
#if PLATFORM_MAC
    if (BridgeSocket >= 0)
    {
        const std::string Bytes = RedFactionVRSocket::Read(BridgeSocket, bBridgeDisconnected);
        PendingOutput += UTF8_TO_TCHAR(Bytes.c_str());
    }
    else
#endif
        PendingOutput += FPlatformProcess::ReadPipe(OutputRead);
    if (bLinkSession)
    {
        // Plain lines for a person; the last one says why when it ends.
        int32 End = INDEX_NONE;
        while (PendingOutput.FindChar(TEXT('\n'), End))
        {
            const FString Said = PendingOutput.Left(End).TrimStartAndEnd().Left(300);
            PendingOutput.RightChopInline(End + 1);
            if (!Said.IsEmpty()) PlayerMessage = Said;
        }
        if (PendingOutput.Len() > 16384) PendingOutput.Reset();
        return;
    }
    const FString Prefix = TEXT("UNREALRED_DK2VR ") + Token + TEXT(" ");
    FString Line;
    int32 Newline = INDEX_NONE;
    while (PendingOutput.FindChar(TEXT('\n'), Newline))
    {
        Line = PendingOutput.Left(Newline).TrimEnd();
        PendingOutput.RightChopInline(Newline + 1);
        if (Line == TEXT("UNREALRED_DK2VR_BUSY"))
        {
            bSessionFailed = true; Status = TEXT("DK2VR is already displaying another UnrealRed game."); RequestStop(); continue;
        }
        if (!Line.StartsWith(Prefix)) continue;
        FString Event, Encoded, Message;
        if (!Line.Mid(Prefix.Len()).Split(TEXT(" "), &Event, &Encoded) ||
            !FBase64::Decode(Encoded, Message)) continue;
        Message = Message.Left(2048);
        if (Event == TEXT("error"))
        {
            bSessionFailed = true; Status = Message; RequestStop();
        }
        else if (State != EState::Stopping && !bSessionFailed)
        {
            if (Event == TEXT("pose"))
            {
#if PLATFORM_MAC
                TArray<FString> Fields;
                Message.ParseIntoArrayWS(Fields);
                uint64 Sequence = 0, Cycles = 0; double X = 0, Y = 0, Z = 0, W = 0;
                if (Fields.Num() == 6 && LexTryParseString(Sequence, *Fields[0]) && LexTryParseString(Cycles, *Fields[1]) &&
                    LexTryParseString(X, *Fields[2]) && LexTryParseString(Y, *Fields[3]) &&
                    LexTryParseString(Z, *Fields[4]) && LexTryParseString(W, *Fields[5]))
                    UnrealRedDK2::SubmitPose(Sequence, Cycles, X, Y, Z, W);
#endif
            }
            else if (Event == TEXT("ready"))
            {
                bCaptureReady = true; Status = TEXT("Waiting for DK2 tracking calibration…");
                // Capture now owns a native window ID; its temporary lookup
                // title no longer needs to appear on the desktop.
                RestoreWindowTitle();
            }
            else if (Event == TEXT("starting"))
            {
                // A capture/device reconnect must not keep presenting the old
                // session while the companion rebuilds its display pipeline.
                if (bStereoStarted)
                {
                    bSessionFailed = true; Status = TEXT("DK2VR restarted its capture. Enable VR again after reconnecting.");
                    RequestStop(); continue;
                }
                bCaptureReady = false;
                State = EState::Starting; Status = Message;
                StartupDeadline = FPlatformTime::Seconds() + 90.0;
            }
        }
    }
    if (PendingOutput.Len() > 16384) PendingOutput = PendingOutput.Right(16384);
}

void URedFactionVRSubsystem::CloseSession()
{
    ReleaseVRInstance(this);
    FCoreDelegates::OnBeginFrame.Remove(BeginFrameHandle);
    BeginFrameHandle.Reset();
    if (StampWidget)
        if (UGameViewportClient* Viewport = GetGameInstance() ? GetGameInstance()->GetGameViewportClient() : nullptr)
            Viewport->RemoveViewportWidgetContent(StampWidget.ToSharedRef());
    StampWidget.Reset();
    if (bLinkSession) URedFactionGraphicsPipelineSubsystem::SetHeadsetInUse(false, 0);
    bLinkSession = false;
    Link.Reset();
    Governor.Reset();
#if PLATFORM_MAC
    if (bOwnsStereoSession) UnrealRedDK2::RetireSession();
    RedFactionVRSocket::Close(BridgeSocket);
#endif
    bBridgeDisconnected = false;
    bOwnsStereoSession = bCaptureReady = bStereoStarted = bPresentSent = false;
    RestoreWindowTitle();
    if (Process.IsValid()) FPlatformProcess::CloseProc(Process);
    Process = FProcHandle();
    FPlatformProcess::ClosePipe(OutputRead, OutputWrite);
    FPlatformProcess::ClosePipe(InputRead, InputWrite);
    OutputRead = OutputWrite = nullptr;
    InputRead = InputWrite = nullptr;
    Token.Reset(); PendingOutput.Reset();
}

void URedFactionVRSubsystem::Tick(float)
{
    if (!Process.IsValid() && BridgeSocket < 0) return;
    ConsumeOutput();
    const bool bAttached = BridgeSocket >= 0;
    if (bAttached ? bBridgeDisconnected : !FPlatformProcess::IsProcRunning(Process))
    {
        int32 ReturnCode = 0;
        const bool bExitKnown = !bAttached && FPlatformProcess::GetProcReturnCode(Process, &ReturnCode);
        ConsumeOutput();
        const bool bUnexpected = State != EState::Stopping && (bAttached || !bExitKnown || ReturnCode != 0);
        const bool bWasLink = bLinkSession;
        CloseSession();
        if (bSessionFailed || bUnexpected)
        {
            if (bWasLink) Status = PlayerMessage.IsEmpty()
                ? FString(TEXT("The DK2 player ended. Check the headset and Screen Recording permission."))
                : TEXT("The DK2 player ended: ") + PlayerMessage;
            else if (!bSessionFailed) Status = TEXT("The DK2VR connection ended. Check the headset and Screen Recording permission.");
            State = EState::Failed;
        }
        else { State = EState::Off; Status = TEXT("VR off"); }
        return;
    }
    if (bAttached && State == EState::Stopping && FPlatformTime::Seconds() > StopDeadline)
    {
        CloseSession(); State = bSessionFailed ? EState::Failed : EState::Off;
        if (!bSessionFailed) Status = TEXT("VR off");
        return;
    }
    if (bLinkSession) return;   // BeginLinkFrame does the rest
#if PLATFORM_MAC
    if (State != EState::Stopping && bCaptureReady && !bStereoStarted && UnrealRedDK2::HasFreshPose())
    {
        if (!UnrealRedDK2::EnableStereo(true))
        {
            bSessionFailed = true; Status = TEXT("Could not enable the DK2 stereo renderer."); RequestStop(); return;
        }
        bStereoStarted = true; StereoStartFrame = GFrameCounter;
    }
    if (State != EState::Stopping && bStereoStarted)
    {
        if (!UnrealRedDK2::HasFreshPose())
        {
            bSessionFailed = true; Status = TEXT("DK2 tracking stopped. VR has been disabled."); RequestStop(); return;
        }
        if (!bPresentSent && GFrameCounter > StereoStartFrame + 1)
        {
            if (!SendControl(TEXT("UNREALRED_DK2VR ") + Token + TEXT(" present\n")))
            {
                bSessionFailed = true; Status = TEXT("DK2VR stopped accepting stereo frames."); RequestStop(); return;
            }
            bPresentSent = true; State = EState::Capturing; Status = TEXT("VR on — immersive DK2 stereo");
        }
    }
#endif
    if (State == EState::Starting && FPlatformTime::Seconds() > StartupDeadline)
    {
        bSessionFailed = true; Status = TEXT("DK2VR did not become ready. Check the headset and Screen Recording permission.");
        RequestStop();
    }
}

bool URedFactionVRSubsystem::SendControl(const FString& Message)
{
    const FTCHARToUTF8 Command(*Message);
#if PLATFORM_MAC
    if (BridgeSocket >= 0) return RedFactionVRSocket::Write(BridgeSocket, Command.Get(), Command.Length());
#endif
    int32 Written = 0;
    return FPlatformProcess::WritePipe(InputWrite, reinterpret_cast<const uint8*>(Command.Get()), Command.Length(), &Written) && Written == Command.Length();
}

void URedFactionVRSubsystem::Recenter()
{
#if PLATFORM_MAC
    if (IsEnabled() && bOwnsStereoSession) UnrealRedDK2::Recenter();
#endif
}

void URedFactionVRSubsystem::Deinitialize()
{
    RequestStop();
    // The child's parent watchdog also handles abrupt game termination. Do
    // not block the game thread waiting for display/USB cleanup.
    CloseSession();
    Super::Deinitialize();
}

TStatId URedFactionVRSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(URedFactionVRSubsystem, STATGROUP_Tickables);
}
