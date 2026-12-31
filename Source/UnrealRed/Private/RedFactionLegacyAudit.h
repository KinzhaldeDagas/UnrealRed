#pragma once
#include "CoreMinimal.h"

class UMaterialInterface;

// Which reconstructed material a surface received, or why it kept its own.
// Only filled while -RFLegacyAudit runs.
void NoteRedFactionLegacySurface(const UMaterialInterface* Material, const FString& Texture, const TCHAR* Reason);

// -RFLegacyAudit=dm02.rfl,l1s1.rfl -RFLegacyAuditOut=<folder>
// Loads each level, compares its surfaces with and without the reconstructed
// materials from the same cameras in one run, writes a report and quits.
void StartRedFactionLegacyAudit();
void StopRedFactionLegacyAudit();
