#include "RedFactionInstallFolderPicker.h"

#include "Mac/CocoaThread.h"
#include "Mac/MacApplication.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#import <AppKit/AppKit.h>

bool RedFactionInstallFolderPicker::Pick(
    const FString& InitialDirectory, FString& OutDirectory, FString& OutError)
{
    OutDirectory.Reset();
    OutError.Reset();
    if (!MacApplication || !NSApp || IsRunningCommandlet() || FApp::IsUnattended())
    {
        OutError = TEXT("Folder browsing needs an interactive game window.");
        return false;
    }

    // Match Unreal's native modal-dialog handling without linking the Editor
    // DesktopPlatform module. Release capture and clear modifiers on return.
    MacApplication->SetCapture(nullptr);
    MacApplication->SystemModalMode(true);
    ON_SCOPE_EXIT
    {
        if (MacApplication)
        {
            MacApplication->SystemModalMode(false);
            MacApplication->ResetModifierKeys();
        }
    };

    return MainThreadReturn(^bool
    {
        SCOPED_AUTORELEASE_POOL;
        NSOpenPanel* Panel = [NSOpenPanel openPanel];
        [Panel setTitle:@"Select the Red Faction folder or its Data folder"];
        [Panel setPrompt:@"Select Folder"];
        [Panel setCanChooseFiles:NO];
        [Panel setCanChooseDirectories:YES];
        [Panel setAllowsMultipleSelection:NO];
        [Panel setCanCreateDirectories:NO];
        [Panel setTreatsFilePackagesAsDirectories:YES];
        [Panel setResolvesAliases:YES];
        if (!InitialDirectory.IsEmpty())
        {
            CFStringRef Path = FPlatformString::TCHARToCFString(*InitialDirectory);
            [Panel setDirectoryURL:[NSURL fileURLWithPath:(NSString*)Path isDirectory:YES]];
            CFRelease(Path);
        }

        bool bSelected = false;
        if ([Panel runModal] == NSModalResponseOK)
        {
            NSURL* Folder = [Panel URL];
            if (Folder && [Folder isFileURL])
            {
                OutDirectory = UTF8_TO_TCHAR([[Folder path] UTF8String]);
                FPaths::NormalizeDirectoryName(OutDirectory);
                bSelected = !OutDirectory.IsEmpty();
            }
        }
        [Panel close];
        return bSelected; // Cancel leaves the existing edit field untouched.
    });
}
