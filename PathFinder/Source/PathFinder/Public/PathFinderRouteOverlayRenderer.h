#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"

class AFGVehiclePathSegment;
class UPathFinderRouteOverlayComponent;
class UWorld;

namespace PathFinder::Routing
{
	struct FPathFinderPaintSample;
}

namespace PathFinder::RouteOverlay
{

class FPathFinderRouteOverlayRenderer
{
public:
	FPathFinderRouteOverlayRenderer();
	~FPathFinderRouteOverlayRenderer();
	struct FLabelGeometry
	{
		FString SegmentKey;
		FVector Location = FVector::ZeroVector;
		FRotator Rotation = FRotator::ZeroRotator;
		FVector TextPlaneNormal = FVector::ZeroVector;
		FVector TextDirection = FVector::ZeroVector;
		FVector StripDirection = FVector::ZeroVector;
		double DistanceCentimeters = 0.0;
	};

	struct FQueuedLabelUpdate
	{
		FString SegmentKey;
		FString LabelText;
	};

	bool DrawPaintSample(UWorld* World, const FString& SegmentKey, const Routing::FPathFinderPaintSample& PaintSample, const FLinearColor& Color, bool bColorChanged, const FString& InitialLabelText);
	bool DrawPathSegment(AFGVehiclePathSegment* SegmentActor, const FString& SegmentKey, const FLinearColor& Color, bool bColorChanged, const FString& InitialLabelText);
	void QueueLabelUpdate(const FString& SegmentKey, const FString& LabelText);
	void FlushQueuedLabelUpdates();
	bool UpdateSegmentColor(const FString& SegmentKey, const FLinearColor& Color);
	void SetUnlimitedRange(bool bUnlimited) { bUnlimitedRange = bUnlimited; }
	void RefreshSegmentRange(const FString& SegmentKey);
	void UpdateSegmentLabel(const FString& SegmentKey, const FString& LabelText);
	void RemoveSegment(const FString& SegmentKey);
	void RemoveStaleSegments(const TSet<FString>& CurrentSegmentKeys);
	bool PruneStep(int32& Cursor, int32& End, double DeadlineSeconds, TFunctionRef<bool(const FString&)> Keep);
	void Clear();
	void ProcessPendingRemovalWork(double TargetSliceMilliseconds);
	bool HasPendingRemovalWork() const;
	void InvalidateVehiclePathSegment(AFGVehiclePathSegment* SegmentActor);
	void RemoveVehiclePathSegment(AFGVehiclePathSegment* SegmentActor);
	FString DescribeMaterialProbe() const;
	int32 GetRenderStateCount() const;
	bool GetNearestLabelGeometry(const FVector& ReferenceLocation, FLabelGeometry& LabelGeometry) const;
	void BeginVehiclePathSegmentIndex(UWorld* World, bool bForceRefresh = false, bool bRetryEmpty = false);
	void ProcessVehiclePathSegmentIndexWork(double TargetSliceMilliseconds);
	bool HasPendingVehiclePathSegmentIndexWork() const;
	const TArray<FString>& GetVehiclePathSegmentKeys() const;
	AFGVehiclePathSegment* FindVehiclePathSegment(const FString& SegmentKey) const;

	static FString DescribeRouteOverlayMaterialProbe();
	AFGVehiclePathSegment* ResolveVehiclePathSegmentActor(UWorld* World, const Routing::FPathFinderPaintSample& PaintSample);

private:
	bool bUnlimitedRange{false};
	struct FVehiclePathSegmentIndexWork;
	struct FRetiredRendererState
	{
		TArray<FQueuedLabelUpdate> QueuedLabelUpdates;
		TMap<FString, TWeakObjectPtr<UPathFinderRouteOverlayComponent>> OverlayComponentsBySegmentKey;
		TMap<FString, FLinearColor> RenderedColorsBySegmentKey;
		TMap<FString, TWeakObjectPtr<AFGVehiclePathSegment>> VehiclePathSegmentsByKey;
		TArray<FString> VehiclePathSegmentKeys;
		TSet<FString> UnresolvedVehiclePathSegmentKeys;
		int32 OverlayComponentCursor = 0;
		int32 RenderedColorCursor = 0;
		int32 VehiclePathSegmentCursor = 0;
		int32 UnresolvedKeyCursor = 0;
	};
	FCriticalSection QueuedLabelUpdatesCriticalSection;
	TArray<FQueuedLabelUpdate> QueuedLabelUpdates;
	TMap<FString, TWeakObjectPtr<UPathFinderRouteOverlayComponent>> OverlayComponentsBySegmentKey;
	TMap<FString, FLinearColor> RenderedColorsBySegmentKey;
	TWeakObjectPtr<UWorld> IndexedWorld;
	TMap<FString, TWeakObjectPtr<AFGVehiclePathSegment>> VehiclePathSegmentsByKey;
	TArray<FString> VehiclePathSegmentKeys;
	TUniquePtr<FVehiclePathSegmentIndexWork> VehiclePathSegmentIndexWork;
	bool bVehiclePathSegmentIndexComplete{false};
	double VehiclePathSegmentIndexCompletedSeconds{0.0};
	TSet<FString> UnresolvedVehiclePathSegmentKeys;
	TArray<TWeakObjectPtr<UPathFinderRouteOverlayComponent>> PendingOverlayComponentDestructions;
	TArray<FRetiredRendererState> RetiredRendererStates;

	void RebuildVehiclePathSegmentIndex(UWorld* World);
	void QueueOverlayComponentDestruction(UPathFinderRouteOverlayComponent* OverlayComponent);
};
}
