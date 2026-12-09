#include "PathFinderRouteOverlayRenderer.h"

using namespace PathFinder::RouteOverlay;
using namespace PathFinder::Routing;

#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"
#include "PathFinderRouteOverlayComponent.h"
#include "PathFinderRouteTypes.h"
#include "EngineUtils.h"
#include "WheeledVehicles/FGVehiclePathNode.h"
#include "WheeledVehicles/FGVehiclePathSegment.h"

using namespace PathFinder::RouteOverlay;

struct FPathFinderRouteOverlayRenderer::FVehiclePathSegmentIndexWork
{
	TWeakObjectPtr<UWorld> World;
	TUniquePtr<TActorIterator<AFGVehiclePathSegment>> Iterator;
};

FPathFinderRouteOverlayRenderer::FPathFinderRouteOverlayRenderer() = default;
FPathFinderRouteOverlayRenderer::~FPathFinderRouteOverlayRenderer() = default;

void FPathFinderRouteOverlayRenderer::BeginVehiclePathSegmentIndex(UWorld* World, const bool bForceRefresh, const bool bRetryEmpty)
{
	if (World == nullptr)
	{
		return;
	}
	if (IndexedWorld.Get() == World && !bForceRefresh)
	{
		const bool bEmptyRetryDue = bRetryEmpty && bVehiclePathSegmentIndexComplete && VehiclePathSegmentKeys.IsEmpty()
			&& FPlatformTime::Seconds() - VehiclePathSegmentIndexCompletedSeconds >= 5.0;
		if (VehiclePathSegmentIndexWork.IsValid() || (bVehiclePathSegmentIndexComplete && !bEmptyRetryDue))
		{
			return;
		}
	}

	IndexedWorld = World;
	VehiclePathSegmentsByKey.Empty();
	VehiclePathSegmentKeys.Empty();
	bVehiclePathSegmentIndexComplete = false;
	UnresolvedVehiclePathSegmentKeys.Empty();
	VehiclePathSegmentIndexWork = MakeUnique<FVehiclePathSegmentIndexWork>();
	VehiclePathSegmentIndexWork->World = World;
	VehiclePathSegmentIndexWork->Iterator = MakeUnique<TActorIterator<AFGVehiclePathSegment>>(World);
}

void FPathFinderRouteOverlayRenderer::ProcessVehiclePathSegmentIndexWork(const double TargetSliceMilliseconds)
{
	if (TargetSliceMilliseconds <= 0.0 || !VehiclePathSegmentIndexWork.IsValid() || !VehiclePathSegmentIndexWork->Iterator.IsValid())
	{
		return;
	}

	const double StartSeconds = FPlatformTime::Seconds();
	while (*VehiclePathSegmentIndexWork->Iterator)
	{
		AFGVehiclePathSegment* SegmentActor = **VehiclePathSegmentIndexWork->Iterator;
		++(*VehiclePathSegmentIndexWork->Iterator);
		if (SegmentActor != nullptr && !SegmentActor->IsActorBeingDestroyed())
		{
			AFGVehiclePathNode* EndNode = SegmentActor->GetEndNode();
			if (EndNode != nullptr)
			{
				const FString SegmentKey = SegmentActor->GetStartPathNodeGuid().ToString(EGuidFormats::DigitsWithHyphens)
					+ TEXT("->") + EndNode->GetPathNodeGUID().ToString(EGuidFormats::DigitsWithHyphens);
				if (!VehiclePathSegmentsByKey.Contains(SegmentKey))
				{
					VehiclePathSegmentKeys.Add(SegmentKey);
				}
				VehiclePathSegmentsByKey.Add(SegmentKey, SegmentActor);
			}
		}

		if ((FPlatformTime::Seconds() - StartSeconds) * 1000.0 >= TargetSliceMilliseconds)
		{
			return;
		}
	}

	VehiclePathSegmentIndexWork.Reset();
	bVehiclePathSegmentIndexComplete = true;
	VehiclePathSegmentIndexCompletedSeconds = FPlatformTime::Seconds();
}

