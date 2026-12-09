#include "Misc/AutomationTest.h"
#include "../PipeXRayGraph.h"

#if WITH_DEV_AUTOMATION_TESTS
using namespace PathFinder::PipeXRay;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderPipeXRayGraphTest, "PathFinder.PipeXRay.GraphConditions",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderPipeXRayGraphTest::RunTest(const FString& Parameters)
{
	FFillDrop Drop;
	TestFalse(TEXT("First sample warms up"), Drop.Observe(10, .9f, .1f));
	TestFalse(TEXT("Less than five seconds"), Drop.Observe(14.9, .9f, .1f));
	TestTrue(TEXT("Stable full side over five seconds"), Drop.Observe(15, .9f, .1f));
	TestFalse(TEXT("Swapping full side resets"), Drop.Observe(16, .1f, .9f));
	TestFalse(TEXT("Oscillation cannot accumulate"), Drop.Observe(21, .9f, .1f));
	TestFalse(TEXT("Unknown fill resets"), Drop.Observe(22, -1.f, .1f));
	TestFalse(TEXT("Warmup restarts after unknown"), Drop.Observe(28, .9f, .1f));
	TestEqual(TEXT("Connection zero flow away"), FlowAwayFromJunction(.2f, 0), .2f);
	TestEqual(TEXT("Connection one flow toward"), FlowAwayFromJunction(.2f, 1), -.2f);
	TArray<FBranchLeg> Legs{{-.1f, FVector(-1, 0, 0)}, {0.f, FVector(1, 0, 0)}, {.1f, FVector(0, 1, 0)}};
	TestTrue(TEXT("Side leg diverts flow from straight continuation"), HasBranchDraw(Legs));
	Legs[2].Away = .00001f;
	TestFalse(TEXT("Noise is not a diversion"), HasBranchDraw(Legs));
	Legs[1].Away = .05f; Legs[2].Away = .05f;
	TestTrue(TEXT("Two material outgoing legs form a split"), HasBranchDraw(Legs));
	Legs[1].Away = .1f; Legs[2].Away = 0.f;
	TestFalse(TEXT("Straight through flow is not branch draw"), HasBranchDraw(Legs));

	// Root 0 is a producer; node 2 represents the pump. The sink side
	// branches and has an unrelated loop, plus a dangling leg.
	TArray<TArray<int32>> Edges;
	Edges.SetNum(10);
	auto Connect = [&Edges](int32 A, int32 B) { Edges[A].Add(B); Edges[B].Add(A); };
	Connect(0, 1); Connect(1, 2); Connect(2, 3); Connect(3, 4);
	Connect(3, 5); Connect(5, 6); Connect(6, 3); Connect(5, 7); Connect(3, 8); Connect(1, 9);
	TArray<int32> Kinds{1, 0, 0, 0, 2, 0, 0, 2, 0, 1};
	auto Analyze = [&Edges, &Kinds]()
	{
		FEndpointCutGraph Graph;
		Graph.Begin(Edges.Num(), 0);
		while (!Graph.Stack.IsEmpty()) Graph.Step([&Edges](int32 I) -> const TArray<int32>& { return Edges[I]; }, [&Kinds](int32 I) { return Kinds[I]; });
		return Graph;
	};
	FEndpointCutGraph Graph = Analyze();
	TestEqual(TEXT("Branched sources and sinks with an unrelated loop retain pump orientation"), Graph.Orientation(2, 3, 2, 2), -1);
	Kinds[8] = 1;
	Graph = Analyze();
	TestEqual(TEXT("Mixed endpoints on one side are ambiguous"), Graph.Orientation(2, 3, 3, 2), 0);
	Kinds[8] = 0;
	Connect(1, 6);
	Graph = Analyze();
	TestEqual(TEXT("A loop crossing the pump is ambiguous"), Graph.Orientation(2, 3, 2, 2), 0);
	TestEqual(TEXT("Missing pump neighbor is ambiguous"), Graph.Orientation(2, INDEX_NONE, 2, 2), 0);

	// 0 source - 1 pipe - 2 valve - 3 pump - 4 junction - mixed endpoints.
	TArray<TArray<int32>> LocalEdges;
	LocalEdges.SetNum(8);
	auto Link = [&LocalEdges](int32 A, int32 B) { LocalEdges[A].Add(B); LocalEdges[B].Add(A); };
	Link(0, 1); Link(1, 2); Link(2, 3); Link(3, 4); Link(4, 5); Link(4, 6);
	TArray<int32> LocalKinds{1, 0, 0, 0, 0, 1, 2, 0};
	TArray<bool> Linear{false, true, true, true, false, false, false, false};
	auto LocalAnalyze = [&]() {
		FLocalAnchorGraph Local;
		Local.Begin(LocalEdges.Num());
		int32 Steps = 0;
		while (!Local.Step([&](int32 I) -> const TArray<int32>& { return LocalEdges[I]; },
			[&](int32 I) { return LocalKinds[I]; }, [&](int32 I) { return Linear[I]; }) && ++Steps < 100) {}
		TestTrue(TEXT("Local traversal is bounded"), Steps < 100);
		return Local;
	};
	FLocalAnchorGraph Local = LocalAnalyze();
	TestEqual(TEXT("Unbranched source reaches valve beside mixed manifold"), Local.Orientation(2, 1, 3), 1);
	TestEqual(TEXT("Source reaches second inline fitting independently"), Local.Orientation(3, 2, 4), 1);
	TestFalse(TEXT("Correct inlet is not marked"), IsWrongDirection(Local.Orientation(2, 1, 3), true));
	TestTrue(TEXT("Reversed valve is marked"), IsWrongDirection(Local.Orientation(2, 1, 3), false));
	TestTrue(TEXT("Reversed pump is marked"), IsWrongDirection(Local.Orientation(3, 2, 4), false));
	LocalKinds[0] = 2;
	Local = LocalAnalyze();
	TestEqual(TEXT("Consumer reverses inferred direction"), Local.Orientation(2, 1, 3), -1);
	TestTrue(TEXT("Consumer contradicts inlet"), IsWrongDirection(Local.Orientation(2, 1, 3), true));
	LocalKinds[0] = 0;
	Local = LocalAnalyze();
	TestEqual(TEXT("No anchor across junction"), Local.Orientation(2, 1, 3), 0);
	Linear[1] = false; LocalKinds[0] = 1;
	Local = LocalAnalyze();
	TestEqual(TEXT("Buffer or unknown component stops evidence"), Local.Orientation(2, 1, 3), 0);

	// A direct source and consumer agree; two sources conflict. A bypass
	// makes both sides junctions and prevents local propagation into the loop.
	LocalEdges.SetNum(5);
	for (TArray<int32>& Adjacent : LocalEdges) Adjacent.Reset();
	Link(0, 2); Link(2, 3); Link(3, 4);
	LocalKinds = {1, 0, 0, 0, 2};
	Linear = {false, false, true, true, false};
	Local = LocalAnalyze();
	TestEqual(TEXT("Direct source and consumer agree"), Local.Orientation(2, 0, 3), 1);
	TestEqual(TEXT("Direct consumer anchors adjacent fitting"), Local.Orientation(3, 2, 4), 1);
	LocalKinds[4] = 0;
	Local = LocalAnalyze();
	TestEqual(TEXT("Direct source alone anchors fitting"), Local.Orientation(2, 0, 3), 1);
	LocalKinds[0] = 0; LocalKinds[4] = 2;
	Local = LocalAnalyze();
	TestEqual(TEXT("Direct consumer alone anchors fitting"), Local.Orientation(3, 2, 4), 1);
	LocalKinds[0] = 1;
	LocalKinds[4] = 1;
	Local = LocalAnalyze();
	TestTrue(TEXT("Conflicting anchors are detected"), Local.Conflicting(2, 0, 3));
	TestEqual(TEXT("Conflicting anchors remain unmarked"), Local.Orientation(2, 0, 3), 0);
	LocalEdges.SetNum(7);
	for (TArray<int32>& Adjacent : LocalEdges) Adjacent.Reset();
	Link(0, 1); Link(1, 2); Link(2, 3); Link(3, 4); Link(4, 6); Link(1, 5); Link(5, 4);
	LocalKinds = {1, 0, 0, 0, 0, 0, 2};
	Linear = {false, false, true, true, false, true, false};
	Local = LocalAnalyze();
	TestEqual(TEXT("Loop bypass has no exclusive anchor"), Local.Orientation(2, 1, 3), 0);
	TestFalse(TEXT("Unknown direction is never marked regardless of flow samples"), IsWrongDirection(0, false));
	return true;
}
#endif
