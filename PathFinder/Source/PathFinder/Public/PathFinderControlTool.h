#pragma once

#include "CoreMinimal.h"
#include "Equipment/FGEquipment.h"
#include "PathFinderVehicleTracingMode.h"
#include "TimerManager.h"
#include "PathFinderControlTool.generated.h"

class UStaticMeshComponent;
class USceneComponent;
class UTimelineComponent;
class UCurveFloat;
class UCanvas;
class UCanvasRenderTarget2D;
class UFont;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class AFGBuildableDockingStation;
class AFGVehiclePathNode;
class AFGVehiclePathSegment;
class UPathFinderRouteMaintenancePreviewComponent;
class UPathFinderRouteMaintenanceTargetingComponent;
class UPathFinderPipeXRayComponent;
class SOverlay;
class UGameViewportClient;
class ULocalPlayer;
#if WITH_DEV_AUTOMATION_TESTS
class FPathFinderControlToolUsesMeshScreenTest;
class FPathFinderControlToolWorldRouteVisualizationModeTest;
class FPathFinderControlToolReplaceStationSelectionTest;
#endif

UENUM(BlueprintType)
enum class EPathFinderControlMode : uint8
{
	// Serialized IDs are append-only; dial placement is defined separately by the ordered descriptor list.
	Off = 0,
	TrafficLoad = 1 UMETA(Hidden),
	NetworkUsage = 2 UMETA(Hidden),
	ReplaceStation = 3,
	RouteMaintenance = 4,
	LocateVehicles = 5,
	NetworkTraffic = 6,
	MendRoute = 7,
	LocateStation = 8,
	PipeXRay = 9
};

UCLASS(Blueprintable)
class PATHFINDER_API APathFinderControlTool : public AFGEquipment
{
	GENERATED_BODY()

public:
	APathFinderControlTool();
	static FText GetFunctionDisplaySubtitle(EPathFinderControlMode ControlMode, bool bUnlimitedRange, bool bDetailedFlow);
	static FVector2D CalculateCenteredScreenTextPosition(const FVector2D& RenderTargetSize, const FVector2D& TextExtent);
	static float CalculateVisibleScreenTextScale(const FVector2D& RenderTargetSize, const FVector2D& TextExtent);
	static float CalculateFunctionDisplayLineScale(const FVector2D& RenderTargetSize, float LineWidth, float ReferenceScale);
	static FRotator CalculateRockerRotation(const FRotator& NeutralRotation, float PressAmount);
	static FRotator CalculateSelectorKnobRotation(EPathFinderControlMode ControlMode);
	static bool TryGetSelectorSlotRotation(int32 SlotIndex, FRotator& OutRotation);
	static EPathFinderControlMode NextControlMode(EPathFinderControlMode ControlMode);
	static void CalculateZapSegmentTransform(const FVector& Start, const FVector& End, FVector& Location, FRotator& Rotation, FVector& Scale);
	static int32 ReplaceStationRouteOccurrences(TArray<FGuid>& Route, const FGuid& SourceStationGuid, const FGuid& DestinationStationGuid);
	static bool ShouldKeepControlToolTickEnabled(bool bTrackAimedStation, bool bPendingStationReplacement);
	/** Returns whether the independently ticking local component may refresh route-maintenance targeting. */
	bool IsRouteMaintenanceTargetingAllowed() const;
	/** Stops local targeting and releases its route-maintenance presentation. */
	void StopRouteMaintenanceTargeting();
	/** Called only by the independently ticking local targeting component. */
	void RefreshRouteMaintenanceTargeting();
	static void SetHoverDiagnosticsEnabled(bool bEnabled);
	static bool IsHoverDiagnosticsEnabled();
	void SyncHoverDiagnosticCapture();
	void WriteHoverSnapshot(FOutputDevice& Output);
	bool WriteHoverProbe(const FString& Method, FOutputDevice& Output);
	bool LogNearbyRouteCandidates(FOutputDevice* Output = nullptr) const;

	UFUNCTION(BlueprintCallable, Category = "PathFinder|Control Tool")
	// Four display positions: positive values are zero-padded, while negatives use the first position as a minus bar.
	// Values outside the representable range are clamped to -999 through 9999.
	void SetNumericDisplayValue(int32 Value);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void WasEquipped_Implementation() override;
	virtual void WasUnEquipped_Implementation() override;
	virtual void HandleDefaultEquipmentActionEvent(EDefaultEquipmentAction Action, EDefaultEquipmentActionEvent ActionEvent) override;
	virtual void Tick(float DeltaSeconds) override;

private:
	friend class UPathFinderPipeXRayComponent;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FPathFinderControlToolUsesMeshScreenTest;
	friend class FPathFinderControlToolWorldRouteVisualizationModeTest;
	friend class FPathFinderControlToolReplaceStationSelectionTest;
#endif