bool FPathFinderRouteOverlayRenderer::HasPendingVehiclePathSegmentIndexWork() const
{
	return VehiclePathSegmentIndexWork.IsValid();
}

const TArray<FString>& FPathFinderRouteOverlayRenderer::GetVehiclePathSegmentKeys() const
{
	return VehiclePathSegmentKeys;
}

AFGVehiclePathSegment* FPathFinderRouteOverlayRenderer::FindVehiclePathSegment(const FString& SegmentKey) const
{
	const TWeakObjectPtr<AFGVehiclePathSegment>* SegmentActorPointer = VehiclePathSegmentsByKey.Find(SegmentKey);
	AFGVehiclePathSegment* SegmentActor = SegmentActorPointer != nullptr ? SegmentActorPointer->Get() : nullptr;
	return SegmentActor != nullptr && !SegmentActor->IsActorBeingDestroyed() ? SegmentActor : nullptr;
}

void FPathFinderRouteOverlayRenderer::RebuildVehiclePathSegmentIndex(UWorld* World)
{
	IndexedWorld = World;
	VehiclePathSegmentsByKey.Empty();
	UnresolvedVehiclePathSegmentKeys.Empty();
	if (World == nullptr)
	{
		return;
	}

	for (TActorIterator<AFGVehiclePathSegment> SegmentIterator(World); SegmentIterator; ++SegmentIterator)
	{
		AFGVehiclePathSegment* SegmentActor = *SegmentIterator;
		if (SegmentActor == nullptr || SegmentActor->IsActorBeingDestroyed())
		{
			continue;
		}

		AFGVehiclePathNode* EndNode = SegmentActor->GetEndNode();
		if (EndNode == nullptr)
		{
			continue;
		}

		const FString SegmentKey = SegmentActor->GetStartPathNodeGuid().ToString(EGuidFormats::DigitsWithHyphens)
			+ TEXT("->") + EndNode->GetPathNodeGUID().ToString(EGuidFormats::DigitsWithHyphens);
		VehiclePathSegmentsByKey.Add(SegmentKey, SegmentActor);
	}
}

AFGVehiclePathSegment* FPathFinderRouteOverlayRenderer::ResolveVehiclePathSegmentActor(UWorld* World, const FPathFinderPaintSample& PaintSample)
{
	if (IndexedWorld.Get() != World)
	{
		BeginVehiclePathSegmentIndex(World);
	}

	const FString SegmentKey = PaintSample.FromNodeGuid.ToString(EGuidFormats::DigitsWithHyphens)
		+ TEXT("->") + PaintSample.ToNodeGuid.ToString(EGuidFormats::DigitsWithHyphens);
	const FString ReverseSegmentKey = PaintSample.ToNodeGuid.ToString(EGuidFormats::DigitsWithHyphens)
		+ TEXT("->") + PaintSample.FromNodeGuid.ToString(EGuidFormats::DigitsWithHyphens);
	const auto FindIndexedSegment = [this](const FString& Key)
	{
		const TWeakObjectPtr<AFGVehiclePathSegment>* SegmentActorPointer = VehiclePathSegmentsByKey.Find(Key);
		AFGVehiclePathSegment* SegmentActor = SegmentActorPointer != nullptr ? SegmentActorPointer->Get() : nullptr;
		return SegmentActor != nullptr && !SegmentActor->IsActorBeingDestroyed() ? SegmentActor : nullptr;
	};
	if (AFGVehiclePathSegment* SegmentActor = FindIndexedSegment(SegmentKey))
	{
		return SegmentActor;
	}
	if (AFGVehiclePathSegment* SegmentActor = FindIndexedSegment(ReverseSegmentKey))
	{
		return SegmentActor;
	}

	// The index is rebuilt only on world activation.  A miss is remembered until the
	// authoritative path-segment hook invalidates this key, avoiding an O(samples * segments)
	// rescan when a route references a segment that has not spawned yet.
	UnresolvedVehiclePathSegmentKeys.Add(SegmentKey);
	return nullptr;
}

