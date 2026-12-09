#include "PathFinderRouteMaintenancePreviewComponent.h"

#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "FGCharacterPlayer.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Controller.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"
#include "UObject/ConstructorHelpers.h"
#include "WheeledVehicles/FGVehiclePathNode.h"
#include "WheeledVehicles/FGVehiclePathSegment.h"
#include "WheeledVehicles/FGVehicleSubsystem.h"

namespace PathFinder::RouteMaintenancePreview
{
	constexpr float ArrowTravelCm = 40.0f;
	constexpr float PreviewHeightCm = 50.0f;
	constexpr float ArrowTailHalfLengthCm = 15.0f;
	constexpr float ArrowHeadLengthCm = 13.0f;
	constexpr float ArrowHeadHalfWidthCm = 15.0f;
	constexpr float ArrowTailHalfWidthCm = 5.0f;
	constexpr float SeparatorHalfWidthCm = 2.5f;
	constexpr float SeparatorHalfLengthCm = 32.0f;
	constexpr float MendSquareHalfSizeCm = 32.0f;
	constexpr float MendSquareHalfThicknessCm = 2.5f;
	constexpr float MendArrowHeadCenterHeightCm = 12.0f;
	constexpr float AnimationCycleSeconds = 1.8f;
}

UPathFinderRouteMaintenancePreviewComponent::UPathFinderRouteMaintenancePreviewComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;

	static ConstructorHelpers::FObjectFinder<UStaticMesh> ConeMeshFinder(TEXT("/Engine/BasicShapes/Cone.Cone"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderMeshFinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeMeshFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> HologramMaterialFinder(TEXT("/PathFinder2/M_PathFinderRouteMaintenanceHologram.M_PathFinderRouteMaintenanceHologram"));
	ConeMesh = ConeMeshFinder.Object;
	CylinderMesh = CylinderMeshFinder.Object;
	CubeMesh = CubeMeshFinder.Object;
	HologramMaterial = HologramMaterialFinder.Object;
}

void UPathFinderRouteMaintenancePreviewComponent::BeginPlay()
{
	Super::BeginPlay();
	if (!IsLocalPreviewOwner())
	{
		SetComponentTickEnabled(false);
		return;
	}
	EnsurePreviewMeshes();
	HidePreview();
}

void UPathFinderRouteMaintenancePreviewComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	HidePreview();
	Super::EndPlay(EndPlayReason);
}

void UPathFinderRouteMaintenancePreviewComponent::SetSplitTarget(AFGVehiclePathSegment* const Segment, const float SplitDistanceAlongSpline)
{
	USplineComponent* const Spline = IsValid(Segment) ? Segment->GetSplineComponent() : nullptr;
	if (Spline == nullptr || !FMath::IsFinite(SplitDistanceAlongSpline))
	{
		LastGeometryResult = TEXT("split-invalid-spline-or-distance");
		HidePreview();
		return;
	}

	if (SetPreviewGeometry(
		Spline->GetLocationAtDistanceAlongSpline(SplitDistanceAlongSpline, ESplineCoordinateSpace::World),
		Spline->GetTangentAtDistanceAlongSpline(SplitDistanceAlongSpline, ESplineCoordinateSpace::World),
		false,
		false))
	{
		SetHighlightedSegments({ Segment });
	}
}

void UPathFinderRouteMaintenancePreviewComponent::SetMendTarget(AFGVehiclePathSegment* const Segment, const float AimDistanceAlongSpline)
{
	USplineComponent* const Spline = IsValid(Segment) ? Segment->GetSplineComponent() : nullptr;
	const float Length = Spline != nullptr ? Spline->GetSplineLength() : 0.0f;
	if (Spline == nullptr || !FMath::IsFinite(Length) || Length <= 0.0f
		|| !FMath::IsFinite(AimDistanceAlongSpline) || AimDistanceAlongSpline < 0.0f || AimDistanceAlongSpline > Length)
	{
		LastGeometryResult = TEXT("mend-invalid-spline-or-distance");
		HidePreview();
		return;
	}
	const FVector Location = Spline->GetLocationAtDistanceAlongSpline(AimDistanceAlongSpline, ESplineCoordinateSpace::World);
	if (Location.ContainsNaN() || !EnsurePreviewMeshes())
	{
		HidePreview();
		return;
	}
	if (!bPreviewVisible || !bMendPreview)
	{
		AnimationElapsedSeconds = 0.0f;
	}
	PreviewLocation = Location + FVector::UpVector * PathFinder::RouteMaintenancePreview::PreviewHeightCm;
	bMendPreview = true;
	bMinimizePreview = false;
	bPreviewVisible = true;
	HologramMaterialInstance->SetVectorParameterValue(TEXT("RouteMaintenanceColor"), FLinearColor(0.75f, 0.42f, 0.08f, 1.0f));
	LastGeometryResult = TEXT("geometry-requested");
	SetPreviewVisible(true);
	UpdatePreviewMeshTransforms();
	SetComponentTickEnabled(bPreviewVisible);
	if (!bPreviewVisible)
	{
		return;
	}
	SetHighlightedSegments({ Segment });
}

