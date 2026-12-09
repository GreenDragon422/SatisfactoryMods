#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "PathFinderRouteMaintenancePreviewComponent.generated.h"

class AFGVehiclePathNode;
class AFGVehiclePathSegment;
class AFGCharacterPlayer;
class UStaticMesh;
class UStaticMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;

/**
 * Local-only holographic aim feedback for the route-maintenance tool.
 *
 * The component owns reusable connector, arrow, and Mend marker meshes. It never
 * traces the world: callers supply an already validated split segment or merge
 * node, and it hides itself when that geometry cannot be resolved.
 */
UCLASS(ClassGroup = (PathFinder), meta = (BlueprintSpawnableComponent))
class PATHFINDER_API UPathFinderRouteMaintenancePreviewComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UPathFinderRouteMaintenancePreviewComponent();

	void SetSplitTarget(AFGVehiclePathSegment* Segment, float SplitDistanceAlongSpline);
	void SetMergeTarget(AFGVehiclePathNode* Node);
	void SetAmbiguousMergeTarget(AFGVehiclePathNode* Node, AFGVehiclePathSegment* AimSegment);
	void SetMinimizeTarget(AFGVehiclePathSegment* Segment, float AimDistanceAlongSpline);
	void SetMendTarget(AFGVehiclePathSegment* Segment, float AimDistanceAlongSpline);
	void HidePreview();
	bool IsPreviewShown() const { return bPreviewVisible; }
	int32 GetHighlightedSegmentCount() const { return HighlightedSegments.Num(); }
	FString DescribeDiagnostics() const;
	const TCHAR* GetGeometryDiagnostic() const { return LastGeometryResult; }
	const TCHAR* GetHighlightDiagnostic() const { return LastHighlightResult; }

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	const TCHAR* LastGeometryResult{TEXT("not-attempted")};
	const TCHAR* LastHighlightResult{TEXT("not-attempted")};
	bool EnsurePreviewMeshes();
	bool IsLocalPreviewOwner() const;
	bool SetPreviewGeometry(const FVector& TargetLocation, const FVector& TargetTangent, bool bInwardMotion, bool bIsMinimizePreview);
	void SetHighlightedSegments(const TArray<AFGVehiclePathSegment*>& Segments);
	void ClearHighlightedSegments();
	void ClearHighlightState(AFGCharacterPlayer* Character);

	UFUNCTION()
	void HandleHighlightingCharacterEndPlay(AActor* EndingActor, EEndPlayReason::Type EndPlayReason);

	void UpdatePreviewMeshTransforms();
	void SetPreviewVisible(bool bVisible);

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> ConnectorMesh;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> FirstArrowMesh;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> SecondArrowMesh;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> FirstArrowTailMesh;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> SecondArrowTailMesh;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> MendSquareMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> ConeMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> CylinderMesh;

	UPROPERTY()
	TObjectPtr<UStaticMesh> CubeMesh;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> HologramMaterial;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> HologramMaterialInstance;

	FVector PreviewLocation{FVector::ZeroVector};
	FVector PreviewTangent{FVector::ForwardVector};
	FVector PreviewSeparatorDirection{FVector::RightVector};
	float AnimationElapsedSeconds{0.0f};
	bool bPreviewVisible{false};
	bool bAnimateInward{false};
	bool bMinimizePreview{false};
	bool bMendPreview{false};
	// The native pending-dismantle material is a visual-only public API.  This
	// list contains only segments enabled by this tool, and is released on every
	// target replacement and lifecycle exit.
	TSet<TWeakObjectPtr<AFGVehiclePathSegment>> HighlightedSegments;
	TWeakObjectPtr<AFGCharacterPlayer> HighlightingCharacter;
};