void FPathFinderRouteOverlayRenderer::QueueOverlayComponentDestruction(UPathFinderRouteOverlayComponent* OverlayComponent)
{
	if (OverlayComponent == nullptr)
	{
		return;
	}

	OverlayComponent->HideOverlay();
	PendingOverlayComponentDestructions.Add(OverlayComponent);
}

void FPathFinderRouteOverlayRenderer::ProcessPendingRemovalWork(const double TargetSliceMilliseconds)
{
	if (TargetSliceMilliseconds <= 0.0)
	{
		return;
	}

	const double DeadlineSeconds = FPlatformTime::Seconds() + TargetSliceMilliseconds / 1000.0;
	while (FPlatformTime::Seconds() < DeadlineSeconds)
	{
		if (!PendingOverlayComponentDestructions.IsEmpty())
		{
			const TWeakObjectPtr<UPathFinderRouteOverlayComponent> ComponentPointer = PendingOverlayComponentDestructions.Pop(EAllowShrinking::No);
			if (UPathFinderRouteOverlayComponent* OverlayComponent = ComponentPointer.Get())
			{
				OverlayComponent->DestroyComponent();
			}
			continue;
		}

		if (RetiredRendererStates.IsEmpty())
		{
			return;
		}

		FRetiredRendererState& State = RetiredRendererStates.Last();
		if (State.OverlayComponentCursor < State.OverlayComponentsBySegmentKey.GetMaxIndex())
		{
			const FSetElementId ElementId = FSetElementId::FromInteger(State.OverlayComponentCursor++);
			if (State.OverlayComponentsBySegmentKey.IsValidId(ElementId))
			{
				const TWeakObjectPtr<UPathFinderRouteOverlayComponent> ComponentPointer = State.OverlayComponentsBySegmentKey.Get(ElementId).Value;
				State.OverlayComponentsBySegmentKey.Remove(ElementId);
				if (UPathFinderRouteOverlayComponent* OverlayComponent = ComponentPointer.Get())
				{
					OverlayComponent->DestroyComponent();
				}
			}
		}
		else if (State.RenderedColorCursor < State.RenderedColorsBySegmentKey.GetMaxIndex())
		{
			const FSetElementId ElementId = FSetElementId::FromInteger(State.RenderedColorCursor++);
			if (State.RenderedColorsBySegmentKey.IsValidId(ElementId))
			{
				State.RenderedColorsBySegmentKey.Remove(ElementId);
			}
		}
		else if (State.VehiclePathSegmentCursor < State.VehiclePathSegmentsByKey.GetMaxIndex())
		{
			const FSetElementId ElementId = FSetElementId::FromInteger(State.VehiclePathSegmentCursor++);
			if (State.VehiclePathSegmentsByKey.IsValidId(ElementId))
			{
				State.VehiclePathSegmentsByKey.Remove(ElementId);
			}
		}
		else if (State.UnresolvedKeyCursor < State.UnresolvedVehiclePathSegmentKeys.GetMaxIndex())
		{
			const FSetElementId ElementId = FSetElementId::FromInteger(State.UnresolvedKeyCursor++);
			if (State.UnresolvedVehiclePathSegmentKeys.IsValidId(ElementId))
			{
				State.UnresolvedVehiclePathSegmentKeys.Remove(ElementId);
			}
		}
		else if (!State.VehiclePathSegmentKeys.IsEmpty())
		{
			State.VehiclePathSegmentKeys.Pop(EAllowShrinking::No);
		}
		else if (!State.QueuedLabelUpdates.IsEmpty())
		{
			State.QueuedLabelUpdates.Pop(EAllowShrinking::No);
		}
		else
		{
			RetiredRendererStates.Pop(EAllowShrinking::No);
			continue;
		}

	}
}

bool FPathFinderRouteOverlayRenderer::HasPendingRemovalWork() const
{
	return !PendingOverlayComponentDestructions.IsEmpty() || !RetiredRendererStates.IsEmpty();
}

