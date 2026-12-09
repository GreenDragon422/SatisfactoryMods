#include "PathFinderPipeXRayComponent.h"
#include "PathFinderControlTool.h"
#include "PathFinderPipeXRayData.h"
#include "PathFinderPipeXRayOverlay.h"
#include "Engine/World.h"
#include "Buildables/FGBuildableFactory.h"
#include "Buildables/FGBuildablePipeline.h"
#include "Buildables/FGBuildablePipelineAttachment.h"
#include "Buildables/FGBuildablePipelinePump.h"
#include "Buildables/FGBuildablePipeReservoir.h"
#include "Components/SplineComponent.h"
#include "FGFluidIntegrantInterface.h"
#include "FGPipeConnectionComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Resources/FGItemDescriptor.h"
#include "PipeXRayGraph.h"

namespace PathFinder::PipeXRay
{
// Native simulation: positive FlowThrough runs from connection 0 to connection 1.
constexpr int32 PositiveFlowFromPortZero = 1;

bool IsTransit(const AActor* Actor)
{
	return Actor && (Actor->IsA<AFGBuildablePipeline>() || Actor->IsA<AFGBuildablePipelineAttachment>() || Actor->IsA<AFGBuildablePipeReservoir>());
}

struct FPortSnapshot
{
	TWeakObjectPtr<UFGPipeConnectionComponent> Port;
	TWeakObjectPtr<UFGPipeConnectionComponentBase> Peer;
	bool bConnected = false;
	FFillDrop Imbalance;
	int32 OtherNode = INDEX_NONE;
	EPipeConnectionType Type = EPipeConnectionType::PCT_ANY;
};

struct FGraphNode
{
	TWeakObjectPtr<AActor> Actor;
	TWeakObjectPtr<UFGPipeConnectionComponentBase> EndpointPort;
	EPipeConnectionType EndpointType = EPipeConnectionType::PCT_ANY;
	bool bEndpoint = false;
	TArray<FPortSnapshot> Ports;
	TArray<int32> Neighbors;
	FHistory History;
	bool bWrongDirection = false;
	FFillDrop PumpImbalance;
	int32 Visual = INDEX_NONE;
};
}

using PathFinder::PipeXRay::EState;
using PathFinder::PipeXRay::Flag;
using PathFinder::PipeXRay::FNodeVisual;
using PathFinder::PipeXRay::FOverlay;
using PathFinder::PipeXRay::FGraphNode;
using PathFinder::PipeXRay::FPortSnapshot;
using PathFinder::PipeXRay::FBranchLeg;
using PathFinder::PipeXRay::IsTransit;
using PathFinder::PipeXRay::PositiveFlowFromPortZero;

struct FPathFinderPipeXRayRuntime
{
	struct FClickIntent
	{
		TWeakObjectPtr<AFGBuildablePipeline> Pipe;
		TWeakObjectPtr<APlayerController> Controller;
		bool bSky = false;
	};
	TWeakObjectPtr<AFGBuildablePipeline> Selected;
	TWeakObjectPtr<APlayerController> Controller;
	TArray<FClickIntent> Clicks;
	TArray<FNodeVisual> Visuals;
	FOverlay Overlay;
	TArray<FGraphNode> Nodes;
	TArray<TWeakObjectPtr<AActor>> Pending;
	TSet<TWeakObjectPtr<AActor>> Seen;
	TMap<TWeakObjectPtr<AActor>, int32> TransitIndex;
	TMap<TWeakObjectPtr<UFGPipeConnectionComponentBase>, int32> EndpointIndex;
	int32 NextPending = 0;
	int32 NextLink = 0;
	int32 NextCheck = 0;
	int32 NextSample = 0;
	int32 NextClassify = 0;
	int32 RouteCursor = 0;
	PathFinder::PipeXRay::FEndpointCutGraph RouteGraph;
	PathFinder::PipeXRay::FLocalAnchorGraph AnchorGraph;
	int32 Source = INDEX_NONE;
	int32 SourceCount = 0;
	int32 SinkCount = 0;
	bool bRouteReady = false;
	bool bRouteStarted = false;
	bool bAnchorsStarted = false;
	bool bAnchorsReady = false;
	bool bClassifying = false;
	double NextSampleAt = 0;
	double SampleEpoch = 0;
	bool bSampling = false;
	bool bDetailed = false;