	static constexpr int32 VehicleRouteReplacementBatchSize = 32;
	static constexpr float RouteMaintenanceAimRefreshIntervalSeconds = 0.1f;
	static constexpr float RouteMaintenanceNodeToleranceCm = 100.0f;
	static constexpr float RouteMaintenanceAimRangeCm = 20000.0f;
	// Server intent is confined to this corridor around the owner's authoritative view ray.
	static constexpr float RouteMaintenanceAimToleranceCm = 200.0f;
	static constexpr float RouteMaintenanceSuccessStatusDurationSeconds = 1.5f;
	static constexpr float RouteMaintenanceErrorStatusDurationSeconds = 2.0f;
	static constexpr float RouteMaintenanceStatusFadeSeconds = 0.4f;
	static constexpr float AmbiguousMergePopupHoldDurationSeconds = 4.0f;
	static constexpr float AmbiguousMergePopupFadeSeconds = 0.35f;

	enum class ERouteMaintenanceTargetKind : uint8
	{
		None,
		Split,
		Merge,
		AmbiguousMerge,
		Minimize,
		Mend
	};
	static ERouteMaintenanceTargetKind SelectRouteMaintenanceTargetKind(bool bShiftDown, bool bJunctionBlock, bool bRetainedMergeTargetAvailable, bool bClosestEndpointTargetAvailable);

	struct FRouteMaintenanceTarget
	{
		ERouteMaintenanceTargetKind Kind{ERouteMaintenanceTargetKind::None};
		TWeakObjectPtr<AFGVehiclePathSegment> Segment;
		TWeakObjectPtr<AFGVehiclePathNode> Node;
		float SplitDistanceAlongSpline{0.0f};
		float AimDistanceAlongSpline{0.0f};
		FText FailureReason;
		FText FailureDisplay;
	};

	void CycleControlMode();
	bool ApplyControlMode(bool bShowModeNotification = true);
	void ApplyOffMode();
	void HandleStationReplacementPrimaryAction();
	void HandleRouteMaintenancePrimaryAction();
	void BeginRouteMaintenance();
	void EndRouteMaintenance();
	void UpdateRouteMaintenanceTarget(bool bLogClick = false);
	void ShowRouteMaintenanceStatus(const FText& DisplayStatus, bool bSucceeded, const FString& Diagnostic = FString(), bool bBusy = false);
	void ClearRouteMaintenanceStatus();
	void BeginRouteMaintenanceStatusFade();
	void UpdateRouteMaintenanceStatusFade();
	void ShowAmbiguousMergePopup();
	void ClearAmbiguousMergePopup();
	void BeginAmbiguousMergePopupFade();
	void UpdateAmbiguousMergePopupFade();
	bool TryGetRouteMaintenanceTarget(FRouteMaintenanceTarget& OutTarget, bool bLogClick = false) const;
	static bool IsMergeableRouteMaintenanceNode(const AFGVehiclePathNode* Node);
	bool ValidateRouteMaintenanceRequest(FString& OutFailureReason, EPathFinderControlMode RequiredMode = EPathFinderControlMode::RouteMaintenance) const;
	bool ValidateRouteMendIntent(AFGVehiclePathSegment* Segment, float AimDistanceAlongSpline, FString& OutFailureReason) const;
	bool ValidateRouteMaintenanceWorldIntent(AActor* ExpectedActor, const FVector& IntendedLocation, FString& OutFailureReason) const;
	bool ValidateRouteMaintenanceSplitIntent(AFGVehiclePathSegment* Segment, float SplitDistanceAlongSpline, FString& OutFailureReason) const;
	bool ValidateRouteMaintenanceMinimizeIntent(AFGVehiclePathSegment* Segment, float AimDistanceAlongSpline, FString& OutFailureReason) const;
	bool ValidateRouteMaintenanceMergeIntent(AFGVehiclePathNode* Node, FString& OutFailureReason) const;
	static bool IsRouteMaintenanceSplitDistanceValid(float SplineLength, float SplitDistanceAlongSpline);
	static bool IsRouteMaintenanceRayIntentWithinTolerance(const FVector& ViewLocation, const FVector& ViewDirection, const FVector& IntendedLocation);
	bool TryGetAimedActor(AActor*& OutActor) const;
	bool TryGetAimedDockingStation(AFGBuildableDockingStation*& OutStation, FGuid& OutStationGuid, FText& OutStationName) const;
	void UpdateAimedStationHighlight();
	void ClearAimedStationHighlight();
	void ClearStationReplacementSelection();
	void ClearPendingStationReplacement();
	void BeginStationReplacement(const FGuid& SourceStationGuid, const FGuid& DestinationStationGuid, const FGuid& RequestId);
	void ProcessStationReplacementBatch();

