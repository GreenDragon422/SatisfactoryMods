#pragma once

#include "CoreMinimal.h"

namespace PathFinder::PipeXRay
{
// Incremental depth-first traversal. A bridge separates its subtree from the
// remainder even when either side contains unrelated cycles or branches.
struct FEndpointCutGraph
{
	struct FVisit { int32 Parent = INDEX_NONE, Next = 0, Discovery = 0, Low = 0, Sources = 0, Sinks = 0; };
	TArray<FVisit> Visits;
	TArray<int32> Stack;
	int32 Clock = 0;

	void Reset() { Visits.Reset(); Stack.Reset(); Clock = 0; }
	void Begin(int32 Count, int32 Root)
	{
		Visits.SetNum(Count);
		Visits[Root].Discovery = Visits[Root].Low = ++Clock;
		Stack.Add(Root);
	}
	template<typename FNeighbors, typename FEndpoint>
	void Step(FNeighbors Neighbors, FEndpoint Endpoint)
	{
		const int32 Current = Stack.Last();
		FVisit& Visit = Visits[Current];
		const TArray<int32>& Adjacent = Neighbors(Current);
		if (Visit.Next < Adjacent.Num())
		{
			const int32 Other = Adjacent[Visit.Next++];
			FVisit& NextVisit = Visits[Other];
			if (!NextVisit.Discovery)
			{
				NextVisit.Parent = Current;
				NextVisit.Discovery = NextVisit.Low = ++Clock;
				Stack.Add(Other);
			}
			else if (Other != Visit.Parent) Visit.Low = FMath::Min(Visit.Low, NextVisit.Discovery);
			return;
		}
		const int32 Kind = Endpoint(Current);
		Visit.Sources += Kind == 1 ? 1 : 0;
		Visit.Sinks += Kind == 2 ? 1 : 0;
		Stack.Pop();
		if (Visit.Parent != INDEX_NONE)
		{
			FVisit& Parent = Visits[Visit.Parent];
			Parent.Low = FMath::Min(Parent.Low, Visit.Low);
			Parent.Sources += Visit.Sources;
			Parent.Sinks += Visit.Sinks;
		}
	}
	// Returns 1 when the child side contains only sources, -1 for only sinks.
	int32 Orientation(int32 Pump, int32 Child, int32 TotalSources, int32 TotalSinks) const
	{
		if (!Visits.IsValidIndex(Pump) || !Visits.IsValidIndex(Child)) return 0;
		const FVisit& Side = Visits[Child];
		if (Side.Parent != Pump || Side.Low <= Visits[Pump].Discovery) return 0;
		const int32 OtherSources = TotalSources - Side.Sources, OtherSinks = TotalSinks - Side.Sinks;
		if (Side.Sources > 0 && Side.Sinks == 0 && OtherSources == 0 && OtherSinks > 0) return 1;
		if (Side.Sinks > 0 && Side.Sources == 0 && OtherSinks == 0 && OtherSources > 0) return -1;
		return 0;
	}
};

// Walk outwards from each fixed-direction endpoint, stopping at every branch,
// buffer, unknown fitting, or incomplete connection. Each walk advances one
// node per step, and a linear segment is visited at most once from each end.
struct FLocalAnchorGraph
{
	TArray<TMap<int32, int32>> Evidence;
	int32 Cursor = 0, Current = INDEX_NONE, Previous = INDEX_NONE, Kind = 0;
	void Begin(int32 Count) { Evidence.SetNum(Count); }
	template<typename FNeighbors, typename FEndpoint, typename FPassThrough>
	bool Step(FNeighbors Neighbors, FEndpoint Endpoint, FPassThrough PassThrough)
	{
		if (Current == INDEX_NONE)
		{
			if (Cursor >= Evidence.Num()) return true;
			const int32 Start = Cursor++;
			const TArray<int32>& Adjacent = Neighbors(Start);
			Kind = Endpoint(Start);
			if (Kind && Adjacent.Num() == 1) { Previous = Start; Current = Adjacent[0]; }
			return false;
		}
		const int32 Node = Current;
		const TArray<int32>& Adjacent = Neighbors(Node);
		Current = INDEX_NONE;
		if (Adjacent.Num() != 2 || !PassThrough(Node)) return false;
		const int32 Side = Adjacent.IndexOfByKey(Previous);
		if (Side == INDEX_NONE) return false;
		Evidence[Node].Add(Previous, Kind);
		Previous = Node;
		Current = Adjacent[1 - Side];
		return false;
	}
	// 1 means flow from side zero to side one; conflicting evidence is unknown.
	int32 Orientation(int32 Node, int32 Side0, int32 Side1) const
	{
		if (!Evidence.IsValidIndex(Node)) return 0;
		const int32* A = Evidence[Node].Find(Side0);
		const int32* B = Evidence[Node].Find(Side1);
		const int32 First = !A ? 0 : *A == 1 ? 1 : -1;
		const int32 Second = !B ? 0 : *B == 1 ? -1 : 1;
		return First && Second && First != Second ? 0 : First ? First : Second;
	}
	bool Conflicting(int32 Node, int32 Side0, int32 Side1) const
	{
		if (!Evidence.IsValidIndex(Node)) return false;
		const int32* A = Evidence[Node].Find(Side0);
		const int32* B = Evidence[Node].Find(Side1);
		return A && B && *A == *B;
	}
};

inline bool IsWrongDirection(int32 Direction, bool bPortZeroInlet)
{
	return Direction != 0 && ((Direction == 1) != bPortZeroInlet);
}

struct FFillDrop
{
	double Since = 0.0;
	int8 FullSide = 0;
	bool Observe(double Epoch, float A, float B)
	{
		const int8 Side = A >= .7f && B >= 0.f && B <= .3f ? 1 : B >= .7f && A >= 0.f && A <= .3f ? -1 : 0;
		if (Side == 0) { FullSide = 0; Since = 0.0; return false; }
		if (Side != FullSide || Epoch < Since) { FullSide = Side; Since = Epoch; return false; }
		return Epoch - Since >= 5.0;
	}
};

// Positive native pipe flow runs from connection 0 to connection 1 (CL523335).
inline float FlowAwayFromJunction(float SignedFlow, int32 JunctionEnd)
{
	return JunctionEnd == 0 ? SignedFlow : -SignedFlow;
}

struct FBranchLeg { float Away; FVector Direction; };
inline bool HasBranchDraw(const TArray<FBranchLeg>& Legs)
{
	constexpr float MinFlow = .001f;
	float Inflow = 0.f, Outflow = 0.f;
	for (const FBranchLeg& Leg : Legs) { if (Leg.Away > MinFlow) Outflow += Leg.Away; else if (Leg.Away < -MinFlow) Inflow -= Leg.Away; }
	if (Inflow <= MinFlow || Outflow <= MinFlow || Outflow < Inflow * .5f) return false;
	int32 MaterialOutgoing = 0;
	for (const FBranchLeg& Leg : Legs) if (Leg.Away > MinFlow && Leg.Away >= Outflow * .1f) ++MaterialOutgoing;
	if (MaterialOutgoing >= 2) return true;
	// One outlet can still divert flow if the incoming leg has one unambiguous
	// straight continuation and the outlet is a different, material side leg.
	for (int32 I = 0; I < Legs.Num(); ++I)
	{
		if (Legs[I].Away >= -MinFlow || Legs[I].Direction.IsNearlyZero()) continue;
		int32 Straight = INDEX_NONE; float Best = -.9f; float Second = 1.f;
		for (int32 J = 0; J < Legs.Num(); ++J)
		{
			if (I == J || Legs[J].Direction.IsNearlyZero()) continue;
			const float Dot = FVector::DotProduct(Legs[I].Direction, Legs[J].Direction);
			if (Dot < Best) { Second = Best; Best = Dot; Straight = J; }
			else if (Dot < Second) Second = Dot;
		}
		if (Straight == INDEX_NONE || Second - Best < .05f) continue;
		for (int32 J = 0; J < Legs.Num(); ++J)
			if (J != I && J != Straight && Legs[J].Away > MinFlow && Legs[J].Away >= Inflow * .1f) return true;
	}
	return false;
}
}