	void ResetGraph()
	{
		Nodes.Reset(); Visuals.Reset(); Pending.Reset(); Seen.Reset(); TransitIndex.Reset(); EndpointIndex.Reset();
		RouteGraph.Reset();
		AnchorGraph = {};
		NextPending = NextLink = NextCheck = NextSample = NextClassify = RouteCursor = 0;
		Source = INDEX_NONE; SourceCount = SinkCount = 0; bRouteReady = bRouteStarted = bClassifying = false;
		bAnchorsStarted = bAnchorsReady = false;
		bSampling = false;
		if (Selected.IsValid()) { Pending.Add(Selected.Get()); Seen.Add(Selected.Get()); }
	}

	void RouteStep()
	{
		if (bRouteReady) return;
		if (!bAnchorsStarted) { AnchorGraph.Begin(Nodes.Num()); bAnchorsStarted = true; }
		if (!bAnchorsReady)
		{
			bAnchorsReady = AnchorGraph.Step(
				[this](int32 I) -> const TArray<int32>& { return Nodes[I].Neighbors; },
				[this](int32 I) {
					const FGraphNode& Node = Nodes[I];
					if (!Node.bEndpoint) return 0;
					return Node.EndpointType == EPipeConnectionType::PCT_PRODUCER ? 1 : Node.EndpointType == EPipeConnectionType::PCT_CONSUMER ? 2 : 0;
				},
				[this](int32 I) {
					const FGraphNode& Node = Nodes[I];
					const AActor* Actor = Node.Actor.Get();
					return Actor && (Actor->IsA<AFGBuildablePipeline>() || Actor->IsA<AFGBuildablePipelinePump>()) && Node.Ports.Num() == 2 &&
						Node.Ports[0].bConnected && Node.Ports[1].bConnected && Node.Ports[0].OtherNode != INDEX_NONE && Node.Ports[1].OtherNode != INDEX_NONE && Node.Ports[0].OtherNode != Node.Ports[1].OtherNode;
				});
			return;
		}
		if (!bRouteStarted)
		{
			if (SourceCount && SinkCount) RouteGraph.Begin(Nodes.Num(), Source);
			bRouteStarted = true;
		}
		if (!RouteGraph.Stack.IsEmpty())
		{
			RouteGraph.Step([this](int32 I) -> const TArray<int32>& { return Nodes[I].Neighbors; },
				[this](int32 I) { const FGraphNode& Node = Nodes[I];
					return !Node.bEndpoint ? 0 : Node.EndpointType == EPipeConnectionType::PCT_PRODUCER ? 1 : Node.EndpointType == EPipeConnectionType::PCT_CONSUMER ? 2 : 0; });
			return;
		}
		if (RouteCursor >= Nodes.Num()) { bRouteReady = true; return; }
		const int32 PumpIndex = RouteCursor++;
		FGraphNode& Node = Nodes[PumpIndex];
		const AFGBuildablePipelinePump* RoutePump = Cast<AFGBuildablePipelinePump>(Node.Actor.Get());
		if (RoutePump && Node.Ports.Num() == 2 && Node.Ports[0].OtherNode != INDEX_NONE && Node.Ports[1].OtherNode != INDEX_NONE &&
			Node.Ports[0].OtherNode != Node.Ports[1].OtherNode)
		{
			const auto Type0 = Node.Ports[0].Type;
			const auto Type1 = Node.Ports[1].Type;
			if (!((Type0 == EPipeConnectionType::PCT_CONSUMER && Type1 == EPipeConnectionType::PCT_PRODUCER) ||
				(Type0 == EPipeConnectionType::PCT_PRODUCER && Type1 == EPipeConnectionType::PCT_CONSUMER))) return;
			const int32 Side0 = Node.Ports[0].OtherNode, Side1 = Node.Ports[1].OtherNode;
			if (AnchorGraph.Conflicting(PumpIndex, Side0, Side1)) return;
			int32 Direction = AnchorGraph.Orientation(PumpIndex, Side0, Side1);
			for (int32 I = 0; !Direction && RouteGraph.Visits.IsValidIndex(PumpIndex) && I < 2; ++I)
			{
				const FPortSnapshot& Child = Node.Ports[I];
				const FPortSnapshot& Parent = Node.Ports[1 - I];
				if (Parent.OtherNode != RouteGraph.Visits[PumpIndex].Parent) continue;
				const int32 CutDirection = RouteGraph.Orientation(PumpIndex, Child.OtherNode, SourceCount, SinkCount);
				Direction = I == 0 ? CutDirection : -CutDirection;
			}
			Node.bWrongDirection = PathFinder::PipeXRay::IsWrongDirection(Direction, Type0 == EPipeConnectionType::PCT_CONSUMER);
		}
	}

