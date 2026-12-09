#include "PathFinderBudgetedLeg.h"

#include "HAL/PlatformTime.h"
#include "WheeledVehicles/FGVehiclePathfinding.h"
#include "WheeledVehicles/FGVehiclePathPreset.h"
#include "WheeledVehicles/FGVehicleSubsystem.h"

namespace PathFinder::Routing
{
namespace
{
// Taking a pointer to the base member avoids casting the UObject to a derived type.
struct FNetworkAccess : UFGVehiclePathNetwork
{
	static auto GraphMember() { return &FNetworkAccess::mNavigationGraph; }
	static auto TypeLookupMember() { return &FNetworkAccess::mVehicleTypeIndexLookup; }
	static auto NodeLookupMember() { return &FNetworkAccess::mPathNodeIndexLookup; }
	static auto SegmentLookupMember() { return &FNetworkAccess::mPathSegmentIndexLookup; }
	static auto TraversabilityVehicleOrderMember() { return &FNetworkAccess::mPathTraversabilityVehicleOrder; }
};

struct FGraphAdapter
{
	using FNodeRef = int32;
	const FVehiclePathNavigationGraph& Graph;
	static bool IsValidRef(int32 Ref) { return Ref != INDEX_NONE; }
};
using FSearch = FGraphAStar<FGraphAdapter>;
}

struct FPathFinderBudgetedLeg::FState
{
	enum class EPhase { Search, LocateOpenNode, Reconstruct, EmitPath, SelectNode, RelaxSegments, Done };
	TWeakObjectPtr<UFGVehiclePathNetwork> Network;
	TWeakObjectPtr<UFGVehiclePathPreset> Preset;
	TSharedPtr<FVehiclePathNavigationGraph> Graph;
	TUniquePtr<FGraphAdapter> Adapter;
	TUniquePtr<FSearch> Search;
	int32 Start = INDEX_NONE, Goal = INDEX_NONE, TypeIndex = INDEX_NONE, FallbackTypeIndex = INDEX_NONE;
	int32 Current = INDEX_NONE, NeighbourCursor = 0, Best = INDEX_NONE;
	int32 OpenNodePoolIndex = INDEX_NONE, OpenNodeCursor = 0;
	FVector::FReal BestCost = TNumericLimits<FVector::FReal>::Max();
	TArray<TPair<FGuid, FGuid>> PathEdges;
	int32 PathCursor = 0;
	TMap<int32, float> Distances;
	TSet<int32> Visited;
	int32 ScanCursor = 0, Selected = INDEX_NONE, SegmentCursor = 0;
	float SelectedDistance = TNumericLimits<float>::Max();
	EPhase Phase = EPhase::Done;

	void BeginFallback()
	{
		if (!Network.IsValid() || !Preset.IsValid() || !Network->GetPathNodes().IsValidIndex(Start))
		{
			Phase = EPhase::Done;
			return;
		}
		Distances.Add(Start, 0.0f);
		Phase = EPhase::SelectNode;
	}