void FPathFinderRouteOverlayRenderer::InvalidateVehiclePathSegment(AFGVehiclePathSegment* SegmentActor)
{
	if (SegmentActor == nullptr)
	{
		return;
	}

	AFGVehiclePathNode* EndNode = SegmentActor->GetEndNode();
	if (EndNode == nullptr)
	{
		return;
	}

	const FString SegmentKey = SegmentActor->GetStartPathNodeGuid().ToString(EGuidFormats::DigitsWithHyphens)
		+ TEXT("->") + EndNode->GetPathNodeGUID().ToString(EGuidFormats::DigitsWithHyphens);
	if (TWeakObjectPtr<UPathFinderRouteOverlayComponent>* ExistingOverlayComponent = OverlayComponentsBySegmentKey.Find(SegmentKey))
	{
		QueueOverlayComponentDestruction(ExistingOverlayComponent->Get());
		OverlayComponentsBySegmentKey.Remove(SegmentKey);
		RenderedColorsBySegmentKey.Remove(SegmentKey);
	}

	if (!VehiclePathSegmentsByKey.Contains(SegmentKey))
	{
		VehiclePathSegmentKeys.Add(SegmentKey);
	}
	VehiclePathSegmentsByKey.Add(SegmentKey, SegmentActor);
	UnresolvedVehiclePathSegmentKeys.Remove(SegmentKey);
}

void FPathFinderRouteOverlayRenderer::RemoveVehiclePathSegment(AFGVehiclePathSegment* SegmentActor)
{
	if (SegmentActor == nullptr)
	{
		return;
	}

	AFGVehiclePathNode* EndNode = SegmentActor->GetEndNode();
	if (EndNode == nullptr)
	{
		return;
	}

	const FString SegmentKey = SegmentActor->GetStartPathNodeGuid().ToString(EGuidFormats::DigitsWithHyphens)
		+ TEXT("->") + EndNode->GetPathNodeGUID().ToString(EGuidFormats::DigitsWithHyphens);
	if (TWeakObjectPtr<UPathFinderRouteOverlayComponent>* ExistingOverlayComponent = OverlayComponentsBySegmentKey.Find(SegmentKey))
	{
		QueueOverlayComponentDestruction(ExistingOverlayComponent->Get());
		OverlayComponentsBySegmentKey.Remove(SegmentKey);
		RenderedColorsBySegmentKey.Remove(SegmentKey);
	}

	VehiclePathSegmentsByKey.Remove(SegmentKey);
	VehiclePathSegmentKeys.RemoveSingleSwap(SegmentKey, EAllowShrinking::No);
	UnresolvedVehiclePathSegmentKeys.Remove(SegmentKey);
}

bool FPathFinderRouteOverlayRenderer::DrawPaintSample(UWorld* World, const FString& SegmentKey, const FPathFinderPaintSample& PaintSample, const FLinearColor& Color, const bool bColorChanged, const FString& InitialLabelText)
{
	AFGVehiclePathSegment* SegmentActor = ResolveVehiclePathSegmentActor(World, PaintSample);
	return DrawPathSegment(SegmentActor, SegmentKey, Color, bColorChanged, InitialLabelText);
}