	void Classify(FGraphNode& Node, double Now)
	{
		if (Node.bEndpoint || !Visuals.IsValidIndex(Node.Visual)) return;
		FNodeVisual& Visual = Visuals[Node.Visual];
		if (Node.bWrongDirection) Visual.States |= Flag(EState::WrongDirection);
		for (FPortSnapshot& Port : Node.Ports)
		{
			if (!Nodes.IsValidIndex(Port.OtherNode) || !Visuals.IsValidIndex(Nodes[Port.OtherNode].Visual)) { Port.Imbalance = {}; continue; }
			const FNodeVisual& Other = Visuals[Nodes[Port.OtherNode].Visual];
			if (Port.Imbalance.Observe(Now, Visual.FillFraction, Other.FillFraction)) Visual.States |= Flag(EState::PersistentFillDrop);
		}
		if (Node.Actor.IsValid() && Node.Actor->IsA<AFGBuildablePipelinePump>() && Node.Ports.Num() == 2 &&
			Nodes.IsValidIndex(Node.Ports[0].OtherNode) && Nodes.IsValidIndex(Node.Ports[1].OtherNode))
		{
			const FGraphNode& A = Nodes[Node.Ports[0].OtherNode];
			const FGraphNode& B = Nodes[Node.Ports[1].OtherNode];
			const float FillA = Visuals.IsValidIndex(A.Visual) ? Visuals[A.Visual].FillFraction : -1.f;
			const float FillB = Visuals.IsValidIndex(B.Visual) ? Visuals[B.Visual].FillFraction : -1.f;
			if (Node.PumpImbalance.Observe(Now, FillA, FillB)) Visual.States |= Flag(EState::PersistentFillDrop);
		}
		if (!Node.Actor.IsValid() || !Node.Actor->IsA<AFGBuildablePipelineAttachment>() || Node.Ports.Num() < 3) return;
		TArray<FBranchLeg> Legs;
		for (const FPortSnapshot& Port : Node.Ports)
		{
			if (!Nodes.IsValidIndex(Port.OtherNode)) continue;
			const FGraphNode& Leg = Nodes[Port.OtherNode];
			if (!Leg.Actor.IsValid() || !Leg.Actor->IsA<AFGBuildablePipeline>() || Leg.Ports.Num() != 2 || !Visuals.IsValidIndex(Leg.Visual)) continue;
			const AFGBuildablePipeline* LegPipe = Cast<AFGBuildablePipeline>(Leg.Actor.Get());
			const int32 End = LegPipe->GetConnection0() == Port.Peer.Get() ? 0 : LegPipe->GetConnection1() == Port.Peer.Get() ? 1 : INDEX_NONE;
			if (End == INDEX_NONE) continue;
			const FNodeVisual& LegVisual = Visuals[Leg.Visual];
			FVector Direction = FVector::ZeroVector;
			if (LegVisual.Points.Num() >= 2)
			{
				const FVector PortLocation = Port.Peer->GetComponentLocation();
				const bool bStartNear = FVector::DistSquared(PortLocation, LegVisual.Points[0]) < FVector::DistSquared(PortLocation, LegVisual.Points.Last());
				const int32 Last = LegVisual.Points.Num() - 1;
				Direction = (bStartNear ? LegVisual.Points[1] - LegVisual.Points[0] : LegVisual.Points[Last - 1] - LegVisual.Points[Last]).GetSafeNormal();
			}
			Legs.Add({PathFinder::PipeXRay::FlowAwayFromJunction(LegVisual.SignedFlow, End), Direction});
		}
		if (PathFinder::PipeXRay::HasBranchDraw(Legs)) Visual.States |= Flag(EState::BranchDraw);
	}