	FVector::FReal Heuristic(int32 A, int32 B) const
	{
		return FVector::Dist(Graph->NodeData[A].NodeLocation, Graph->NodeData[B].NodeLocation);
	}
};

FPathFinderBudgetedLeg::FPathFinderBudgetedLeg(UFGVehiclePathNetwork* Network, const UFGVehiclePathPreset* Preset, const FGuid& From, const FGuid& To)
	: State(MakeUnique<FState>())
{
	FState& S = *State;
	S.Network = Network;
	S.Preset = const_cast<UFGVehiclePathPreset*>(Preset);
	if (!IsValid(Network) || !IsValid(Preset) || !From.IsValid() || !To.IsValid()) return;
	const auto& NodeLookup = Network->*FNetworkAccess::NodeLookupMember();
	const int32* StartIndex = NodeLookup.Find(From);
	const int32* GoalIndex = NodeLookup.Find(To);
	if (!StartIndex) return;
	S.Start = *StartIndex;
	S.Goal = GoalIndex ? *GoalIndex : INDEX_NONE;
	S.Graph = Network->*FNetworkAccess::GraphMember();
	const auto& TypeLookup = Network->*FNetworkAccess::TypeLookupMember();
	const int32* Type = TypeLookup.Find(const_cast<UFGVehiclePathPreset*>(Preset));
	if (Type) S.TypeIndex = *Type;
	const auto& TraversabilityVehicleOrder = Network->*FNetworkAccess::TraversabilityVehicleOrderMember();
	S.FallbackTypeIndex = TraversabilityVehicleOrder.IndexOfByKey(const_cast<UFGVehiclePathPreset*>(Preset));
	if (!S.Graph.IsValid() || !S.Graph->NodeData.IsValidIndex(S.Start) || !S.Graph->NodeData.IsValidIndex(S.Goal) || S.TypeIndex < 0 || S.TypeIndex >= 64)
	{
		S.BeginFallback();
		return;
	}
	if (S.Start == S.Goal) return;
	S.Adapter = MakeUnique<FGraphAdapter>(FGraphAdapter{*S.Graph});
	S.Search = MakeUnique<FSearch>(*S.Adapter);
	FSearch::FSearchNode& Initial = S.Search->NodePool.Add(FSearch::FSearchNode(S.Start));
	Initial.TraversalCost = 0;
	Initial.TotalCost = S.Heuristic(S.Start, S.Goal);
	S.Search->OpenList.Push(Initial);
	S.Best = Initial.SearchNodeIndex;
	S.BestCost = Initial.TotalCost;
	S.Phase = FState::EPhase::Search;
}

FPathFinderBudgetedLeg::~FPathFinderBudgetedLeg() = default;

bool FPathFinderBudgetedLeg::Step(double DeadlineSeconds, TFunctionRef<void(const FGuid&, const FGuid&)> Emit)
{
	FState& S = *State;
	while (S.Phase != FState::EPhase::Done && FPlatformTime::Seconds() < DeadlineSeconds)
	{
		switch (S.Phase)
		{
		case FState::EPhase::Search:
		{
			auto& Search = *S.Search;
			if (S.Current == INDEX_NONE)
			{
				if (Search.OpenList.Num() == 0)
				{
					if (S.BestCost == 0.0)
					{
						// FindPath treats a zero best heuristic as success even if the
						// goal was not popped; CompletePathEndpoints then appends it.
						const int32 Last = Search.NodePool[S.Best].NodeRef;
						if (Last != S.Goal && S.Network.IsValid())
						{
							const auto& SegmentLookup = S.Network.Get()->*FNetworkAccess::SegmentLookupMember();
							if (SegmentLookup.Contains(TPair<int32, int32>(Last, S.Goal)))
								S.PathEdges.Emplace(S.Graph->NodeData[Last].NodeGuid, S.Graph->NodeData[S.Goal].NodeGuid);
						}
						S.Phase = FState::EPhase::Reconstruct;
					}
					else S.BeginFallback();
					break;
				}
				S.Current = Search.OpenList.PopIndex();
				Search.NodePool[S.Current].MarkClosed();
				if (Search.NodePool[S.Current].NodeRef == S.Goal)
				{
					S.Best = S.Current;
					S.Phase = FState::EPhase::Reconstruct;
					break;
				}
				S.NeighbourCursor = 0;
			}
			const int32 From = Search.NodePool[S.Current].NodeRef;
			const auto& Neighbours = S.Graph->NodeData[From].LeavingConnections;
			if (!Neighbours.IsValidIndex(S.NeighbourCursor)) { S.Current = INDEX_NONE; break; }
			const int32 To = Neighbours[S.NeighbourCursor++];
			if (!S.Graph->NodeData.IsValidIndex(To) || To == From || To == Search.NodePool[S.Current].ParentRef) break;
			const auto* Link = S.Graph->NodeLinks.Find(TPair<int32, int32>(From, To));
			if (!Link || !(Link->VehicleTypeTraversalMask & (uint64(1) << S.TypeIndex))) break;
			FSearch::FSearchNode& Next = Search.NodePool.FindOrAdd(To);
			const FVector::FReal Traversal = Search.NodePool[S.Current].TraversalCost + Link->TraversalCost;
			const FVector::FReal Estimate = To == S.Goal ? 0.0 : S.Heuristic(To, S.Goal);
			const FVector::FReal Total = Traversal + Estimate;
			if (Total >= Next.TotalCost) break;
			Next.TraversalCost = Traversal;
			Next.TotalCost = Total;
			Next.ParentRef = From;
			Next.ParentNodeIndex = S.Current;
			Next.MarkNotClosed();
			if (!Next.IsOpened()) Search.OpenList.Push(Next);
			else
			{
				S.OpenNodePoolIndex = Next.SearchNodeIndex;
				S.OpenNodeCursor = 0;
				S.Phase = FState::EPhase::LocateOpenNode;
			}
			if (Estimate < S.BestCost) { S.BestCost = Estimate; S.Best = Next.SearchNodeIndex; }
			break;
		}
		case FState::EPhase::LocateOpenNode:
		{
			auto& Search = *S.Search;
			if (Search.OpenList.IsValidIndex(S.OpenNodeCursor))
			{
				const int32 HeapIndex = S.OpenNodeCursor++;
				if (Search.OpenList[HeapIndex] == S.OpenNodePoolIndex)
				{
					AlgoImpl::HeapSiftUp(Search.OpenList.GetData(), 0, HeapIndex, FIdentityFunctor(), Search.NodeSorter);
					S.Phase = FState::EPhase::Search;
				}
			}
			else S.Phase = FState::EPhase::Search;
			break;
		}
		case FState::EPhase::Reconstruct:
		{
			const auto& Node = S.Search->NodePool[S.Best];
			if (Node.NodeRef == S.Start) { S.PathCursor = S.PathEdges.Num(); S.Phase = FState::EPhase::EmitPath; break; }
			if (!S.Search->NodePool.IsValidIndex(Node.ParentNodeIndex) || S.PathEdges.Num() + 1 >= FGraphAStarDefaultPolicy::FatalPathLength)
			{ S.PathEdges.Reset(); S.BeginFallback(); break; }
			const auto& Parent = S.Search->NodePool[Node.ParentNodeIndex];
			S.PathEdges.Emplace(S.Graph->NodeData[Parent.NodeRef].NodeGuid, S.Graph->NodeData[Node.NodeRef].NodeGuid);
			S.Best = Node.ParentNodeIndex;
			break;
		}
		case FState::EPhase::EmitPath:
			if (S.PathCursor == 0) S.Phase = FState::EPhase::Done;
			else { const auto& Edge = S.PathEdges[--S.PathCursor]; Emit(Edge.Key, Edge.Value); }
			break;
		case FState::EPhase::SelectNode:
		{
			if (!S.Network.IsValid() || !S.Preset.IsValid()) { S.Phase = FState::EPhase::Done; break; }
			const int32 Count = S.Network->GetPathNodes().Num();
			if (S.ScanCursor < Count)
			{
				const int32 Index = S.ScanCursor++;
				const float* Distance = S.Distances.Find(Index);
				if (Distance && !S.Visited.Contains(Index) && *Distance < S.SelectedDistance)
				{ S.Selected = Index; S.SelectedDistance = *Distance; }
				break;
			}
			if (S.Selected == INDEX_NONE) { S.Phase = FState::EPhase::Done; break; }
			S.Visited.Add(S.Selected);
			S.SegmentCursor = 0;
			S.Phase = FState::EPhase::RelaxSegments;
			break;
		}
		case FState::EPhase::RelaxSegments:
		{
			UFGVehiclePathNetwork* Network = S.Network.Get();
			UFGVehiclePathPreset* Preset = S.Preset.Get();
			if (!Network || !Preset) { S.Phase = FState::EPhase::Done; break; }
			const auto& Segments = Network->GetPathSegments();
			const auto& Nodes = Network->GetPathNodes();
			if (!Segments.IsValidIndex(S.SegmentCursor))
			{
				S.ScanCursor = 0; S.Selected = INDEX_NONE; S.SelectedDistance = TNumericLimits<float>::Max();
				S.Phase = FState::EPhase::SelectNode; break;
			}
			const auto& Segment = Segments[S.SegmentCursor++];
			if (Segment.FromNodeIndex != S.Selected || !Nodes.IsValidIndex(Segment.ToNodeIndex) || S.FallbackTypeIndex < 0 || S.FallbackTypeIndex >= 64 || !(Segment.VehicleTraversabilityMask & (uint64(1) << S.FallbackTypeIndex))) break;
			const float Candidate = S.SelectedDistance + FMath::Max(Segment.SegmentLength, 0.0f);
			float* Existing = S.Distances.Find(Segment.ToNodeIndex);
			if (Candidate >= (Existing ? *Existing : TNumericLimits<float>::Max())) break;
			S.Distances.Add(Segment.ToNodeIndex, Candidate);
			Emit(Nodes[Segment.FromNodeIndex].PathNodeGuid, Nodes[Segment.ToNodeIndex].PathNodeGuid);
			break;
		}
		case FState::EPhase::Done: break;
		}
	}
	return S.Phase == FState::EPhase::Done;
}
}