bool FPathFinderRouteOverlayRenderer::DrawPathSegment(AFGVehiclePathSegment* SegmentActor, const FString& SegmentKey, const FLinearColor& Color, const bool bColorChanged, const FString& InitialLabelText)
{
	AActor* MeshOwner = Cast<AActor>(SegmentActor);
	if (MeshOwner == nullptr || MeshOwner->GetRootComponent() == nullptr)
	{
		return false;
	}

	UPathFinderRouteOverlayComponent* OverlayComponent = nullptr;
	TWeakObjectPtr<UPathFinderRouteOverlayComponent>* ExistingOverlayComponent = OverlayComponentsBySegmentKey.Find(SegmentKey);
	if (ExistingOverlayComponent != nullptr)
	{
		OverlayComponent = ExistingOverlayComponent->Get();
		if (OverlayComponent != nullptr && OverlayComponent->GetOwner() != MeshOwner)
		{
			QueueOverlayComponentDestruction(OverlayComponent);
			OverlayComponentsBySegmentKey.Remove(SegmentKey);
			RenderedColorsBySegmentKey.Remove(SegmentKey);
			OverlayComponent = nullptr;
		}
	}

	if (OverlayComponent == nullptr)
	{
		const FName ComponentName = MakeUniqueObjectName(MeshOwner, UPathFinderRouteOverlayComponent::StaticClass(), TEXT("PathFinderRouteOverlay"));
		OverlayComponent = NewObject<UPathFinderRouteOverlayComponent>(MeshOwner, UPathFinderRouteOverlayComponent::StaticClass(), ComponentName);
		if (OverlayComponent == nullptr)
		{
			return false;
		}

		MeshOwner->AddInstanceComponent(OverlayComponent);
		OverlayComponent->RegisterComponent();
		OverlayComponentsBySegmentKey.Add(SegmentKey, OverlayComponent);
	}

	OverlayComponent->SetUnlimitedRange(bUnlimitedRange);
	const bool bDrawn = OverlayComponent->DrawPaintSample(SegmentActor, Color, bColorChanged, InitialLabelText);
	if (bDrawn)
	{
		RenderedColorsBySegmentKey.Add(SegmentKey, Color);
	}
	return bDrawn;
}

void FPathFinderRouteOverlayRenderer::QueueLabelUpdate(const FString& SegmentKey, const FString& LabelText)
{
	FScopeLock Lock(&QueuedLabelUpdatesCriticalSection);
	QueuedLabelUpdates.Add({ SegmentKey, LabelText });
}

void FPathFinderRouteOverlayRenderer::FlushQueuedLabelUpdates()
{
	TArray<FQueuedLabelUpdate> LabelUpdatesToApply;
	{
		FScopeLock Lock(&QueuedLabelUpdatesCriticalSection);
		LabelUpdatesToApply = MoveTemp(QueuedLabelUpdates);
		QueuedLabelUpdates.Empty();
	}

	for (const FQueuedLabelUpdate& LabelUpdate : LabelUpdatesToApply)
	{
		TWeakObjectPtr<UPathFinderRouteOverlayComponent>* OverlayComponentPointer = OverlayComponentsBySegmentKey.Find(LabelUpdate.SegmentKey);
		if (OverlayComponentPointer == nullptr)
		{
			continue;
		}

		UPathFinderRouteOverlayComponent* OverlayComponent = OverlayComponentPointer->Get();
		if (OverlayComponent != nullptr)
		{
			OverlayComponent->SetLabelText(LabelUpdate.LabelText);
		}
	}
}

void FPathFinderRouteOverlayRenderer::UpdateSegmentLabel(const FString& SegmentKey, const FString& LabelText)
{
	if (const TWeakObjectPtr<UPathFinderRouteOverlayComponent>* Component = OverlayComponentsBySegmentKey.Find(SegmentKey))
	{
		if (UPathFinderRouteOverlayComponent* OverlayComponent = Component->Get())
		{
			OverlayComponent->SetLabelText(LabelText);
		}
	}
}

void FPathFinderRouteOverlayRenderer::RefreshSegmentRange(const FString& SegmentKey)
{
	if (const TWeakObjectPtr<UPathFinderRouteOverlayComponent>* Component = OverlayComponentsBySegmentKey.Find(SegmentKey))
	{
		if (UPathFinderRouteOverlayComponent* Overlay = Component->Get()) Overlay->SetUnlimitedRange(bUnlimitedRange);
	}
}