	void DiscoverOne()
	{
		AActor* Actor = Pending[NextPending++].Get();
		if (!IsValid(Actor)) return;
		IFGFluidIntegrantInterface* Integrant = Cast<IFGFluidIntegrantInterface>(Actor);
		if (!Integrant) return;
		FGraphNode Node;
		Node.Actor = Actor;
		Node.Visual = Visuals.AddDefaulted();
		FNodeVisual& Visual = Visuals[Node.Visual];
		Visual.Anchor = Actor->GetActorLocation();
		Visual.Bounds += Visual.Anchor;
		if (AFGBuildablePipeline* Pipe = Cast<AFGBuildablePipeline>(Actor))
		{
			Visual.bIsPipe = true;
			if (USplineComponent* Spline = Pipe->GetSplineComponent())
			{
				const float Length = Spline->GetSplineLength();
				const int32 Segments = FMath::Clamp(FMath::CeilToInt(Length / 200.f), 1, 128);
				for (int32 I = 0; I <= Segments; ++I)
				{
					const FVector Point = Spline->GetLocationAtDistanceAlongSpline(Length * I / Segments, ESplineCoordinateSpace::World);
					Visual.Points.Add(Point);
					Visual.Bounds += Point;
				}
				Visual.Anchor = Spline->GetLocationAtDistanceAlongSpline(Length * .5f, ESplineCoordinateSpace::World);
			}
		}
		for (UFGPipeConnectionComponent* Port : Integrant->GetPipeConnections())
		{
			if (!IsValid(Port)) continue;
			const bool bConnected = Port->IsConnected();
			UFGPipeConnectionComponentBase* Peer = bConnected ? Port->GetConnection() : nullptr;
			Node.Ports.Add({Port, Peer, bConnected, {}, INDEX_NONE, Port->GetPipeConnectionType()});
			if (!bConnected) { Visuals[Node.Visual].States |= Flag(EState::OpenEnd); continue; }
			if (!IsValid(Peer) || !IsValid(Peer->GetOwner())) continue;
			AActor* Other = Peer->GetOwner();
			if (IsTransit(Other))
			{
				if (!Seen.Contains(Other)) { Seen.Add(Other); Pending.Add(Other); }
			}
			else
			{
				FGraphNode Endpoint;
				Endpoint.Actor = Other;
				Endpoint.EndpointPort = Peer;
				Endpoint.EndpointType = Peer->GetPipeConnectionType();
				Endpoint.bEndpoint = true;
				Endpoint.Visual = Visuals.AddDefaulted();
				Visuals[Endpoint.Visual].Anchor = Peer->GetComponentLocation();
				Visuals[Endpoint.Visual].Bounds += Visuals[Endpoint.Visual].Anchor;
				EndpointIndex.Add(Peer, Nodes.Add(MoveTemp(Endpoint)));
			}
		}
		TransitIndex.Add(Actor, Nodes.Add(MoveTemp(Node)));
	}

