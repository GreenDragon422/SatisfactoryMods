#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "PathFinderBudgetedLeg.h"
#include "WheeledVehicles/FGVehiclePathfinding.h"
#include "WheeledVehicles/FGVehiclePathPreset.h"
#include "WheeledVehicles/FGVehicleSubsystem.h"

namespace
{
using FPathFinderTestDirectedEdge = TPair<FGuid, FGuid>;

// Access the actual network's protected caches without casting the UObject.
struct FTestNetworkAccess : UFGVehiclePathNetwork
{
	static auto Graph() { return &FTestNetworkAccess::mNavigationGraph; }
	static auto Types() { return &FTestNetworkAccess::mVehicleTypeIndexLookup; }
	static auto TypeOrder() { return &FTestNetworkAccess::mPathTraversabilityVehicleOrder; }
	static auto Nodes() { return &FTestNetworkAccess::mPathNodeData; }
	static auto NodeLookup() { return &FTestNetworkAccess::mPathNodeIndexLookup; }
	static auto Segments() { return &FTestNetworkAccess::mPathSegmentData; }
	static auto SegmentLookup() { return &FTestNetworkAccess::mPathSegmentIndexLookup; }
};

struct FNetworkFixture
{
	UFGVehiclePathNetwork* Network = NewObject<UFGVehiclePathNetwork>(GetMutableDefault<AFGVehicleSubsystem>());
	UFGVehiclePathPreset* Preset = GetMutableDefault<UFGVehiclePathPreset>();
	TSharedPtr<FVehiclePathNavigationGraph> Graph = MakeShared<FVehiclePathNavigationGraph>();
	TArray<FGuid> Ids;

	FNetworkFixture()
	{
		Network->*FTestNetworkAccess::Graph() = Graph;
		(Network->*FTestNetworkAccess::Types()).Add(Preset, 0);
		(Network->*FTestNetworkAccess::TypeOrder()).Add(Preset);
		for (int32 Index = 0; Index < 5; ++Index)
		{
			Ids.Emplace(Index + 1, 0, 0, 1);
			const FVector Location = Index == 1 ? FVector(1, 1, 0) : Index == 2 ? FVector(1, -1, 0) : FVector(Index == 3 ? 2 : Index == 4 ? 3 : 0, 0, 0);
			FVehiclePathNetworkNodeData& Node = (Network->*FTestNetworkAccess::Nodes()).AddDefaulted_GetRef();
			Node.PathNodeGuid = Ids[Index];
			Node.PathNodeLocation = Location;
			(Network->*FTestNetworkAccess::NodeLookup()).Add(Ids[Index], Index);
			FVehiclePathNavigationNode& GraphNode = Graph->NodeData.AddDefaulted_GetRef();
			GraphNode.NodeGuid = Ids[Index];
			GraphNode.NodeLocation = Location;
		}
		AddLink(0, 1, true);
		AddLink(0, 2, true);
		AddLink(1, 3, true);
		AddLink(2, 3, true);
		AddLink(3, 4, false);
	}

	void AddLink(int32 From, int32 To, bool bTraversable)
	{
		const TPair<int32, int32> Key(From, To);
		Graph->NodeData[From].LeavingConnections.Add(To);
		FVehiclePathNavigationLink& Link = Graph->NodeLinks.Add(Key);
		Link.TraversalCost = 2.0f;
		Link.VehicleTypeTraversalMask = bTraversable ? 1 : 0;
		auto& Segments = Network->*FTestNetworkAccess::Segments();
		const int32 SegmentIndex = Segments.AddDefaulted();
		auto& Segment = Segments[SegmentIndex];
		Segment.FromNodeIndex = From;
		Segment.ToNodeIndex = To;
		Segment.SegmentLength = 2.0f;
		Segment.VehicleTraversabilityMask = bTraversable ? 1 : 0;
		(Network->*FTestNetworkAccess::SegmentLookup()).Add(Key, SegmentIndex);
	}
};

// Use the engine's unsliced A* with fixture-backed graph operations. The SDK
// implementations of the vehicle graph and network search are editor stubs.
struct FEngineGraphAdapter
{
	using FNodeRef = int32;
	const FVehiclePathNavigationGraph& Graph;

