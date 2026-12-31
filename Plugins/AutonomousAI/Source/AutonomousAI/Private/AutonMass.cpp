#include "AutonMass.h"
#include "MassExecutionContext.h"

UAutonIntegrateProcessor::UAutonIntegrateProcessor() : Query(*this)
{
	bAutoRegisterWithProcessingPhases = false;
	ExecutionFlags = static_cast<uint8>(EProcessorExecutionFlags::AllNetModes);
}

void UAutonIntegrateProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>&)
{
	Query.AddRequirement<FAutonHotFragment>(EMassFragmentAccess::ReadWrite);
}

void UAutonIntegrateProcessor::Execute(FMassEntityManager&, FMassExecutionContext& Context)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Auton_MassIntegrate);
	Query.ParallelForEachEntityChunk(Context, [](FMassExecutionContext& Chunk)
	{
		const float Seconds = Chunk.GetDeltaTimeSeconds();
		for (FAutonHotFragment& Fragment : Chunk.GetMutableFragmentView<FAutonHotFragment>()) { Fragment.Hot.Integrate(Seconds); }
	});
}