	void LinkOne()
	{
		const int32 Index = NextLink++;
		FGraphNode& Node = Nodes[Index];
		if (Node.bEndpoint)
		{
			if (Node.EndpointType == EPipeConnectionType::PCT_PRODUCER) { Source = Index; ++SourceCount; }
			if (Node.EndpointType == EPipeConnectionType::PCT_CONSUMER) ++SinkCount;
			return;
		}
		for (FPortSnapshot& Port : Node.Ports)
		{
			UFGPipeConnectionComponentBase* Peer = Port.Peer.Get();
			if (!Peer) continue;
			const int32* Other = IsTransit(Peer->GetOwner()) ? TransitIndex.Find(Peer->GetOwner()) : EndpointIndex.Find(Peer);
			if (!Other || *Other == Index) continue;
			Port.OtherNode = *Other;
			Node.Neighbors.AddUnique(*Other);
			Nodes[*Other].Neighbors.AddUnique(Index);
		}
	}

	bool IsChanged(const FGraphNode& Node) const
	{
		if (!Node.Actor.IsValid()) return true;
		if (Node.bEndpoint)
		{
			const UFGPipeConnectionComponentBase* Port = Node.EndpointPort.Get();
			return !Port || Port->GetPipeConnectionType() != Node.EndpointType;
		}
		IFGFluidIntegrantInterface* Integrant = Cast<IFGFluidIntegrantInterface>(Node.Actor.Get());
		if (!Integrant) return true;
		const TArray<UFGPipeConnectionComponent*> Ports = Integrant->GetPipeConnections();
		if (Ports.Num() != Node.Ports.Num()) return true;
		for (int32 I = 0; I < Ports.Num(); ++I)
		{
			UFGPipeConnectionComponent* Port = Ports[I];
			if (!IsValid(Port) || Node.Ports[I].Port.Get() != Port || Port->GetPipeConnectionType() != Node.Ports[I].Type) return true;
			const bool bConnected = Port->IsConnected();
			if (bConnected != Node.Ports[I].bConnected || (bConnected && Port->GetConnection() != Node.Ports[I].Peer.Get())) return true;
		}
		return false;
	}