void UPathFinderRouteMaintenancePreviewComponent::SetMinimizeTarget(
	AFGVehiclePathSegment* const Segment,
	const float AimDistanceAlongSpline)
{
	if (!IsValid(Segment) || !Segment->IsJunctionBlock())
	{
		LastGeometryResult = TEXT("minimize-invalid-segment-or-not-junction");
		HidePreview();
		return;
	}

	USplineComponent* const Spline = IsValid(Segment) ? Segment->GetSplineComponent() : nullptr;
	const float SplineLength = Spline != nullptr ? Spline->GetSplineLength() : 0.0f;
	if (Spline == nullptr || !FMath::IsFinite(AimDistanceAlongSpline) || !FMath::IsFinite(SplineLength)
		|| SplineLength <= 0.0f || AimDistanceAlongSpline < 0.0f || AimDistanceAlongSpline > SplineLength)
	{
		LastGeometryResult = TEXT("minimize-invalid-spline-or-distance");
		HidePreview();
		return;
	}

	if (SetPreviewGeometry(
		Spline->GetLocationAtDistanceAlongSpline(AimDistanceAlongSpline, ESplineCoordinateSpace::World),
		Spline->GetTangentAtDistanceAlongSpline(AimDistanceAlongSpline, ESplineCoordinateSpace::World),
		true,
		true))
	{
		SetHighlightedSegments({ Segment });
	}
}

void UPathFinderRouteMaintenancePreviewComponent::SetMergeTarget(AFGVehiclePathNode* const Node)
{
	if (!IsValid(Node))
	{
		LastGeometryResult = TEXT("merge-invalid-node");
		HidePreview();
		return;
	}
	if (Node->GetArrivingConnections().Num() != 1 || Node->GetLeavingConnections().Num() != 1)
	{
		LastGeometryResult = TEXT("merge-connection-count");
		HidePreview();
		return;
	}

	const TOptional<FVector> ForcedForward = Node->GetNodeForcedForwardDirection();
	FVector TargetTangent = ForcedForward.IsSet() ? ForcedForward.GetValue() : FVector::ZeroVector;
	if (TargetTangent.IsNearlyZero() || FMath::IsNearlyZero(TargetTangent.Z))
	{
		FVector ConnectedTangent = FVector::ZeroVector;
		const TArray<AFGVehiclePathSegment*>& Arriving = Node->GetArrivingConnections();
		const TArray<AFGVehiclePathSegment*>& Leaving = Node->GetLeavingConnections();
		if (Arriving.Num() == 1)
		{
			if (USplineComponent* ArrivingSpline = Arriving[0] != nullptr ? Arriving[0]->GetSplineComponent() : nullptr)
			{
				ConnectedTangent = ArrivingSpline->GetTangentAtDistanceAlongSpline(
					ArrivingSpline->GetSplineLength(),
					ESplineCoordinateSpace::World);
			}
		}
		if (ConnectedTangent.IsNearlyZero() && Leaving.Num() == 1)
		{
			if (USplineComponent* LeavingSpline = Leaving[0] != nullptr ? Leaving[0]->GetSplineComponent() : nullptr)
			{
				ConnectedTangent = LeavingSpline->GetTangentAtDistanceAlongSpline(0.0f, ESplineCoordinateSpace::World);
			}
		}
		if (TargetTangent.IsNearlyZero())
		{
			TargetTangent = ConnectedTangent;
		}
		else if (!ConnectedTangent.ContainsNaN())
		{
			const FVector ConnectedHorizontal(ConnectedTangent.X, ConnectedTangent.Y, 0.0f);
			const FVector ForcedHorizontal(TargetTangent.X, TargetTangent.Y, 0.0f);
			const double ConnectedLength = ConnectedHorizontal.Size();
			if (ConnectedLength > SMALL_NUMBER && ForcedHorizontal.SizeSquared() > SMALL_NUMBER)
			{
				const double Alignment = FVector::DotProduct(ConnectedHorizontal, ForcedHorizontal) < 0.0 ? -1.0 : 1.0;
				TargetTangent.Z = Alignment * ConnectedTangent.Z * ForcedHorizontal.Size() / ConnectedLength;
			}
		}
	}

	if (TargetTangent.IsNearlyZero())
	{
		HidePreview();
		LastGeometryResult = TEXT("merge-zero-tangent");
		return;
	}

	if (SetPreviewGeometry(Node->GetActorLocation(), TargetTangent, true, false))
	{
		SetHighlightedSegments({ Node->GetArrivingConnections()[0], Node->GetLeavingConnections()[0] });
	}
}