	UFUNCTION(Server, Reliable)
	void ServerRequestStationReplacement(FGuid SourceStationGuid, FGuid DestinationStationGuid, FGuid RequestId);

	UFUNCTION(Server, Reliable)
	void ServerSetControlMode(EPathFinderControlMode NewMode);

	UFUNCTION(Server, Reliable)
	void ServerRequestRouteSplit(AFGVehiclePathSegment* Segment, float SplitDistanceAlongSpline, FGuid RequestId);

	UFUNCTION(Server, Reliable)
	void ServerRequestRouteMerge(AFGVehiclePathNode* Node, FGuid RequestId);

	UFUNCTION(Server, Reliable)
	void ServerRequestRouteMinimize(AFGVehiclePathSegment* Segment, float AimDistanceAlongSpline, FGuid RequestId);

	UFUNCTION(Server, Reliable)
	void ServerRequestRouteMend(AFGVehiclePathSegment* Segment, float AimDistanceAlongSpline, FGuid RequestId);

	UFUNCTION(Client, Reliable)
	void ClientReceiveRouteMaintenanceResult(bool bSucceeded, uint8 StatusCode, const FString& FailureReason, FGuid RequestId);

	UFUNCTION(Client, Reliable)
	void ClientReceiveStationReplacementResult(bool bSucceeded, int32 UpdatedVehicleCount, int32 UpdatedOccurrenceCount, FGuid RequestId);
	void InitializeFunctionDisplay();
	void InitializeNumericDisplay();
	static uint8 GetNumericDisplaySegmentMask(int32 Digit);
	static void EncodeNumericDisplayValue(int32 Value, uint8 (&OutSegmentMasks)[4]);
	bool BuildToolBodyFirstPersonMaterials(UMaterialInterface* ScreenMaterial, UMaterialInterface* NumericScreenMaterial, TArray<UMaterialInterface*>& Materials) const;
	void RegisterFirstPersonMaterials();
	void RepaintFunctionDisplay();
	void RepaintNumericDisplay();
	void UpdateSelectorKnobRotation();
	void InitializePrimaryActivationFeedback();
	void PlayPrimaryActivationFeedback();
	void ResetPrimaryActivationFeedback();
	void ShowZapArc();
	void HideZapArc();
	UFUNCTION()
	void UpdateRockerAnimation(float PressAmount);

	UFUNCTION()
	void CompleteRockerAnimation();

	UFUNCTION()
	void PaintFunctionDisplay(UCanvas* Canvas, int32 Width, int32 Height);

	UFUNCTION()
	void PaintNumericDisplay(UCanvas* Canvas, int32 Width, int32 Height);

	static PathFinder::RouteOverlay::EPathFinderVehicleTracingMode GetWorldRouteVisualizationMode(EPathFinderControlMode ControlMode);
	bool SetWorldRouteVisualizationMode(EPathFinderControlMode ControlMode) const;
	void ShowCurrentSelection() const;
	void ShowNotification(const FText& Message) const;
	FText GetControlModeName() const;
	FText GetControlModeDisplayText() const;

	UPROPERTY(VisibleAnywhere, Category = "PathFinder|Control Tool")
	TObjectPtr<USceneComponent> ToolRoot;

	UPROPERTY(VisibleAnywhere, Category = "PathFinder|Control Tool")
	TObjectPtr<UPathFinderRouteMaintenancePreviewComponent> RouteMaintenancePreview;

	UPROPERTY(VisibleAnywhere, Category = "PathFinder|Control Tool")
	TObjectPtr<UPathFinderRouteMaintenanceTargetingComponent> RouteMaintenanceTargeting;

	UPROPERTY(VisibleAnywhere, Category = "PathFinder|Control Tool")
	TObjectPtr<UStaticMeshComponent> ToolBody;

	UPROPERTY(VisibleAnywhere, Category = "PathFinder|Control Tool")
	TObjectPtr<USceneComponent> AuthoredGripAlignment;

	UPROPERTY(VisibleAnywhere, Category = "PathFinder|Control Tool")
	TObjectPtr<USceneComponent> RockerHinge;