	void Sample(FGraphNode& Node, double Now)
	{
		AActor* Actor = Node.Actor.Get();
		if (!Actor || !Visuals.IsValidIndex(Node.Visual)) return;
		FNodeVisual& Visual = Visuals[Node.Visual];
		if (UFGPipeConnectionComponentBase* Endpoint = Node.EndpointPort.Get())
		{
			Visual.DisplayFlowDirection = 0.f;
			Visual.States = 0;
			if (Endpoint->GetPipeConnectionType() == EPipeConnectionType::PCT_CONSUMER)
				if (const AFGBuildableFactory* Factory = Cast<AFGBuildableFactory>(Actor))
					if (Factory->IsProductionPaused() || !Factory->IsProducing()) Visual.States |= Flag(EState::ConsumerIdle);
			if (!Visual.bHasDetailUpdate || Now >= Visual.NextDetailUpdateAt)
			{
				Visual.Detail = TEXT("Connection");
				Visual.bHasDetailUpdate = true;
				Visual.NextDetailUpdateAt = Now + 1.0;
			}
			return;
		}
		IFGFluidIntegrantInterface* Integrant = Cast<IFGFluidIntegrantInterface>(Actor);
		FFluidBox* Box = Integrant ? Integrant->GetFluidBox() : nullptr;
		if (!Box) { Visual.FillFraction = -1.f; Visual.FlowFraction = -1.f; Visual.SignedFlow = 0.f; Visual.SplineFlowDirection = 0.f; Visual.DisplayFlowDirection = 0.f; Visual.States = 0; Visual.Detail.Reset(); Visual.bHasDetailUpdate = false; return; }
		const AFGBuildablePipeline* Pipe = Cast<AFGBuildablePipeline>(Actor);
		const float Rate = Box->FlowThrough;
		const AFGBuildablePipelinePump* Pump = Cast<AFGBuildablePipelinePump>(Actor);
		const float Limit = Pipe ? Pipe->GetFlowLimit() : Pump ? Pump->GetFlowLimit() : Box->FlowLimit;
		Visual.SignedFlow = Rate;
		Visual.FlowFraction = Pipe ? PathFinder::PipeXRay::FlowFraction(Rate, Limit) : -1.0f;
		Visual.SplineFlowDirection = 0.f;
		if (Pipe && IsValid(Pipe->GetConnection0()) && Visual.Points.Num() >= 2)
		{
			const FVector PortLocation = Pipe->GetConnection0()->GetComponentLocation();
			const float StartDistance = FVector::DistSquared(PortLocation, Visual.Points[0]);
			const float EndDistance = FVector::DistSquared(PortLocation, Visual.Points.Last());
			if (!FMath::IsNearlyEqual(StartDistance, EndDistance)) Visual.SplineFlowDirection = PositiveFlowFromPortZero * (StartDistance < EndDistance ? 1.f : -1.f);
		}
		Visual.FillFraction = Box->MaxContent > KINDA_SMALL_NUMBER ? Box->Content / Box->MaxContent : -1.f;
		Visual.States = Node.History.Observe(Now, Rate, Limit, Box->Content, Box->MaxContent);
		for (const FPortSnapshot& Port : Node.Ports) if (!Port.bConnected) Visual.States |= Flag(EState::OpenEnd);
		const bool bUpdateDetail = !Visual.bHasDetailUpdate || Now >= Visual.NextDetailUpdateAt;
		if (bUpdateDetail)
		{
			Visual.DisplayFlowDirection = Rate * Visual.SplineFlowDirection;
			const TCHAR* Kind = Pipe ? TEXT("Pipe") : Pump ? TEXT("Pump / valve") : Actor->IsA<AFGBuildablePipeReservoir>() ? TEXT("Reservoir") : TEXT("Fitting");
			const FString Fill = Visual.FillFraction >= 0.f ? FString::Printf(TEXT("%.0f%%"), Visual.FillFraction * 100.f) : TEXT("n/a");
			Visual.Detail = FString::Printf(TEXT("%s  %.1f m3/min  fill %s\nForward %.2f / reverse %.2f m3\nover %.1f s"), Kind, Rate * 60.f, *Fill, Node.History.ForwardVolumeM3, Node.History.ReverseVolumeM3, Node.History.ElapsedSeconds);
			Visual.bHasDetailUpdate = true;
			Visual.NextDetailUpdateAt = Now + 1.0;
		}
		if (Pump)
		{
			const float MaxHead = Pump->GetMaxHeadLift();
			const float UserLimit = Pump->GetUserFlowLimit();
			if (MaxHead <= KINDA_SMALL_NUMBER && UserLimit >= 0.f && UserLimit <= KINDA_SMALL_NUMBER) Visual.States |= Flag(EState::ValveClosed);
			bool bLiquid = false;
			for (const FPortSnapshot& Port : Node.Ports)
			{
				if (const UFGPipeConnectionComponent* Connection = Port.Port.Get())
				{
					const TSubclassOf<UFGItemDescriptor> Descriptor = Connection->GetFluidDescriptor();
					if (Descriptor && UFGItemDescriptor::GetForm(Descriptor) == EResourceForm::RF_LIQUID) { bLiquid = true; break; }
				}
			}
			if (MaxHead > KINDA_SMALL_NUMBER && bLiquid)
			{
				if (Box->GetCurrentAddedPressure() <= KINDA_SMALL_NUMBER) Visual.States |= Flag(EState::PumpNoHead);
				if (Pump->GetDesignHeadLift() > KINDA_SMALL_NUMBER && Pump->GetIndicatorHeadLift() >= .95f * Pump->GetDesignHeadLift()) Visual.States |= Flag(EState::HighPumpHead);
			}
			if (bUpdateDetail) Visual.Detail += FString::Printf(TEXT("\nHead %.1f / %.1f m\nLimit %.1f m3/min"), Pump->GetIndicatorHeadLift(), Pump->GetDesignHeadLift(), Pump->GetFlowLimit() * 60.f);
		}
	}
};