void UPathFinderRouteMaintenancePreviewComponent::SetAmbiguousMergeTarget(
	AFGVehiclePathNode* const Node,
	AFGVehiclePathSegment* const AimSegment)
{
	if (!IsValid(Node) || !IsValid(AimSegment)
		|| (AimSegment->GetStartNode() != Node && AimSegment->GetEndNode() != Node))
	{
		LastGeometryResult = TEXT("ambiguous-merge-invalid-target");
		HidePreview();
		return;
	}
	USplineComponent* const Spline = AimSegment->GetSplineComponent();
	if (Spline == nullptr)
	{
		LastGeometryResult = TEXT("ambiguous-merge-invalid-spline");
		HidePreview();
		return;
	}
	const float TangentDistance = AimSegment->GetEndNode() == Node ? Spline->GetSplineLength() : 0.0f;
	const FVector AimTangent = Spline->GetTangentAtDistanceAlongSpline(
		TangentDistance,
		ESplineCoordinateSpace::World);
	if (SetPreviewGeometry(Node->GetActorLocation(), AimTangent, true, false))
	{
		ClearHighlightedSegments();
	}
}

void UPathFinderRouteMaintenancePreviewComponent::HidePreview()
{
	ClearHighlightedSegments();
	bPreviewVisible = false;
	bMinimizePreview = false;
	bMendPreview = false;
	SetPreviewVisible(false);
	SetComponentTickEnabled(false);
}