	UPROPERTY(VisibleAnywhere, Category = "PathFinder|Control Tool")
	TObjectPtr<UStaticMeshComponent> RockerSwitch;

	UPROPERTY(VisibleAnywhere, Category = "PathFinder|Control Tool")
	TObjectPtr<UStaticMeshComponent> SelectorKnob;

	TArray<TObjectPtr<UStaticMeshComponent>> ZapArcSegments;

	UPROPERTY(VisibleAnywhere, Category = "PathFinder|Control Tool")
	TObjectPtr<UTimelineComponent> RockerTimeline;

	UPROPERTY(Transient)
	TObjectPtr<UCurveFloat> RockerCurve;

	UPROPERTY(Transient)
	TObjectPtr<UCanvasRenderTarget2D> FunctionDisplayRenderTarget;

	UPROPERTY(Transient)
	TObjectPtr<UCanvasRenderTarget2D> NumericDisplayRenderTarget;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> FunctionDisplayMaterial1P;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> FunctionDisplayMaterial3P;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> NumericDisplayMaterial1P;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> NumericDisplayMaterial3P;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> FunctionDisplayMaterialBase1P;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> FunctionDisplayMaterialBase3P;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> NumericDisplayMaterialBase1P;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> NumericDisplayMaterialBase3P;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> ToolAtlasMaterialA1P;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> ToolAtlasMaterialB1P;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> SmokedGlassMaterial1P;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> RockerMaterial1P;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> ZapMaterial1P;

	UPROPERTY()
	TObjectPtr<UFont> FunctionDisplayFont;

	int32 FunctionDisplayMaterialIndex{INDEX_NONE};
	int32 NumericDisplayMaterialIndex{INDEX_NONE};
	int32 NumericDisplayValue{0};
	FRotator RockerNeutralRotation{FRotator::ZeroRotator};
	FTimerHandle ZapHideTimer;
	FTimerHandle RouteMaintenanceStatusTimer;
	FTimerHandle RouteMaintenanceStatusFadeTimer;
	FTimerHandle AmbiguousMergePopupTimer;
	FTimerHandle AmbiguousMergePopupFadeTimer;

	EPathFinderControlMode SelectedControlMode{EPathFinderControlMode::Off};
	bool bNetworkTrafficUnlimitedRange{false};
	EPathFinderControlMode ServerValidatedControlMode{EPathFinderControlMode::Off};
	TSharedPtr<struct FVehiclePathVisualizationHandle> RouteMaintenanceVisualizationHandle;
	FRouteMaintenanceTarget RouteMaintenanceTarget;
	static bool bHoverDiagnosticsEnabled;
	double LastHoverDiagnosticSeconds{-1.0};
	double LastHoverTransitionSeconds{-1.0};
	uint32 SuppressedHoverTransitions{0};
	uint64 HoverDiagnosticGeneration{0};
	FText RouteMaintenanceStatus;
	double RouteMaintenanceStatusEndTime{0.0};
	TSharedPtr<SOverlay> AmbiguousMergePopupWidget;
	TWeakObjectPtr<ULocalPlayer> AmbiguousMergePopupLocalPlayer;
	TWeakObjectPtr<UGameViewportClient> AmbiguousMergePopupViewportClient;
	double AmbiguousMergePopupEndTime{0.0};
	bool bRouteMaintenanceSucceeded{false};
	bool bRouteMaintenanceBusy{false};
	float RouteMaintenanceAimRefreshElapsedSeconds{RouteMaintenanceAimRefreshIntervalSeconds};
	FGuid SelectedReplacementSourceStationGuid;
	FGuid CurrentStationReplacementRequestId;
	FGuid CurrentRouteMaintenanceRequestId;
	ERouteMaintenanceTargetKind RequestedRouteMaintenanceKind{ERouteMaintenanceTargetKind::None};
	FGuid PendingStationReplacementRequestId;
	FText SelectedReplacementSourceStationName;
	TWeakObjectPtr<AFGBuildableDockingStation> HighlightedAimedStation;
	TWeakObjectPtr<class AFGVehicleSubsystem> PendingVehicleSubsystem;
	TArray<TWeakObjectPtr<class AFGWheeledVehicleIdentifier>> PendingVehicleIdentifiers;
	FGuid PendingSourceStationGuid;
	FGuid PendingDestinationStationGuid;
	int32 PendingVehicleIndex{0};
	int32 PendingUpdatedVehicleCount{0};
	int32 PendingUpdatedOccurrenceCount{0};
};