UPathFinderPipeXRayComponent::UPathFinderPipeXRayComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

UPathFinderPipeXRayComponent::~UPathFinderPipeXRayComponent() { delete Runtime; }

UPathFinderPipeXRayComponent* UPathFinderPipeXRayComponent::Find(APlayerController* Controller)
{
	return IsValid(Controller) ? Controller->FindComponentByClass<UPathFinderPipeXRayComponent>() : nullptr;
}

UPathFinderPipeXRayComponent* UPathFinderPipeXRayComponent::GetOrCreate(APlayerController* Controller)
{
	if (!IsValid(Controller) || !Controller->IsLocalController()) return nullptr;
	if (UPathFinderPipeXRayComponent* Existing = Find(Controller)) return Existing;
	UPathFinderPipeXRayComponent* Component = NewObject<UPathFinderPipeXRayComponent>(Controller, NAME_None, RF_Transient);
	Controller->AddInstanceComponent(Component);
	Component->RegisterComponent();
	return Component;
}

void UPathFinderPipeXRayComponent::SetDisplayTool(APathFinderControlTool* Tool) { DisplayTool = Tool; }
void UPathFinderPipeXRayComponent::ClearDisplayTool(APathFinderControlTool* Tool)
{
	if (DisplayTool.Get() == Tool) DisplayTool.Reset();
}
void UPathFinderPipeXRayComponent::RepaintDisplay()
{
	if (APathFinderControlTool* Tool = DisplayTool.Get()) Tool->RepaintFunctionDisplay();
}

bool UPathFinderPipeXRayComponent::SelectPipe(AFGBuildablePipeline* Pipe, APlayerController* Controller)
{
	if (!IsValid(Controller) || !Controller->IsLocalController()) return false;
	if (Runtime && (!Runtime->Clicks.IsEmpty() ||
		(IsValid(Pipe) && !Runtime->Seen.Contains(Pipe) && Runtime->NextPending < Runtime->Pending.Num())))
	{
		FPathFinderPipeXRayRuntime::FClickIntent& Intent = Runtime->Clicks.AddDefaulted_GetRef();
		Intent.Pipe = Pipe;
		Intent.Controller = Controller;
		Intent.bSky = !IsValid(Pipe);
		return true;
	}
	return ApplyPipeSelection(Pipe, Controller);
}

bool UPathFinderPipeXRayComponent::ApplyPipeSelection(AFGBuildablePipeline* Pipe, APlayerController* Controller)
{
	if (Runtime && (!IsValid(Pipe) || Runtime->Seen.Contains(Pipe)))
	{
		Runtime->bDetailed = !Runtime->bDetailed;
		Runtime->Overlay.SetDetailed(Runtime->bDetailed);
		return true;
	}
	if (!IsValid(Pipe)) return false;
	const bool bDetailed = Runtime && Runtime->bDetailed;
	if (Runtime) Runtime->Overlay.Stop();
	else Runtime = new FPathFinderPipeXRayRuntime();
	Runtime->Selected = Pipe; Runtime->Controller = Controller;
	Runtime->bDetailed = bDetailed;
	Runtime->ResetGraph();
	if (!Runtime->Overlay.Start(Controller, Runtime->Visuals)) { ClearSelection(); return false; }
	Runtime->Overlay.SetDetailed(bDetailed);
	SetComponentTickEnabled(true);
	return true;
}