void UPathFinderRouteMaintenancePreviewComponent::SetHighlightedSegments(const TArray<AFGVehiclePathSegment*>& Segments)
{
	TSet<TWeakObjectPtr<AFGVehiclePathSegment>> DesiredHighlightedSegments;
	for (AFGVehiclePathSegment* const Segment : Segments)
	{
		if (IsValid(Segment))
		{
			DesiredHighlightedSegments.Add(Segment);
		}
	}

	AActor* const Owner = GetOwner();
	AFGCharacterPlayer* const CurrentCharacter = IsValid(Owner)
		? Cast<AFGCharacterPlayer>(Owner->GetInstigator())
		: nullptr;
	AFGCharacterPlayer* const PreviousCharacter = HighlightingCharacter.Get();
	if (PreviousCharacter != nullptr && PreviousCharacter != CurrentCharacter)
	{
		if (IsValid(PreviousCharacter))
		{
			ClearHighlightState(PreviousCharacter);
		}
		else
		{
			// The end-play callback normally clears this before the weak pointer expires.
			HighlightedSegments.Reset();
			HighlightingCharacter.Reset();
		}
	}
	const bool bHighlightRejected = DesiredHighlightedSegments.Num() > 0 && (!IsValid(CurrentCharacter) || !IsLocalPreviewOwner());
	if (bHighlightRejected)
	{
		LastHighlightResult = TEXT("rejected-character-or-local-owner");
		DesiredHighlightedSegments.Reset();
	}
	AFGCharacterPlayer* const ClearingCharacter = IsValid(HighlightingCharacter.Get())
		? HighlightingCharacter.Get()
		: CurrentCharacter;
	if (!IsValid(ClearingCharacter))
	{
		if (!bHighlightRejected) LastHighlightResult = TEXT("no-clearing-character");
		// There is no live character to pass to the native stop API; clear local state.
		HighlightedSegments.Reset();
		HighlightingCharacter.Reset();
		return;
	}
	AFGVehicleSubsystem* const VehicleSubsystem = AFGVehicleSubsystem::Get(this);

	for (const TWeakObjectPtr<AFGVehiclePathSegment>& PreviouslyHighlighted : HighlightedSegments)
	{
		AFGVehiclePathSegment* const Segment = PreviouslyHighlighted.Get();
		if (IsValid(Segment) && !DesiredHighlightedSegments.Contains(PreviouslyHighlighted))
		{
			Segment->StopIsLookedAtForDismantle_Implementation(ClearingCharacter);
			Segment->MarkVisualizationDirty();
			if (VehicleSubsystem != nullptr)
			{
				VehicleSubsystem->RequestPathSegmentVisualizationUpdate(Segment);
			}
		}
	}

	if (DesiredHighlightedSegments.Num() > 0 && HighlightedSegments.Num() == 0)
	{
		// Bind before the first native start so actor teardown cannot leave selection set.
		CurrentCharacter->OnEndPlay.AddUniqueDynamic(this, &UPathFinderRouteMaintenancePreviewComponent::HandleHighlightingCharacterEndPlay);
	}

	for (const TWeakObjectPtr<AFGVehiclePathSegment>& DesiredHighlighted : DesiredHighlightedSegments)
	{
		AFGVehiclePathSegment* const Segment = DesiredHighlighted.Get();
		if (IsValid(Segment) && !HighlightedSegments.Contains(DesiredHighlighted))
		{
			Segment->StartIsLookedAtForDismantle_Implementation(CurrentCharacter);
			Segment->MarkVisualizationDirty();
			if (VehicleSubsystem != nullptr)
			{
				VehicleSubsystem->RequestPathSegmentVisualizationUpdate(Segment);
			}
		}
	}

	HighlightedSegments = MoveTemp(DesiredHighlightedSegments);
	if (HighlightedSegments.Num() > 0) LastHighlightResult = VehicleSubsystem ? TEXT("requested-with-subsystem") : TEXT("requested-without-subsystem");
	if (HighlightedSegments.Num() > 0)
	{
		HighlightingCharacter = CurrentCharacter;
	}
	else
	{
		if (AFGCharacterPlayer* const ActiveCharacter = HighlightingCharacter.Get(); IsValid(ActiveCharacter))
		{
			ActiveCharacter->OnEndPlay.RemoveDynamic(this, &UPathFinderRouteMaintenancePreviewComponent::HandleHighlightingCharacterEndPlay);
		}
		HighlightingCharacter.Reset();
	}
}

void UPathFinderRouteMaintenancePreviewComponent::ClearHighlightState(AFGCharacterPlayer* const Character)
{
	if (Character == nullptr)
	{
		HighlightedSegments.Reset();
		HighlightingCharacter.Reset();
		return;
	}

	AFGVehicleSubsystem* const VehicleSubsystem = AFGVehicleSubsystem::Get(this);
	for (const TWeakObjectPtr<AFGVehiclePathSegment>& Highlighted : HighlightedSegments)
	{
		AFGVehiclePathSegment* const Segment = Highlighted.Get();
		if (IsValid(Segment))
		{
			Segment->StopIsLookedAtForDismantle_Implementation(Character);
			Segment->MarkVisualizationDirty();
			if (VehicleSubsystem != nullptr)
			{
				VehicleSubsystem->RequestPathSegmentVisualizationUpdate(Segment);
			}
		}
	}

	Character->OnEndPlay.RemoveDynamic(this, &UPathFinderRouteMaintenancePreviewComponent::HandleHighlightingCharacterEndPlay);
	HighlightedSegments.Reset();
	HighlightingCharacter.Reset();
}

void UPathFinderRouteMaintenancePreviewComponent::HandleHighlightingCharacterEndPlay(
	AActor* const EndingActor,
	const EEndPlayReason::Type EndPlayReason)
{
	AFGCharacterPlayer* const EndingCharacter = Cast<AFGCharacterPlayer>(EndingActor);
	if (EndingCharacter == nullptr || EndingCharacter != HighlightingCharacter.Get())
	{
		return;
	}

	// OnEndPlay broadcasts before actor components end play, so this callback pointer remains usable.
	ClearHighlightState(EndingCharacter);
}

void UPathFinderRouteMaintenancePreviewComponent::ClearHighlightedSegments()
{
	SetHighlightedSegments({});
}

