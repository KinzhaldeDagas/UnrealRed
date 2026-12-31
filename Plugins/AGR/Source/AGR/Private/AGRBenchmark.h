#pragma once
// -AGRBenchmark=/Game/AGR/X/DA_X,... -AGROut=<absolute folder> on a -game run: draws every
// reconstruction and its source in the real renderer, measures GPU time and quits.
namespace AGRBenchmark
{
void Register();
void Unregister();
}
