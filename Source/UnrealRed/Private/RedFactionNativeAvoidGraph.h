#pragma once
#include "RedFactionOriginalAIRoute.h"

//519040/518320/518770 query core. The caller owns40DF30's route reset,
//retained target, shared request and mode transitions; this is not that owner.
class FRedFactionNativeAvoidGraph
{
public:
    static ERedFactionOriginalAIRouteResult Search(FRedFactionOriginalAINavigationScene& Scene,
        const FVector3f& Start, const FVector3f& Avoid, float Radius, float Height,
        int32 FirstHint, int32 SecondHint, float SquaredAvoidThreshold,
        TFunctionRef<bool(const FVector3f&,const FVector3f&,float,bool&)> Clearance,
        TArray<FVector3f>& OutFirstFour, float& OutParentCostSum, TArray<int32>* NodeIds = nullptr);
};