void UPathFinderRouteMaintenancePreviewComponent::TickComponent(
	const float DeltaTime,
	const ELevelTick TickType,
	FActorComponentTickFunction* const ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!bPreviewVisible)
	{
		return;
	}

	AnimationElapsedSeconds += FMath::Max(DeltaTime, 0.0f);
	UpdatePreviewMeshTransforms();
}

bool UPathFinderRouteMaintenancePreviewComponent::EnsurePreviewMeshes()
{
	if (ConnectorMesh != nullptr && FirstArrowMesh != nullptr && SecondArrowMesh != nullptr
		&& FirstArrowTailMesh != nullptr && SecondArrowTailMesh != nullptr && MendSquareMesh != nullptr
		&& HologramMaterialInstance != nullptr)
	{
		return true;
	}

	if (!IsLocalPreviewOwner())
	{
		LastGeometryResult = TEXT("mesh-not-local-owner");
		return false;
	}

	AActor* const Owner = GetOwner();
	if (!IsValid(Owner) || ConeMesh == nullptr || CylinderMesh == nullptr || CubeMesh == nullptr || HologramMaterial == nullptr)
	{
		LastGeometryResult = TEXT("mesh-missing-root-or-resource");
		return false;
	}

	HologramMaterialInstance = UMaterialInstanceDynamic::Create(HologramMaterial, this);
	if (HologramMaterialInstance == nullptr)
	{
		LastGeometryResult = TEXT("mesh-material-instance-failed");
		return false;
	}

	auto CreatePreviewMesh = [this, Owner](TObjectPtr<UStaticMeshComponent>& MeshComponent, const FName Name, UStaticMesh* Mesh)
	{
		MeshComponent = NewObject<UStaticMeshComponent>(Owner, Name, RF_Transient);
		Owner->AddInstanceComponent(MeshComponent);
		MeshComponent->SetStaticMesh(Mesh);
		MeshComponent->SetMaterial(0, HologramMaterialInstance);
		MeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		MeshComponent->SetGenerateOverlapEvents(false);
		MeshComponent->SetCanEverAffectNavigation(false);
		MeshComponent->SetCastShadow(false);
		MeshComponent->SetReceivesDecals(false);
		MeshComponent->SetVisibility(false, true);
		MeshComponent->RegisterComponent();
	};

	CreatePreviewMesh(ConnectorMesh, TEXT("RouteMaintenancePreviewConnector"), CylinderMesh);
	CreatePreviewMesh(FirstArrowMesh, TEXT("RouteMaintenancePreviewFirstArrow"), ConeMesh);
	CreatePreviewMesh(SecondArrowMesh, TEXT("RouteMaintenancePreviewSecondArrow"), ConeMesh);
	CreatePreviewMesh(FirstArrowTailMesh, TEXT("RouteMaintenancePreviewFirstArrowTail"), CylinderMesh);
	CreatePreviewMesh(SecondArrowTailMesh, TEXT("RouteMaintenancePreviewSecondArrowTail"), CylinderMesh);
	CreatePreviewMesh(MendSquareMesh, TEXT("RouteMaintenancePreviewMendSquare"), CubeMesh);
	return true;
}

FString UPathFinderRouteMaintenancePreviewComponent::DescribeDiagnostics() const
{
	const AActor* Owner = GetOwner();
	auto DescribeMesh = [](const UStaticMeshComponent* Mesh)
	{
		return FString::Printf(TEXT("%s(reg=%d visible=%d asset=%s material=%s)"), *GetNameSafe(Mesh), Mesh && Mesh->IsRegistered(), Mesh && Mesh->IsVisible(), *GetNameSafe(Mesh ? Mesh->GetStaticMesh() : nullptr), *GetNameSafe(Mesh ? Mesh->GetMaterial(0) : nullptr));
	};
	return FString::Printf(TEXT("[RouteHover] preview lastGeometry=%s lastHighlight=%s shown=%d localOwner=%d owner=%s instigator=%s root=%s cone=%s cylinder=%s material=%s materialInstance=%s meshes=%s,%s,%s,%s,%s highlightCharacter=%s vehicleSubsystem=%s tick=%d"),
		LastGeometryResult, LastHighlightResult, bPreviewVisible,
		IsLocalPreviewOwner(), *GetNameSafe(Owner), *GetNameSafe(Owner ? Owner->GetInstigator() : nullptr),
		*GetNameSafe(Owner ? Owner->GetRootComponent() : nullptr), *GetNameSafe(ConeMesh.Get()), *GetNameSafe(CylinderMesh.Get()),
		*GetNameSafe(HologramMaterial.Get()), *GetNameSafe(HologramMaterialInstance.Get()), *DescribeMesh(ConnectorMesh.Get()),
		*DescribeMesh(FirstArrowMesh.Get()), *DescribeMesh(SecondArrowMesh.Get()), *DescribeMesh(FirstArrowTailMesh.Get()), *DescribeMesh(SecondArrowTailMesh.Get()),
		*GetNameSafe(HighlightingCharacter.Get()), *GetNameSafe(AFGVehicleSubsystem::Get(this)), IsComponentTickEnabled());
}