	bool IsValidRef(int32 Node) const { return Graph.NodeData.IsValidIndex(Node); }
	int32 GetNeighbourCount(int32 Node) const { return Graph.NodeData[Node].LeavingConnections.Num(); }
	int32 GetNeighbour(int32 Node, int32 Index) const { return Graph.NodeData[Node].LeavingConnections[Index]; }
};

struct FEngineQueryFilter
{
	const FVehiclePathNavigationGraph& Graph;
	uint64 VehicleMask = 1;

	FVector::FReal GetHeuristicScale() const { return 1.0; }
	FVector::FReal GetHeuristicCost(int32 From, int32 To) const
	{
		return FVector::Dist(Graph.NodeData[From].NodeLocation, Graph.NodeData[To].NodeLocation);
	}
	FVector::FReal GetTraversalCost(int32 From, int32 To) const
	{
		return Graph.NodeLinks.FindChecked(TPair<int32, int32>(From, To)).TraversalCost;
	}
	bool IsTraversalAllowed(int32 From, int32 To) const
	{
		const FVehiclePathNavigationLink* Link = Graph.NodeLinks.Find(TPair<int32, int32>(From, To));
		return Link && (Link->VehicleTypeTraversalMask & VehicleMask) != 0;
	}
	bool WantsPartialSolution() const { return false; }
	bool ShouldIncludeStartNodeInPath() const { return true; }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderBudgetedLegEngineParityTest,
	"PathFinder.BudgetedLeg.EngineParity",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderBudgetedLegEngineParityTest::RunTest(const FString& Parameters)
{
	FNetworkFixture Fixture;
	FEngineGraphAdapter Graph{*Fixture.Graph};
	FEngineQueryFilter Filter{*Fixture.Graph};
	FGraphAStar<FEngineGraphAdapter> EngineSearch(Graph);
	TArray<int32> EnginePath;
	if (!TestTrue(TEXT("Engine A* reaches the tied branch target"), EngineSearch.FindPath(0, 3, Filter, EnginePath) == SearchSuccess)) return false;
	if (!TestTrue(TEXT("Engine path includes both endpoints"), EnginePath.Num() >= 2 && EnginePath[0] == 0 && EnginePath.Last() == 3)) return false;
	TArray<FPathFinderTestDirectedEdge> Expected;
	for (int32 Index = 1; Index < EnginePath.Num(); ++Index)
		Expected.Emplace(Fixture.Graph->NodeData[EnginePath[Index - 1]].NodeGuid, Fixture.Graph->NodeData[EnginePath[Index]].NodeGuid);

	PathFinder::Routing::FPathFinderBudgetedLeg Leg(Fixture.Network, Fixture.Preset, Fixture.Ids[0], Fixture.Ids[3]);
	TArray<FPathFinderTestDirectedEdge> Actual;
	auto Emit = [&Actual](const FGuid& From, const FGuid& To) { Actual.Emplace(From, To); };
	TestFalse(TEXT("Expired deadline leaves search pending"), Leg.Step(0.0, Emit));
	TestEqual(TEXT("Expired deadline emits nothing"), Actual.Num(), 0);
	bool bDone = false;
	for (int32 Slice = 0; Slice < 10000 && !bDone; ++Slice) bDone = Leg.Step(FPlatformTime::Seconds() + 0.000001, Emit);
	if (!TestTrue(TEXT("Search resumes and completes"), bDone)) return false;
	TestTrue(TEXT("Ordered directed edges match the engine A* path"), Actual == Expected);

	EnginePath.Reset();
	TestTrue(TEXT("Engine A* rejects the masked destination"), EngineSearch.FindPath(0, 4, Filter, EnginePath) == GoalUnreachable);
	PathFinder::Routing::FPathFinderBudgetedLeg FailedLeg(Fixture.Network, Fixture.Preset, Fixture.Ids[0], Fixture.Ids[4]);
	Actual.Reset();
	bDone = FailedLeg.Step(FPlatformTime::Seconds() + 1.0, Emit);
	TestTrue(TEXT("Failed search completes its fallback"), bDone);
	TArray<FPathFinderTestDirectedEdge> Fallback;
	Fallback.Emplace(Fixture.Ids[0], Fixture.Ids[1]);
	Fallback.Emplace(Fixture.Ids[0], Fixture.Ids[2]);
	Fallback.Emplace(Fixture.Ids[1], Fixture.Ids[3]);
	TestTrue(TEXT("Fallback emits reachable improvements in legacy order"), Actual == Fallback);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderBudgetedLegSliceTimingTest,
	"PathFinder.BudgetedLeg.SliceTiming",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderBudgetedLegSliceTimingTest::RunTest(const FString& Parameters)
{
	FNetworkFixture Fixture;
	constexpr int32 EdgeCount = 6954;
	const int32 FirstNodeIndex = Fixture.Graph->NodeData.Num();
	TArray<FGuid> ChainIds;
	ChainIds.Reserve(EdgeCount + 1);
	for (int32 Index = 0; Index <= EdgeCount; ++Index)
	{
		const FGuid NodeId(100000 + Index, 0, 0, 1);
		ChainIds.Add(NodeId);
		const int32 NodeIndex = FirstNodeIndex + Index;
		FVehiclePathNetworkNodeData& Node = (Fixture.Network->*FTestNetworkAccess::Nodes()).AddDefaulted_GetRef();
		Node.PathNodeGuid = NodeId;
		Node.PathNodeLocation = FVector(Index, 0, 0);
		(Fixture.Network->*FTestNetworkAccess::NodeLookup()).Add(NodeId, NodeIndex);
		FVehiclePathNavigationNode& GraphNode = Fixture.Graph->NodeData.AddDefaulted_GetRef();
		GraphNode.NodeGuid = NodeId;
		GraphNode.NodeLocation = FVector(Index, 0, 0);
	}
	for (int32 Index = 0; Index < EdgeCount; ++Index)
	{
		Fixture.AddLink(FirstNodeIndex + Index, FirstNodeIndex + Index + 1, true);
	}

	PathFinder::Routing::FPathFinderBudgetedLeg Leg(Fixture.Network, Fixture.Preset, ChainIds[0], ChainIds.Last());
	int32 OutputCount = 0;
	auto CountOutput = [&OutputCount](const FGuid&, const FGuid&) { ++OutputCount; };
	TArray<double> SliceDurationsMicroseconds;
	SliceDurationsMicroseconds.Reserve(128);
	bool bDone = false;
	constexpr int32 MaximumSlices = 10000;
	for (int32 Slice = 0; Slice < MaximumSlices && !bDone; ++Slice)
	{
		const double SliceStart = FPlatformTime::Seconds();
		bDone = Leg.Step(SliceStart + 0.00175, CountOutput);
		SliceDurationsMicroseconds.Add((FPlatformTime::Seconds() - SliceStart) * 1000000.0);
	}

	double WorstSliceMicroseconds = 0.0;
	int32 SlicesOver2000Microseconds = 0;
	FString SliceDurations;
	for (const double Duration : SliceDurationsMicroseconds)
	{
		WorstSliceMicroseconds = FMath::Max(WorstSliceMicroseconds, Duration);
		SlicesOver2000Microseconds += Duration > 2000.0 ? 1 : 0;
		if (!SliceDurations.IsEmpty()) SliceDurations += TEXT(",");
		SliceDurations += FString::Printf(TEXT("%.1f"), Duration);
	}
	const FString BenchmarkInfo = FString::Printf(
		TEXT("PathFinderSliceBenchmark edges=%d slices=%d worst_us=%.1f over_2000us=%d output_edges=%d durations_us=[%s]"),
		EdgeCount, SliceDurationsMicroseconds.Num(), WorstSliceMicroseconds, SlicesOver2000Microseconds, OutputCount, *SliceDurations);
	AddInfo(BenchmarkInfo);
	UE_LOG(LogTemp, Display, TEXT("%s"), *BenchmarkInfo);

	TestTrue(TEXT("Search completes within the bounded slice count"), bDone);
	TestEqual(TEXT("Search emits every chain edge"), OutputCount, EdgeCount);
	TestTrue(TEXT("Search spans multiple slices"), SliceDurationsMicroseconds.Num() > 1);
	return true;
}

#endif