bool FPathFinderRouteOverlayRenderer::UpdateSegmentColor(const FString& SegmentKey, const FLinearColor& Color)
{
	TWeakObjectPtr<UPathFinderRouteOverlayComponent>* OverlayComponentPointer = OverlayComponentsBySegmentKey.Find(SegmentKey);
	if (OverlayComponentPointer == nullptr)
	{
		return false;
	}

	UPathFinderRouteOverlayComponent* OverlayComponent = OverlayComponentPointer->Get();
	if (OverlayComponent == nullptr)
	{
		return false;
	}
	// A component can exist after its initial draw failed. Retry drawing until
	// geometry was successfully created instead of treating a color update as a draw.
	if (!RenderedColorsBySegmentKey.Contains(SegmentKey))
	{
		return false;
	}
	if (const FLinearColor* ExistingColor = RenderedColorsBySegmentKey.Find(SegmentKey); ExistingColor != nullptr && ExistingColor->Equals(Color))
	{
		return true;
	}

	OverlayComponent->SetColor(Color);
	RenderedColorsBySegmentKey.Add(SegmentKey, Color);
	return true;
}

FString FPathFinderRouteOverlayRenderer::DescribeMaterialProbe() const
{
	return DescribeRouteOverlayMaterialProbe();
}

FString FPathFinderRouteOverlayRenderer::DescribeRouteOverlayMaterialProbe()
{
	return UPathFinderRouteOverlayComponent::DescribeRouteOverlayMaterialProbe();
}

int32 FPathFinderRouteOverlayRenderer::GetRenderStateCount() const
{
	return OverlayComponentsBySegmentKey.Num();
}

bool FPathFinderRouteOverlayRenderer::GetNearestLabelGeometry(
	const FVector& ReferenceLocation,
	FLabelGeometry& LabelGeometry) const
{
	bool FoundLabel = false;
	double ClosestDistanceSquared = TNumericLimits<double>::Max();

	for (const TPair<FString, TWeakObjectPtr<UPathFinderRouteOverlayComponent>>& OverlayEntry : OverlayComponentsBySegmentKey)
	{
		const UPathFinderRouteOverlayComponent* OverlayComponent = OverlayEntry.Value.Get();
		if (OverlayComponent == nullptr)
		{
			continue;
		}

		FLabelGeometry CandidateGeometry;
		if (!OverlayComponent->GetLabelGeometry(
			CandidateGeometry.Location,
			CandidateGeometry.Rotation,
			CandidateGeometry.TextPlaneNormal,
			CandidateGeometry.TextDirection,
			CandidateGeometry.StripDirection))
		{
			continue;
		}

		const double DistanceSquared = FVector::DistSquared(ReferenceLocation, CandidateGeometry.Location);
		if (DistanceSquared >= ClosestDistanceSquared)
		{
			continue;
		}

		ClosestDistanceSquared = DistanceSquared;
		CandidateGeometry.SegmentKey = OverlayEntry.Key;
		CandidateGeometry.DistanceCentimeters = FMath::Sqrt(DistanceSquared);
		LabelGeometry = CandidateGeometry;
		FoundLabel = true;
	}

	return FoundLabel;
}

void FPathFinderRouteOverlayRenderer::RemoveStaleSegments(const TSet<FString>& CurrentSegmentKeys)
{
	TArray<FString> StaleSegmentKeys;
	for (const TPair<FString, TWeakObjectPtr<UPathFinderRouteOverlayComponent>>& OverlayComponentEntry : OverlayComponentsBySegmentKey)
	{
		if (!CurrentSegmentKeys.Contains(OverlayComponentEntry.Key))
		{
			StaleSegmentKeys.Add(OverlayComponentEntry.Key);
		}
	}

	for (const FString& StaleSegmentKey : StaleSegmentKeys)
	{
		TWeakObjectPtr<UPathFinderRouteOverlayComponent>* OverlayComponentPointer = OverlayComponentsBySegmentKey.Find(StaleSegmentKey);
		if (OverlayComponentPointer != nullptr)
		{
			UPathFinderRouteOverlayComponent* OverlayComponent = OverlayComponentPointer->Get();
			if (OverlayComponent != nullptr)
			{
				QueueOverlayComponentDestruction(OverlayComponent);
			}
		}

		OverlayComponentsBySegmentKey.Remove(StaleSegmentKey);
		RenderedColorsBySegmentKey.Remove(StaleSegmentKey);
	}
}