bool UPathFinderRouteMaintenancePreviewComponent::IsLocalPreviewOwner() const
{
	if (GetNetMode() == NM_DedicatedServer)
	{
		return false;
	}

	const AActor* const Owner = GetOwner();
	const AController* const InstigatorController = IsValid(Owner) ? Owner->GetInstigatorController() : nullptr;
	return IsValid(InstigatorController) && InstigatorController->IsLocalController();
}

bool UPathFinderRouteMaintenancePreviewComponent::SetPreviewGeometry(
	const FVector& TargetLocation,
	const FVector& TargetTangent,
	const bool bInwardMotion,
	const bool bIsMinimizePreview)
{
	if (TargetLocation.ContainsNaN())
	{
		LastGeometryResult = TEXT("geometry-invalid-location");
		HidePreview();
		return false;
	}
	FVector Along = TargetTangent;
	if (Along.ContainsNaN() || !Along.Normalize())
	{
		LastGeometryResult = TEXT("geometry-invalid-tangent");
		HidePreview();
		return false;
	}
	FVector Across = FVector::CrossProduct(FVector::UpVector, Along);
	if (!Across.Normalize())
	{
		LastGeometryResult = TEXT("geometry-vertical-tangent");
		HidePreview();
		return false;
	}
	const FVector Up = FVector::CrossProduct(Along, Across);
	if (!EnsurePreviewMeshes())
	{
		HidePreview();
		return false;
	}

	const bool bRestartAnimation = !bPreviewVisible || bMendPreview || bAnimateInward != bInwardMotion || bMinimizePreview != bIsMinimizePreview;
	PreviewLocation = TargetLocation + Up * PathFinder::RouteMaintenancePreview::PreviewHeightCm;
	PreviewTangent = bIsMinimizePreview ? Across : Along;
	PreviewSeparatorDirection = bIsMinimizePreview ? -Along : Across;
	bAnimateInward = bInwardMotion;
	bMinimizePreview = bIsMinimizePreview;
	bMendPreview = false;
	HologramMaterialInstance->SetVectorParameterValue(
		TEXT("RouteMaintenanceColor"),
		bIsMinimizePreview ? FLinearColor(0.75f, 0.42f, 0.08f, 1.0f)
			: bInwardMotion ? FLinearColor(0.02f, 1.0f, 0.12f, 1.0f) : FLinearColor(0.02f, 0.22f, 1.0f, 1.0f));
	if (bRestartAnimation)
	{
		AnimationElapsedSeconds = 0.0f;
	}
	bPreviewVisible = true;
	LastGeometryResult = TEXT("geometry-requested");
	SetPreviewVisible(true);
	UpdatePreviewMeshTransforms();
	SetComponentTickEnabled(true);
	return true;
}