bool UPathFinderPipeXRayComponent::IsDetailed() const { return Runtime && Runtime->bDetailed; }

void UPathFinderPipeXRayComponent::ClearSelection()
{
	const bool bWasDetailed = Runtime && Runtime->bDetailed;
	SetComponentTickEnabled(false);
	if (Runtime) Runtime->Overlay.Stop();
	delete Runtime;
	Runtime = nullptr;
	if (bWasDetailed)
	{
		RepaintDisplay();
	}
}

void UPathFinderPipeXRayComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	ClearSelection(); Super::EndPlay(Reason);
}

void UPathFinderPipeXRayComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	if (!Runtime || !Runtime->Selected.IsValid() || !Runtime->Controller.IsValid()) { ClearSelection(); return; }
	const double Deadline = FPlatformTime::Seconds() + .001;
	while (FPlatformTime::Seconds() < Deadline)
	{
		if (!Runtime->Clicks.IsEmpty())
		{
			const FPathFinderPipeXRayRuntime::FClickIntent Intent = Runtime->Clicks[0];
			if (!Intent.Controller.IsValid() || (!Intent.bSky && !Intent.Pipe.IsValid()))
			{
				Runtime->Clicks.RemoveAt(0);
				continue;
			}
			if (Intent.bSky || Runtime->Seen.Contains(Intent.Pipe.Get()) || Runtime->NextPending >= Runtime->Pending.Num())
			{
				Runtime->Clicks.RemoveAt(0);
				if (!ApplyPipeSelection(Intent.Pipe.Get(), Intent.Controller.Get())) return;
				RepaintDisplay();
				continue;
			}
		}
		if (Runtime->NextPending >= Runtime->Pending.Num()) break;
		Runtime->DiscoverOne();
	}
	if (Runtime->NextPending < Runtime->Pending.Num()) return;
	if (Runtime->Nodes.IsEmpty()) { ClearSelection(); return; }
	while (FPlatformTime::Seconds() < Deadline && Runtime->NextLink < Runtime->Nodes.Num()) Runtime->LinkOne();
	if (Runtime->NextLink < Runtime->Nodes.Num()) return;
	while (FPlatformTime::Seconds() < Deadline && !Runtime->bRouteReady) Runtime->RouteStep();
	if (!Runtime->bRouteReady) return;
	if (FPlatformTime::Seconds() < Deadline)
	{
		if (Runtime->IsChanged(Runtime->Nodes[Runtime->NextCheck])) { Runtime->ResetGraph(); return; }
		Runtime->NextCheck = (Runtime->NextCheck + 1) % Runtime->Nodes.Num();
	}
	const double Now = FPlatformTime::Seconds();
	if (!Runtime->bSampling && !Runtime->bClassifying && Now >= Runtime->NextSampleAt) { Runtime->bSampling = true; Runtime->NextSample = 0; Runtime->SampleEpoch = Now; Runtime->NextSampleAt = Now + .25; }
	while (FPlatformTime::Seconds() < Deadline && Runtime->bSampling)
	{
		Runtime->Sample(Runtime->Nodes[Runtime->NextSample++], Runtime->SampleEpoch);
		if (Runtime->NextSample >= Runtime->Nodes.Num()) { Runtime->bSampling = false; Runtime->bClassifying = true; Runtime->NextClassify = 0; }
	}
	while (FPlatformTime::Seconds() < Deadline && Runtime->bClassifying)
	{
		FGraphNode& Node = Runtime->Nodes[Runtime->NextClassify++];
		Runtime->Classify(Node, Runtime->SampleEpoch);
		if (Runtime->Visuals.IsValidIndex(Node.Visual))
		{
			FNodeVisual& Visual = Runtime->Visuals[Node.Visual];
			Visual.DisplayStates.Observe(Visual.States, Runtime->SampleEpoch);
		}
		if (Runtime->NextClassify >= Runtime->Nodes.Num()) Runtime->bClassifying = false;
	}
}
