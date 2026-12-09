#if WITH_DEV_AUTOMATION_TESTS

#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "PathFinderControlTool.h"
#include "PathFinderRouteMaintenance.h"
#include "PathFinderVehicleLocatorComponent.h"
#include "PathFinderRouteMaintenanceTargetingComponent.h"

#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderControlToolSubtitleTest, "PathFinder.ControlTool.Subtitle", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderControlToolSubtitleTest::RunTest(const FString& Parameters)
{
	bool bPassed = true;
	for (const EPathFinderControlMode Mode : { EPathFinderControlMode::NetworkTraffic, EPathFinderControlMode::TrafficLoad, EPathFinderControlMode::NetworkUsage })
	{
		bPassed &= TestEqual(TEXT("Visible range subtitle"), APathFinderControlTool::GetFunctionDisplaySubtitle(Mode, false, false).ToString(), FString(TEXT("visible range")));
		bPassed &= TestEqual(TEXT("Unlimited range subtitle"), APathFinderControlTool::GetFunctionDisplaySubtitle(Mode, true, false).ToString(), FString(TEXT("unlimited range")));
	}
	bPassed &= TestEqual(TEXT("General flow subtitle"), APathFinderControlTool::GetFunctionDisplaySubtitle(EPathFinderControlMode::PipeXRay, false, false).ToString(), FString(TEXT("general flow")));
	bPassed &= TestEqual(TEXT("Detailed flow subtitle"), APathFinderControlTool::GetFunctionDisplaySubtitle(EPathFinderControlMode::PipeXRay, false, true).ToString(), FString(TEXT("detailed flow")));
	bPassed &= TestTrue(TEXT("Other modes have no subtitle"), APathFinderControlTool::GetFunctionDisplaySubtitle(EPathFinderControlMode::ReplaceStation, true, true).IsEmpty());
	return bPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderControlToolUsesMeshScreenTest, "PathFinder.ControlTool.UsesMeshScreen", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderControlToolUsesMeshScreenTest::RunTest(const FString& Parameters)
{
	APathFinderControlTool* ControlTool = GetMutableDefault<APathFinderControlTool>();
	const UStaticMeshComponent* ToolBody = Cast<UStaticMeshComponent>(ControlTool->GetDefaultSubobjectByName(TEXT("ToolBody")));
	const UTextRenderComponent* FloatingText = ControlTool->FindComponentByClass<UTextRenderComponent>();
	const UStaticMeshComponent* RockerSwitch = Cast<UStaticMeshComponent>(ControlTool->GetDefaultSubobjectByName(TEXT("RockerSwitch")));
	const UStaticMeshComponent* SelectorKnob = Cast<UStaticMeshComponent>(ControlTool->GetDefaultSubobjectByName(TEXT("SelectorKnob")));
	const USceneComponent* RockerHinge = Cast<USceneComponent>(ControlTool->GetDefaultSubobjectByName(TEXT("RockerHinge")));
	const UStaticMeshComponent* ZapArc = Cast<UStaticMeshComponent>(ControlTool->GetDefaultSubobjectByName(TEXT("ZapArc0")));
	const USceneComponent* AuthoredGripAlignment = Cast<USceneComponent>(ControlTool->GetDefaultSubobjectByName(TEXT("AuthoredGripAlignment")));
	const UObject* LegacyAlignmentRoot = ControlTool->GetDefaultSubobjectByName(TEXT("AuthoredAlignmentRoot"));

	bool bPassed = true;
	bPassed &= TestTrue(TEXT("The screen material slot should resolve during construction."), ControlTool->FunctionDisplayMaterialIndex != INDEX_NONE);
	bPassed &= TestNotNull(TEXT("Atlas A should have a first-person material."), ControlTool->ToolAtlasMaterialA1P.Get());
	bPassed &= TestNotNull(TEXT("Atlas B should have a first-person material."), ControlTool->ToolAtlasMaterialB1P.Get());
	bPassed &= TestNotNull(TEXT("Smoked glass should have a first-person material."), ControlTool->SmokedGlassMaterial1P.Get());
	bPassed &= TestNotNull(TEXT("The screen should have a first-person material base."), ControlTool->FunctionDisplayMaterialBase1P.Get());
	bPassed &= TestNotNull(TEXT("The rocker should have a first-person material."), ControlTool->RockerMaterial1P.Get());
	bPassed &= TestNotNull(TEXT("The zap should have a first-person material."), ControlTool->ZapMaterial1P.Get());
	bPassed &= TestNotNull(TEXT("The control tool should own a static-mesh body."), ToolBody);
	bPassed &= TestNotNull(TEXT("The control tool should own a separately rotatable selector knob."), SelectorKnob);
	const double ExpectedSlots[] = {0.0, -27.8, -49.9, -75.2, -103.0, -125.4, -164.3, -195.4, -222.6, -257.1, -285.1, -310.5, -332.8};
	for (int32 Slot = 0; Slot < UE_ARRAY_COUNT(ExpectedSlots); ++Slot)
	{
		FRotator Rotation;
		bPassed &= TestTrue(TEXT("Measured selector slot exists."), APathFinderControlTool::TryGetSelectorSlotRotation(Slot, Rotation));
		bPassed &= TestEqual(TEXT("Measured selector slot angle."), Rotation, FRotator(ExpectedSlots[Slot], 0.0, 0.0));
	}
	FRotator InvalidSlot;
	bPassed &= TestFalse(TEXT("A negative selector slot is invalid."), APathFinderControlTool::TryGetSelectorSlotRotation(-1, InvalidSlot));
	bPassed &= TestFalse(TEXT("A selector slot beyond the dial is invalid."), APathFinderControlTool::TryGetSelectorSlotRotation(UE_ARRAY_COUNT(ExpectedSlots), InvalidSlot));
	const UEnum* ModeEnum = StaticEnum<EPathFinderControlMode>();
	TSet<uint8> CanonicalModes;
	if (ModeEnum != nullptr)
	{
		for (int32 EnumIndex = 0; EnumIndex < ModeEnum->NumEnums(); ++EnumIndex)
		{
			const int64 ModeValue = ModeEnum->GetValueByIndex(EnumIndex);
			if (ModeValue != static_cast<int64>(EPathFinderControlMode::TrafficLoad)
				&& ModeValue != static_cast<int64>(EPathFinderControlMode::NetworkUsage)
				&& ModeValue != ModeEnum->GetMaxEnumValue())
			{
				CanonicalModes.Add(static_cast<uint8>(ModeValue));
			}
		}
	}
	bPassed &= TestTrue(TEXT("The selector mode enum should be reflected."), ModeEnum != nullptr);
	const uint8 ExpectedSerializedIds[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
	const EPathFinderControlMode SerializedModes[] = {EPathFinderControlMode::Off, EPathFinderControlMode::TrafficLoad, EPathFinderControlMode::NetworkUsage, EPathFinderControlMode::ReplaceStation, EPathFinderControlMode::RouteMaintenance, EPathFinderControlMode::LocateVehicles, EPathFinderControlMode::NetworkTraffic, EPathFinderControlMode::MendRoute, EPathFinderControlMode::LocateStation, EPathFinderControlMode::PipeXRay};
	for (int32 ModeIndex = 0; ModeIndex < UE_ARRAY_COUNT(ExpectedSerializedIds); ++ModeIndex)
	{
		bPassed &= TestEqual(TEXT("Serialized control mode IDs remain stable."), static_cast<uint8>(SerializedModes[ModeIndex]), ExpectedSerializedIds[ModeIndex]);
	}

	TSet<uint8> VisitedModes;
	EPathFinderControlMode CurrentMode = EPathFinderControlMode::Off;
	for (int32 Slot = 0; Slot < CanonicalModes.Num(); ++Slot)
	{
		const uint8 ModeId = static_cast<uint8>(CurrentMode);
		bPassed &= TestTrue(TEXT("Dial cycling should visit each canonical mode once."), CanonicalModes.Contains(ModeId) && !VisitedModes.Contains(ModeId));
		VisitedModes.Add(ModeId);
		FRotator ExpectedRotation;
		bPassed &= TestTrue(TEXT("Each dial mode should have a corresponding physical slot."), APathFinderControlTool::TryGetSelectorSlotRotation(Slot, ExpectedRotation));
		bPassed &= TestEqual(TEXT("Dial cycling should use the calibrated slot for each row."), APathFinderControlTool::CalculateSelectorKnobRotation(CurrentMode), ExpectedRotation);
		ControlTool->SelectedControlMode = CurrentMode;
		bPassed &= TestFalse(TEXT("Every dial mode should have a visible label."), ControlTool->GetControlModeName().IsEmpty());
		bPassed &= TestFalse(TEXT("Every dial mode should have visible display text."), ControlTool->GetControlModeDisplayText().IsEmpty());
		ControlTool->ServerSetControlMode_Implementation(CurrentMode);
		bPassed &= TestTrue(TEXT("Server validation should accept every canonical mode."), ControlTool->ServerValidatedControlMode == CurrentMode);
		CurrentMode = APathFinderControlTool::NextControlMode(CurrentMode);
	}
	bPassed &= TestEqual(TEXT("The cycle should cover all canonical modes."), VisitedModes.Num(), CanonicalModes.Num());
	bPassed &= TestTrue(TEXT("The cycle wraps to the Off home position."), CurrentMode == EPathFinderControlMode::Off);
	bPassed &= TestTrue(TEXT("Legacy traffic shares the network traffic rotation."), APathFinderControlTool::CalculateSelectorKnobRotation(EPathFinderControlMode::TrafficLoad) == APathFinderControlTool::CalculateSelectorKnobRotation(EPathFinderControlMode::NetworkTraffic));
	bPassed &= TestTrue(TEXT("Legacy network shares the network traffic rotation."), APathFinderControlTool::CalculateSelectorKnobRotation(EPathFinderControlMode::NetworkUsage) == APathFinderControlTool::CalculateSelectorKnobRotation(EPathFinderControlMode::NetworkTraffic));
	bPassed &= TestTrue(TEXT("Legacy traffic advances to the same successor as network traffic."), APathFinderControlTool::NextControlMode(EPathFinderControlMode::TrafficLoad) == APathFinderControlTool::NextControlMode(EPathFinderControlMode::NetworkTraffic));
	bPassed &= TestTrue(TEXT("Legacy network advances to the same successor as network traffic."), APathFinderControlTool::NextControlMode(EPathFinderControlMode::NetworkUsage) == APathFinderControlTool::NextControlMode(EPathFinderControlMode::NetworkTraffic));
	bPassed &= TestEqual(TEXT("Off preserves the authored home detent."), APathFinderControlTool::CalculateSelectorKnobRotation(EPathFinderControlMode::Off), FRotator::ZeroRotator);
	ControlTool->SelectedControlMode = EPathFinderControlMode::TrafficLoad;
	const FText NetworkTrafficName = ControlTool->GetControlModeName();
	const FText NetworkTrafficDisplay = ControlTool->GetControlModeDisplayText();
	ControlTool->SelectedControlMode = EPathFinderControlMode::NetworkUsage;
	bPassed &= TestTrue(TEXT("Legacy aliases share the canonical mode name."), ControlTool->GetControlModeName().EqualTo(NetworkTrafficName));
	bPassed &= TestTrue(TEXT("Legacy aliases share the canonical display text."), ControlTool->GetControlModeDisplayText().EqualTo(NetworkTrafficDisplay));
	bPassed &= TestTrue(TEXT("Invalid modes return to Off."), APathFinderControlTool::NextControlMode(static_cast<EPathFinderControlMode>(255)) == EPathFinderControlMode::Off);
	bPassed &= TestEqual(TEXT("Unknown modes use the home selector rotation."), APathFinderControlTool::CalculateSelectorKnobRotation(static_cast<EPathFinderControlMode>(255)), FRotator::ZeroRotator);
	ControlTool->SelectedControlMode = static_cast<EPathFinderControlMode>(255);
	bPassed &= TestTrue(TEXT("Unknown modes have no label."), ControlTool->GetControlModeName().IsEmpty());
	bPassed &= TestTrue(TEXT("Unknown modes have no display text."), ControlTool->GetControlModeDisplayText().IsEmpty());
	ControlTool->ServerSetControlMode_Implementation(EPathFinderControlMode::TrafficLoad);
	bPassed &= TestTrue(TEXT("Server validation accepts an original legacy mode ID."), ControlTool->ServerValidatedControlMode == EPathFinderControlMode::TrafficLoad);
	ControlTool->ServerSetControlMode_Implementation(static_cast<EPathFinderControlMode>(255));
	bPassed &= TestTrue(TEXT("Server validation maps an unsupported mode to Off."), ControlTool->ServerValidatedControlMode == EPathFinderControlMode::Off);
	ControlTool->SelectedControlMode = EPathFinderControlMode::Off;
	const FGuid LocatorStation(1, 2, 3, 4);
	const FGuid OtherStation(5, 6, 7, 8);
	bPassed &= TestTrue(TEXT("Repeated station visits match the selected station."), UPathFinderVehicleLocatorComponent::RouteMatches({OtherStation, LocatorStation, LocatorStation}, LocatorStation));
	bPassed &= TestFalse(TEXT("A route without the selected station does not match."), UPathFinderVehicleLocatorComponent::RouteMatches({OtherStation}, LocatorStation));
	bPassed &= TestFalse(TEXT("An invalid station cannot match."), UPathFinderVehicleLocatorComponent::RouteMatches({FGuid()}, FGuid()));
	bPassed &= TestTrue(TEXT("A split intent accepts a finite distance away from both endpoints."), APathFinderControlTool::IsRouteMaintenanceSplitDistanceValid(1000.0f, 500.0f));
	bPassed &= TestFalse(TEXT("A split intent rejects the 100 cm endpoint-adjacent boundary."), APathFinderControlTool::IsRouteMaintenanceSplitDistanceValid(1000.0f, 100.0f));
	bPassed &= TestTrue(TEXT("A split intent accepts a distance beyond the endpoint tolerance."), APathFinderControlTool::IsRouteMaintenanceSplitDistanceValid(1000.0f, 200.0f));
	bPassed &= TestFalse(TEXT("A split intent rejects the opposite 100 cm endpoint-adjacent boundary."), APathFinderControlTool::IsRouteMaintenanceSplitDistanceValid(1000.0f, 900.0f));
	bPassed &= TestFalse(TEXT("A split intent rejects a non-finite distance."), APathFinderControlTool::IsRouteMaintenanceSplitDistanceValid(1000.0f, std::numeric_limits<float>::infinity()));
	bPassed &= TestTrue(TEXT("A route intent accepts the submitted point on the bounded view ray."), APathFinderControlTool::IsRouteMaintenanceRayIntentWithinTolerance(FVector::ZeroVector, FVector::ForwardVector, FVector(1000.0f, 0.0f, 0.0f)));
	bPassed &= TestFalse(TEXT("A route intent rejects a submitted point outside the view corridor."), APathFinderControlTool::IsRouteMaintenanceRayIntentWithinTolerance(FVector::ZeroVector, FVector::ForwardVector, FVector(1000.0f, 201.0f, 0.0f)));
	bPassed &= TestFalse(TEXT("A route intent rejects a submitted point beyond its maximum range."), APathFinderControlTool::IsRouteMaintenanceRayIntentWithinTolerance(FVector::ZeroVector, FVector::ForwardVector, FVector(20001.0f, 0.0f, 0.0f)));
	bPassed &= TestEqual(TEXT("A retained route join remains a merge without Shift."), APathFinderControlTool::SelectRouteMaintenanceTargetKind(false, false, true, false), APathFinderControlTool::ERouteMaintenanceTargetKind::Merge);
	bPassed &= TestEqual(TEXT("A closest endpoint remains a merge without Shift."), APathFinderControlTool::SelectRouteMaintenanceTargetKind(false, true, false, true), APathFinderControlTool::ERouteMaintenanceTargetKind::Merge);
	bPassed &= TestEqual(TEXT("Shift on a green junction overrides a retained route join with Minimize."), APathFinderControlTool::SelectRouteMaintenanceTargetKind(true, true, true, false), APathFinderControlTool::ERouteMaintenanceTargetKind::Minimize);
	bPassed &= TestEqual(TEXT("Shift on a green junction overrides a closest endpoint with Minimize."), APathFinderControlTool::SelectRouteMaintenanceTargetKind(true, true, false, true), APathFinderControlTool::ERouteMaintenanceTargetKind::Minimize);
	bPassed &= TestEqual(TEXT("Shift on a clear segment rejects a retained route join."), APathFinderControlTool::SelectRouteMaintenanceTargetKind(true, false, true, false), APathFinderControlTool::ERouteMaintenanceTargetKind::None);
	bPassed &= TestEqual(TEXT("Shift on a clear segment rejects a closest endpoint."), APathFinderControlTool::SelectRouteMaintenanceTargetKind(true, false, false, true), APathFinderControlTool::ERouteMaintenanceTargetKind::None);
	bPassed &= TestEqual(TEXT("A clear segment splits without Shift."), APathFinderControlTool::SelectRouteMaintenanceTargetKind(false, false, false, false), APathFinderControlTool::ERouteMaintenanceTargetKind::Split);
	UPathFinderRouteMaintenanceTargetingComponent* const TargetingComponent = Cast<UPathFinderRouteMaintenanceTargetingComponent>(ControlTool->GetDefaultSubobjectByName(TEXT("RouteMaintenanceTargeting")));
	bPassed &= TestNotNull(TEXT("The control tool should own a route-maintenance targeting component."), TargetingComponent);
	if (TargetingComponent != nullptr)
	{
		bPassed &= TestTrue(TEXT("Route-maintenance targeting can tick."), TargetingComponent->PrimaryComponentTick.bCanEverTick);
		UPathFinderRouteMaintenanceTargetingComponent* const MutableTargetingComponent = NewObject<UPathFinderRouteMaintenanceTargetingComponent>(GetTransientPackage());
		bPassed &= TestNotNull(TEXT("A mutable route-maintenance targeting component should be created for lifecycle checks."), MutableTargetingComponent);
		if (MutableTargetingComponent != nullptr)
		{
			MutableTargetingComponent->BeginTargeting();
			bPassed &= TestTrue(TEXT("Route-maintenance targeting begins without an initial path target."), MutableTargetingComponent->IsTargetingActive());
			bPassed &= TestTrue(TEXT("Route-maintenance targeting enables its component tick."), MutableTargetingComponent->IsComponentTickEnabled());
			MutableTargetingComponent->EndTargeting();
			bPassed &= TestFalse(TEXT("Route-maintenance targeting ends by disabling its own lifecycle."), MutableTargetingComponent->IsTargetingActive());
			bPassed &= TestFalse(TEXT("Route-maintenance targeting disables its component tick when it ends."), MutableTargetingComponent->IsComponentTickEnabled());
		}
	}
	bPassed &= TestTrue(TEXT("A pending station replacement keeps the actor tick enabled until its batch completes."), APathFinderControlTool::ShouldKeepControlToolTickEnabled(false, true));
	bPassed &= TestFalse(TEXT("The actor tick stops when no station tracking or batch work remains."), APathFinderControlTool::ShouldKeepControlToolTickEnabled(false, false));
	ControlTool->SelectedControlMode = EPathFinderControlMode::RouteMaintenance;
	ControlTool->RouteMaintenanceTarget = APathFinderControlTool::FRouteMaintenanceTarget();
	bPassed &= TestEqual(TEXT("Route maintenance keeps its mode name before a valid path target exists."), ControlTool->GetControlModeDisplayText().ToString(), FString(TEXT("ROUTE\nMAINTENANCE")));
	ControlTool->RouteMaintenanceTarget.Kind = APathFinderControlTool::ERouteMaintenanceTargetKind::Split;
	bPassed &= TestEqual(TEXT("Route maintenance keeps its mode name for a split target."), ControlTool->GetControlModeDisplayText().ToString(), FString(TEXT("ROUTE\nMAINTENANCE")));
	ControlTool->RouteMaintenanceTarget.Kind = APathFinderControlTool::ERouteMaintenanceTargetKind::Merge;
	bPassed &= TestEqual(TEXT("Route maintenance keeps its mode name for a merge target."), ControlTool->GetControlModeDisplayText().ToString(), FString(TEXT("ROUTE\nMAINTENANCE")));
	ControlTool->RouteMaintenanceStatus = FText::FromString(TEXT("ROUTE UPDATED"));
	bPassed &= TestEqual(TEXT("Route maintenance status does not replace the mode name."), ControlTool->GetControlModeDisplayText().ToString(), FString(TEXT("ROUTE\nMAINTENANCE")));
	const FGuid RequestId = FGuid::NewGuid();
	ControlTool->CurrentRouteMaintenanceRequestId = RequestId;
	ControlTool->ClientReceiveRouteMaintenanceResult_Implementation(
		true,
		static_cast<uint8>(EPathFinderRouteMaintenanceStatus::SplitUpdated),
		FString(), RequestId);
	bPassed &= TestTrue(TEXT("A split result displays success."), ControlTool->bRouteMaintenanceSucceeded && !ControlTool->bRouteMaintenanceBusy);
	ControlTool->ClientReceiveRouteMaintenanceResult_Implementation(
		true,
		static_cast<uint8>(EPathFinderRouteMaintenanceStatus::MinimizeUpdated),
		FString(), RequestId);
	bPassed &= TestTrue(TEXT("A minimize result displays success."), ControlTool->bRouteMaintenanceSucceeded && !ControlTool->bRouteMaintenanceBusy);
	ControlTool->SelectedControlMode = EPathFinderControlMode::LocateStation;
	bPassed &= TestEqual(TEXT("Locate Station retains its function title."), ControlTool->GetControlModeDisplayText().ToString(), FString(TEXT("LOCATE\nSTATION")));
	ControlTool->SelectedControlMode = EPathFinderControlMode::PipeXRay;
	bPassed &= TestEqual(TEXT("Pipe X-ray has its two-line dial label."), ControlTool->GetControlModeDisplayText().ToString(), FString(TEXT("PIPE\nX-RAY")));
	bPassed &= TestEqual(TEXT("Pipe X-ray has its localized mode name."), ControlTool->GetControlModeName().ToString(), FString(TEXT("Pipe X-ray")));
	ControlTool->SelectedControlMode = EPathFinderControlMode::MendRoute;
	bPassed &= TestEqual(TEXT("Mend retains its mode title."), ControlTool->GetControlModeDisplayText().ToString(), FString(TEXT("MEND\nROUTE")));
	ControlTool->ClientReceiveRouteMaintenanceResult_Implementation(true, static_cast<uint8>(EPathFinderRouteMaintenanceStatus::MendRevalidationQueued), FString(), RequestId);
	bPassed &= TestTrue(TEXT("A queued mend displays success."), ControlTool->bRouteMaintenanceSucceeded && !ControlTool->bRouteMaintenanceBusy);
	ControlTool->ClientReceiveRouteMaintenanceResult_Implementation(true, static_cast<uint8>(EPathFinderRouteMaintenanceStatus::MendGradeMismatchRevalidationQueued), FString(), RequestId);
	bPassed &= TestTrue(TEXT("A grade mismatch reports the queued recheck truthfully."), ControlTool->bRouteMaintenanceSucceeded && ControlTool->RouteMaintenanceStatus.ToString() == TEXT("Recheck queued"));
	ControlTool->ClientReceiveRouteMaintenanceResult_Implementation(true, static_cast<uint8>(EPathFinderRouteMaintenanceStatus::MendStraightenedAndQueued), FString(), RequestId);
	bPassed &= TestTrue(TEXT("A straightened mend displays success."), ControlTool->bRouteMaintenanceSucceeded && !ControlTool->bRouteMaintenanceBusy);
	ControlTool->ClientReceiveRouteMaintenanceResult_Implementation(false, static_cast<uint8>(EPathFinderRouteMaintenanceStatus::RouteOccupiedAfterPartialMinimize), FString(), RequestId);
	bPassed &= TestTrue(TEXT("A partial update with traffic displays busy."), ControlTool->bRouteMaintenanceBusy);
	ControlTool->ClientReceiveRouteMaintenanceResult_Implementation(false, static_cast<uint8>(EPathFinderRouteMaintenanceStatus::RouteOccupied), FString(), RequestId);
	bPassed &= TestTrue(TEXT("An occupied path displays busy."), ControlTool->bRouteMaintenanceBusy);
	ControlTool->ClientReceiveRouteMaintenanceResult_Implementation(false, static_cast<uint8>(EPathFinderRouteMaintenanceStatus::Rejected), FString(), FGuid::NewGuid());
	bPassed &= TestTrue(TEXT("A stale result does not replace busy feedback."), ControlTool->bRouteMaintenanceBusy);
	ControlTool->ClientReceiveRouteMaintenanceResult_Implementation(false, static_cast<uint8>(EPathFinderRouteMaintenanceStatus::Rejected), FString(), RequestId);
	bPassed &= TestTrue(TEXT("A rejected action displays failure."), !ControlTool->bRouteMaintenanceSucceeded && !ControlTool->bRouteMaintenanceBusy && !ControlTool->RouteMaintenanceStatus.IsEmpty());
	bPassed &= TestEqual(TEXT("Mend keeps its title after an outcome."), ControlTool->GetControlModeDisplayText().ToString(), FString(TEXT("MEND\nROUTE")));
	ControlTool->RouteMaintenanceStatus = FText::GetEmpty();
	ControlTool->SelectedControlMode = EPathFinderControlMode::Off;
	ControlTool->RouteMaintenanceTarget = APathFinderControlTool::FRouteMaintenanceTarget();
	uint8 ZeroSegments[4];
	APathFinderControlTool::EncodeNumericDisplayValue(0, ZeroSegments);
	bPassed &= TestEqual(TEXT("Zero should illuminate every segment except the middle bar."), ZeroSegments[0], static_cast<uint8>(0x3F));
	ControlTool->SetNumericDisplayValue(42);
	bPassed &= TestEqual(TEXT("The numeric display stores a normal four-position value for repaint."), ControlTool->NumericDisplayValue, 42);
	uint8 FortyTwoSegments[4];
	APathFinderControlTool::EncodeNumericDisplayValue(ControlTool->NumericDisplayValue, FortyTwoSegments);
	bPassed &= TestEqual(TEXT("Forty-two should encode the last two seven-segment positions."), FortyTwoSegments[2], static_cast<uint8>(0x66));
	bPassed &= TestEqual(TEXT("Forty-two should encode the final seven-segment position."), FortyTwoSegments[3], static_cast<uint8>(0x5B));
	ControlTool->SetNumericDisplayValue(-42);
	bPassed &= TestEqual(TEXT("Negative values reserve the first numeric position for a minus segment."), ControlTool->NumericDisplayValue, -42);
	uint8 NegativeSegments[4];
	APathFinderControlTool::EncodeNumericDisplayValue(ControlTool->NumericDisplayValue, NegativeSegments);
	bPassed &= TestEqual(TEXT("Negative values render a seven-segment minus bar instead of font glyphs."), NegativeSegments[0], static_cast<uint8>(0x40));
	ControlTool->SetNumericDisplayValue(10000);
	bPassed &= TestEqual(TEXT("Numeric overflow clamps to the four-digit maximum."), ControlTool->NumericDisplayValue, 9999);
	ControlTool->SetNumericDisplayValue(-1000);
	bPassed &= TestEqual(TEXT("Negative overflow clamps to a minus and three digits."), ControlTool->NumericDisplayValue, -999);
	bPassed &= TestNull(TEXT("No hidden legacy alignment root should remain."), LegacyAlignmentRoot);
	bPassed &= TestNotNull(TEXT("The separately animated parts should retain the authored grip frame."), AuthoredGripAlignment);
	if (ToolBody != nullptr)
	{
		bPassed &= TestEqual(TEXT("The runtime mesh component should be the PathFinder-owned ToolBody subobject."), ToolBody->GetFName(), FName(TEXT("ToolBody")));
		bPassed &= TestTrue(TEXT("The control-tool body should use the user-approved authored location."), ToolBody->GetRelativeLocation().Equals(FVector(-5.0, 1.0, -2.0)));
		bPassed &= TestTrue(TEXT("The control-tool body should use the user-approved authored orientation."), ToolBody->GetRelativeRotation().Equals(FRotator(-4.0, -82.0, -12.0)));
		bPassed &= TestTrue(TEXT("The control-tool body should use the user-approved authored scale."), ToolBody->GetRelativeScale3D().Equals(FVector(1.9)));
	}
	const UStaticMesh* ToolMesh = ToolBody != nullptr ? ToolBody->GetStaticMesh().Get() : nullptr;
	bPassed &= TestNotNull(TEXT("The control tool should assign the composed runtime mesh."), ToolMesh);
	if (ToolBody != nullptr && ToolBody->GetStaticMesh() != nullptr)
	{
		const double LargestBodyDimension = ToolBody->GetStaticMesh()->GetBoundingBox().GetSize().GetMax();
		bPassed &= TestTrue(TEXT("The exported body should fit within the requested hand-sized envelope."), LargestBodyDimension >= 9.0 && LargestBodyDimension <= 12.0);
		bPassed &= TestEqual(TEXT("The control tool should use the composed PathFinder mesh."), ToolBody->GetStaticMesh()->GetPathName(), FString(TEXT("/PathFinder2/SM_PathFinderControlTool.SM_PathFinderControlTool")));
		const int32 ScreenMaterialIndex = ToolBody->GetStaticMesh()->GetMaterialIndex(TEXT("PF_FunctionDisplay_RuntimeScreen"));
		bPassed &= TestTrue(TEXT("The composed PathFinder mesh should expose a dedicated runtime screen material slot."), ScreenMaterialIndex != INDEX_NONE);
		if (ScreenMaterialIndex != INDEX_NONE)
		{
			const UMaterialInterface* ScreenMaterial = ToolBody->GetMaterial(ScreenMaterialIndex);
			bPassed &= TestNotNull(TEXT("The runtime screen slot should have a material."), ScreenMaterial);
			if (ScreenMaterial != nullptr)
			{
				bPassed &= TestEqual(TEXT("The runtime screen should use the PathFinder-owned display material."), ScreenMaterial->GetPathName(), FString(TEXT("/PathFinder2/M_PathFinderTool_FunctionDisplay.M_PathFinderTool_FunctionDisplay")));
			}
		}
	}
	bPassed &= TestNull(TEXT("The mode label should be painted into the mesh screen instead of floating above the tool."), FloatingText);
	bPassed &= TestNotNull(TEXT("The control tool should own a separate animatable rocker mesh."), RockerSwitch);
	bPassed &= TestNotNull(TEXT("The rocker should use a dedicated top-edge hinge."), RockerHinge);
	bPassed &= TestNotNull(TEXT("The control tool should own a reusable zap arc component."), ZapArc);
	if (ToolBody != nullptr && AuthoredGripAlignment != nullptr)
	{
		bPassed &= TestTrue(TEXT("The authored grip frame should remain below ToolBody."), AuthoredGripAlignment->GetAttachParent() == ToolBody);
		const FTransform ScannerComponentTransform(FRotator(0.0, -90.0, 0.0), FVector::ZeroVector, FVector::OneVector);
		const FTransform AuthoredGripTransform(FRotator(-30.0, 90.0, 0.0), FVector(2.42, 1.08, 1.02), FVector(0.72));
		const FTransform ExpectedGripAlignment = AuthoredGripTransform.GetRelativeTransform(ScannerComponentTransform);
		bPassed &= TestTrue(TEXT("The animated parts should retain the hand-sized authored grip alignment below ToolBody."), AuthoredGripAlignment->GetRelativeTransform().Equals(ExpectedGripAlignment, 0.001));
	}
	if (AuthoredGripAlignment != nullptr && RockerHinge != nullptr && RockerSwitch != nullptr)
	{
		bPassed &= TestTrue(TEXT("The rocker hinge should follow ToolBody through the authored grip frame."), RockerHinge->GetAttachParent() == AuthoredGripAlignment);
		bPassed &= TestTrue(TEXT("The rocker mesh should swing below the dedicated hinge."), RockerSwitch->GetAttachParent() == RockerHinge);
		const FVector ExpectedHingeLocation = FVector(-2.734578, 0.0, 1.80) + FRotator(4.801803, 0.0, 0.0).RotateVector(FVector(0.281381, 0.0, 1.075));
		bPassed &= TestTrue(TEXT("The rocker hinge should use the inward-seated upper-edge position."), RockerHinge->GetRelativeLocation().Equals(ExpectedHingeLocation, 0.001));
		bPassed &= TestTrue(TEXT("The rocker hinge should retain the neutral authored angle."), RockerHinge->GetRelativeRotation().Equals(FRotator(4.801803, 0.0, 0.0), 0.001));
		bPassed &= TestTrue(TEXT("The rocker mesh origin should be offset from the actual upper-edge axis."), RockerSwitch->GetRelativeLocation().Equals(FVector(-0.281381, 0.0, -1.075), 0.001));
		bPassed &= TestTrue(TEXT("The rocker mesh should not add a second rotation below the hinge."), RockerSwitch->GetRelativeRotation().IsNearlyZero());
	}
	if (AuthoredGripAlignment != nullptr && ZapArc != nullptr)
	{
		bPassed &= TestTrue(TEXT("The zap should follow ToolBody through the authored grip frame."), ZapArc->GetAttachParent() == AuthoredGripAlignment);
	}
	if (RockerSwitch != nullptr && RockerSwitch->GetStaticMesh() != nullptr)
	{
		bPassed &= TestEqual(TEXT("The rocker component should use the separated runtime rocker mesh."), RockerSwitch->GetStaticMesh()->GetPathName(), FString(TEXT("/PathFinder2/SM_PathFinderControlTool_Rocker.SM_PathFinderControlTool_Rocker")));
	}
	if (ZapArc != nullptr)
	{
		bPassed &= TestFalse(TEXT("The zap arc should remain hidden until a primary-fire event."), ZapArc->IsVisible());
	}
	const UClass* BlueprintEquipmentClass = LoadClass<APathFinderControlTool>(
		nullptr,
		TEXT("/PathFinder2/BP_PathFinderControlTool.BP_PathFinderControlTool_C"));
	const APathFinderControlTool* BlueprintEquipmentDefault = BlueprintEquipmentClass != nullptr
		? BlueprintEquipmentClass->GetDefaultObject<APathFinderControlTool>()
		: nullptr;
	bPassed &= TestNotNull(TEXT("The PathFinder equipment Blueprint should load for material-contract validation."), BlueprintEquipmentDefault);
	if (BlueprintEquipmentDefault != nullptr)
	{
		bPassed &= TestEqual(TEXT("The generated equipment should use the Object Scanner's generic one-hand family value."), BlueprintEquipmentDefault->GetArmsAnimation(), EArmEquipment::AE_Generic1Hand);
	}
	auto TestFirstPersonMaterialEntry = [this, BlueprintEquipmentDefault, &bPassed](const FName ComponentName, const int32 ExpectedMaterialCount)
	{
		const FFirstPersonMaterialArray* Entry = BlueprintEquipmentDefault != nullptr
			? BlueprintEquipmentDefault->mComponentNameToFirstPersonMaterials.Find(ComponentName)
			: nullptr;
		bPassed &= TestNotNull(*FString::Printf(TEXT("%s should have a complete first-person material entry."), *ComponentName.ToString()), Entry);
		if (Entry != nullptr)
		{
			bPassed &= TestEqual(*FString::Printf(TEXT("%s should map every material slot."), *ComponentName.ToString()), Entry->FirstPersonMaterials.Num(), ExpectedMaterialCount);
			for (const UMaterialInterface* Material : Entry->FirstPersonMaterials)
			{
				bPassed &= TestNotNull(*FString::Printf(TEXT("%s should not contain a null first-person material."), *ComponentName.ToString()), Material);
				if (Material != nullptr)
				{
					bPassed &= TestTrue(*FString::Printf(TEXT("%s should use an instance of the shared switchable material."), *ComponentName.ToString()), Material->IsA<UMaterialInstance>());
				}
			}
		}
	};
	TestFirstPersonMaterialEntry(TEXT("ToolBody"), 5);
	TestFirstPersonMaterialEntry(TEXT("RockerSwitch"), 1);
	TestFirstPersonMaterialEntry(TEXT("ZapArc0"), 1);
	TestFirstPersonMaterialEntry(TEXT("ZapArc1"), 1);
	TestFirstPersonMaterialEntry(TEXT("ZapArc2"), 1);
	const FFirstPersonMaterialArray* BodyEntry = BlueprintEquipmentDefault != nullptr
		? BlueprintEquipmentDefault->mComponentNameToFirstPersonMaterials.Find(TEXT("ToolBody"))
		: nullptr;
	if (ToolMesh != nullptr && BodyEntry != nullptr)
	{
		const TMap<FName, FString> ExpectedMaterialBySlot{
			{TEXT("M_PathFinderTool_AtlasA"), TEXT("/PathFinder2/M_PathFinderTool_AtlasA_1P.M_PathFinderTool_AtlasA_1P")},
			{TEXT("M_PathFinderTool_AtlasB"), TEXT("/PathFinder2/M_PathFinderTool_AtlasB_1P.M_PathFinderTool_AtlasB_1P")},
			{TEXT("PF_FunctionDisplay_SmokedGlass"), TEXT("/PathFinder2/PF_FunctionDisplay_SmokedGlass_1P.PF_FunctionDisplay_SmokedGlass_1P")},
			{TEXT("PF_FunctionDisplay_RuntimeScreen"), TEXT("/PathFinder2/M_PathFinderTool_FunctionDisplay_1P.M_PathFinderTool_FunctionDisplay_1P")},
			{TEXT("PF_NumericDisplay_RuntimeScreen"), TEXT("/PathFinder2/M_PathFinderTool_NumericDisplay_1P.M_PathFinderTool_NumericDisplay_1P")}};
		const TArray<FStaticMaterial>& StaticMaterials = ToolMesh->GetStaticMaterials();
		for (int32 MaterialIndex = 0; MaterialIndex < StaticMaterials.Num(); ++MaterialIndex)
		{
			const FName SlotName = StaticMaterials[MaterialIndex].MaterialSlotName;
			const FString* ExpectedMaterial = ExpectedMaterialBySlot.Find(SlotName);
			bPassed &= TestNotNull(*FString::Printf(TEXT("%s should be a recognized semantic body slot."), *SlotName.ToString()), ExpectedMaterial);
			if (ExpectedMaterial != nullptr && BodyEntry->FirstPersonMaterials.IsValidIndex(MaterialIndex))
			{
				bPassed &= TestEqual(
					*FString::Printf(TEXT("%s should resolve its named first-person material regardless of slot index."), *SlotName.ToString()),
					BodyEntry->FirstPersonMaterials[MaterialIndex]->GetPathName(),
					*ExpectedMaterial);
			}
		}
	}
	return bPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderControlToolScreenLayoutTest, "PathFinder.ControlTool.ScreenLayout", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderControlToolScreenLayoutTest::RunTest(const FString& Parameters)
{
	bool bPassed = true;
	const FVector2D SmallRenderTargetSize(512.0, 512.0);
	const FVector2D LargeRenderTargetSize(1024.0, 1024.0);
	const FVector2D ShortLabelExtent(180.0, 80.0);
	const FVector2D LongLabelExtent(900.0, 220.0);
	const FVector2D TallLabelExtent(220.0, 1200.0);
	const FVector2D ExpectedVisibleCenter(0.5, 0.5);
	const FVector2D VisibleSafeSize(0.6099585, 0.9889503);

	const float SmallScale = APathFinderControlTool::CalculateVisibleScreenTextScale(SmallRenderTargetSize, ShortLabelExtent);
	const FVector2D SmallPosition = APathFinderControlTool::CalculateCenteredScreenTextPosition(SmallRenderTargetSize, ShortLabelExtent * SmallScale);
	const FVector2D SmallCenter = (SmallPosition + ShortLabelExtent * SmallScale * 0.5) / SmallRenderTargetSize;

	const float LargeScale = APathFinderControlTool::CalculateVisibleScreenTextScale(LargeRenderTargetSize, ShortLabelExtent);
	const FVector2D LargePosition = APathFinderControlTool::CalculateCenteredScreenTextPosition(LargeRenderTargetSize, ShortLabelExtent * LargeScale);
	const FVector2D LargeCenter = (LargePosition + ShortLabelExtent * LargeScale * 0.5) / LargeRenderTargetSize;

	const float LongScale = APathFinderControlTool::CalculateVisibleScreenTextScale(LargeRenderTargetSize, LongLabelExtent);
	const FVector2D LongPosition = APathFinderControlTool::CalculateCenteredScreenTextPosition(LargeRenderTargetSize, LongLabelExtent * LongScale);
	const FVector2D LongCenter = (LongPosition + LongLabelExtent * LongScale * 0.5) / LargeRenderTargetSize;
	const float TallScale = APathFinderControlTool::CalculateVisibleScreenTextScale(LargeRenderTargetSize, TallLabelExtent);
	const FVector2D TallPosition = APathFinderControlTool::CalculateCenteredScreenTextPosition(LargeRenderTargetSize, TallLabelExtent * TallScale);
	const FVector2D TallCenter = (TallPosition + TallLabelExtent * TallScale * 0.5) / LargeRenderTargetSize;
	const float ExpectedLongScale = FMath::Min(1.0f, FMath::Min(VisibleSafeSize.X * LargeRenderTargetSize.X / LongLabelExtent.X, VisibleSafeSize.Y * LargeRenderTargetSize.Y / LongLabelExtent.Y));
	const float ExpectedTallScale = FMath::Min(1.0f, FMath::Min(VisibleSafeSize.X * LargeRenderTargetSize.X / TallLabelExtent.X, VisibleSafeSize.Y * LargeRenderTargetSize.Y / TallLabelExtent.Y));
	const float ReferenceScale = APathFinderControlTool::CalculateVisibleScreenTextScale(SmallRenderTargetSize, FVector2D(500.0, 260.0));
	const float ShortLineScale = APathFinderControlTool::CalculateFunctionDisplayLineScale(SmallRenderTargetSize, 200.0f, ReferenceScale);
	const float LongLineScale = APathFinderControlTool::CalculateFunctionDisplayLineScale(SmallRenderTargetSize, 1000.0f, ReferenceScale);
	const FVector2D OneLineExtent(200.0, 125.0);
	const FVector2D TwoLineExtent(1000.0, 260.0);
	const FVector2D OneLinePosition = APathFinderControlTool::CalculateCenteredScreenTextPosition(SmallRenderTargetSize, OneLineExtent * ReferenceScale);
	const FVector2D TwoLinePosition = APathFinderControlTool::CalculateCenteredScreenTextPosition(SmallRenderTargetSize, TwoLineExtent * ReferenceScale);
	bPassed &= TestTrue(TEXT("A fitting line retains the reference title scale."), FMath::IsNearlyEqual(ShortLineScale, ReferenceScale));
	bPassed &= TestTrue(TEXT("A long line compresses horizontally to the visible width."), LongLineScale < ReferenceScale && FMath::IsNearlyEqual(1000.0 * LongLineScale, VisibleSafeSize.X * SmallRenderTargetSize.X, 0.01));
	bPassed &= TestTrue(TEXT("One-line and two-line titles share the reference center."), (OneLinePosition + OneLineExtent * ReferenceScale * 0.5).Equals(TwoLinePosition + TwoLineExtent * ReferenceScale * 0.5, 0.0001));

	bPassed &= TestTrue(TEXT("Text that fits should remain at its requested scale on a small render target."), FMath::IsNearlyEqual(SmallScale, 1.0f));
	bPassed &= TestTrue(TEXT("Text that fits should remain at its requested scale on a large render target."), FMath::IsNearlyEqual(LargeScale, 1.0f));
	bPassed &= TestTrue(TEXT("The label center should follow the Blender-derived visible opening on a small render target."), SmallCenter.Equals(ExpectedVisibleCenter, 0.0001));
	bPassed &= TestTrue(TEXT("The visible-opening center should be resolution independent."), LargeCenter.Equals(ExpectedVisibleCenter, 0.0001));
	bPassed &= TestTrue(TEXT("A long label should scale down to remain inside the visible opening."), LongScale < 1.0f);
	bPassed &= TestTrue(TEXT("A scaled long label should fit inside the bezel-visible width."), LongLabelExtent.X * LongScale / LargeRenderTargetSize.X <= VisibleSafeSize.X + KINDA_SMALL_NUMBER);
	bPassed &= TestTrue(TEXT("A scaled long label should fit inside the bezel-visible height."), LongLabelExtent.Y * LongScale / LargeRenderTargetSize.Y <= VisibleSafeSize.Y + KINDA_SMALL_NUMBER);
	bPassed &= TestTrue(TEXT("A width-constrained label should use the largest scale that fits."), FMath::IsNearlyEqual(LongScale, ExpectedLongScale));
	bPassed &= TestTrue(TEXT("A scaled long label should remain centered in the visible opening."), LongCenter.Equals(ExpectedVisibleCenter, 0.0001));
	bPassed &= TestTrue(TEXT("A height-constrained label should use the largest scale that fits."), FMath::IsNearlyEqual(TallScale, ExpectedTallScale));
	bPassed &= TestTrue(TEXT("A scaled tall label should fit inside the bezel-visible width."), TallLabelExtent.X * TallScale / LargeRenderTargetSize.X <= VisibleSafeSize.X + KINDA_SMALL_NUMBER);
	bPassed &= TestTrue(TEXT("A scaled tall label should fit inside the bezel-visible height."), TallLabelExtent.Y * TallScale / LargeRenderTargetSize.Y <= VisibleSafeSize.Y + KINDA_SMALL_NUMBER);
	bPassed &= TestTrue(TEXT("A scaled tall label should remain centered in the visible opening."), TallCenter.Equals(ExpectedVisibleCenter, 0.0001));
	return bPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderControlToolFeedbackGeometryTest, "PathFinder.ControlTool.FeedbackGeometry", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderControlToolFeedbackGeometryTest::RunTest(const FString& Parameters)
{
	bool bPassed = true;
	const FRotator NeutralRotation(4.801803, 0.0, 0.0);
	bPassed &= TestTrue(TEXT("The rocker should remain neutral at the start of the click."), APathFinderControlTool::CalculateRockerRotation(NeutralRotation, 0.0f).Equals(NeutralRotation, KINDA_SMALL_NUMBER));
	bPassed &= TestTrue(TEXT("The rocker should return to neutral at the end of the click."), APathFinderControlTool::CalculateRockerRotation(NeutralRotation, -1.0f).Equals(NeutralRotation, KINDA_SMALL_NUMBER));
	const FRotator PressedRotation = APathFinderControlTool::CalculateRockerRotation(NeutralRotation, 2.0f);
	bPassed &= TestTrue(TEXT("The rocker should clamp the pressed pose inward."), FMath::IsNearlyEqual(PressedRotation.Pitch, NeutralRotation.Pitch + 20.0f, KINDA_SMALL_NUMBER));
	const FVector LowerPeakFromHinge(-0.281381, 0.0, -2.15);
	bPassed &= TestTrue(TEXT("The pressed rocker peak should swing toward the body while the hinge remains fixed."), PressedRotation.RotateVector(LowerPeakFromHinge).X > NeutralRotation.RotateVector(LowerPeakFromHinge).X);

	const FVector Start(-0.803289, 0.094011, 7.709483);
	const FVector End(0.803289, 0.094011, 7.709483);
	FVector Location;
	FRotator Rotation;
	FVector Scale;
	APathFinderControlTool::CalculateZapSegmentTransform(Start, End, Location, Rotation, Scale);
	bPassed &= TestTrue(TEXT("A zap segment should be centered between its endpoints."), Location.Equals((Start + End) * 0.5, KINDA_SMALL_NUMBER));
	bPassed &= TestTrue(TEXT("A zap segment should retain a thin visible radius."), FMath::IsNearlyEqual(Scale.X, 0.0015) && FMath::IsNearlyEqual(Scale.Y, 0.0015));
	bPassed &= TestTrue(TEXT("A zap segment should span the complete endpoint distance."), FMath::IsNearlyEqual(Scale.Z * 100.0, FVector::Distance(Start, End)));
	return bPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderControlToolWorldRouteVisualizationModeTest, "PathFinder.ControlTool.WorldRouteVisualizationModes", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderControlToolWorldRouteVisualizationModeTest::RunTest(const FString& Parameters)
{
	using PathFinder::RouteOverlay::EPathFinderVehicleTracingMode;
	bool bPassed = true;
	bPassed &= TestEqual(
		TEXT("Off should stop the in-world vehicle tracing overlay."),
		APathFinderControlTool::GetWorldRouteVisualizationMode(EPathFinderControlMode::Off),
		EPathFinderVehicleTracingMode::Off);
	bPassed &= TestEqual(
		TEXT("Legacy Traffic Load should activate the combined overlay."),
		APathFinderControlTool::GetWorldRouteVisualizationMode(EPathFinderControlMode::TrafficLoad),
		EPathFinderVehicleTracingMode::NetworkTraffic);
	bPassed &= TestEqual(
		TEXT("Legacy Network Usage should activate the combined overlay."),
		APathFinderControlTool::GetWorldRouteVisualizationMode(EPathFinderControlMode::NetworkUsage),
		EPathFinderVehicleTracingMode::NetworkTraffic);
	bPassed &= TestEqual(
		TEXT("Network Traffic should activate the combined overlay."),
		APathFinderControlTool::GetWorldRouteVisualizationMode(EPathFinderControlMode::NetworkTraffic),
		EPathFinderVehicleTracingMode::NetworkTraffic);
	bPassed &= TestEqual(TEXT("Replace leaves the overlay off."), APathFinderControlTool::GetWorldRouteVisualizationMode(EPathFinderControlMode::ReplaceStation), EPathFinderVehicleTracingMode::Off);
	bPassed &= TestEqual(TEXT("Locate leaves the overlay off."), APathFinderControlTool::GetWorldRouteVisualizationMode(EPathFinderControlMode::LocateVehicles), EPathFinderVehicleTracingMode::Off);
	bPassed &= TestEqual(
		TEXT("Route maintenance should use native vehicle-path visualization instead of the world overlay."),
		APathFinderControlTool::GetWorldRouteVisualizationMode(EPathFinderControlMode::RouteMaintenance),
		EPathFinderVehicleTracingMode::Off);
	return bPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderControlToolReplaceStationRouteTest, "PathFinder.ControlTool.ReplaceStationRoute", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderControlToolReplaceStationRouteTest::RunTest(const FString& Parameters)
{
	const FGuid SourceStationGuid(1, 2, 3, 4);
	const FGuid DestinationStationGuid(5, 6, 7, 8);
	const FGuid UnchangedStationGuid(9, 10, 11, 12);
	TArray<FGuid> Route{SourceStationGuid, UnchangedStationGuid, SourceStationGuid, DestinationStationGuid, SourceStationGuid};

	const int32 ReplacedOccurrenceCount = APathFinderControlTool::ReplaceStationRouteOccurrences(
		Route,
		SourceStationGuid,
		DestinationStationGuid);

	bool bPassed = true;
	bPassed &= TestEqual(TEXT("All source-station visits are replaced."), ReplacedOccurrenceCount, 3);
	bPassed &= TestEqual(TEXT("Replacing stations preserves the route cardinality."), Route.Num(), 5);
	bPassed &= TestEqual(TEXT("The first source visit is replaced in place."), Route[0], DestinationStationGuid);
	bPassed &= TestEqual(TEXT("Unrelated route entries retain their position."), Route[1], UnchangedStationGuid);
	bPassed &= TestEqual(TEXT("The second source visit is replaced in place."), Route[2], DestinationStationGuid);
	bPassed &= TestEqual(TEXT("Existing destination visits retain their position."), Route[3], DestinationStationGuid);
	bPassed &= TestEqual(TEXT("The final source visit is replaced in place."), Route[4], DestinationStationGuid);

	TArray<FGuid> EmptyRoute;
	bPassed &= TestEqual(TEXT("An empty route has no station visits to replace."), APathFinderControlTool::ReplaceStationRouteOccurrences(EmptyRoute, SourceStationGuid, DestinationStationGuid), 0);

	TArray<FGuid> UnmatchedRoute{UnchangedStationGuid};
	bPassed &= TestEqual(TEXT("A route without the source station remains unchanged."), APathFinderControlTool::ReplaceStationRouteOccurrences(UnmatchedRoute, SourceStationGuid, DestinationStationGuid), 0);
	bPassed &= TestEqual(TEXT("An unmatched route preserves its entry."), UnmatchedRoute[0], UnchangedStationGuid);

	TArray<FGuid> SameStationRoute{SourceStationGuid};
	bPassed &= TestEqual(TEXT("Replacing a station with itself is rejected."), APathFinderControlTool::ReplaceStationRouteOccurrences(SameStationRoute, SourceStationGuid, SourceStationGuid), 0);
	bPassed &= TestEqual(TEXT("A rejected same-station replacement preserves the route."), SameStationRoute[0], SourceStationGuid);
	return bPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderControlToolReplaceStationSelectionTest, "PathFinder.ControlTool.ReplaceStationSelection", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderControlToolReplaceStationSelectionTest::RunTest(const FString& Parameters)
{
	APathFinderControlTool* const ControlTool = GetMutableDefault<APathFinderControlTool>();
	const FGuid SourceStationGuid(13, 14, 15, 16);
	ControlTool->SelectedControlMode = EPathFinderControlMode::ReplaceStation;
	ControlTool->SelectedReplacementSourceStationGuid = SourceStationGuid;
	ControlTool->SelectedReplacementSourceStationName = FText::FromString(TEXT("Source Alpha"));

	bool bPassed = true;
	bPassed &= TestEqual(TEXT("A selected source does not replace the prominent replacement mode name."), ControlTool->GetControlModeDisplayText().ToString(), FString(TEXT("REPLACE\nSTATION")));

	ControlTool->ClearStationReplacementSelection();
	bPassed &= TestFalse(TEXT("Leaving replacement mode cancels the uncommitted source selection."), ControlTool->SelectedReplacementSourceStationGuid.IsValid());
	bPassed &= TestEqual(TEXT("Cancellation retains the prominent replacement mode name."), ControlTool->GetControlModeDisplayText().ToString(), FString(TEXT("REPLACE\nSTATION")));
	ControlTool->SelectedControlMode = EPathFinderControlMode::Off;
	return bPassed;
}

#endif