void UPathFinderRouteMaintenancePreviewComponent::UpdatePreviewMeshTransforms()
{
	if (ConnectorMesh == nullptr || FirstArrowMesh == nullptr || SecondArrowMesh == nullptr
		|| FirstArrowTailMesh == nullptr || SecondArrowTailMesh == nullptr || ConeMesh == nullptr || CylinderMesh == nullptr)
	{
		LastGeometryResult = TEXT("transform-missing-mesh-or-resource");
		HidePreview();
		return;
	}

	const float AnimationPhase = FMath::Fmod(AnimationElapsedSeconds, PathFinder::RouteMaintenancePreview::AnimationCycleSeconds)
		/ PathFinder::RouteMaintenancePreview::AnimationCycleSeconds;
	const float CosineProgress = 0.5f - 0.5f * FMath::Cos(2.0f * PI * AnimationPhase);
	if (bMendPreview)
	{
		const FBoxSphereBounds CubeBounds = CubeMesh->GetBounds();
		const FBoxSphereBounds ConeBounds = ConeMesh->GetBounds();
		const FBoxSphereBounds CylinderBounds = CylinderMesh->GetBounds();
		if (CubeBounds.BoxExtent.GetMin() <= SMALL_NUMBER || ConeBounds.BoxExtent.GetMin() <= SMALL_NUMBER || CylinderBounds.BoxExtent.GetMin() <= SMALL_NUMBER)
		{
			HidePreview();
			return;
		}
		const FVector SquareScale(PathFinder::RouteMaintenancePreview::MendSquareHalfSizeCm / CubeBounds.BoxExtent.X,
			PathFinder::RouteMaintenancePreview::MendSquareHalfSizeCm / CubeBounds.BoxExtent.Y,
			PathFinder::RouteMaintenancePreview::MendSquareHalfThicknessCm / CubeBounds.BoxExtent.Z);
		const FVector HeadScale(PathFinder::RouteMaintenancePreview::ArrowHeadHalfWidthCm / ConeBounds.BoxExtent.X,
			PathFinder::RouteMaintenancePreview::ArrowHeadHalfWidthCm / ConeBounds.BoxExtent.Y,
			PathFinder::RouteMaintenancePreview::ArrowHeadLengthCm * 0.5f / ConeBounds.BoxExtent.Z);
		const FVector TailScale(PathFinder::RouteMaintenancePreview::ArrowTailHalfWidthCm / CylinderBounds.BoxExtent.X,
			PathFinder::RouteMaintenancePreview::ArrowTailHalfWidthCm / CylinderBounds.BoxExtent.Y,
			PathFinder::RouteMaintenancePreview::ArrowTailHalfLengthCm / CylinderBounds.BoxExtent.Z);
		const FRotator DownRotation = FRotationMatrix::MakeFromZ(-FVector::UpVector).Rotator();
		const FVector HeadCenter = PreviewLocation + FVector::UpVector * (PathFinder::RouteMaintenancePreview::MendArrowHeadCenterHeightCm
			+ PathFinder::RouteMaintenancePreview::ArrowTravelCm * CosineProgress);
		const FVector TailCenter = HeadCenter + FVector::UpVector * (PathFinder::RouteMaintenancePreview::ArrowTailHalfLengthCm
			+ PathFinder::RouteMaintenancePreview::ArrowHeadLengthCm * 0.5f);
		MendSquareMesh->SetWorldScale3D(SquareScale);
		MendSquareMesh->SetWorldLocationAndRotation(PreviewLocation - CubeBounds.Origin * SquareScale, FRotator::ZeroRotator);
		FirstArrowMesh->SetWorldScale3D(HeadScale);
		FirstArrowMesh->SetWorldLocationAndRotation(HeadCenter - DownRotation.RotateVector(ConeBounds.Origin * HeadScale), DownRotation);
		FirstArrowTailMesh->SetWorldScale3D(TailScale);
		FirstArrowTailMesh->SetWorldLocationAndRotation(TailCenter - DownRotation.RotateVector(CylinderBounds.Origin * TailScale), DownRotation);
		return;
	}
	const float ClosestOffset = bAnimateInward
		? PathFinder::RouteMaintenancePreview::ArrowTailHalfLengthCm + PathFinder::RouteMaintenancePreview::ArrowHeadLengthCm
			+ PathFinder::RouteMaintenancePreview::SeparatorHalfWidthCm
		: PathFinder::RouteMaintenancePreview::ArrowTailHalfLengthCm
			+ PathFinder::RouteMaintenancePreview::SeparatorHalfWidthCm;
	const float Offset = ClosestOffset + PathFinder::RouteMaintenancePreview::ArrowTravelCm
		* (bAnimateInward ? (1.0f - CosineProgress) : CosineProgress);
	const FVector FirstDirection = bAnimateInward ? PreviewTangent : -PreviewTangent;
	const FVector SecondDirection = -FirstDirection;
	const FVector FirstLocation = PreviewLocation - PreviewTangent * Offset;
	const FVector SecondLocation = PreviewLocation + PreviewTangent * Offset;

	const FVector FirstHeadLocation = FirstLocation + FirstDirection
		* (PathFinder::RouteMaintenancePreview::ArrowTailHalfLengthCm + PathFinder::RouteMaintenancePreview::ArrowHeadLengthCm * 0.5f);
	const FVector SecondHeadLocation = SecondLocation + SecondDirection
		* (PathFinder::RouteMaintenancePreview::ArrowTailHalfLengthCm + PathFinder::RouteMaintenancePreview::ArrowHeadLengthCm * 0.5f);
	const FRotator FirstRotation = FRotationMatrix::MakeFromZ(FirstDirection).Rotator();
	const FRotator SecondRotation = FRotationMatrix::MakeFromZ(SecondDirection).Rotator();
	const FBoxSphereBounds ConeBounds = ConeMesh->GetBounds();
	const FBoxSphereBounds CylinderBounds = CylinderMesh->GetBounds();
	const FVector ConeExtent = ConeBounds.BoxExtent;
	const FVector CylinderExtent = CylinderBounds.BoxExtent;
	if (ConeExtent.X <= SMALL_NUMBER || ConeExtent.Y <= SMALL_NUMBER || ConeExtent.Z <= SMALL_NUMBER
		|| CylinderExtent.X <= SMALL_NUMBER || CylinderExtent.Y <= SMALL_NUMBER || CylinderExtent.Z <= SMALL_NUMBER)
	{
		HidePreview();
		return;
	}
	const FVector HeadScale(
		PathFinder::RouteMaintenancePreview::ArrowHeadHalfWidthCm / ConeExtent.X,
		PathFinder::RouteMaintenancePreview::ArrowHeadHalfWidthCm / ConeExtent.Y,
		(PathFinder::RouteMaintenancePreview::ArrowHeadLengthCm * 0.5f) / ConeExtent.Z);
	const FVector TailScale(
		PathFinder::RouteMaintenancePreview::ArrowTailHalfWidthCm / CylinderExtent.X,
		PathFinder::RouteMaintenancePreview::ArrowTailHalfWidthCm / CylinderExtent.Y,
		PathFinder::RouteMaintenancePreview::ArrowTailHalfLengthCm / CylinderExtent.Z);
	const FVector SeparatorScale(
		PathFinder::RouteMaintenancePreview::SeparatorHalfWidthCm / CylinderExtent.X,
		PathFinder::RouteMaintenancePreview::SeparatorHalfWidthCm / CylinderExtent.Y,
		PathFinder::RouteMaintenancePreview::SeparatorHalfLengthCm / CylinderExtent.Z);
	FirstArrowMesh->SetWorldScale3D(HeadScale);
	SecondArrowMesh->SetWorldScale3D(HeadScale);
	FirstArrowTailMesh->SetWorldScale3D(TailScale);
	SecondArrowTailMesh->SetWorldScale3D(TailScale);

	const FRotator SeparatorRotation = FRotationMatrix::MakeFromZ(PreviewSeparatorDirection).Rotator();
	ConnectorMesh->SetWorldScale3D(SeparatorScale);
	FirstArrowMesh->SetWorldLocationAndRotation(
		FirstHeadLocation - FirstRotation.RotateVector(ConeBounds.Origin * HeadScale), FirstRotation);
	SecondArrowMesh->SetWorldLocationAndRotation(
		SecondHeadLocation - SecondRotation.RotateVector(ConeBounds.Origin * HeadScale), SecondRotation);
	FirstArrowTailMesh->SetWorldLocationAndRotation(
		FirstLocation - FirstRotation.RotateVector(CylinderBounds.Origin * TailScale), FirstRotation);
	SecondArrowTailMesh->SetWorldLocationAndRotation(
		SecondLocation - SecondRotation.RotateVector(CylinderBounds.Origin * TailScale), SecondRotation);
	ConnectorMesh->SetWorldLocationAndRotation(
		PreviewLocation - SeparatorRotation.RotateVector(CylinderBounds.Origin * SeparatorScale), SeparatorRotation);
}

void UPathFinderRouteMaintenancePreviewComponent::SetPreviewVisible(const bool bVisible)
{
	for (UStaticMeshComponent* const MeshComponent : { ConnectorMesh.Get(), FirstArrowMesh.Get(), SecondArrowMesh.Get(), FirstArrowTailMesh.Get(), SecondArrowTailMesh.Get(), MendSquareMesh.Get() })
	{
		if (MeshComponent != nullptr)
		{
			const bool bMendMesh = MeshComponent == MendSquareMesh || MeshComponent == FirstArrowMesh || MeshComponent == FirstArrowTailMesh;
			MeshComponent->SetVisibility(bVisible && (bMendPreview ? bMendMesh : MeshComponent != MendSquareMesh), true);
		}
	}
}