void FPathFinderRouteOverlayRenderer::RemoveSegment(const FString& SegmentKey)
{
	if (const TWeakObjectPtr<UPathFinderRouteOverlayComponent>* ComponentPointer = OverlayComponentsBySegmentKey.Find(SegmentKey))
	{
		if (UPathFinderRouteOverlayComponent* OverlayComponent = ComponentPointer->Get())
		{
			QueueOverlayComponentDestruction(OverlayComponent);
		}
	}
	OverlayComponentsBySegmentKey.Remove(SegmentKey);
	RenderedColorsBySegmentKey.Remove(SegmentKey);
}

bool FPathFinderRouteOverlayRenderer::PruneStep(
	int32& Cursor,
	int32& End,
	const double DeadlineSeconds,
	TFunctionRef<bool(const FString&)> Keep)
{
	if (End == INDEX_NONE)
	{
		Cursor = 0;
		End = OverlayComponentsBySegmentKey.GetMaxIndex();
	}

	while (Cursor < End && FPlatformTime::Seconds() < DeadlineSeconds)
	{
		const FSetElementId ElementId = FSetElementId::FromInteger(Cursor++);
		if (!OverlayComponentsBySegmentKey.IsValidId(ElementId))
		{
			continue;
		}

		FString StaleSegmentKey;
		{
			const FString& SegmentKey = OverlayComponentsBySegmentKey.Get(ElementId).Key;
			if (Keep(SegmentKey))
			{
				continue;
			}
			StaleSegmentKey = SegmentKey;
		}

		if (const TWeakObjectPtr<UPathFinderRouteOverlayComponent>* ComponentPointer = OverlayComponentsBySegmentKey.Find(StaleSegmentKey))
		{
			if (UPathFinderRouteOverlayComponent* OverlayComponent = ComponentPointer->Get())
			{
				QueueOverlayComponentDestruction(OverlayComponent);
			}
		}

		OverlayComponentsBySegmentKey.Remove(StaleSegmentKey);
		RenderedColorsBySegmentKey.Remove(StaleSegmentKey);
	}

	return Cursor >= End;
}

void FPathFinderRouteOverlayRenderer::Clear()
{
	TArray<FQueuedLabelUpdate> RetiredLabelUpdates;
	{
		FScopeLock Lock(&QueuedLabelUpdatesCriticalSection);
		RetiredLabelUpdates = MoveTemp(QueuedLabelUpdates);
	}

	const bool bHasRetirableState = !OverlayComponentsBySegmentKey.IsEmpty()
		|| !RenderedColorsBySegmentKey.IsEmpty()
		|| !VehiclePathSegmentsByKey.IsEmpty()
		|| !VehiclePathSegmentKeys.IsEmpty()
		|| !UnresolvedVehiclePathSegmentKeys.IsEmpty()
		|| !RetiredLabelUpdates.IsEmpty();
	if (bHasRetirableState)
	{
		FRetiredRendererState RetiredState;
		RetiredState.QueuedLabelUpdates = MoveTemp(RetiredLabelUpdates);
		RetiredState.OverlayComponentsBySegmentKey = MoveTemp(OverlayComponentsBySegmentKey);
		RetiredState.RenderedColorsBySegmentKey = MoveTemp(RenderedColorsBySegmentKey);
		RetiredState.VehiclePathSegmentsByKey = MoveTemp(VehiclePathSegmentsByKey);
		RetiredState.VehiclePathSegmentKeys = MoveTemp(VehiclePathSegmentKeys);
		RetiredState.UnresolvedVehiclePathSegmentKeys = MoveTemp(UnresolvedVehiclePathSegmentKeys);
		RetiredRendererStates.Add(MoveTemp(RetiredState));
	}

	VehiclePathSegmentIndexWork.Reset();
	bVehiclePathSegmentIndexComplete = false;
	IndexedWorld.Reset();
}
