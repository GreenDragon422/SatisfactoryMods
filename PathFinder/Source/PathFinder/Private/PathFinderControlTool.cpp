#include "PathFinderControlTool.h"
#include "PathFinderPipeXRayComponent.h"
#include "Buildables/FGBuildablePipeline.h"
#include "EngineUtils.h"
#include "PathFinderVehicleLocatorComponent.h"

#include "PathFinderRouteMaintenancePreviewComponent.h"
#include "PathFinderRouteMaintenanceTargetingComponent.h"

#include "Buildables/FGBuildableDockingStation.h"
#include "CanvasItem.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/TimelineComponent.h"
#include "Curves/CurveFloat.h"
#include "Engine/Canvas.h"
#include "Engine/CanvasRenderTarget2D.h"
#include "Engine/Font.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "FGOutlineComponent.h"
#include "FGBlueprintProxy.h"
#include "FGPlayerController.h"
#include "Components/SplineComponent.h"
#include "PathFinderRouteMaintenance.h"
#include "PathFinderRouteMaintenanceDiagnostics.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/OutputDevice.h"
#include "PathFinderModule.h"

DEFINE_LOG_CATEGORY_STATIC(LogPathFinderRouteMaintenance, Log, All);
#define PATHFINDER_ROUTE_CLICK_LOG(...) do { const FString Line = FString::Printf(__VA_ARGS__); UE_LOG(LogPathFinderRouteMaintenance, Warning, TEXT("%s"), *Line); FPathFinderRouteMaintenanceDiagnostics::RecordClickLine(Line); } while (false)
#include "Rendering/SlateRenderer.h"
#include "TimerManager.h"
#include "UI/FGGameUI.h"
#include "UObject/ConstructorHelpers.h"
#include "WheeledVehicles/FGDockingStationIdentifier.h"
#include "WheeledVehicles/FGWheeledVehicle.h"
#include "WheeledVehicles/FGVehiclePathNode.h"
#include "WheeledVehicles/FGVehiclePathSegment.h"
#include "WheeledVehicles/FGVehicleSubsystem.h"
#include "WheeledVehicles/FGWheeledVehicleIdentifier.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace PathFinder::ControlToolScreen
{
	constexpr int32 RenderTargetDimension = 512;
	constexpr int32 NumericRenderTargetDimension = 256;
	constexpr int32 FontSize = 128;
	constexpr float LineSpacing = 10.0f;
	const FVector2D VisibleSafeMinimum(0.1950207469, 0.0055248619);
	const FVector2D VisibleSafeMaximum(0.8049792531, 0.9944751381);
	const FName TextureParameterName(TEXT("Text"));
	const FLinearColor TextColor = FLinearColor::FromSRGBColor(FColor(255, 146, 32));
	const FLinearColor InactiveNumericSegmentColor = FLinearColor::FromSRGBColor(FColor(42, 13, 2));
	const TCHAR* ToolMeshPath = TEXT("/PathFinder2/SM_PathFinderControlTool.SM_PathFinderControlTool");
	const TCHAR* RockerMeshPath = TEXT("/PathFinder2/SM_PathFinderControlTool_Rocker.SM_PathFinderControlTool_Rocker");
	const TCHAR* SelectorKnobMeshPath = TEXT("/PathFinder2/SM_PathFinderControlTool_SelectorKnob.SM_PathFinderControlTool_SelectorKnob");
	const TCHAR* ZapMeshPath = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");
	const TCHAR* ZapMaterialPath = TEXT("/PathFinder2/M_PathFinderTool_Zap.M_PathFinderTool_Zap");
	const TCHAR* ToolAtlasMaterialA1PPath = TEXT("/PathFinder2/M_PathFinderTool_AtlasA_1P.M_PathFinderTool_AtlasA_1P");
	const TCHAR* ToolAtlasMaterialB1PPath = TEXT("/PathFinder2/M_PathFinderTool_AtlasB_1P.M_PathFinderTool_AtlasB_1P");
	const TCHAR* SmokedGlassMaterial1PPath = TEXT("/PathFinder2/PF_FunctionDisplay_SmokedGlass_1P.PF_FunctionDisplay_SmokedGlass_1P");
	const TCHAR* RockerMaterial1PPath = TEXT("/PathFinder2/M_PathFinderTool_Rocker_1P.M_PathFinderTool_Rocker_1P");
	const TCHAR* ZapMaterial1PPath = TEXT("/PathFinder2/M_PathFinderTool_Zap_1P.M_PathFinderTool_Zap_1P");
	const TCHAR* FirstPersonScreenMaterialPath = TEXT("/PathFinder2/M_PathFinderTool_FunctionDisplay_1P.M_PathFinderTool_FunctionDisplay_1P");
	const TCHAR* ThirdPersonScreenMaterialPath = TEXT("/PathFinder2/M_PathFinderTool_FunctionDisplay.M_PathFinderTool_FunctionDisplay");
	const TCHAR* FirstPersonNumericScreenMaterialPath = TEXT("/PathFinder2/M_PathFinderTool_NumericDisplay_1P.M_PathFinderTool_NumericDisplay_1P");
	const TCHAR* ThirdPersonNumericScreenMaterialPath = TEXT("/PathFinder2/M_PathFinderTool_NumericDisplay.M_PathFinderTool_NumericDisplay");
	const TCHAR* DescriptionFontPath = TEXT("/Game/FactoryGame/Interface/Font/DescriptionText.DescriptionText");
	constexpr float RockerPressedAngle = 20.0f;
	constexpr float ZapDuration = 0.12f;
	const FVector RockerRelativeLocation(-2.734578, 0.0, 1.80);
	const FRotator RockerRelativeRotation(4.801803, 0.0, 0.0);
	const FVector RockerTopPivot(0.281381, 0.0, 1.075);
	const FVector SelectorKnobRelativeLocation(-0.04, -0.251026, -1.91);
	const FTransform ScannerComponentTransform(FRotator(0.0, -90.0, 0.0), FVector::ZeroVector, FVector::OneVector);
	const FTransform AuthoredGripTransform(FRotator(-30.0, 90.0, 0.0), FVector(2.42, 1.08, 1.02), FVector(0.72));
	const FVector LeftProngTip(0.803289, 0.094011, 7.709483);
	const FVector RightProngTip(-0.803289, 0.094011, 7.709483);
	TSet<TWeakObjectPtr<AFGVehicleSubsystem>> ActiveStationReplacementSubsystems;

	bool IsStationReplacementValid(
		AFGVehicleSubsystem* const VehicleSubsystem,
		const FGuid& SourceStationGuid,
		const FGuid& DestinationStationGuid)
	{
		return IsValid(VehicleSubsystem)
			&& SourceStationGuid.IsValid()
			&& DestinationStationGuid.IsValid()
			&& SourceStationGuid != DestinationStationGuid
			&& IsValid(VehicleSubsystem->FindDockingStationIdentifierForPathNodeGuid(SourceStationGuid))
			&& IsValid(VehicleSubsystem->FindDockingStationIdentifierForPathNodeGuid(DestinationStationGuid));
	}

	bool TryAcquireStationReplacement(AFGVehicleSubsystem* const VehicleSubsystem)
	{
		for (auto It = ActiveStationReplacementSubsystems.CreateIterator(); It; ++It)
		{
			if (!It->IsValid())
			{
				It.RemoveCurrent();
			}
		}

		const TWeakObjectPtr<AFGVehicleSubsystem> WeakVehicleSubsystem(VehicleSubsystem);
		if (ActiveStationReplacementSubsystems.Contains(WeakVehicleSubsystem))
		{
			return false;
		}

		ActiveStationReplacementSubsystems.Add(WeakVehicleSubsystem);
		return true;
	}

	void ReleaseStationReplacement(const TWeakObjectPtr<AFGVehicleSubsystem>& VehicleSubsystem)
	{
		ActiveStationReplacementSubsystems.Remove(VehicleSubsystem);
	}
}

namespace PathFinder::ControlTool
{
	constexpr float RouteMaintenanceOutlineSampleLengthCm = 100.0f;
	constexpr int32 RouteMaintenanceOutlineMaxSamples = 256;
	bool TryGetRouteMaintenanceSplitFromViewRay(
		USplineComponent* const Spline,
		const FVector& RayStart,
		const FVector& RayDirection,
		const float MaximumRayDistance,
		float& OutSplitDistance,
		FVector& OutSplineLocation)
	{
		if (Spline == nullptr || !FMath::IsFinite(MaximumRayDistance) || MaximumRayDistance <= KINDA_SMALL_NUMBER)
		{
			return false;
		}

		const FVector NormalizedRayDirection = RayDirection.GetSafeNormal();
		const float SplineLength = Spline->GetSplineLength();
		if (NormalizedRayDirection.IsNearlyZero() || !FMath::IsFinite(SplineLength) || SplineLength <= KINDA_SMALL_NUMBER)
		{
			return false;
		}

		float NearestDistanceSquared = TNumericLimits<float>::Max();
		bool bFoundClosestPair = false;
		FVector NearestSplinePoint = FVector::ZeroVector;
		const auto ConsiderClosestPair = [&NearestDistanceSquared, &NearestSplinePoint, &bFoundClosestPair, &RayStart, &NormalizedRayDirection, MaximumRayDistance](
			const FVector& SegmentStart,
			const FVector& SegmentVector,
			const float RayDistance,
			const float SegmentAlpha)
		{
			if (!FMath::IsFinite(RayDistance) || !FMath::IsFinite(SegmentAlpha))
			{
				return;
			}

			const FVector RayPoint = RayStart + NormalizedRayDirection * FMath::Clamp(RayDistance, 0.0f, MaximumRayDistance);
			const FVector SplinePoint = SegmentStart + SegmentVector * FMath::Clamp(SegmentAlpha, 0.0f, 1.0f);
			const float DistanceSquared = FVector::DistSquared(RayPoint, SplinePoint);
			if (FMath::IsFinite(DistanceSquared) && DistanceSquared < NearestDistanceSquared)
			{
				NearestDistanceSquared = DistanceSquared;
				NearestSplinePoint = SplinePoint;
				bFoundClosestPair = true;
			}
		};

		const int32 SampleCount = FMath::Clamp(
			FMath::CeilToInt(SplineLength / RouteMaintenanceOutlineSampleLengthCm),
			1,
			RouteMaintenanceOutlineMaxSamples);
		const float SampleLength = SplineLength / static_cast<float>(SampleCount);
		const FVector RayEnd = RayStart + NormalizedRayDirection * MaximumRayDistance;
		for (int32 SampleIndex = 0; SampleIndex < SampleCount; ++SampleIndex)
		{
			const float StartDistance = static_cast<float>(SampleIndex) * SampleLength;
			const float EndDistance = FMath::Min(StartDistance + SampleLength, SplineLength);
			const FVector SegmentStart = Spline->GetLocationAtDistanceAlongSpline(StartDistance, ESplineCoordinateSpace::World);
			const FVector SegmentEnd = Spline->GetLocationAtDistanceAlongSpline(EndDistance, ESplineCoordinateSpace::World);
			const FVector SegmentVector = SegmentEnd - SegmentStart;
			const float SegmentLengthSquared = SegmentVector.SizeSquared();
			if (SegmentStart.ContainsNaN() || SegmentEnd.ContainsNaN() || !FMath::IsFinite(SegmentLengthSquared)
				|| SegmentLengthSquared <= KINDA_SMALL_NUMBER)
			{
				continue;
			}

			const FVector RayToSegmentStart = RayStart - SegmentStart;
			const float RayDotSegment = FVector::DotProduct(NormalizedRayDirection, SegmentVector);
			const float RayDotOffset = FVector::DotProduct(NormalizedRayDirection, RayToSegmentStart);
			const float SegmentDotOffset = FVector::DotProduct(SegmentVector, RayToSegmentStart);
			const float Denominator = SegmentLengthSquared - FMath::Square(RayDotSegment);
			if (FMath::Abs(Denominator) > KINDA_SMALL_NUMBER)
			{
				const float SegmentAlpha = (SegmentDotOffset - RayDotSegment * RayDotOffset) / Denominator;
				const float RayDistance = SegmentAlpha * RayDotSegment - RayDotOffset;
				if (SegmentAlpha >= 0.0f && SegmentAlpha <= 1.0f && RayDistance >= 0.0f && RayDistance <= MaximumRayDistance)
				{
					ConsiderClosestPair(SegmentStart, SegmentVector, RayDistance, SegmentAlpha);
				}
			}

			ConsiderClosestPair(SegmentStart, SegmentVector, 0.0f, FVector::DotProduct(RayStart - SegmentStart, SegmentVector) / SegmentLengthSquared);
			ConsiderClosestPair(SegmentStart, SegmentVector, MaximumRayDistance, FVector::DotProduct(RayEnd - SegmentStart, SegmentVector) / SegmentLengthSquared);
			ConsiderClosestPair(SegmentStart, SegmentVector, FVector::DotProduct(SegmentStart - RayStart, NormalizedRayDirection), 0.0f);
			ConsiderClosestPair(SegmentStart, SegmentVector, FVector::DotProduct(SegmentEnd - RayStart, NormalizedRayDirection), 1.0f);
		}

		if (!bFoundClosestPair || !FMath::IsFinite(NearestDistanceSquared))
		{
			return false;
		}

		const float InputKey = Spline->FindInputKeyClosestToWorldLocation(NearestSplinePoint);
		OutSplitDistance = FMath::Clamp(Spline->GetDistanceAlongSplineAtSplineInputKey(InputKey), 0.0f, SplineLength);
		OutSplineLocation = Spline->GetLocationAtDistanceAlongSpline(OutSplitDistance, ESplineCoordinateSpace::World);
		return FMath::IsFinite(OutSplitDistance) && !OutSplineLocation.ContainsNaN();
	}

#if WITH_DEV_AUTOMATION_TESTS
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FPathFinderControlToolRouteMaintenanceViewRaySplitTest,
		"PathFinder.ControlTool.RouteMaintenanceViewRaySplit",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

	bool FPathFinderControlToolRouteMaintenanceViewRaySplitTest::RunTest(const FString& Parameters)
	{
		USplineComponent* Spline = NewObject<USplineComponent>();
		TestNotNull(TEXT("A test spline is created"), Spline);
		if (Spline == nullptr)
		{
			return false;
		}

		Spline->ClearSplinePoints(false);
		Spline->AddSplinePoint(FVector::ZeroVector, ESplineCoordinateSpace::World, false);
		Spline->AddSplinePoint(FVector(1000.0f, 0.0f, 0.0f), ESplineCoordinateSpace::World, false);
		Spline->SetSplinePointType(0, ESplinePointType::Linear, false);
		Spline->SetSplinePointType(1, ESplinePointType::Linear, false);
		Spline->UpdateSpline();

		const FVector ViewStart(0.0f, -1000.0f, 0.0f);
		float FirstSplitDistance = 0.0f;
		FVector FirstSplineLocation = FVector::ZeroVector;
		TestTrue(
			TEXT("Aiming at the first interior point of a straight spline resolves a split"),
			TryGetRouteMaintenanceSplitFromViewRay(Spline, ViewStart, FVector(250.0f, 1000.0f, 0.0f), 2000.0f, FirstSplitDistance, FirstSplineLocation));
		TestTrue(TEXT("The first aim direction resolves the first interior split distance"), FMath::IsNearlyEqual(FirstSplitDistance, 250.0f, 1.0f));
		TestTrue(TEXT("The first aim direction resolves the first interior world location"), FirstSplineLocation.Equals(FVector(250.0f, 0.0f, 0.0f), 1.0f));

		float SecondSplitDistance = 0.0f;
		FVector SecondSplineLocation = FVector::ZeroVector;
		TestTrue(
			TEXT("Changing only the aim direction resolves the second interior split"),
			TryGetRouteMaintenanceSplitFromViewRay(Spline, ViewStart, FVector(750.0f, 1000.0f, 0.0f), 2000.0f, SecondSplitDistance, SecondSplineLocation));
		TestTrue(TEXT("The second aim direction resolves the second interior split distance"), FMath::IsNearlyEqual(SecondSplitDistance, 750.0f, 1.0f));
		TestTrue(TEXT("The second aim direction resolves the second interior world location"), SecondSplineLocation.Equals(FVector(750.0f, 0.0f, 0.0f), 1.0f));
		TestTrue(TEXT("Different aim directions produce distinct split distances"), !FMath::IsNearlyEqual(FirstSplitDistance, SecondSplitDistance, 1.0f));

		float RejectedSplitDistance = 0.0f;
		FVector RejectedSplineLocation = FVector::ZeroVector;
		TestFalse(
			TEXT("A zero-length view ray is rejected"),
			TryGetRouteMaintenanceSplitFromViewRay(Spline, ViewStart, FVector::ZeroVector, 2000.0f, RejectedSplitDistance, RejectedSplineLocation));

		USplineComponent* DegenerateSpline = NewObject<USplineComponent>();
		TestNotNull(TEXT("A degenerate test spline is created"), DegenerateSpline);
		if (DegenerateSpline == nullptr)
		{
			return false;
		}
		DegenerateSpline->ClearSplinePoints(false);
		DegenerateSpline->AddSplinePoint(FVector::ZeroVector, ESplineCoordinateSpace::World, false);
		DegenerateSpline->UpdateSpline();
		TestFalse(
			TEXT("A spline without measurable length is rejected"),
			TryGetRouteMaintenanceSplitFromViewRay(DegenerateSpline, ViewStart, FVector(0.0f, 1.0f, 0.0f), 2000.0f, RejectedSplitDistance, RejectedSplineLocation));

		return true;
	}
#endif

	constexpr uint8 SevenSegmentTop = 1 << 0;
	constexpr uint8 SevenSegmentUpperRight = 1 << 1;
	constexpr uint8 SevenSegmentLowerRight = 1 << 2;
	constexpr uint8 SevenSegmentBottom = 1 << 3;
	constexpr uint8 SevenSegmentLowerLeft = 1 << 4;
	constexpr uint8 SevenSegmentUpperLeft = 1 << 5;
	constexpr uint8 SevenSegmentMiddle = 1 << 6;

	void DrawNumericSegment(UCanvas* Canvas, const FVector2D& Position, const FVector2D& Size, const FLinearColor& Color)
	{
		FCanvasTileItem SegmentItem(Position, Size, Color);
		Canvas->DrawItem(SegmentItem);
	}

	void DrawSevenSegmentDigit(
		UCanvas* Canvas,
		const FVector2D& TopLeft,
		const float DigitWidth,
		const float DigitHeight,
		const uint8 SegmentMask)
	{
		const float SegmentThickness = FMath::Max(2.0f, DigitWidth * 0.14f);
		const float HorizontalLength = DigitWidth - SegmentThickness * 2.0f;
		const float VerticalLength = (DigitHeight - SegmentThickness * 3.0f) * 0.5f;
		const float MiddleY = TopLeft.Y + (DigitHeight - SegmentThickness) * 0.5f;
		const FLinearColor& ActiveColor = PathFinder::ControlToolScreen::TextColor;
		const FLinearColor& InactiveColor = PathFinder::ControlToolScreen::InactiveNumericSegmentColor;
		const auto SegmentColor = [SegmentMask, &ActiveColor, &InactiveColor](const uint8 Segment) -> const FLinearColor&
		{
			return (SegmentMask & Segment) != 0 ? ActiveColor : InactiveColor;
		};

		DrawNumericSegment(Canvas, FVector2D(TopLeft.X + SegmentThickness, TopLeft.Y), FVector2D(HorizontalLength, SegmentThickness), SegmentColor(SevenSegmentTop));
		DrawNumericSegment(Canvas, FVector2D(TopLeft.X + DigitWidth - SegmentThickness, TopLeft.Y + SegmentThickness), FVector2D(SegmentThickness, VerticalLength), SegmentColor(SevenSegmentUpperRight));
		DrawNumericSegment(Canvas, FVector2D(TopLeft.X + DigitWidth - SegmentThickness, MiddleY + SegmentThickness), FVector2D(SegmentThickness, VerticalLength), SegmentColor(SevenSegmentLowerRight));
		DrawNumericSegment(Canvas, FVector2D(TopLeft.X + SegmentThickness, TopLeft.Y + DigitHeight - SegmentThickness), FVector2D(HorizontalLength, SegmentThickness), SegmentColor(SevenSegmentBottom));
		DrawNumericSegment(Canvas, FVector2D(TopLeft.X, MiddleY + SegmentThickness), FVector2D(SegmentThickness, VerticalLength), SegmentColor(SevenSegmentLowerLeft));
		DrawNumericSegment(Canvas, FVector2D(TopLeft.X, TopLeft.Y + SegmentThickness), FVector2D(SegmentThickness, VerticalLength), SegmentColor(SevenSegmentUpperLeft));
		DrawNumericSegment(Canvas, FVector2D(TopLeft.X + SegmentThickness, MiddleY), FVector2D(HorizontalLength, SegmentThickness), SegmentColor(SevenSegmentMiddle));
	}
}

namespace PathFinder
{
	bool IsRouteMaintenanceEndpointContact(const FHitResult& Hit, const FVector& End)
	{
		constexpr float EndpointContactToleranceCm = 1.0f;
		return !Hit.bStartPenetrating && FVector::DistSquared(Hit.ImpactPoint, End) <= FMath::Square(EndpointContactToleranceCm);
	}

	bool IsBlueprintSelectionBounds(const FHitResult& Hit)
	{
		const AFGBlueprintProxy* Proxy = Cast<AFGBlueprintProxy>(Hit.GetActor());
		return Proxy != nullptr && Hit.GetComponent() != nullptr && Hit.GetComponent() == Proxy->GetBoundingBox();
	}

	bool TraceRouteMaintenanceVisibility(const UWorld* World, FHitResult& OutHit, const FVector& Start, const FVector& End,
		FCollisionQueryParams QueryParameters, bool bLogClick)
	{
		TSet<const UPrimitiveComponent*> IgnoredBounds;
		while (World->LineTraceSingleByChannel(OutHit, Start, End, ECC_Visibility, QueryParameters))
		{
			if (!IsBlueprintSelectionBounds(OutHit))
			{
				return !IsRouteMaintenanceEndpointContact(OutHit, End);
			}
			const UPrimitiveComponent* Component = OutHit.GetComponent();
			if (IgnoredBounds.Contains(Component))
			{
				if (bLogClick) PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] branch=duplicate-ignored-blueprint-bounds actor=%s component=%s"), *GetNameSafe(OutHit.GetActor()), *GetNameSafe(Component));
				return true;
			}
			if (bLogClick) PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] ignored-blueprint-bounds visibility actor=%s component=%s point=%s"), *GetNameSafe(OutHit.GetActor()), *GetNameSafe(Component), *OutHit.ImpactPoint.ToString());
			IgnoredBounds.Add(Component);
			QueryParameters.AddIgnoredComponent(Component);
		}
		return false;
	}

#if WITH_DEV_AUTOMATION_TESTS
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FPathFinderControlToolRouteMaintenanceEndpointContactTest,
		"PathFinder.ControlTool.RouteMaintenanceEndpointContact",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

	bool FPathFinderControlToolRouteMaintenanceEndpointContactTest::RunTest(const FString& Parameters)
	{
		const FVector End(100.0f, 200.0f, 300.0f);
		const auto MakeHit = [&End](const FVector& Offset, const bool bStartPenetrating)
		{
			FHitResult Hit;
			Hit.ImpactPoint = End + Offset;
			Hit.bStartPenetrating = bStartPenetrating;
			return Hit;
		};

		TestTrue(TEXT("A surface contact offset by 0.169 cm is accepted"), IsRouteMaintenanceEndpointContact(MakeHit(FVector(0.169f, 0.0f, 0.0f), false), End));
		TestTrue(TEXT("A surface contact offset by 0.240 cm is accepted"), IsRouteMaintenanceEndpointContact(MakeHit(FVector(0.0f, 0.240f, 0.0f), false), End));
		TestTrue(TEXT("A surface contact offset by 0.338 cm is accepted"), IsRouteMaintenanceEndpointContact(MakeHit(FVector(0.0f, 0.0f, 0.338f), false), End));
		TestTrue(TEXT("The observed 0.169, 0.240, 0.338 cm contact offset is accepted by Euclidean distance"), IsRouteMaintenanceEndpointContact(MakeHit(FVector(0.169f, 0.240f, 0.338f), false), End));
		TestFalse(TEXT("A blocker 2 cm before the endpoint remains occluding"), IsRouteMaintenanceEndpointContact(MakeHit(FVector(-2.0f, 0.0f, 0.0f), false), End));
		TestFalse(TEXT("A start-penetrating hit at the endpoint remains occluding"), IsRouteMaintenanceEndpointContact(MakeHit(FVector::ZeroVector, true), End));
		return true;
	}
#endif

	void AddRouteMaintenanceNodeSegmentsToIgnoredActors(FCollisionQueryParams& QueryParameters, const AFGVehiclePathNode* Node)
	{
		const TArray<AFGVehiclePathSegment*>& ArrivingConnections = Node->GetArrivingConnections();
		const TArray<AFGVehiclePathSegment*>& LeavingConnections = Node->GetLeavingConnections();
		QueryParameters.AddIgnoredActor(ArrivingConnections[0]);
		QueryParameters.AddIgnoredActor(LeavingConnections[0]);
	}
}

namespace PathFinder::ControlTool
{
	namespace Dial
	{
		static constexpr double SelectorPitches[] = {0.0, -27.8, -49.9, -75.2, -103.0, -125.4, -164.3, -195.4, -222.6, -257.1, -285.1, -310.5, -332.8};
		struct FControlModeDescriptor
		{
			EPathFinderControlMode Mode;
			FText Name;
			FText DisplayText;
		};

		TConstArrayView<FControlModeDescriptor> GetDialLayout()
		{
			// Reorder rows to change the dial; append new serialized enum IDs, then insert their row at the desired notch.
			static const FControlModeDescriptor Modes[] = {
				{EPathFinderControlMode::Off, NSLOCTEXT("PathFinder", "ControlToolOff", "Off"), NSLOCTEXT("PathFinder", "ControlToolOffDisplay", "OFF")},
				{EPathFinderControlMode::NetworkTraffic, NSLOCTEXT("PathFinder", "ControlToolNetworkTraffic", "Network Traffic"), NSLOCTEXT("PathFinder", "ControlToolNetworkTrafficDisplay", "NETWORK\nTRAFFIC")},
				{EPathFinderControlMode::ReplaceStation, NSLOCTEXT("PathFinder", "ControlToolReplaceStation", "Replace Station"), NSLOCTEXT("PathFinder", "ControlToolReplaceStationDisplay", "REPLACE\nSTATION")},
				{EPathFinderControlMode::LocateVehicles, NSLOCTEXT("PathFinder", "ControlToolLocateVehicles", "Locate Vehicles"), NSLOCTEXT("PathFinder", "ControlToolLocateVehiclesDisplay", "LOCATE\nVEHICLES")},
				{EPathFinderControlMode::LocateStation, NSLOCTEXT("PathFinder", "ControlToolLocateStation", "Locate Station"), NSLOCTEXT("PathFinder", "ControlToolLocateStationDisplay", "LOCATE\nSTATION")},
				{EPathFinderControlMode::RouteMaintenance, NSLOCTEXT("PathFinder", "ControlToolRouteMaintenance", "Route Maintenance"), NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceDisplay", "ROUTE\nMAINTENANCE")},
				{EPathFinderControlMode::MendRoute, NSLOCTEXT("PathFinder", "ControlToolMendRoute", "Mend Route"), NSLOCTEXT("PathFinder", "ControlToolMendRouteDisplay", "MEND\nROUTE")},
				{EPathFinderControlMode::PipeXRay, NSLOCTEXT("PathFinder", "ControlToolPipeXRay", "Pipe X-ray"), NSLOCTEXT("PathFinder", "ControlToolPipeXRayDisplay", "PIPE\nX-RAY")},
			};
			static_assert(UE_ARRAY_COUNT(Modes) <= UE_ARRAY_COUNT(SelectorPitches), "Every dial mode must have a physical selector detent.");
			return MakeArrayView(Modes);
		}

		int32 FindSlot(const EPathFinderControlMode ControlMode)
		{
			const EPathFinderControlMode CanonicalMode = ControlMode == EPathFinderControlMode::TrafficLoad
				|| ControlMode == EPathFinderControlMode::NetworkUsage
				? EPathFinderControlMode::NetworkTraffic
				: ControlMode;
			const TConstArrayView<FControlModeDescriptor> Modes = GetDialLayout();

			for (int32 Index = 0; Index < Modes.Num(); ++Index)
			{
				if (Modes[Index].Mode == CanonicalMode)
				{
					return Index;
				}
			}
			return INDEX_NONE;
		}

		const FControlModeDescriptor* FindDescriptor(const EPathFinderControlMode ControlMode)
		{
			const int32 Slot = FindSlot(ControlMode);
			const TConstArrayView<FControlModeDescriptor> Modes = GetDialLayout();
			return Modes.IsValidIndex(Slot) ? &Modes[Slot] : nullptr;
		}
	}

	FText GetRouteMaintenanceStatusDisplayText(const EPathFinderRouteMaintenanceStatus Status)
	{
		switch (Status)
		{
		case EPathFinderRouteMaintenanceStatus::SegmentTooShort:
			return NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceTooShortDisplay", "Too short");
		case EPathFinderRouteMaintenanceStatus::SegmentTooLong:
			return NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceTooLongDisplay", "Too long");
		case EPathFinderRouteMaintenanceStatus::CannotMinimize:
			return NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceCannotMinimizeDisplay", "Cannot minimize");
		case EPathFinderRouteMaintenanceStatus::AlreadyMinimal:
			return NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceAlreadyMinimalDisplay", "Already minimized");
		case EPathFinderRouteMaintenanceStatus::RouteOccupied:
			return NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceOccupiedDisplay", "Path busy");
		case EPathFinderRouteMaintenanceStatus::CheckRoute:
			return NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceCheckDisplay", "Invalid path");
		case EPathFinderRouteMaintenanceStatus::NoUsableBlueConnection:
			return NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceNoUsableBlueDisplay", "No blue path");
		case EPathFinderRouteMaintenanceStatus::NeighborAtLengthLimit:
			return NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceNeighborAtLimitDisplay", "Blue path at limit");
		case EPathFinderRouteMaintenanceStatus::OverlapCoversRoute:
			return NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceOverlapCoversRouteDisplay", "Overlap too long");
		case EPathFinderRouteMaintenanceStatus::NoSafeShortening:
			return NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceNoSafeShorteningDisplay", "Cannot minimize");
	case EPathFinderRouteMaintenanceStatus::UnsupportedOverlappingSection:
			return NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceUnsupportedOverlappingSectionDisplay", "Can't merge");
		case EPathFinderRouteMaintenanceStatus::SplitUpdated:
			return NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceSplitUpdatedDisplay", "Path split");
		case EPathFinderRouteMaintenanceStatus::MergeUpdated:
			return NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceMergeUpdatedDisplay", "Routes merged");
		case EPathFinderRouteMaintenanceStatus::MinimizeUpdated:
			return NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceMinimizeUpdatedDisplay", "Conjunction minimized");
		case EPathFinderRouteMaintenanceStatus::MendRevalidationQueued:
			return NSLOCTEXT("PathFinder", "ControlToolMendQueuedDisplay", "Mend queued");
		case EPathFinderRouteMaintenanceStatus::MendGradeMismatchRevalidationQueued:
			return NSLOCTEXT("PathFinder", "ControlToolMendGradeMismatchDisplay", "Recheck queued");
		case EPathFinderRouteMaintenanceStatus::MendStraightenedAndQueued:
			return NSLOCTEXT("PathFinder", "ControlToolMendStraightenedDisplay", "Straightened, queued");
		case EPathFinderRouteMaintenanceStatus::RouteOccupiedAfterPartialMinimize:
			return NSLOCTEXT("PathFinder", "ControlToolMendPartialBusyDisplay", "Partially updated; path busy");
		default:
			return NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceRejectedDisplay", "Update failed");
		}
	}
}

APathFinderControlTool::APathFinderControlTool()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;

	mEquipmentSlot = EEquipmentSlot::ES_ARMS;
	mAttachSocket = TEXT("hand_rSocket");
	mArmAnimation = EArmEquipment::AE_Generic1Hand;
	mNeedsDefaultEquipmentMappingContext = true;
	mDefaultEquipmentActions = static_cast<uint8>(EDefaultEquipmentAction::PrimaryFire)
		| static_cast<uint8>(EDefaultEquipmentAction::SecondaryFire);

	ToolRoot = CreateDefaultSubobject<USceneComponent>(TEXT("ToolRoot"));
	SetRootComponent(ToolRoot);
	RouteMaintenancePreview = CreateDefaultSubobject<UPathFinderRouteMaintenancePreviewComponent>(TEXT("RouteMaintenancePreview"));
	RouteMaintenanceTargeting = CreateDefaultSubobject<UPathFinderRouteMaintenanceTargetingComponent>(TEXT("RouteMaintenanceTargeting"));

	ToolBody = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ToolBody"));
	ToolBody->SetupAttachment(ToolRoot);
	ToolBody->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	ToolBody->SetRelativeLocation(FVector(-5.0, 1.0, -2.0));
	ToolBody->SetRelativeRotation(FRotator(-4.0, -82.0, -12.0));
	ToolBody->SetRelativeScale3D(FVector(1.9));

	AuthoredGripAlignment = CreateDefaultSubobject<USceneComponent>(TEXT("AuthoredGripAlignment"));
	AuthoredGripAlignment->SetupAttachment(ToolBody);
	AuthoredGripAlignment->SetRelativeTransform(
		PathFinder::ControlToolScreen::AuthoredGripTransform.GetRelativeTransform(
			PathFinder::ControlToolScreen::ScannerComponentTransform
		)
	);

	RockerHinge = CreateDefaultSubobject<USceneComponent>(TEXT("RockerHinge"));
	RockerHinge->SetupAttachment(AuthoredGripAlignment);
	RockerHinge->SetRelativeLocation(
		PathFinder::ControlToolScreen::RockerRelativeLocation
		+ PathFinder::ControlToolScreen::RockerRelativeRotation.RotateVector(PathFinder::ControlToolScreen::RockerTopPivot)
	);
	RockerHinge->SetRelativeRotation(PathFinder::ControlToolScreen::RockerRelativeRotation);

	RockerSwitch = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("RockerSwitch"));
	RockerSwitch->SetupAttachment(RockerHinge);
	RockerSwitch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	RockerSwitch->SetRelativeLocation(-PathFinder::ControlToolScreen::RockerTopPivot);
	RockerSwitch->SetRelativeRotation(FRotator::ZeroRotator);
	RockerNeutralRotation = PathFinder::ControlToolScreen::RockerRelativeRotation;

	SelectorKnob = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SelectorKnob"));
	SelectorKnob->SetupAttachment(AuthoredGripAlignment);
	SelectorKnob->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SelectorKnob->SetRelativeLocation(PathFinder::ControlToolScreen::SelectorKnobRelativeLocation);
	SelectorKnob->SetRelativeRotation(FRotator::ZeroRotator);

	for (int32 SegmentIndex = 0; SegmentIndex < 3; ++SegmentIndex)
	{
		const FName SegmentName(*FString::Printf(TEXT("ZapArc%d"), SegmentIndex));
		UStaticMeshComponent* ZapArcSegment = CreateDefaultSubobject<UStaticMeshComponent>(SegmentName);
		ZapArcSegment->SetupAttachment(AuthoredGripAlignment);
		ZapArcSegment->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		ZapArcSegment->SetCastShadow(false);
		ZapArcSegment->SetVisibility(false, true);
		ZapArcSegments.Add(ZapArcSegment);
	}

	RockerTimeline = CreateDefaultSubobject<UTimelineComponent>(TEXT("RockerTimeline"));
	RockerTimeline->SetLooping(false);
	RockerTimeline->SetTimelineLengthMode(ETimelineLengthMode::TL_LastKeyFrame);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> ToolMesh(PathFinder::ControlToolScreen::ToolMeshPath);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> RockerMesh(PathFinder::ControlToolScreen::RockerMeshPath);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SelectorKnobMesh(PathFinder::ControlToolScreen::SelectorKnobMeshPath);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> ZapMesh(PathFinder::ControlToolScreen::ZapMeshPath);
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> ZapMaterial(PathFinder::ControlToolScreen::ZapMaterialPath);
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> ToolAtlasMaterialA1PAsset(PathFinder::ControlToolScreen::ToolAtlasMaterialA1PPath);
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> ToolAtlasMaterialB1PAsset(PathFinder::ControlToolScreen::ToolAtlasMaterialB1PPath);
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> SmokedGlassMaterial1PAsset(PathFinder::ControlToolScreen::SmokedGlassMaterial1PPath);
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> RockerMaterial1PAsset(PathFinder::ControlToolScreen::RockerMaterial1PPath);
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> ZapMaterial1PAsset(PathFinder::ControlToolScreen::ZapMaterial1PPath);
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> FirstPersonScreenMaterial(PathFinder::ControlToolScreen::FirstPersonScreenMaterialPath);
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> ThirdPersonScreenMaterial(PathFinder::ControlToolScreen::ThirdPersonScreenMaterialPath);
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> FirstPersonNumericScreenMaterial(PathFinder::ControlToolScreen::FirstPersonNumericScreenMaterialPath);
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> ThirdPersonNumericScreenMaterial(PathFinder::ControlToolScreen::ThirdPersonNumericScreenMaterialPath);
	static ConstructorHelpers::FObjectFinder<UFont> DescriptionFont(PathFinder::ControlToolScreen::DescriptionFontPath);

	ToolBody->SetStaticMesh(ToolMesh.Object);
	FunctionDisplayMaterialIndex = ToolMesh.Object != nullptr
		? ToolMesh.Object->GetMaterialIndex(TEXT("PF_FunctionDisplay_RuntimeScreen"))
		: INDEX_NONE;
	NumericDisplayMaterialIndex = ToolMesh.Object != nullptr
		? ToolMesh.Object->GetMaterialIndex(TEXT("PF_NumericDisplay_RuntimeScreen"))
		: INDEX_NONE;
	RockerSwitch->SetStaticMesh(RockerMesh.Object);
	SelectorKnob->SetStaticMesh(SelectorKnobMesh.Object);
	for (UStaticMeshComponent* ZapArcSegment : ZapArcSegments)
	{
		ZapArcSegment->SetStaticMesh(ZapMesh.Object);
		ZapArcSegment->SetMaterial(0, ZapMaterial.Object);
	}
	FunctionDisplayMaterialBase1P = FirstPersonScreenMaterial.Object;
	FunctionDisplayMaterialBase3P = ThirdPersonScreenMaterial.Object;
	NumericDisplayMaterialBase1P = FirstPersonNumericScreenMaterial.Object;
	NumericDisplayMaterialBase3P = ThirdPersonNumericScreenMaterial.Object;
	ToolAtlasMaterialA1P = ToolAtlasMaterialA1PAsset.Object;
	ToolAtlasMaterialB1P = ToolAtlasMaterialB1PAsset.Object;
	SmokedGlassMaterial1P = SmokedGlassMaterial1PAsset.Object;
	RockerMaterial1P = RockerMaterial1PAsset.Object;
	ZapMaterial1P = ZapMaterial1PAsset.Object;
	FunctionDisplayFont = DescriptionFont.Object;

	TArray<UMaterialInterface*> ToolBodyFirstPersonMaterials;
	if (BuildToolBodyFirstPersonMaterials(FunctionDisplayMaterialBase1P, NumericDisplayMaterialBase1P, ToolBodyFirstPersonMaterials))
	{
		FFirstPersonMaterialArray ToolBodyMaterials;
		ToolBodyMaterials.FirstPersonMaterials = MoveTemp(ToolBodyFirstPersonMaterials);
		mComponentNameToFirstPersonMaterials.Add(ToolBody->GetFName(), MoveTemp(ToolBodyMaterials));
	}
	FFirstPersonMaterialArray SelectorKnobMaterials;
	SelectorKnobMaterials.FirstPersonMaterials = {ToolAtlasMaterialB1P};
	mComponentNameToFirstPersonMaterials.Add(SelectorKnob->GetFName(), MoveTemp(SelectorKnobMaterials));
	FFirstPersonMaterialArray RockerMaterials;
	RockerMaterials.FirstPersonMaterials = {RockerMaterial1P};
	mComponentNameToFirstPersonMaterials.Add(RockerSwitch->GetFName(), MoveTemp(RockerMaterials));
	for (UStaticMeshComponent* ZapArcSegment : ZapArcSegments)
	{
		FFirstPersonMaterialArray ZapMaterials;
		ZapMaterials.FirstPersonMaterials = {ZapMaterial1P};
		mComponentNameToFirstPersonMaterials.Add(ZapArcSegment->GetFName(), MoveTemp(ZapMaterials));
	}
}

FText APathFinderControlTool::GetFunctionDisplaySubtitle(EPathFinderControlMode ControlMode, bool bUnlimitedRange, bool bDetailedFlow)
{
	if (ControlMode == EPathFinderControlMode::PipeXRay)
	{
		return bDetailedFlow ? NSLOCTEXT("PathFinder", "DetailedFlow", "detailed flow") : NSLOCTEXT("PathFinder", "GeneralFlow", "general flow");
	}
	if (ControlMode == EPathFinderControlMode::NetworkTraffic || ControlMode == EPathFinderControlMode::TrafficLoad || ControlMode == EPathFinderControlMode::NetworkUsage)
	{
		return bUnlimitedRange ? NSLOCTEXT("PathFinder", "UnlimitedRange", "unlimited range") : NSLOCTEXT("PathFinder", "VisibleRange", "visible range");
	}
	return FText::GetEmpty();
}

FVector2D APathFinderControlTool::CalculateCenteredScreenTextPosition(const FVector2D& RenderTargetSize, const FVector2D& TextExtent)
{
	const FVector2D VisibleSafeCenter = (PathFinder::ControlToolScreen::VisibleSafeMinimum + PathFinder::ControlToolScreen::VisibleSafeMaximum) * 0.5;
	return RenderTargetSize * VisibleSafeCenter - TextExtent * 0.5;
}

float APathFinderControlTool::CalculateVisibleScreenTextScale(const FVector2D& RenderTargetSize, const FVector2D& TextExtent)
{
	if (RenderTargetSize.X <= 0.0 || RenderTargetSize.Y <= 0.0 || TextExtent.X <= 0.0 || TextExtent.Y <= 0.0)
	{
		return 1.0f;
	}

	const FVector2D VisibleSafeSize = PathFinder::ControlToolScreen::VisibleSafeMaximum - PathFinder::ControlToolScreen::VisibleSafeMinimum;
	const float WidthScale = VisibleSafeSize.X * RenderTargetSize.X / TextExtent.X;
	const float HeightScale = VisibleSafeSize.Y * RenderTargetSize.Y / TextExtent.Y;
	return FMath::Min(1.0f, FMath::Min(WidthScale, HeightScale));
}

float APathFinderControlTool::CalculateFunctionDisplayLineScale(const FVector2D& RenderTargetSize, const float LineWidth, const float ReferenceScale)
{
	if (LineWidth <= 0.0f || RenderTargetSize.X <= 0.0)
	{
		return ReferenceScale;
	}
	const double SafeWidth = (PathFinder::ControlToolScreen::VisibleSafeMaximum.X - PathFinder::ControlToolScreen::VisibleSafeMinimum.X) * RenderTargetSize.X;
	return FMath::Min(ReferenceScale, static_cast<float>(SafeWidth / LineWidth));
}

void APathFinderControlTool::BeginPlay()
{
	Super::BeginPlay();
	InitializePrimaryActivationFeedback();
	InitializeFunctionDisplay();
	InitializeNumericDisplay();
}

void APathFinderControlTool::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	ClearAimedStationHighlight();
	if (UPathFinderPipeXRayComponent* PipeXRay = UPathFinderPipeXRayComponent::Find(Cast<APlayerController>(GetInstigatorController()))) PipeXRay->ClearDisplayTool(this);
	EndRouteMaintenance();
	ClearAmbiguousMergePopup();
	if (FunctionDisplayRenderTarget != nullptr)
	{
		FunctionDisplayRenderTarget->OnCanvasRenderTargetUpdate.RemoveDynamic(this, &APathFinderControlTool::PaintFunctionDisplay);
	}
	if (NumericDisplayRenderTarget != nullptr)
	{
		NumericDisplayRenderTarget->OnCanvasRenderTargetUpdate.RemoveDynamic(this, &APathFinderControlTool::PaintNumericDisplay);
	}
	if (HasAuthority())
	{
		ClearPendingStationReplacement();
	}
	ResetPrimaryActivationFeedback();

	Super::EndPlay(EndPlayReason);
}

void APathFinderControlTool::WasEquipped_Implementation()
{
	Super::WasEquipped_Implementation();
	if (UPathFinderPipeXRayComponent* PipeXRay = UPathFinderPipeXRayComponent::Find(Cast<APlayerController>(GetInstigatorController()))) PipeXRay->SetDisplayTool(this);

	if (HasAuthority())
	{
		ServerValidatedControlMode = SelectedControlMode;
	}
	else if (IsLocalInstigator())
	{
		ServerSetControlMode(SelectedControlMode);
	}
	UpdateSelectorKnobRotation();
	ResetPrimaryActivationFeedback();
	ApplyControlMode();
	RepaintFunctionDisplay();
	if (IsLocalInstigator())
	{
		ShowNotification(NSLOCTEXT("PathFinder", "ControlToolEquipped", "Route Filter: Secondary selects and activates a mode. Primary reapplies it."));
		ShowCurrentSelection();
	}
}

void APathFinderControlTool::WasUnEquipped_Implementation()
{
	if (UPathFinderPipeXRayComponent* PipeXRay = UPathFinderPipeXRayComponent::Find(Cast<APlayerController>(GetInstigatorController()))) PipeXRay->ClearDisplayTool(this);
	CurrentRouteMaintenanceRequestId.Invalidate();
	if (UPathFinderVehicleLocatorComponent* Locator = UPathFinderVehicleLocatorComponent::Find(GetInstigatorController())) Locator->CancelPendingCompletion();
	CurrentStationReplacementRequestId.Invalidate();
	ClearRouteMaintenanceStatus();
	ClearAmbiguousMergePopup();
	ClearAimedStationHighlight();
	ClearStationReplacementSelection();
	EndRouteMaintenance();
	ApplyOffMode();
	if (HasAuthority())
	{
		ServerValidatedControlMode = EPathFinderControlMode::Off;
	}
	else if (IsLocalInstigator())
	{
		ServerSetControlMode(EPathFinderControlMode::Off);
	}
	ResetPrimaryActivationFeedback();
	RepaintFunctionDisplay();
	Super::WasUnEquipped_Implementation();
}

void APathFinderControlTool::HandleDefaultEquipmentActionEvent(const EDefaultEquipmentAction Action, const EDefaultEquipmentActionEvent ActionEvent)
{
	Super::HandleDefaultEquipmentActionEvent(Action, ActionEvent);

	if (!IsLocalInstigator() || ActionEvent != EDefaultEquipmentActionEvent::Pressed)
	{
		return;
	}

	if (Action == EDefaultEquipmentAction::PrimaryFire)
	{
		CurrentRouteMaintenanceRequestId = FGuid::NewGuid();
		if (SelectedControlMode == EPathFinderControlMode::NetworkTraffic || SelectedControlMode == EPathFinderControlMode::TrafficLoad || SelectedControlMode == EPathFinderControlMode::NetworkUsage)
		{
			const bool bRequestedUnlimited = !bNetworkTrafficUnlimitedRange;
			const bool bApplied = FPathFinderModule::Get().SetNetworkTrafficUnlimitedRange(bRequestedUnlimited, GetWorld());
			if (bApplied) bNetworkTrafficUnlimitedRange = bRequestedUnlimited;
			RepaintFunctionDisplay();
			ShowNotification(bApplied
				? (bNetworkTrafficUnlimitedRange ? NSLOCTEXT("PathFinder", "TrafficRangeUnlimited", "Network Traffic range: unlimited.") : NSLOCTEXT("PathFinder", "TrafficRangeLimited", "Network Traffic range: limited."))
				: NSLOCTEXT("PathFinder", "TrafficRangeUnavailable", "Network Traffic range is unavailable."));
			ShowRouteMaintenanceStatus(NSLOCTEXT("PathFinder", "TrafficRangeStatus", "Network Traffic range"), bApplied);
		}
		else if (SelectedControlMode == EPathFinderControlMode::ReplaceStation)
		{
			HandleStationReplacementPrimaryAction();
		}
		else if (SelectedControlMode == EPathFinderControlMode::LocateVehicles)
		{
			AFGBuildableDockingStation* Station = nullptr;
			FGuid StationGuid;
			FText StationName;
			ClearRouteMaintenanceStatus();
			UPathFinderVehicleLocatorComponent* Locator = UPathFinderVehicleLocatorComponent::GetOrCreate(GetInstigatorController());
			if (Locator) Locator->CancelPendingCompletion();
			if (TryGetAimedDockingStation(Station, StationGuid, StationName))
			{
				if (Locator)
				{
					const bool bWasSelected = Locator->IsStationSelected(StationGuid);
					TWeakObjectPtr<APathFinderControlTool> WeakTool(this);
					Locator->SelectStation(StationGuid, [WeakTool](bool bSucceeded)
					{
						if (APathFinderControlTool* Tool = WeakTool.Get(); Tool && Tool->SelectedControlMode == EPathFinderControlMode::LocateVehicles)
						{
							Tool->ShowRouteMaintenanceStatus(NSLOCTEXT("PathFinder", "LocatorActionStatus", "Locate Vehicles"), bSucceeded);
						}
					});
					const FText DisplayName = StationName.IsEmpty() ? FText::FromString(StationGuid.ToString().Left(8)) : StationName;
					if (bWasSelected)
					{
						ShowNotification(FText::Format(NSLOCTEXT("PathFinder", "ControlToolStationDeselected", "{0} deselected."), DisplayName));
					}
					else if (Locator->IsStationSelected(StationGuid))
					{
						ShowNotification(FText::Format(NSLOCTEXT("PathFinder", "ControlToolStationSelected", "{0} selected."), DisplayName));
					}
				}
				else ShowRouteMaintenanceStatus(NSLOCTEXT("PathFinder", "LocatorActionStatus", "Locate Vehicles"), false);
			}
			else
			{
				ShowRouteMaintenanceStatus(NSLOCTEXT("PathFinder", "LocatorActionStatus", "Locate Vehicles"), false);
				ShowNotification(NSLOCTEXT("PathFinder", "LocatorInvalidStation", "Aim at a Truck Station."));
			}
		}
		else if (SelectedControlMode == EPathFinderControlMode::LocateStation)
		{
			ClearRouteMaintenanceStatus();
			UPathFinderVehicleLocatorComponent* Locator = UPathFinderVehicleLocatorComponent::GetOrCreate(GetInstigatorController());
			if (Locator) Locator->CancelPendingCompletion();
			AActor* AimedActor = nullptr;
			TryGetAimedActor(AimedActor);
			AFGWheeledVehicle* const AimedVehicle = Cast<AFGWheeledVehicle>(AimedActor);
			AFGWheeledVehicleIdentifier* VehicleIdentifier = IsValid(AimedVehicle) ? AimedVehicle->GetVehicleIdentifier() : nullptr;
			if (!IsValid(VehicleIdentifier))
			{
				ShowRouteMaintenanceStatus(NSLOCTEXT("PathFinder", "LocatorStationActionStatus", "Locate Station"), false);
				ShowNotification(NSLOCTEXT("PathFinder", "LocatorInvalidVehicle", "Aim at a wheeled vehicle."));
			}
			else if (Locator)
			{
				TWeakObjectPtr<APathFinderControlTool> WeakTool(this);
				Locator->SelectVehicle(VehicleIdentifier, [WeakTool](const bool bSucceeded)
				{
					if (APathFinderControlTool* Tool = WeakTool.Get(); Tool && Tool->SelectedControlMode == EPathFinderControlMode::LocateStation)
					{
						Tool->ShowRouteMaintenanceStatus(NSLOCTEXT("PathFinder", "LocatorStationActionStatus", "Locate Station"), bSucceeded);
						if (!bSucceeded)
						{
							Tool->ShowNotification(NSLOCTEXT("PathFinder", "LocatorVehicleNoStations", "This vehicle has no marked stations."));
						}
					}
				});
			}
			else
			{
				ShowRouteMaintenanceStatus(NSLOCTEXT("PathFinder", "LocatorStationActionStatus", "Locate Station"), false);
			}
		}
		else if (SelectedControlMode == EPathFinderControlMode::PipeXRay)
		{
			AActor* AimedActor = nullptr;
			TryGetAimedActor(AimedActor);
			AFGBuildablePipeline* const Pipe = Cast<AFGBuildablePipeline>(AimedActor);
			UPathFinderPipeXRayComponent* PipeXRay = UPathFinderPipeXRayComponent::GetOrCreate(Cast<APlayerController>(GetInstigatorController()));
			if (PipeXRay != nullptr) PipeXRay->SetDisplayTool(this);
			const bool bSucceeded = PipeXRay != nullptr
				&& PipeXRay->SelectPipe(Pipe, Cast<APlayerController>(GetInstigatorController()));
			if (!IsValid(Pipe) && !bSucceeded)
			{
				ShowNotification(NSLOCTEXT("PathFinder", "ControlToolPipeXRayInvalidTarget", "Aim at a pipeline segment"));
			}
			ShowRouteMaintenanceStatus(NSLOCTEXT("PathFinder", "ControlToolPipeXRayActionStatus", "Pipe X-ray"), bSucceeded);
			RepaintFunctionDisplay();
		}
		else if (SelectedControlMode == EPathFinderControlMode::RouteMaintenance || SelectedControlMode == EPathFinderControlMode::MendRoute)
		{
			HandleRouteMaintenancePrimaryAction();
		}
		else
		{
			if (SelectedControlMode == EPathFinderControlMode::Off)
			{
				if (UPathFinderPipeXRayComponent* PipeXRay = UPathFinderPipeXRayComponent::Find(Cast<APlayerController>(GetInstigatorController()))) PipeXRay->ClearSelection();
				if (UPathFinderVehicleLocatorComponent* Locator = UPathFinderVehicleLocatorComponent::Find(GetInstigatorController())) Locator->ClearSelection();
			}
			const bool bApplied = ApplyControlMode(false);
			ShowNotification(SelectedControlMode == EPathFinderControlMode::Off
				? NSLOCTEXT("PathFinder", "ControlToolOffAction", "Off")
				: NSLOCTEXT("PathFinder", "ControlToolTrafficAction", "Diagnose and show vehicle route load"));
			ShowRouteMaintenanceStatus(NSLOCTEXT("PathFinder", "ControlToolModeApplied", "Mode applied"), bApplied);
		}
		PlayPrimaryActivationFeedback();
	}
	else if (Action == EDefaultEquipmentAction::SecondaryFire)
	{
		CycleControlMode();
	}
}

void APathFinderControlTool::CycleControlMode()
{
	CurrentRouteMaintenanceRequestId.Invalidate();
	if (UPathFinderVehicleLocatorComponent* Locator = UPathFinderVehicleLocatorComponent::Find(GetInstigatorController())) Locator->CancelPendingCompletion();
	CurrentStationReplacementRequestId.Invalidate();
	ClearRouteMaintenanceStatus();
	if (SelectedControlMode == EPathFinderControlMode::ReplaceStation)
	{
		ClearStationReplacementSelection();
	}
	else if (SelectedControlMode == EPathFinderControlMode::RouteMaintenance || SelectedControlMode == EPathFinderControlMode::MendRoute)
	{
		EndRouteMaintenance();
	}
	SelectedControlMode = NextControlMode(SelectedControlMode);
	if (SelectedControlMode == EPathFinderControlMode::Off)
	{
		if (UPathFinderPipeXRayComponent* PipeXRay = UPathFinderPipeXRayComponent::Find(Cast<APlayerController>(GetInstigatorController()))) PipeXRay->ClearSelection();
		if (UPathFinderVehicleLocatorComponent* Locator = UPathFinderVehicleLocatorComponent::Find(GetInstigatorController()))
		{
			Locator->ClearSelection();
		}
	}
	if (HasAuthority())
	{
		ServerValidatedControlMode = SelectedControlMode;
	}
	else
	{
		ServerSetControlMode(SelectedControlMode);
	}
	UpdateSelectorKnobRotation();
	RepaintFunctionDisplay();
	ApplyControlMode(false);
	if (IsLocalInstigator() && SelectedControlMode == EPathFinderControlMode::ReplaceStation && !SelectedReplacementSourceStationGuid.IsValid())
	{
		SetActorTickEnabled(true);
	}
}

EPathFinderControlMode APathFinderControlTool::NextControlMode(const EPathFinderControlMode ControlMode)
{
	const TConstArrayView<PathFinder::ControlTool::Dial::FControlModeDescriptor> Modes = PathFinder::ControlTool::Dial::GetDialLayout();
	const int32 Index = PathFinder::ControlTool::Dial::FindSlot(ControlMode);
	if (Index == INDEX_NONE)
	{
		return EPathFinderControlMode::Off;
	}
	return Modes[(Index + 1) % Modes.Num()].Mode;
}

void APathFinderControlTool::InitializePrimaryActivationFeedback()
{
	if (GetNetMode() == NM_DedicatedServer || RockerTimeline == nullptr || RockerHinge == nullptr)
	{
		return;
	}

	RockerNeutralRotation = RockerHinge->GetRelativeRotation();
	RockerCurve = NewObject<UCurveFloat>(this, TEXT("RockerPressCurve"));
	RockerCurve->FloatCurve.AddKey(0.0f, 0.0f);
	RockerCurve->FloatCurve.AddKey(0.15f, 1.0f);
	RockerCurve->FloatCurve.AddKey(0.25f, 1.0f);
	RockerCurve->FloatCurve.AddKey(0.50f, 0.0f);

	FOnTimelineFloat UpdateDelegate;
	UpdateDelegate.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(APathFinderControlTool, UpdateRockerAnimation));
	RockerTimeline->AddInterpFloat(RockerCurve, UpdateDelegate, NAME_None, TEXT("RockerPress"));
	FOnTimelineEvent FinishedDelegate;
	FinishedDelegate.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(APathFinderControlTool, CompleteRockerAnimation));
	RockerTimeline->SetTimelineFinishedFunc(FinishedDelegate);
}

void APathFinderControlTool::PlayPrimaryActivationFeedback()
{
	if (RockerTimeline != nullptr)
	{
		RockerTimeline->PlayFromStart();
	}
	ShowZapArc();
}

void APathFinderControlTool::ResetPrimaryActivationFeedback()
{
	if (RockerTimeline != nullptr)
	{
		RockerTimeline->Stop();
		RockerTimeline->Deactivate();
	}
	if (RockerHinge != nullptr)
	{
		RockerHinge->SetRelativeRotation(RockerNeutralRotation);
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(ZapHideTimer);
	}
	HideZapArc();
}

void APathFinderControlTool::UpdateRockerAnimation(const float PressAmount)
{
	if (RockerHinge != nullptr)
	{
		RockerHinge->SetRelativeRotation(CalculateRockerRotation(RockerNeutralRotation, PressAmount));
	}
}

FRotator APathFinderControlTool::CalculateRockerRotation(const FRotator& NeutralRotation, const float PressAmount)
{
	return NeutralRotation + FRotator(PathFinder::ControlToolScreen::RockerPressedAngle * FMath::Clamp(PressAmount, 0.0f, 1.0f), 0.0, 0.0);
}

FRotator APathFinderControlTool::CalculateSelectorKnobRotation(const EPathFinderControlMode ControlMode)
{
	const int32 Slot = PathFinder::ControlTool::Dial::FindSlot(ControlMode);
	FRotator Rotation = FRotator::ZeroRotator;
	TryGetSelectorSlotRotation(Slot, Rotation);
	return Rotation;
}

bool APathFinderControlTool::TryGetSelectorSlotRotation(const int32 SlotIndex, FRotator& OutRotation)
{
	if (SlotIndex < 0 || SlotIndex >= UE_ARRAY_COUNT(PathFinder::ControlTool::Dial::SelectorPitches))
	{
		OutRotation = FRotator::ZeroRotator;
		return false;
	}
	OutRotation = FRotator(PathFinder::ControlTool::Dial::SelectorPitches[SlotIndex], 0.0, 0.0);
	return true;
}

APathFinderControlTool::ERouteMaintenanceTargetKind APathFinderControlTool::SelectRouteMaintenanceTargetKind(
	const bool bShiftDown,
	const bool bJunctionBlock,
	const bool bRetainedMergeTargetAvailable,
	const bool bClosestEndpointTargetAvailable)
{
	if (bShiftDown)
	{
		return bJunctionBlock ? ERouteMaintenanceTargetKind::Minimize : ERouteMaintenanceTargetKind::None;
	}

	return (bRetainedMergeTargetAvailable || bClosestEndpointTargetAvailable)
		? ERouteMaintenanceTargetKind::Merge
		: ERouteMaintenanceTargetKind::Split;
}

void APathFinderControlTool::UpdateSelectorKnobRotation()
{
	if (SelectorKnob != nullptr)
	{
		SelectorKnob->SetRelativeRotation(CalculateSelectorKnobRotation(SelectedControlMode));
	}
}

void APathFinderControlTool::SetNumericDisplayValue(const int32 Value)
{
	const int32 ClampedValue = FMath::Clamp(Value, -999, 9999);
	if (NumericDisplayValue == ClampedValue)
	{
		return;
	}
	NumericDisplayValue = ClampedValue;
	RepaintNumericDisplay();
}

uint8 APathFinderControlTool::GetNumericDisplaySegmentMask(const int32 Digit)
{
	using PathFinder::ControlTool::SevenSegmentTop;
	using PathFinder::ControlTool::SevenSegmentUpperRight;
	using PathFinder::ControlTool::SevenSegmentLowerRight;
	using PathFinder::ControlTool::SevenSegmentBottom;
	using PathFinder::ControlTool::SevenSegmentLowerLeft;
	using PathFinder::ControlTool::SevenSegmentUpperLeft;
	using PathFinder::ControlTool::SevenSegmentMiddle;
	static constexpr uint8 DigitSegments[] = {
		SevenSegmentTop | SevenSegmentUpperRight | SevenSegmentLowerRight | SevenSegmentBottom | SevenSegmentLowerLeft | SevenSegmentUpperLeft,
		SevenSegmentUpperRight | SevenSegmentLowerRight,
		SevenSegmentTop | SevenSegmentUpperRight | SevenSegmentMiddle | SevenSegmentLowerLeft | SevenSegmentBottom,
		SevenSegmentTop | SevenSegmentUpperRight | SevenSegmentMiddle | SevenSegmentLowerRight | SevenSegmentBottom,
		SevenSegmentUpperLeft | SevenSegmentMiddle | SevenSegmentUpperRight | SevenSegmentLowerRight,
		SevenSegmentTop | SevenSegmentUpperLeft | SevenSegmentMiddle | SevenSegmentLowerRight | SevenSegmentBottom,
		SevenSegmentTop | SevenSegmentUpperLeft | SevenSegmentMiddle | SevenSegmentLowerLeft | SevenSegmentLowerRight | SevenSegmentBottom,
		SevenSegmentTop | SevenSegmentUpperRight | SevenSegmentLowerRight,
		PathFinder::ControlTool::SevenSegmentTop | PathFinder::ControlTool::SevenSegmentUpperRight | PathFinder::ControlTool::SevenSegmentLowerRight | PathFinder::ControlTool::SevenSegmentBottom | PathFinder::ControlTool::SevenSegmentLowerLeft | PathFinder::ControlTool::SevenSegmentUpperLeft | PathFinder::ControlTool::SevenSegmentMiddle,
		SevenSegmentTop | SevenSegmentUpperRight | SevenSegmentLowerRight | SevenSegmentBottom | SevenSegmentUpperLeft | SevenSegmentMiddle,
	};
	return Digit >= 0 && Digit < UE_ARRAY_COUNT(DigitSegments) ? DigitSegments[Digit] : 0;
}

void APathFinderControlTool::EncodeNumericDisplayValue(const int32 Value, uint8 (&OutSegmentMasks)[4])
{
	const int32 ClampedValue = FMath::Clamp(Value, -999, 9999);
	int32 RemainingValue = FMath::Abs(ClampedValue);
	for (int32 Position = UE_ARRAY_COUNT(OutSegmentMasks) - 1; Position >= 0; --Position)
	{
		OutSegmentMasks[Position] = GetNumericDisplaySegmentMask(RemainingValue % 10);
		RemainingValue /= 10;
	}
	if (ClampedValue < 0)
	{
		OutSegmentMasks[0] = PathFinder::ControlTool::SevenSegmentMiddle;
	}
}

void APathFinderControlTool::CalculateZapSegmentTransform(
	const FVector& Start,
	const FVector& End,
	FVector& Location,
	FRotator& Rotation,
	FVector& Scale)
{
	const FVector SegmentVector = End - Start;
	Location = (Start + End) * 0.5f;
	Rotation = FRotationMatrix::MakeFromZ(SegmentVector).Rotator();
	Scale = FVector(0.0015, 0.0015, SegmentVector.Length() / 100.0f);
}

void APathFinderControlTool::CompleteRockerAnimation()
{
	if (RockerHinge != nullptr)
	{
		RockerHinge->SetRelativeRotation(RockerNeutralRotation);
	}
}

void APathFinderControlTool::ShowZapArc()
{
	if (ZapArcSegments.Num() != 3 || GetNetMode() == NM_DedicatedServer)
	{
		return;
	}

	const FVector Start = PathFinder::ControlToolScreen::RightProngTip;
	const FVector End = PathFinder::ControlToolScreen::LeftProngTip;
	const FVector FirstBend = FMath::Lerp(Start, End, 1.0 / 3.0) + FVector(0.0, FMath::FRandRange(-0.09, 0.09), FMath::FRandRange(-0.1, 0.1));
	const FVector SecondBend = FMath::Lerp(Start, End, 2.0 / 3.0) + FVector(0.0, FMath::FRandRange(-0.09, 0.09), FMath::FRandRange(-0.1, 0.1));
	const FVector SegmentStarts[] = {Start, FirstBend, SecondBend};
	const FVector SegmentEnds[] = {FirstBend, SecondBend, End};
	for (int32 SegmentIndex = 0; SegmentIndex < ZapArcSegments.Num(); ++SegmentIndex)
	{
		UStaticMeshComponent* ZapArcSegment = ZapArcSegments[SegmentIndex];
		FVector SegmentLocation;
		FRotator SegmentRotation;
		FVector SegmentScale;
		CalculateZapSegmentTransform(SegmentStarts[SegmentIndex], SegmentEnds[SegmentIndex], SegmentLocation, SegmentRotation, SegmentScale);
		ZapArcSegment->SetRelativeLocation(SegmentLocation);
		ZapArcSegment->SetRelativeRotation(SegmentRotation);
		ZapArcSegment->SetRelativeScale3D(SegmentScale);
		ZapArcSegment->SetVisibility(true, true);
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(
			ZapHideTimer,
			this,
			&APathFinderControlTool::HideZapArc,
			PathFinder::ControlToolScreen::ZapDuration,
			false);
	}
}

void APathFinderControlTool::HideZapArc()
{
	for (UStaticMeshComponent* ZapArcSegment : ZapArcSegments)
	{
		if (ZapArcSegment != nullptr)
		{
			ZapArcSegment->SetVisibility(false, true);
		}
	}
}

bool APathFinderControlTool::ApplyControlMode(const bool bShowModeNotification)
{
	const bool bApplied = SetWorldRouteVisualizationMode(SelectedControlMode);
	if (SelectedControlMode == EPathFinderControlMode::RouteMaintenance || SelectedControlMode == EPathFinderControlMode::MendRoute)
	{
		BeginRouteMaintenance();
		return bApplied;
	}
	EndRouteMaintenance();
	if (!bShowModeNotification)
	{
		return bApplied;
	}
	if (SelectedControlMode == EPathFinderControlMode::ReplaceStation)
	{
		ShowNotification(SelectedReplacementSourceStationGuid.IsValid()
			? FText::Format(
				NSLOCTEXT("PathFinder", "ControlToolReplaceStationSelectDestination", "{0} selected. Aim at the destination Truck Station and click."),
				SelectedReplacementSourceStationName)
			: NSLOCTEXT("PathFinder", "ControlToolReplaceStationSelectSource", "Aim at the source Truck Station and click."));
		return bApplied;
	}
	ShowCurrentSelection();
	return bApplied;
}

void APathFinderControlTool::ApplyOffMode()
{
	EndRouteMaintenance();
	SetWorldRouteVisualizationMode(EPathFinderControlMode::Off);
}

void APathFinderControlTool::BeginRouteMaintenance()
{
	if (bHoverDiagnosticsEnabled) SyncHoverDiagnosticCapture();
	if (bHoverDiagnosticsEnabled) PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] lifecycle=begin equipped=%d local=%d mode=%d"), IsEquipped(), IsLocalInstigator(), static_cast<int32>(SelectedControlMode));
	if (!IsLocalInstigator())
	{
		return;
	}

	AFGVehicleSubsystem* VehicleSubsystem = AFGVehicleSubsystem::Get(this);
	if (!IsValid(VehicleSubsystem))
	{
		RouteMaintenanceTarget = FRouteMaintenanceTarget();
		RouteMaintenanceTarget.FailureReason = NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceUnavailable", "Route paths are unavailable.");
		RepaintFunctionDisplay();
		if (RouteMaintenanceTargeting != nullptr)
		{
			RouteMaintenanceTargeting->BeginTargeting();
		}
		return;
	}

	if (!RouteMaintenanceVisualizationHandle.IsValid())
	{
		RouteMaintenanceVisualizationHandle = MakeShared<FVehiclePathVisualizationHandle>();
		VehicleSubsystem->RequestVehiclePathVisualization(RouteMaintenanceVisualizationHandle);
	}

	if (RouteMaintenanceTargeting != nullptr)
	{
		RouteMaintenanceTargeting->BeginTargeting();
	}
}

void APathFinderControlTool::EndRouteMaintenance()
{
	if (bHoverDiagnosticsEnabled) PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] lifecycle=end equipped=%d local=%d mode=%d suppressed=%u"), IsEquipped(), IsLocalInstigator(), static_cast<int32>(SelectedControlMode), SuppressedHoverTransitions);
	if (RouteMaintenanceTargeting != nullptr)
	{
		RouteMaintenanceTargeting->EndTargeting();
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(RouteMaintenanceStatusTimer);
		World->GetTimerManager().ClearTimer(RouteMaintenanceStatusFadeTimer);
	}
	RouteMaintenanceStatus = FText::GetEmpty();
	if (RouteMaintenanceVisualizationHandle.IsValid())
	{
		if (AFGVehicleSubsystem* VehicleSubsystem = AFGVehicleSubsystem::Get(this))
		{
			VehicleSubsystem->RemoveVehiclePathVisualization(RouteMaintenanceVisualizationHandle);
		}
		RouteMaintenanceVisualizationHandle.Reset();
	}

	RouteMaintenanceTarget = FRouteMaintenanceTarget();
	if (RouteMaintenancePreview != nullptr)
	{
		RouteMaintenancePreview->HidePreview();
	}
	RouteMaintenanceAimRefreshElapsedSeconds = RouteMaintenanceAimRefreshIntervalSeconds;
}

bool APathFinderControlTool::IsMergeableRouteMaintenanceNode(const AFGVehiclePathNode* Node)
{
	return IsValid(Node)
		&& Node->GetArrivingConnections().Num() == 1
		&& Node->GetLeavingConnections().Num() == 1;
}

bool APathFinderControlTool::TryGetRouteMaintenanceTarget(FRouteMaintenanceTarget& OutTarget, const bool bLogClick) const
{
	OutTarget = FRouteMaintenanceTarget();
	AFGPlayerController* PlayerController = Cast<AFGPlayerController>(GetInstigatorController());
	UWorld* World = GetWorld();
	if (PlayerController == nullptr || World == nullptr)
	{
		if (bLogClick) PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] branch=no-view controller=%s world=%s"), *GetNameSafe(PlayerController), *GetNameSafe(World));
		OutTarget.FailureReason = NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceNoView", "No player view.");
		return false;
	}

	FVector ViewLocation;
	FRotator ViewRotation;
	PlayerController->GetPlayerViewPoint(ViewLocation, ViewRotation);
	if (bLogClick)
	{
		PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteClick] view=%s direction=%s"), *ViewLocation.ToString(), *ViewRotation.Vector().ToString());
	}
	TArray<FHitResult> HitResults;
	const auto CaptureAimTrace = [&]()
	{
		FCollisionQueryParams QueryParameters(SCENE_QUERY_STAT(PathFinderRouteMaintenanceAim), true);
		QueryParameters.AddIgnoredActor(this);
		QueryParameters.AddIgnoredActor(PlayerController->GetPawn());
		TSet<const UPrimitiveComponent*> IgnoredBounds;
		for (;;)
		{
		World->LineTraceMultiByObjectType(
			HitResults,
			ViewLocation,
			ViewLocation + ViewRotation.Vector() * RouteMaintenanceAimRangeCm,
			FCollisionObjectQueryParams::AllObjects,
			QueryParameters);
		if (bLogClick)
		{
			PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteClick] aim hits=%d"), HitResults.Num());
			for (int32 HitIndex = 0; HitIndex < FMath::Min(HitResults.Num(), 16); ++HitIndex)
			{
				const FHitResult& Hit = HitResults[HitIndex];
				const UPrimitiveComponent* Component = Hit.GetComponent();
				const AFGVehiclePathSegment* HitSegment = Cast<AFGVehiclePathSegment>(Hit.GetActor());
				PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteClick] hit=%d actor=%s component=%s point=%s blocking=%d actorCollision=%d componentCollision=%d boundsOrigin=%s boundsExtent=%s startNode=%s startGuid=%s endNode=%s endGuid=%s"),
					HitIndex, *GetNameSafe(Hit.GetActor()), *GetNameSafe(Component), *Hit.ImpactPoint.ToString(), Hit.bBlockingHit,
					Hit.GetActor() && Hit.GetActor()->GetActorEnableCollision(), Component ? static_cast<int32>(Component->GetCollisionEnabled()) : -1,
					*(Component ? Component->Bounds.Origin.ToString() : FString(TEXT("none"))), *(Component ? Component->Bounds.BoxExtent.ToString() : FString(TEXT("none"))),
					*GetNameSafe(HitSegment ? HitSegment->GetStartNode() : nullptr),
					*(HitSegment && HitSegment->GetStartNode() ? HitSegment->GetStartNode()->GetPathNodeGUID().ToString() : FString(TEXT("none"))),
					*GetNameSafe(HitSegment ? HitSegment->GetEndNode() : nullptr),
					*(HitSegment && HitSegment->GetEndNode() ? HitSegment->GetEndNode()->GetPathNodeGUID().ToString() : FString(TEXT("none"))));
			}
		}
		bool bAddedBounds = false;
		TSet<const UPrimitiveComponent*> CurrentBounds;
		for (const FHitResult& Hit : HitResults)
		{
			if (!PathFinder::IsBlueprintSelectionBounds(Hit)) continue;
			const UPrimitiveComponent* Component = Hit.GetComponent();
			if (CurrentBounds.Contains(Component)) continue;
			if (IgnoredBounds.Contains(Component))
			{
				if (bLogClick) PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] branch=duplicate-ignored-blueprint-bounds actor=%s component=%s"), *GetNameSafe(Hit.GetActor()), *GetNameSafe(Component));
				return false;
			}
			if (bLogClick) PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] ignored-blueprint-bounds aim actor=%s component=%s point=%s"), *GetNameSafe(Hit.GetActor()), *GetNameSafe(Component), *Hit.ImpactPoint.ToString());
			IgnoredBounds.Add(Component);
			CurrentBounds.Add(Component);
			QueryParameters.AddIgnoredComponent(Component);
			bAddedBounds = true;
		}
		if (!bAddedBounds) return true;
		}
	};
	if (bLogClick)
	{
		if (!CaptureAimTrace()) return false;
	}
	const bool bShiftDown = FSlateApplication::IsInitialized()
		&& FSlateApplication::Get().GetModifierKeys().IsShiftDown();
	if (bLogClick)
	{
		PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] shift=%d rangeCm=%.0f nodeToleranceCm=%.0f serverAimToleranceCm=%.0f"), bShiftDown, RouteMaintenanceAimRangeCm, RouteMaintenanceNodeToleranceCm, RouteMaintenanceAimToleranceCm);
	}
	if (!bLogClick)
	{
		if (!CaptureAimTrace()) return false;
	}

	for (const FHitResult& HitResult : HitResults)
	{
		AFGVehiclePathSegment* Segment = Cast<AFGVehiclePathSegment>(HitResult.GetActor());
		if (!IsValid(Segment))
		{
			if (!HitResult.bBlockingHit)
			{
				continue;
			}
			if (bLogClick) PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] branch=blocking-aim-hit actor=%s component=%s point=%s"), *GetNameSafe(HitResult.GetActor()), *GetNameSafe(HitResult.GetComponent()), *HitResult.ImpactPoint.ToString());
			OutTarget.FailureReason = NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceOccluded", "No route selected.");
			return false;
		}
		USplineComponent* Spline = Segment->GetSplineComponent();
		if (Spline == nullptr)
		{
			if (bLogClick) PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] branch=missing-spline segment=%s"), *GetNameSafe(Segment));
			OutTarget.FailureReason = NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceNoSpline", "Route spline is unavailable.");
			OutTarget.FailureDisplay = NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceInvalidRouteFeedback", "Cannot use route");
			return false;
		}

		const float NativeSignificanceRangeCm = Segment->GetSignificanceRange_Implementation();
		const float ProjectionDistanceCapCm = FMath::IsFinite(NativeSignificanceRangeCm) && NativeSignificanceRangeCm > 0.0f
			? FMath::Min(NativeSignificanceRangeCm, RouteMaintenanceAimRangeCm)
			: RouteMaintenanceAimRangeCm;
		float SplitDistance = 0.0f;
		FVector SplineLocation = FVector::ZeroVector;
		if (!PathFinder::ControlTool::TryGetRouteMaintenanceSplitFromViewRay(
			Spline,
			ViewLocation,
			ViewRotation.Vector(),
			ProjectionDistanceCapCm,
			SplitDistance,
			SplineLocation))
		{
			if (bLogClick) PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] branch=projection-failed segment=%s projectionCapCm=%.1f splineLength=%.1f"), *GetNameSafe(Segment), ProjectionDistanceCapCm, Spline->GetSplineLength());
			OutTarget.FailureReason = NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceAimProjection", "Route aim projection is unavailable.");
			OutTarget.FailureDisplay = NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceInvalidRouteFeedback", "Cannot use route");
			return false;
		}
		if (SplineLocation.ContainsNaN()
			|| FVector::DistSquared(ViewLocation, SplineLocation) > FMath::Square(ProjectionDistanceCapCm))
		{
			if (bLogClick) PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] branch=projection-out-of-range segment=%s point=%s projectionCapCm=%.1f"), *GetNameSafe(Segment), *SplineLocation.ToString(), ProjectionDistanceCapCm);
			continue;
		}
		if (bLogClick)
		{
			const FVector Direction = ViewRotation.Vector();
			const float AlongRay = FVector::DotProduct(SplineLocation - ViewLocation, Direction);
			const FVector RayPoint = ViewLocation + Direction * FMath::Clamp(AlongRay, 0.0f, ProjectionDistanceCapCm);
			PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] projected segment=%s splinePoint=%s distanceAlongSpline=%.1f alongRay=%.1f rayDistance=%.1fcm projectionCapCm=%.1f junction=%d vehiclesOnSegment=%d"),
				*GetNameSafe(Segment), *SplineLocation.ToString(), SplitDistance, AlongRay, FVector::Distance(RayPoint, SplineLocation), ProjectionDistanceCapCm, Segment->IsJunctionBlock(), Segment->GetVehicles().Num());
		}
		FCollisionQueryParams OcclusionQueryParameters(SCENE_QUERY_STAT(PathFinderRouteMaintenanceAimProjection), false);
		OcclusionQueryParameters.AddIgnoredActor(this);
		OcclusionQueryParameters.AddIgnoredActor(PlayerController->GetPawn());
		OcclusionQueryParameters.AddIgnoredActor(Segment);
		FHitResult OcclusionHit;
		if (PathFinder::TraceRouteMaintenanceVisibility(World, OcclusionHit, ViewLocation, SplineLocation, OcclusionQueryParameters, bLogClick))
		{
			if (bLogClick)
			{
				PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteClick] projection occluded actor=%s component=%s point=%s splinePoint=%s"), *GetNameSafe(OcclusionHit.GetActor()), *GetNameSafe(OcclusionHit.GetComponent()), *OcclusionHit.ImpactPoint.ToString(), *SplineLocation.ToString());
			}
			OutTarget.FailureReason = NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceOccluded", "No route selected.");
			return false;
		}
		if (SelectedControlMode == EPathFinderControlMode::MendRoute)
		{
			OutTarget.Kind = ERouteMaintenanceTargetKind::Mend;
			OutTarget.Segment = Segment;
			OutTarget.AimDistanceAlongSpline = SplitDistance;
			return true;
		}
		AFGVehiclePathNode* ClosestEndpoint = nullptr;
		float ClosestEndpointDistance = TNumericLimits<float>::Max();
		for (AFGVehiclePathNode* Endpoint : {Segment->GetStartNode(), Segment->GetEndNode()})
		{
			if (!IsValid(Endpoint))
			{
				continue;
			}
			const float EndpointDistance = FVector::Distance(SplineLocation, Endpoint->GetActorLocation());
			if (EndpointDistance <= RouteMaintenanceNodeToleranceCm && EndpointDistance < ClosestEndpointDistance)
			{
				ClosestEndpoint = Endpoint;
				ClosestEndpointDistance = EndpointDistance;
			}
		}

		const ERouteMaintenanceTargetKind SelectedTargetKind = SelectRouteMaintenanceTargetKind(
			bShiftDown,
			Segment->IsJunctionBlock(),
			false,
			ClosestEndpoint != nullptr);
		if (bLogClick) PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] branch=operation-choice kind=%d endpoint=%s endpointDistance=%.1f splineLength=%.1f"), static_cast<int32>(SelectedTargetKind), *GetNameSafe(ClosestEndpoint), ClosestEndpointDistance, Spline->GetSplineLength());
		if (SelectedTargetKind == ERouteMaintenanceTargetKind::Minimize)
		{
			const FPathFinderRouteMaintenanceResult MinimizeResult = FPathFinderRouteMaintenance::QueryMinimizeGeometry(Segment, nullptr);
			if (MinimizeResult.bSucceeded)
			{
				OutTarget.Kind = ERouteMaintenanceTargetKind::Minimize;
				OutTarget.Segment = Segment;
				OutTarget.AimDistanceAlongSpline = SplitDistance;
				return true;
			}
			OutTarget.FailureReason = FText::FromString(MinimizeResult.FailureReason);
			OutTarget.FailureDisplay = PathFinder::ControlTool::GetRouteMaintenanceStatusDisplayText(MinimizeResult.Status);
			return false;
		}
		if (SelectedTargetKind == ERouteMaintenanceTargetKind::None)
		{
			OutTarget.FailureReason = NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceMinimizeUnavailable", "Cannot minimize");
			OutTarget.FailureDisplay = OutTarget.FailureReason;
			return false;
		}

		if (ClosestEndpoint != nullptr)
		{
			const auto CountValidAttachedRoutes = [](
				const AFGVehiclePathNode* Endpoint,
				const TArray<AFGVehiclePathSegment*>& Connections,
				const bool bIncoming)
			{
				TSet<const AFGVehiclePathSegment*> ValidRoutes;
				for (AFGVehiclePathSegment* Connection : Connections)
				{
					if (IsValid(Connection)
						&& (bIncoming ? Connection->GetEndNode() == Endpoint : Connection->GetStartNode() == Endpoint))
					{
						ValidRoutes.Add(Connection);
					}
				}
				return ValidRoutes.Num();
			};
			const int32 IncomingRouteCount = CountValidAttachedRoutes(ClosestEndpoint, ClosestEndpoint->GetArrivingConnections(), true);
			const int32 OutgoingRouteCount = CountValidAttachedRoutes(ClosestEndpoint, ClosestEndpoint->GetLeavingConnections(), false);
			if (IncomingRouteCount > 1 || OutgoingRouteCount > 1)
			{
				OutTarget.Kind = ERouteMaintenanceTargetKind::AmbiguousMerge;
				OutTarget.Node = ClosestEndpoint;
				OutTarget.Segment = Segment;
				return true;
			}
			if (IncomingRouteCount != 1 || OutgoingRouteCount != 1)
			{
				OutTarget.FailureReason = NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceJunction", "Aim at a one-in / one-out route join.");
				OutTarget.FailureDisplay = NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceCannotMergeFeedback", "Cannot merge");
				return false;
			}
			OutTarget.Kind = ERouteMaintenanceTargetKind::Merge;
			OutTarget.Node = ClosestEndpoint;
			return true;
		}

		OutTarget.Kind = ERouteMaintenanceTargetKind::Split;
		OutTarget.Segment = Segment;
		OutTarget.SplitDistanceAlongSpline = SplitDistance;
		return true;
	}

	if (bLogClick) PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] branch=no-segment-hit"));
	OutTarget.FailureReason = NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceAim", "Aim at route.");
	return false;
}

bool APathFinderControlTool::IsRouteMaintenanceSplitDistanceValid(const float SplineLength, const float SplitDistanceAlongSpline)
{
	return FMath::IsFinite(SplineLength)
		&& FMath::IsFinite(SplitDistanceAlongSpline)
		&& SplineLength > RouteMaintenanceNodeToleranceCm * 2.0f
		&& SplitDistanceAlongSpline > RouteMaintenanceNodeToleranceCm
		&& SplitDistanceAlongSpline < SplineLength - RouteMaintenanceNodeToleranceCm;
}

bool APathFinderControlTool::IsRouteMaintenanceRayIntentWithinTolerance(
	const FVector& ViewLocation,
	const FVector& ViewDirection,
	const FVector& IntendedLocation)
{
	const FVector NormalizedDirection = ViewDirection.GetSafeNormal();
	if (NormalizedDirection.IsNearlyZero())
	{
		return false;
	}

	const float DistanceAlongRay = FVector::DotProduct(IntendedLocation - ViewLocation, NormalizedDirection);
	if (!FMath::IsFinite(DistanceAlongRay) || DistanceAlongRay < 0.0f || DistanceAlongRay > RouteMaintenanceAimRangeCm)
	{
		return false;
	}

	const FVector ClosestPointOnRay = ViewLocation + NormalizedDirection * DistanceAlongRay;
	return FVector::DistSquared(ClosestPointOnRay, IntendedLocation) <= FMath::Square(RouteMaintenanceAimToleranceCm);
}

bool APathFinderControlTool::ValidateRouteMaintenanceRequest(FString& OutFailureReason, const EPathFinderControlMode RequiredMode) const
{
	if (!IsEquipped())
	{
		OutFailureReason = TEXT("Route tool is not equipped.");
		return false;
	}
	if (ServerValidatedControlMode != RequiredMode)
	{
		OutFailureReason = TEXT("Route maintenance mode is not active.");
		return false;
	}
	return true;
}

bool APathFinderControlTool::ValidateRouteMaintenanceWorldIntent(
	AActor* ExpectedActor,
	const FVector& IntendedLocation,
	FString& OutFailureReason) const
{
	AFGPlayerController* PlayerController = Cast<AFGPlayerController>(GetInstigatorController());
	UWorld* World = GetWorld();
	if (PlayerController == nullptr || World == nullptr)
	{
		OutFailureReason = TEXT("No authoritative player view is available.");
		return false;
	}

	FVector ViewLocation;
	FRotator ViewRotation;
	PlayerController->GetPlayerViewPoint(ViewLocation, ViewRotation);
	if (!IsRouteMaintenanceRayIntentWithinTolerance(ViewLocation, ViewRotation.Vector(), IntendedLocation))
	{
		OutFailureReason = TEXT("Route target is outside the authorized aim corridor.");
		return false;
	}

	FCollisionQueryParams QueryParameters(SCENE_QUERY_STAT(PathFinderRouteMaintenanceServerIntent), false);
	QueryParameters.AddIgnoredActor(this);
	QueryParameters.AddIgnoredActor(GetInstigator());
	QueryParameters.AddIgnoredActor(ExpectedActor);
	if (AFGVehiclePathNode* ExpectedNode = Cast<AFGVehiclePathNode>(ExpectedActor);
		ExpectedNode != nullptr && IsMergeableRouteMaintenanceNode(ExpectedNode))
	{
		PathFinder::AddRouteMaintenanceNodeSegmentsToIgnoredActors(QueryParameters, ExpectedNode);
	}
	FHitResult OcclusionHit;
	if (PathFinder::TraceRouteMaintenanceVisibility(World, OcclusionHit, ViewLocation, IntendedLocation, QueryParameters, false))
	{
		OutFailureReason = TEXT("Another object blocks this route.");
		return false;
	}
	return true;
}

bool APathFinderControlTool::ValidateRouteMaintenanceSplitIntent(
	AFGVehiclePathSegment* Segment,
	const float SplitDistanceAlongSpline,
	FString& OutFailureReason) const
{
	if (!IsValid(Segment) || Segment->GetSplineComponent() == nullptr)
	{
		OutFailureReason = TEXT("Route segment is unavailable.");
		return false;
	}

	USplineComponent* Spline = Segment->GetSplineComponent();
	const float SplineLength = Spline->GetSplineLength();
	if (!IsRouteMaintenanceSplitDistanceValid(SplineLength, SplitDistanceAlongSpline))
	{
		OutFailureReason = TEXT("Route split must remain clear of both endpoints.");
		return false;
	}

	const FVector IntendedLocation = Spline->GetLocationAtDistanceAlongSpline(SplitDistanceAlongSpline, ESplineCoordinateSpace::World);
	if (!FMath::IsFinite(IntendedLocation.X) || !FMath::IsFinite(IntendedLocation.Y) || !FMath::IsFinite(IntendedLocation.Z))
	{
		OutFailureReason = TEXT("Route split location is invalid.");
		return false;
	}
	return ValidateRouteMaintenanceWorldIntent(Segment, IntendedLocation, OutFailureReason);
}

bool APathFinderControlTool::ValidateRouteMaintenanceMergeIntent(AFGVehiclePathNode* Node, FString& OutFailureReason) const
{
	if (!IsMergeableRouteMaintenanceNode(Node))
	{
		OutFailureReason = TEXT("Route join must have one incoming and one outgoing connection.");
		return false;
	}
	return ValidateRouteMaintenanceWorldIntent(Node, Node->GetActorLocation(), OutFailureReason);
}

bool APathFinderControlTool::bHoverDiagnosticsEnabled = false;

void APathFinderControlTool::SetHoverDiagnosticsEnabled(const bool bEnabled)
{
	bHoverDiagnosticsEnabled = bEnabled;
}

bool APathFinderControlTool::IsHoverDiagnosticsEnabled()
{
	return bHoverDiagnosticsEnabled;
}

void APathFinderControlTool::SyncHoverDiagnosticCapture()
{
	const uint64 Generation = FPathFinderRouteMaintenanceDiagnostics::GetHoverCaptureGeneration();
	if (HoverDiagnosticGeneration == Generation) return;
	HoverDiagnosticGeneration = Generation;
	LastHoverDiagnosticSeconds = -1.0;
	LastHoverTransitionSeconds = -1.0;
	SuppressedHoverTransitions = 0;
}

void APathFinderControlTool::WriteHoverSnapshot(FOutputDevice& Output)
{
	SyncHoverDiagnosticCapture();
	WriteHoverProbe(TEXT("state"), Output);
	WriteHoverProbe(TEXT("preview"), Output);
	FRouteMaintenanceTarget Evaluated;
	TryGetRouteMaintenanceTarget(Evaluated, true);
	if (Evaluated.Kind == ERouteMaintenanceTargetKind::None) LogNearbyRouteCandidates();
	const FString Result = FString::Printf(TEXT("[RouteHover] snapshot evaluation kind=%d segment=%s node=%s failure=%s; trace details in Saved/Logs/PathFinderRouteMaintenance.log"),
		static_cast<int32>(Evaluated.Kind), *GetNameSafe(Evaluated.Segment.Get()), *GetNameSafe(Evaluated.Node.Get()), *Evaluated.FailureReason.ToString());
	Output.Logf(TEXT("%s"), *Result);
	FPathFinderRouteMaintenanceDiagnostics::RecordClickLine(Result);
}

bool APathFinderControlTool::WriteHoverProbe(const FString& Method, FOutputDevice& Output)
{
	SyncHoverDiagnosticCapture();
	if (Method == TEXT("state"))
	{
		const FString State = FString::Printf(TEXT("[RouteHover] enabled=%d equipped=%d local=%d mode=%d targetingAllowed=%d targetingComponent=%s targetingActive=%d targetingTick=%d previewComponent=%s preview=%d highlightedSegments=%d currentKind=%d currentSegment=%s currentNode=%s currentFailure=%s suppressedTransitions=%u rangeCm=%.0f nodeToleranceCm=%.0f serverAimToleranceCm=%.0f"),
		bHoverDiagnosticsEnabled, IsEquipped(), IsLocalInstigator(), static_cast<int32>(SelectedControlMode),
		IsRouteMaintenanceTargetingAllowed(), *GetNameSafe(RouteMaintenanceTargeting.Get()),
		RouteMaintenanceTargeting != nullptr && RouteMaintenanceTargeting->IsTargetingActive(),
		RouteMaintenanceTargeting != nullptr && RouteMaintenanceTargeting->IsComponentTickEnabled(), *GetNameSafe(RouteMaintenancePreview.Get()),
		RouteMaintenancePreview != nullptr && RouteMaintenancePreview->IsPreviewShown(),
		RouteMaintenancePreview != nullptr ? RouteMaintenancePreview->GetHighlightedSegmentCount() : 0,
		static_cast<int32>(RouteMaintenanceTarget.Kind), *GetNameSafe(RouteMaintenanceTarget.Segment.Get()),
		*GetNameSafe(RouteMaintenanceTarget.Node.Get()), *RouteMaintenanceTarget.FailureReason.ToString(), SuppressedHoverTransitions,
		RouteMaintenanceAimRangeCm, RouteMaintenanceNodeToleranceCm, RouteMaintenanceAimToleranceCm);
		Output.Logf(TEXT("%s"), *State);
		FPathFinderRouteMaintenanceDiagnostics::RecordClickLine(State);
		return true;
	}
	if (Method == TEXT("preview"))
	{
		if (RouteMaintenancePreview == nullptr)
		{
			const FString Missing = TEXT("[RouteHover] preview unavailable: preview component missing");
			Output.Logf(TEXT("%s"), *Missing);
			FPathFinderRouteMaintenanceDiagnostics::RecordClickLine(Missing);
			return false;
		}
		const FString PreviewState = RouteMaintenancePreview->DescribeDiagnostics();
		Output.Logf(TEXT("%s"), *PreviewState);
		FPathFinderRouteMaintenanceDiagnostics::RecordClickLine(PreviewState);
		return true;
	}
	if (Method == TEXT("candidates")) return LogNearbyRouteCandidates(&Output);
	if (Method != TEXT("evaluate")) return false;
	const bool bHasView = Cast<AFGPlayerController>(GetInstigatorController()) != nullptr && GetWorld() != nullptr;
	FRouteMaintenanceTarget Evaluated;
	const bool bFound = TryGetRouteMaintenanceTarget(Evaluated, true);
	const FString Result = FString::Printf(TEXT("[RouteHover] evaluate found=%d kind=%d segment=%s node=%s failure=%s targetingAllowed=%d; collision details in log"),
		bFound, static_cast<int32>(Evaluated.Kind), *GetNameSafe(Evaluated.Segment.Get()), *GetNameSafe(Evaluated.Node.Get()), *Evaluated.FailureReason.ToString(), IsRouteMaintenanceTargetingAllowed());
	Output.Logf(TEXT("%s"), *Result);
	FPathFinderRouteMaintenanceDiagnostics::RecordClickLine(Result);
	return bHasView;
}

void APathFinderControlTool::UpdateRouteMaintenanceTarget(const bool bLogClick)
{
	if (bHoverDiagnosticsEnabled) SyncHoverDiagnosticCapture();
	const auto PreviousKind = RouteMaintenanceTarget.Kind;
	const auto PreviousSegment = RouteMaintenanceTarget.Segment;
	const auto PreviousNode = RouteMaintenanceTarget.Node;
	const FText PreviousFailure = RouteMaintenanceTarget.FailureReason;
	const TCHAR* PreviousGeometry = RouteMaintenancePreview ? RouteMaintenancePreview->GetGeometryDiagnostic() : nullptr;
	const TCHAR* PreviousHighlight = RouteMaintenancePreview ? RouteMaintenancePreview->GetHighlightDiagnostic() : nullptr;
	const bool bPreviousShown = RouteMaintenancePreview && RouteMaintenancePreview->IsPreviewShown();
	const int32 PreviousHighlights = RouteMaintenancePreview ? RouteMaintenancePreview->GetHighlightedSegmentCount() : 0;
	const double Now = bHoverDiagnosticsEnabled ? FPlatformTime::Seconds() : 0.0;
	const bool bLogHover = bHoverDiagnosticsEnabled && (LastHoverDiagnosticSeconds < 0.0 || Now - LastHoverDiagnosticSeconds >= 1.0);
	if (bLogHover)
	{
		LastHoverDiagnosticSeconds = Now;
		PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] evaluation time=%.3f"), Now);
	}
	FRouteMaintenanceTarget NewTarget;
	TryGetRouteMaintenanceTarget(NewTarget, bLogClick || bLogHover);
	RouteMaintenanceTarget = MoveTemp(NewTarget);
	if (RouteMaintenancePreview != nullptr)
	{
		switch (RouteMaintenanceTarget.Kind)
		{
		case ERouteMaintenanceTargetKind::Split:
			RouteMaintenancePreview->SetSplitTarget(
				RouteMaintenanceTarget.Segment.Get(),
				RouteMaintenanceTarget.SplitDistanceAlongSpline);
			break;
		case ERouteMaintenanceTargetKind::Merge:
			RouteMaintenancePreview->SetMergeTarget(RouteMaintenanceTarget.Node.Get());
			break;
		case ERouteMaintenanceTargetKind::AmbiguousMerge:
			RouteMaintenancePreview->SetAmbiguousMergeTarget(
				RouteMaintenanceTarget.Node.Get(), RouteMaintenanceTarget.Segment.Get());
			break;
		case ERouteMaintenanceTargetKind::Minimize:
			RouteMaintenancePreview->SetMinimizeTarget(
				RouteMaintenanceTarget.Segment.Get(),
				RouteMaintenanceTarget.AimDistanceAlongSpline);
			break;
		case ERouteMaintenanceTargetKind::Mend:
			RouteMaintenancePreview->SetMendTarget(RouteMaintenanceTarget.Segment.Get(), RouteMaintenanceTarget.AimDistanceAlongSpline);
			break;
		case ERouteMaintenanceTargetKind::None:
		default:
			RouteMaintenancePreview->HidePreview();
			break;
		}
	}
	if (bHoverDiagnosticsEnabled && (PreviousKind != RouteMaintenanceTarget.Kind || PreviousSegment != RouteMaintenanceTarget.Segment || PreviousNode != RouteMaintenanceTarget.Node || !PreviousFailure.EqualTo(RouteMaintenanceTarget.FailureReason)
		|| PreviousGeometry != (RouteMaintenancePreview ? RouteMaintenancePreview->GetGeometryDiagnostic() : nullptr)
		|| PreviousHighlight != (RouteMaintenancePreview ? RouteMaintenancePreview->GetHighlightDiagnostic() : nullptr)
		|| bPreviousShown != (RouteMaintenancePreview && RouteMaintenancePreview->IsPreviewShown())
		|| PreviousHighlights != (RouteMaintenancePreview ? RouteMaintenancePreview->GetHighlightedSegmentCount() : 0)))
	{
		if (LastHoverTransitionSeconds < 0.0 || Now - LastHoverTransitionSeconds >= 0.2)
		{
			PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] transition kind=%d segment=%s node=%s failure=%s preview=%d highlights=%d suppressed=%u"), static_cast<int32>(RouteMaintenanceTarget.Kind), *GetNameSafe(RouteMaintenanceTarget.Segment.Get()), *GetNameSafe(RouteMaintenanceTarget.Node.Get()), *RouteMaintenanceTarget.FailureReason.ToString(), RouteMaintenancePreview && RouteMaintenancePreview->IsPreviewShown(), RouteMaintenancePreview ? RouteMaintenancePreview->GetHighlightedSegmentCount() : 0, SuppressedHoverTransitions);
			if (RouteMaintenancePreview) PATHFINDER_ROUTE_CLICK_LOG(TEXT("%s"), *RouteMaintenancePreview->DescribeDiagnostics());
			LastHoverTransitionSeconds = Now;
			SuppressedHoverTransitions = 0;
		}
		else ++SuppressedHoverTransitions;
	}
	if (bLogHover)
	{
		PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteHover] kind=%d segment=%s node=%s failure=%s preview=%d highlightedSegments=%d suppressed=%u"),
			static_cast<int32>(RouteMaintenanceTarget.Kind), *GetNameSafe(RouteMaintenanceTarget.Segment.Get()), *GetNameSafe(RouteMaintenanceTarget.Node.Get()),
			*RouteMaintenanceTarget.FailureReason.ToString(), RouteMaintenancePreview != nullptr && RouteMaintenancePreview->IsPreviewShown(),
			RouteMaintenancePreview != nullptr ? RouteMaintenancePreview->GetHighlightedSegmentCount() : 0, SuppressedHoverTransitions);
		SuppressedHoverTransitions = 0;
		if (RouteMaintenancePreview != nullptr)
		{
			const FString PreviewState = RouteMaintenancePreview->DescribeDiagnostics();
			PATHFINDER_ROUTE_CLICK_LOG(TEXT("%s"), *PreviewState);
		}
		if (RouteMaintenanceTarget.Kind == ERouteMaintenanceTargetKind::None) LogNearbyRouteCandidates();
	}
	RepaintFunctionDisplay();
}

bool APathFinderControlTool::IsRouteMaintenanceTargetingAllowed() const
{
	return IsLocalInstigator() && (SelectedControlMode == EPathFinderControlMode::RouteMaintenance || SelectedControlMode == EPathFinderControlMode::MendRoute);
}

void APathFinderControlTool::StopRouteMaintenanceTargeting()
{
	if (RouteMaintenanceTargeting != nullptr && RouteMaintenanceTargeting->IsTargetingActive())
	{
		EndRouteMaintenance();
	}
}

void APathFinderControlTool::RefreshRouteMaintenanceTargeting()
{
	if (IsRouteMaintenanceTargetingAllowed())
	{
		UpdateRouteMaintenanceTarget();
	}
}

void APathFinderControlTool::ShowRouteMaintenanceStatus(
	const FText& DisplayStatus,
	const bool bSucceeded,
	const FString& Diagnostic,
	const bool bBusy)
{
	if (!Diagnostic.IsEmpty())
	{
		UE_LOG(LogPathFinderRouteMaintenance, Warning, TEXT("Route maintenance request failed: %s"), *Diagnostic);
	}
	RouteMaintenanceStatus = DisplayStatus;
	bRouteMaintenanceSucceeded = bSucceeded;
	bRouteMaintenanceBusy = bBusy;
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(RouteMaintenanceStatusTimer);
		World->GetTimerManager().ClearTimer(RouteMaintenanceStatusFadeTimer);
		const float Duration = bSucceeded && !bBusy ? RouteMaintenanceSuccessStatusDurationSeconds : RouteMaintenanceErrorStatusDurationSeconds;
		RouteMaintenanceStatusEndTime = World->GetTimeSeconds() + Duration;
		World->GetTimerManager().SetTimer(
			RouteMaintenanceStatusTimer,
			this,
			&APathFinderControlTool::BeginRouteMaintenanceStatusFade,
			Duration - RouteMaintenanceStatusFadeSeconds,
			false);
	}
	RepaintFunctionDisplay();
}

void APathFinderControlTool::ClearRouteMaintenanceStatus()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(RouteMaintenanceStatusTimer);
		World->GetTimerManager().ClearTimer(RouteMaintenanceStatusFadeTimer);
	}
	RouteMaintenanceStatus = FText::GetEmpty();
	RouteMaintenanceStatusEndTime = 0.0;
	RepaintFunctionDisplay();
}

void APathFinderControlTool::BeginRouteMaintenanceStatusFade()
{
	if (UWorld* World = GetWorld())
	{
		UpdateRouteMaintenanceStatusFade();
		if (!RouteMaintenanceStatus.IsEmpty())
		{
			World->GetTimerManager().SetTimer(RouteMaintenanceStatusFadeTimer, this,
				&APathFinderControlTool::UpdateRouteMaintenanceStatusFade, 1.0f / 30.0f, true);
		}
	}
}

void APathFinderControlTool::UpdateRouteMaintenanceStatusFade()
{
	if (UWorld* World = GetWorld())
	{
		if (World->GetTimeSeconds() >= RouteMaintenanceStatusEndTime)
		{
			ClearRouteMaintenanceStatus();
			return;
		}
		RepaintFunctionDisplay();
	}
}

void APathFinderControlTool::ShowAmbiguousMergePopup()
{
	ClearAmbiguousMergePopup();
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}

	AFGPlayerController* PlayerController = Cast<AFGPlayerController>(GetInstigatorController());
	ULocalPlayer* LocalPlayer = IsValid(PlayerController) ? PlayerController->GetLocalPlayer() : nullptr;
	UGameInstance* GameInstance = IsValid(LocalPlayer) ? LocalPlayer->GetGameInstance() : nullptr;
	UGameViewportClient* ViewportClient = IsValid(GameInstance) ? GameInstance->GetGameViewportClient() : nullptr;
	if (!IsValid(LocalPlayer) || !IsValid(ViewportClient))
	{
		return;
	}

	SAssignNew(AmbiguousMergePopupWidget, SOverlay)
		.Visibility(EVisibility::HitTestInvisible)
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
			.Padding(FMargin(24.0f, 16.0f))
			.BorderBackgroundColor(FLinearColor(0.015f, 0.025f, 0.035f, 0.88f))
			[
				SNew(STextBlock)
				.Text(NSLOCTEXT("PathFinder", "AmbiguousRouteMergePopup", "More than one route is linked here.\nLeave one route on each side to merge."))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 18))
				.Justification(ETextJustify::Center)
				.ColorAndOpacity(FSlateColor(FLinearColor::White))
			]
		];
	AmbiguousMergePopupLocalPlayer = LocalPlayer;
	AmbiguousMergePopupViewportClient = ViewportClient;
	ViewportClient->AddViewportWidgetForPlayer(LocalPlayer, AmbiguousMergePopupWidget.ToSharedRef(), 1000);
	if (UWorld* World = GetWorld())
	{
		AmbiguousMergePopupEndTime = World->GetTimeSeconds()
			+ AmbiguousMergePopupHoldDurationSeconds + AmbiguousMergePopupFadeSeconds;
		World->GetTimerManager().SetTimer(
			AmbiguousMergePopupTimer,
			this,
			&APathFinderControlTool::BeginAmbiguousMergePopupFade,
			AmbiguousMergePopupHoldDurationSeconds,
			false);
	}
	else
	{
		ClearAmbiguousMergePopup();
	}
}

void APathFinderControlTool::ClearAmbiguousMergePopup()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(AmbiguousMergePopupTimer);
		World->GetTimerManager().ClearTimer(AmbiguousMergePopupFadeTimer);
	}
	if (AmbiguousMergePopupWidget.IsValid())
	{
		if (UGameViewportClient* ViewportClient = AmbiguousMergePopupViewportClient.Get())
		{
			if (ULocalPlayer* LocalPlayer = AmbiguousMergePopupLocalPlayer.Get())
			{
				ViewportClient->RemoveViewportWidgetForPlayer(LocalPlayer, AmbiguousMergePopupWidget.ToSharedRef());
			}
		}
		AmbiguousMergePopupWidget.Reset();
	}
	AmbiguousMergePopupLocalPlayer.Reset();
	AmbiguousMergePopupViewportClient.Reset();
	AmbiguousMergePopupEndTime = 0.0;
}

void APathFinderControlTool::BeginAmbiguousMergePopupFade()
{
	if (!AmbiguousMergePopupWidget.IsValid())
	{
		ClearAmbiguousMergePopup();
		return;
	}
	if (UWorld* World = GetWorld())
	{
		UpdateAmbiguousMergePopupFade();
		if (AmbiguousMergePopupWidget.IsValid())
		{
			World->GetTimerManager().SetTimer(
				AmbiguousMergePopupFadeTimer,
				this,
				&APathFinderControlTool::UpdateAmbiguousMergePopupFade,
				1.0f / 30.0f,
				true);
		}
	}
	else
	{
		ClearAmbiguousMergePopup();
	}
}

void APathFinderControlTool::UpdateAmbiguousMergePopupFade()
{
	UWorld* World = GetWorld();
	if (!IsValid(World) || !AmbiguousMergePopupWidget.IsValid())
	{
		ClearAmbiguousMergePopup();
		return;
	}
	const double FadeStartTime = AmbiguousMergePopupEndTime - AmbiguousMergePopupFadeSeconds;
	const float FadeProgress = FMath::Clamp(
		static_cast<float>((World->GetTimeSeconds() - FadeStartTime) / AmbiguousMergePopupFadeSeconds),
		0.0f,
		1.0f);
	AmbiguousMergePopupWidget->SetRenderOpacity(1.0f - FadeProgress);
	if (FadeProgress >= 1.0f)
	{
		ClearAmbiguousMergePopup();
	}
}

void APathFinderControlTool::HandleRouteMaintenancePrimaryAction()
{
	ClearRouteMaintenanceStatus();
	UpdateRouteMaintenanceTarget(true);
	const AFGVehiclePathSegment* SelectedSegment = RouteMaintenanceTarget.Segment.Get();
	const AFGVehiclePathNode* SelectedNode = RouteMaintenanceTarget.Node.Get();
	PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteClick] result kind=%d segment=%s start=%s end=%s node=%s nodeGuid=%s splitDistance=%.1f aimDistance=%.1f failure=%s"),
		static_cast<int32>(RouteMaintenanceTarget.Kind), *GetNameSafe(SelectedSegment),
		*GetNameSafe(SelectedSegment ? SelectedSegment->GetStartNode() : nullptr), *GetNameSafe(SelectedSegment ? SelectedSegment->GetEndNode() : nullptr),
		*GetNameSafe(SelectedNode), *(SelectedNode ? SelectedNode->GetPathNodeGUID().ToString() : FString(TEXT("none"))),
		RouteMaintenanceTarget.SplitDistanceAlongSpline, RouteMaintenanceTarget.AimDistanceAlongSpline, *RouteMaintenanceTarget.FailureReason.ToString());
	LogNearbyRouteCandidates();
	if (RouteMaintenanceTarget.Kind == ERouteMaintenanceTargetKind::AmbiguousMerge)
	{
		ShowAmbiguousMergePopup();
		return;
	}
	RequestedRouteMaintenanceKind = RouteMaintenanceTarget.Kind;
	if (RouteMaintenanceTarget.Kind == ERouteMaintenanceTargetKind::Split)
	{
		ServerRequestRouteSplit(RouteMaintenanceTarget.Segment.Get(), RouteMaintenanceTarget.SplitDistanceAlongSpline, CurrentRouteMaintenanceRequestId);
	}
	else if (RouteMaintenanceTarget.Kind == ERouteMaintenanceTargetKind::Merge)
	{
		ServerRequestRouteMerge(RouteMaintenanceTarget.Node.Get(), CurrentRouteMaintenanceRequestId);
	}
	else if (RouteMaintenanceTarget.Kind == ERouteMaintenanceTargetKind::Minimize)
	{
		ServerRequestRouteMinimize(RouteMaintenanceTarget.Segment.Get(), RouteMaintenanceTarget.AimDistanceAlongSpline, CurrentRouteMaintenanceRequestId);
	}
	else if (RouteMaintenanceTarget.Kind == ERouteMaintenanceTargetKind::Mend)
	{
		ServerRequestRouteMend(RouteMaintenanceTarget.Segment.Get(), RouteMaintenanceTarget.AimDistanceAlongSpline, CurrentRouteMaintenanceRequestId);
	}
	else
	{
		ShowNotification(RouteMaintenanceTarget.FailureDisplay.IsEmpty()
			? NSLOCTEXT("PathFinder", "ControlToolNoRouteDetected", "No route detected")
			: RouteMaintenanceTarget.FailureDisplay);
		const bool bShiftDown = FSlateApplication::IsInitialized()
			&& FSlateApplication::Get().GetModifierKeys().IsShiftDown();
		ShowRouteMaintenanceStatus(
			bShiftDown
				? NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceMinimizeUnavailable", "Cannot minimize")
				: NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceNoTargetDisplay", "No route selected"),
			false,
			RouteMaintenanceTarget.FailureReason.ToString());
	}
}

bool APathFinderControlTool::LogNearbyRouteCandidates(FOutputDevice* Output) const
{
	// Registry geometry remains available when visualization colliders are absent. Bound both
	// traversal and output; endpoint-chord distance is only an approximation for curved paths.
	AFGPlayerController* PlayerController = Cast<AFGPlayerController>(GetInstigatorController());
	AFGVehicleSubsystem* VehicleSubsystem = AFGVehicleSubsystem::Get(this);
	if (PlayerController && VehicleSubsystem)
	{
		FVector ViewLocation;
		FRotator ViewRotation;
		PlayerController->GetPlayerViewPoint(ViewLocation, ViewRotation);
		const FVector RayEnd = ViewLocation + ViewRotation.Vector() * 20000.0;
		struct FCandidate
		{
			double DistanceSquared;
			int32 NetworkId;
			int32 SegmentIndex;
			FGuid From;
			FGuid To;
		};
		TArray<FCandidate> Candidates;
		int32 Examined = 0;
		constexpr int32 MaxExamined = 4096;
		for (const UFGVehiclePathNetwork* Network : VehicleSubsystem->GetAllPathNetworks())
		{
			if (Examined >= MaxExamined) break;
			if (!IsValid(Network)) continue;
			const auto& Nodes = Network->GetPathNodes();
			const auto& Segments = Network->GetPathSegments();
			for (int32 Index = 0; Index < Segments.Num() && Examined < MaxExamined; ++Index)
			{
				++Examined;
				const auto& Segment = Segments[Index];
				if (!Nodes.IsValidIndex(Segment.FromNodeIndex) || !Nodes.IsValidIndex(Segment.ToNodeIndex)) continue;
				const auto& From = Nodes[Segment.FromNodeIndex];
				const auto& To = Nodes[Segment.ToNodeIndex];
				FVector ClosestRay;
				FVector ClosestChord;
				FMath::SegmentDistToSegmentSafe(ViewLocation, RayEnd, From.PathNodeLocation, To.PathNodeLocation, ClosestRay, ClosestChord);
				const double DistanceSquared = FVector::DistSquared(ClosestRay, ClosestChord);
				Candidates.Add({DistanceSquared, Network->GetNetworkID(), Index, From.PathNodeGuid, To.PathNodeGuid});
				Candidates.Sort([](const FCandidate& A, const FCandidate& B) { return A.DistanceSquared < B.DistanceSquared; });
				if (Candidates.Num() > 5) Candidates.Pop();
			}
		}
		const FString Summary = FString::Printf(TEXT("[RouteClick] candidate endpoint-chords examined=%d returned=%d limit=%d (truncation possible)"), Examined, Candidates.Num(), MaxExamined);
		PATHFINDER_ROUTE_CLICK_LOG(TEXT("%s"), *Summary);
		if (Output) Output->Logf(TEXT("%s"), *Summary);
		for (const FCandidate& Candidate : Candidates)
		{
			const FString CandidateDiagnosticLine = FString::Printf(TEXT("[RouteClick] candidate network=%d segmentIndex=%d from=%s to=%s rayChordDistance=%.1fcm"),
				Candidate.NetworkId, Candidate.SegmentIndex, *Candidate.From.ToString(), *Candidate.To.ToString(), FMath::Sqrt(Candidate.DistanceSquared));
			PATHFINDER_ROUTE_CLICK_LOG(TEXT("%s"), *CandidateDiagnosticLine);
			if (Output) Output->Logf(TEXT("%s"), *CandidateDiagnosticLine);
		}
		return true;
	}
	else
	{
		PATHFINDER_ROUTE_CLICK_LOG(TEXT("[RouteClick] candidates unavailable: player or vehicle subsystem missing"));
		if (Output) Output->Logf(TEXT("[RouteClick] candidates unavailable: player or vehicle subsystem missing"));
		return false;
	}
}

void APathFinderControlTool::ServerRequestRouteSplit_Implementation(AFGVehiclePathSegment* Segment, const float SplitDistanceAlongSpline, const FGuid RequestId)
{
	const FString ActionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	FPathFinderRouteMaintenanceDiagnostics::RecordActionStart(TEXT("split"), ActionId);
	const FPathFinderRouteMaintenanceActionSnapshot Snapshot = FPathFinderRouteMaintenanceDiagnostics::CaptureActionSnapshot(
		Segment, nullptr, SplitDistanceAlongSpline);
	FString FailureReason;
	if (!ValidateRouteMaintenanceRequest(FailureReason)
		|| !ValidateRouteMaintenanceSplitIntent(Segment, SplitDistanceAlongSpline, FailureReason))
	{
		FPathFinderRouteMaintenanceResult Rejected;
		Rejected.FailureReason = FailureReason;
		FPathFinderRouteMaintenanceDiagnostics::RecordActionResult(TEXT("split"), ActionId, TEXT("server.request.intent"), Rejected, Snapshot);
		ClientReceiveRouteMaintenanceResult(false, static_cast<uint8>(EPathFinderRouteMaintenanceStatus::Rejected), FailureReason, RequestId);
		return;
	}

	const FPathFinderRouteMaintenanceResult Result = FPathFinderRouteMaintenance::ExecuteSplitServer(
		Segment,
		SplitDistanceAlongSpline,
		nullptr);
	FPathFinderRouteMaintenanceDiagnostics::RecordActionResult(TEXT("split"), ActionId, TEXT("server.execute.split"), Result, Snapshot);
	ClientReceiveRouteMaintenanceResult(Result.bSucceeded, static_cast<uint8>(Result.bSucceeded ? EPathFinderRouteMaintenanceStatus::SplitUpdated : Result.Status), Result.FailureReason, RequestId);
}

void APathFinderControlTool::ServerRequestRouteMerge_Implementation(AFGVehiclePathNode* Node, const FGuid RequestId)
{
	const FString ActionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	FPathFinderRouteMaintenanceDiagnostics::RecordActionStart(TEXT("merge"), ActionId);
	const FPathFinderRouteMaintenanceActionSnapshot Snapshot = FPathFinderRouteMaintenanceDiagnostics::CaptureActionSnapshot(nullptr, Node);
	FString FailureReason;
	if (!ValidateRouteMaintenanceRequest(FailureReason)
		|| !ValidateRouteMaintenanceMergeIntent(Node, FailureReason))
	{
		FPathFinderRouteMaintenanceResult Rejected;
		Rejected.FailureReason = FailureReason;
		FPathFinderRouteMaintenanceDiagnostics::RecordActionResult(TEXT("merge"), ActionId, TEXT("server.request.intent"), Rejected, Snapshot);
		ClientReceiveRouteMaintenanceResult(false, static_cast<uint8>(EPathFinderRouteMaintenanceStatus::Rejected), FailureReason, RequestId);
		return;
	}

	const FPathFinderRouteMaintenanceResult Result = FPathFinderRouteMaintenance::ExecuteMergeServer(Node, nullptr);
	FPathFinderRouteMaintenanceDiagnostics::RecordActionResult(TEXT("merge"), ActionId, TEXT("server.execute.merge"), Result, Snapshot);
	ClientReceiveRouteMaintenanceResult(Result.bSucceeded, static_cast<uint8>(Result.bSucceeded ? EPathFinderRouteMaintenanceStatus::MergeUpdated : Result.Status), Result.FailureReason, RequestId);
}

bool APathFinderControlTool::ValidateRouteMaintenanceMinimizeIntent(AFGVehiclePathSegment* Segment, const float AimDistanceAlongSpline, FString& OutFailureReason) const
{
	if (!IsValid(Segment) || !FMath::IsFinite(AimDistanceAlongSpline))
	{
		OutFailureReason = TEXT("Invalid minimize target.");
		return false;
	}
	USplineComponent* const Spline = Segment->GetSplineComponent();
	if (Spline == nullptr)
	{
		OutFailureReason = TEXT("Invalid minimize distance.");
		return false;
	}
	const float SplineLength = Spline->GetSplineLength();
	if (!FMath::IsFinite(SplineLength) || SplineLength <= 0.0f || AimDistanceAlongSpline < 0.0f || AimDistanceAlongSpline > SplineLength)
	{
		OutFailureReason = TEXT("Invalid minimize distance.");
		return false;
	}
	if (!Segment->IsJunctionBlock())
	{
		OutFailureReason = TEXT("Route is not eligible for minimization.");
		return false;
	}
	const FPathFinderRouteMaintenanceResult MinimizeResult = FPathFinderRouteMaintenance::QueryMinimizeGeometry(Segment, nullptr);
	if (!MinimizeResult.bSucceeded)
	{
		OutFailureReason = MinimizeResult.FailureReason;
		return false;
	}
	return ValidateRouteMaintenanceWorldIntent(Segment, Spline->GetLocationAtDistanceAlongSpline(AimDistanceAlongSpline, ESplineCoordinateSpace::World), OutFailureReason);
}

bool APathFinderControlTool::ValidateRouteMendIntent(AFGVehiclePathSegment* Segment, const float AimDistanceAlongSpline, FString& OutFailureReason) const
{
	USplineComponent* const Spline = IsValid(Segment) ? Segment->GetSplineComponent() : nullptr;
	const float Length = Spline != nullptr ? Spline->GetSplineLength() : 0.0f;
	if (Spline == nullptr || !FMath::IsFinite(Length) || Length <= 0.0f || !FMath::IsFinite(AimDistanceAlongSpline)
		|| AimDistanceAlongSpline < 0.0f || AimDistanceAlongSpline > Length)
	{
		OutFailureReason = TEXT("Invalid mend target or distance.");
		return false;
	}
	const FVector Location = Spline->GetLocationAtDistanceAlongSpline(AimDistanceAlongSpline, ESplineCoordinateSpace::World);
	if (!FMath::IsFinite(Location.X) || !FMath::IsFinite(Location.Y) || !FMath::IsFinite(Location.Z))
	{
		OutFailureReason = TEXT("Invalid mend location.");
		return false;
	}
	return ValidateRouteMaintenanceWorldIntent(Segment, Location, OutFailureReason);
}

void APathFinderControlTool::ServerRequestRouteMend_Implementation(AFGVehiclePathSegment* Segment, const float AimDistanceAlongSpline, const FGuid RequestId)
{
	FString FailureReason;
	if (!ValidateRouteMaintenanceRequest(FailureReason, EPathFinderControlMode::MendRoute)
		|| !ValidateRouteMendIntent(Segment, AimDistanceAlongSpline, FailureReason))
	{
		ClientReceiveRouteMaintenanceResult(false, static_cast<uint8>(EPathFinderRouteMaintenanceStatus::Rejected), FailureReason, RequestId);
		return;
	}
	const FPathFinderRouteMaintenanceResult Result = FPathFinderRouteMaintenance::MendPathSection(Segment, AimDistanceAlongSpline);
	ClientReceiveRouteMaintenanceResult(Result.bSucceeded, static_cast<uint8>(Result.Status), Result.FailureReason, RequestId);
}

void APathFinderControlTool::ServerRequestRouteMinimize_Implementation(AFGVehiclePathSegment* Segment, const float AimDistanceAlongSpline, const FGuid RequestId)
{
	const FString ActionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	FPathFinderRouteMaintenanceDiagnostics::RecordActionStart(TEXT("minimize"), ActionId);
	const FPathFinderRouteMaintenanceActionSnapshot Snapshot = FPathFinderRouteMaintenanceDiagnostics::CaptureActionSnapshot(
		Segment, nullptr, AimDistanceAlongSpline);
	FString FailureReason;
	if (!ValidateRouteMaintenanceRequest(FailureReason) || !ValidateRouteMaintenanceMinimizeIntent(Segment, AimDistanceAlongSpline, FailureReason))
	{
		FPathFinderRouteMaintenanceResult Rejected;
		Rejected.FailureReason = FailureReason;
		FPathFinderRouteMaintenanceDiagnostics::RecordActionResult(TEXT("minimize"), ActionId, TEXT("server.request.intent"), Rejected, Snapshot);
		ClientReceiveRouteMaintenanceResult(false, static_cast<uint8>(EPathFinderRouteMaintenanceStatus::Rejected), FailureReason, RequestId);
		return;
	}
	const FPathFinderRouteMaintenanceResult Result = FPathFinderRouteMaintenance::ExecuteMinimizeServer(Segment, nullptr);
	FPathFinderRouteMaintenanceDiagnostics::RecordActionResult(TEXT("minimize"), ActionId, TEXT("server.execute.minimize"), Result, Snapshot);
	ClientReceiveRouteMaintenanceResult(Result.bSucceeded, static_cast<uint8>(Result.bSucceeded ? EPathFinderRouteMaintenanceStatus::MinimizeUpdated : Result.Status), Result.FailureReason, RequestId);
}

void APathFinderControlTool::ServerSetControlMode_Implementation(const EPathFinderControlMode NewMode)
{
	ServerValidatedControlMode = PathFinder::ControlTool::Dial::FindDescriptor(NewMode) != nullptr
		? NewMode
		: EPathFinderControlMode::Off;
}

void APathFinderControlTool::ClientReceiveRouteMaintenanceResult_Implementation(const bool bSucceeded, const uint8 StatusCode, const FString& FailureReason, const FGuid RequestId)
{
	if (!RequestId.IsValid() || RequestId != CurrentRouteMaintenanceRequestId)
	{
		if (!FailureReason.IsEmpty())
		{
			UE_LOG(LogPathFinderRouteMaintenance, Warning, TEXT("Route maintenance request failed: %s"), *FailureReason);
		}
		return;
	}
	if (bSucceeded)
	{
		RouteMaintenanceTarget = FRouteMaintenanceTarget();
		if (RouteMaintenancePreview != nullptr)
		{
			RouteMaintenancePreview->HidePreview();
		}
	}
	ShowRouteMaintenanceStatus(
		PathFinder::ControlTool::GetRouteMaintenanceStatusDisplayText(static_cast<EPathFinderRouteMaintenanceStatus>(StatusCode)),
		bSucceeded,
		FailureReason,
		static_cast<EPathFinderRouteMaintenanceStatus>(StatusCode) == EPathFinderRouteMaintenanceStatus::RouteOccupied
			|| static_cast<EPathFinderRouteMaintenanceStatus>(StatusCode) == EPathFinderRouteMaintenanceStatus::RouteOccupiedAfterPartialMinimize);
	if (static_cast<EPathFinderRouteMaintenanceStatus>(StatusCode) == EPathFinderRouteMaintenanceStatus::MendGradeMismatchRevalidationQueued)
	{
		ShowNotification(NSLOCTEXT("PathFinder", "ControlToolMendGradeMismatchFeedback", "The route join needs to be on the same grade."));
	}
	if (!bSucceeded)
	{
		const EPathFinderRouteMaintenanceStatus Status = static_cast<EPathFinderRouteMaintenanceStatus>(StatusCode);
		FText Feedback = Status == EPathFinderRouteMaintenanceStatus::RouteOccupied
			? NSLOCTEXT("PathFinder", "ControlToolRouteBusyFeedback", "Route busy")
			: Status == EPathFinderRouteMaintenanceStatus::RouteOccupiedAfterPartialMinimize
				? NSLOCTEXT("PathFinder", "ControlToolRoutePartialBusyFeedback", "Route partially updated; route busy")
				: PathFinder::ControlTool::GetRouteMaintenanceStatusDisplayText(Status);
		if (Status == EPathFinderRouteMaintenanceStatus::Rejected)
		{
			switch (RequestedRouteMaintenanceKind)
			{
			case ERouteMaintenanceTargetKind::Split: Feedback = NSLOCTEXT("PathFinder", "ControlToolRouteCannotSplitFeedback", "Cannot split"); break;
			case ERouteMaintenanceTargetKind::Merge: Feedback = NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceCannotMergeFeedback", "Cannot merge"); break;
			case ERouteMaintenanceTargetKind::Minimize: Feedback = NSLOCTEXT("PathFinder", "ControlToolRouteMaintenanceMinimizeUnavailable", "Cannot minimize"); break;
			case ERouteMaintenanceTargetKind::Mend: Feedback = NSLOCTEXT("PathFinder", "ControlToolRouteCannotMendFeedback", "Cannot mend"); break;
			default: break;
			}
		}
		ShowNotification(Feedback);
	}
	RouteMaintenanceAimRefreshElapsedSeconds = RouteMaintenanceAimRefreshIntervalSeconds;
}

int32 APathFinderControlTool::ReplaceStationRouteOccurrences(
	TArray<FGuid>& Route,
	const FGuid& SourceStationGuid,
	const FGuid& DestinationStationGuid)
{
	if (!SourceStationGuid.IsValid() || !DestinationStationGuid.IsValid() || SourceStationGuid == DestinationStationGuid)
	{
		return 0;
	}

	int32 ReplacedOccurrenceCount = 0;
	for (FGuid& RouteNodeGuid : Route)
	{
		if (RouteNodeGuid == SourceStationGuid)
		{
			RouteNodeGuid = DestinationStationGuid;
			++ReplacedOccurrenceCount;
		}
	}
	return ReplacedOccurrenceCount;
}

void APathFinderControlTool::HandleStationReplacementPrimaryAction()
{
	CurrentStationReplacementRequestId.Invalidate();
	AFGBuildableDockingStation* AimedStation = nullptr;
	FGuid AimedStationGuid;
	FText AimedStationName;
	if (!TryGetAimedDockingStation(AimedStation, AimedStationGuid, AimedStationName))
	{
		ShowNotification(NSLOCTEXT("PathFinder", "ControlToolReplaceStationInvalidTarget", "Aim at a Truck Station."));
		ShowRouteMaintenanceStatus(NSLOCTEXT("PathFinder", "ControlToolReplaceStationInvalidDisplay", "Invalid station"), false);
		return;
	}

	if (!SelectedReplacementSourceStationGuid.IsValid())
	{
		SelectedReplacementSourceStationGuid = AimedStationGuid;
		SelectedReplacementSourceStationName = AimedStationName.IsEmpty()
			? FText::FromString(AimedStationGuid.ToString().Left(8))
			: AimedStationName;
		ClearAimedStationHighlight();
		RepaintFunctionDisplay();
		ApplyControlMode();
		ShowRouteMaintenanceStatus(NSLOCTEXT("PathFinder", "ControlToolReplaceStationSourceDisplay", "Source selected"), true);
		return;
	}

	if (SelectedReplacementSourceStationGuid == AimedStationGuid)
	{
		ShowNotification(NSLOCTEXT("PathFinder", "ControlToolReplaceStationSameTarget", "Choose a different destination Truck Station."));
		ShowRouteMaintenanceStatus(NSLOCTEXT("PathFinder", "ControlToolReplaceStationSameDisplay", "Choose another station"), false);
		return;
	}

	CurrentStationReplacementRequestId = FGuid::NewGuid();
	ShowRouteMaintenanceStatus(NSLOCTEXT("PathFinder", "ControlToolReplaceStationBusyDisplay", "Updating"), false, FString(), true);
	ServerRequestStationReplacement(SelectedReplacementSourceStationGuid, AimedStationGuid, CurrentStationReplacementRequestId);
	SelectedReplacementSourceStationGuid.Invalidate();
	SelectedReplacementSourceStationName = FText::GetEmpty();
	RepaintFunctionDisplay();
	ShowNotification(NSLOCTEXT("PathFinder", "ControlToolReplaceStationRequested", "Updating vehicle routes."));
}

bool APathFinderControlTool::TryGetAimedActor(AActor*& OutActor) const
{
	OutActor = nullptr;
	AFGPlayerController* PlayerController = Cast<AFGPlayerController>(GetInstigatorController());
	UWorld* World = GetWorld();
	if (PlayerController == nullptr || World == nullptr)
	{
		return false;
	}

	FVector ViewLocation;
	FRotator ViewRotation;
	PlayerController->GetPlayerViewPoint(ViewLocation, ViewRotation);

	FHitResult HitResult;
	FCollisionQueryParams QueryParameters(SCENE_QUERY_STAT(PathFinderReplaceStationAim), true);
	QueryParameters.AddIgnoredActor(this);
	QueryParameters.AddIgnoredActor(PlayerController->GetPawn());
	const bool bHit = World->LineTraceSingleByChannel(
		HitResult,
		ViewLocation,
		ViewLocation + ViewRotation.Vector() * 20000.0,
		ECC_Visibility,
		QueryParameters);
	OutActor = bHit ? HitResult.GetActor() : nullptr;
	return OutActor != nullptr;
}

bool APathFinderControlTool::TryGetAimedDockingStation(
	AFGBuildableDockingStation*& OutStation,
	FGuid& OutStationGuid,
	FText& OutStationName) const
{
	OutStation = nullptr;
	OutStationGuid.Invalidate();
	OutStationName = FText::GetEmpty();
	AActor* AimedActor = nullptr;
	TryGetAimedActor(AimedActor);
	OutStation = Cast<AFGBuildableDockingStation>(AimedActor);
	AFGDockingStationIdentifier* StationIdentifier = OutStation != nullptr ? OutStation->GetStationIdentifier() : nullptr;
	if (StationIdentifier == nullptr)
	{
		OutStation = nullptr;
		return false;
	}

	OutStationGuid = StationIdentifier->GetPathNodeGUID();
	OutStationName = StationIdentifier->GetStationName();
	if (!OutStationGuid.IsValid())
	{
		OutStation = nullptr;
		return false;
	}
	return true;
}

void APathFinderControlTool::UpdateAimedStationHighlight()
{
	AFGBuildableDockingStation* AimedStation = nullptr;
	FGuid AimedStationGuid;
	FText AimedStationName;
	if (!TryGetAimedDockingStation(AimedStation, AimedStationGuid, AimedStationName))
	{
		ClearAimedStationHighlight();
		return;
	}

	if (HighlightedAimedStation.Get() == AimedStation)
	{
		return;
	}

	ClearAimedStationHighlight();
	if (UFGOutlineComponent* OutlineComponent = UFGOutlineComponent::Get(GetWorld()))
	{
		OutlineComponent->ShowOutline(AimedStation, EOutlineColor::OC_INPUTOUTPUT, true, false);
		HighlightedAimedStation = AimedStation;
	}
}

void APathFinderControlTool::ClearAimedStationHighlight()
{
	if (AFGBuildableDockingStation* HighlightedStation = HighlightedAimedStation.Get())
	{
		if (UFGOutlineComponent* OutlineComponent = UFGOutlineComponent::Get(GetWorld()))
		{
			OutlineComponent->HideOutline(HighlightedStation);
		}
	}
	HighlightedAimedStation.Reset();
}

void APathFinderControlTool::ClearStationReplacementSelection()
{
	ClearAimedStationHighlight();
	SelectedReplacementSourceStationGuid.Invalidate();
	SelectedReplacementSourceStationName = FText::GetEmpty();
	RepaintFunctionDisplay();
}

void APathFinderControlTool::ServerRequestStationReplacement_Implementation(
	FGuid SourceStationGuid,
	FGuid DestinationStationGuid,
	FGuid RequestId)
{
	BeginStationReplacement(SourceStationGuid, DestinationStationGuid, RequestId);
}

void APathFinderControlTool::BeginStationReplacement(
	const FGuid& SourceStationGuid,
	const FGuid& DestinationStationGuid,
	const FGuid& RequestId)
{
	AFGVehicleSubsystem* const VehicleSubsystem = AFGVehicleSubsystem::Get(GetWorld());
	if (!PathFinder::ControlToolScreen::IsStationReplacementValid(VehicleSubsystem, SourceStationGuid, DestinationStationGuid) ||
		!PathFinder::ControlToolScreen::TryAcquireStationReplacement(VehicleSubsystem))
	{
		ClientReceiveStationReplacementResult(false, 0, 0, RequestId);
		return;
	}

	PendingVehicleSubsystem = VehicleSubsystem;
	PendingStationReplacementRequestId = RequestId;
	PendingSourceStationGuid = SourceStationGuid;
	PendingDestinationStationGuid = DestinationStationGuid;
	PendingVehicleIndex = 0;
	PendingUpdatedVehicleCount = 0;
	PendingUpdatedOccurrenceCount = 0;
	PendingVehicleIdentifiers.Reset();
	for (AFGWheeledVehicleIdentifier* const VehicleIdentifier : VehicleSubsystem->GetAllVehicles())
	{
		if (IsValid(VehicleIdentifier))
		{
			PendingVehicleIdentifiers.Add(VehicleIdentifier);
		}
	}

	if (PendingVehicleIdentifiers.IsEmpty())
	{
		ClearPendingStationReplacement();
		ClientReceiveStationReplacementResult(true, 0, 0, RequestId);
		return;
	}

	SetActorTickEnabled(true);
}

void APathFinderControlTool::ProcessStationReplacementBatch()
{
	AFGVehicleSubsystem* const VehicleSubsystem = PendingVehicleSubsystem.Get();
	if (!PathFinder::ControlToolScreen::IsStationReplacementValid(VehicleSubsystem, PendingSourceStationGuid, PendingDestinationStationGuid))
	{
		const int32 UpdatedVehicleCount = PendingUpdatedVehicleCount;
		const int32 UpdatedOccurrenceCount = PendingUpdatedOccurrenceCount;
		const FGuid RequestId = PendingStationReplacementRequestId;
		ClearPendingStationReplacement();
		ClientReceiveStationReplacementResult(false, UpdatedVehicleCount, UpdatedOccurrenceCount, RequestId);
		return;
	}

	const int32 BatchEndIndex = FMath::Min(PendingVehicleIndex + VehicleRouteReplacementBatchSize, PendingVehicleIdentifiers.Num());
	for (; PendingVehicleIndex < BatchEndIndex; ++PendingVehicleIndex)
	{
		AFGWheeledVehicleIdentifier* const VehicleIdentifier = PendingVehicleIdentifiers[PendingVehicleIndex].Get();
		if (!IsValid(VehicleIdentifier))
		{
			continue;
		}

		TArray<FGuid> UpdatedRoute = VehicleIdentifier->GetVehicleRoute();
		const int32 ReplacedOccurrenceCount = ReplaceStationRouteOccurrences(
			UpdatedRoute,
			PendingSourceStationGuid,
			PendingDestinationStationGuid);
		if (ReplacedOccurrenceCount > 0)
		{
			VehicleIdentifier->SetVehicleRoute(UpdatedRoute);
			++PendingUpdatedVehicleCount;
			PendingUpdatedOccurrenceCount += ReplacedOccurrenceCount;
		}
	}

	if (PendingVehicleIndex >= PendingVehicleIdentifiers.Num())
	{
		const int32 UpdatedVehicleCount = PendingUpdatedVehicleCount;
		const int32 UpdatedOccurrenceCount = PendingUpdatedOccurrenceCount;
		const FGuid RequestId = PendingStationReplacementRequestId;
		ClearPendingStationReplacement();
		ClientReceiveStationReplacementResult(true, UpdatedVehicleCount, UpdatedOccurrenceCount, RequestId);
	}
}

void APathFinderControlTool::ClearPendingStationReplacement()
{
	PathFinder::ControlToolScreen::ReleaseStationReplacement(PendingVehicleSubsystem);
	PendingVehicleSubsystem.Reset();
	PendingVehicleIdentifiers.Reset();
	PendingSourceStationGuid.Invalidate();
	PendingDestinationStationGuid.Invalidate();
	PendingStationReplacementRequestId.Invalidate();
	PendingVehicleIndex = 0;
	PendingUpdatedVehicleCount = 0;
	PendingUpdatedOccurrenceCount = 0;
	const bool bTrackAimedStation = IsLocalInstigator()
		&& SelectedControlMode == EPathFinderControlMode::ReplaceStation
		&& !SelectedReplacementSourceStationGuid.IsValid();
	SetActorTickEnabled(ShouldKeepControlToolTickEnabled(bTrackAimedStation, false));
}

bool APathFinderControlTool::ShouldKeepControlToolTickEnabled(
	const bool bTrackAimedStation,
	const bool bPendingStationReplacement)
{
	return bTrackAimedStation || bPendingStationReplacement;
}

void APathFinderControlTool::ClientReceiveStationReplacementResult_Implementation(
	const bool bSucceeded,
	const int32 UpdatedVehicleCount,
	const int32 UpdatedOccurrenceCount,
	const FGuid RequestId)
{
	if (IsEquipped() && SelectedControlMode == EPathFinderControlMode::ReplaceStation && RequestId == CurrentStationReplacementRequestId)
	{
		CurrentStationReplacementRequestId.Invalidate();
		ShowRouteMaintenanceStatus(NSLOCTEXT("PathFinder", "ControlToolReplaceStationResultDisplay", "Replacement result"), bSucceeded);
	}
	if (!bSucceeded)
	{
		if (UpdatedVehicleCount > 0 || UpdatedOccurrenceCount > 0)
		{
			ShowNotification(FText::Format(
				NSLOCTEXT("PathFinder", "ControlToolReplaceStationPartial", "Interrupted after updating {0} vehicle routes and {1} station visits."),
				FText::AsNumber(UpdatedVehicleCount),
				FText::AsNumber(UpdatedOccurrenceCount)));
			return;
		}

		ShowNotification(NSLOCTEXT("PathFinder", "ControlToolReplaceStationRejected", "The selected Truck Stations are no longer valid or another replacement is in progress."));
		return;
	}

	ShowNotification(FText::Format(
		NSLOCTEXT("PathFinder", "ControlToolReplaceStationComplete", "Updated {0} vehicle routes and {1} station visits."),
		FText::AsNumber(UpdatedVehicleCount),
		FText::AsNumber(UpdatedOccurrenceCount)));
}

void APathFinderControlTool::Tick(const float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const bool bTrackAimedStation = IsLocalInstigator()
		&& SelectedControlMode == EPathFinderControlMode::ReplaceStation
		&& !SelectedReplacementSourceStationGuid.IsValid();
	if (bTrackAimedStation)
	{
		UpdateAimedStationHighlight();
	}
	else
	{
		ClearAimedStationHighlight();
	}

	if (!HasAuthority())
	{
		if (!ShouldKeepControlToolTickEnabled(bTrackAimedStation, false))
		{
			SetActorTickEnabled(false);
		}
		return;
	}

	if (!PendingVehicleSubsystem.IsValid())
	{
		if (PendingSourceStationGuid.IsValid() || PendingDestinationStationGuid.IsValid())
		{
			const int32 UpdatedVehicleCount = PendingUpdatedVehicleCount;
			const int32 UpdatedOccurrenceCount = PendingUpdatedOccurrenceCount;
			const FGuid RequestId = PendingStationReplacementRequestId;
			ClearPendingStationReplacement();
			ClientReceiveStationReplacementResult(false, UpdatedVehicleCount, UpdatedOccurrenceCount, RequestId);
		}
		else if (!ShouldKeepControlToolTickEnabled(bTrackAimedStation, false))
		{
			SetActorTickEnabled(false);
		}
		return;
	}

	ProcessStationReplacementBatch();
}

void APathFinderControlTool::InitializeFunctionDisplay()
{
	if (GetNetMode() == NM_DedicatedServer || ToolBody == nullptr || FunctionDisplayFont == nullptr)
	{
		return;
	}

	UStaticMesh* ToolMesh = ToolBody->GetStaticMesh();
	FunctionDisplayMaterialIndex = ToolMesh != nullptr
		? ToolMesh->GetMaterialIndex(TEXT("PF_FunctionDisplay_RuntimeScreen"))
		: INDEX_NONE;
	if (FunctionDisplayMaterialIndex == INDEX_NONE || FunctionDisplayMaterialBase1P == nullptr || FunctionDisplayMaterialBase3P == nullptr)
	{
		return;
	}

	FunctionDisplayRenderTarget = UCanvasRenderTarget2D::CreateCanvasRenderTarget2D(
		this,
		UCanvasRenderTarget2D::StaticClass(),
		PathFinder::ControlToolScreen::RenderTargetDimension,
		PathFinder::ControlToolScreen::RenderTargetDimension);
	if (FunctionDisplayRenderTarget == nullptr)
	{
		return;
	}

	FunctionDisplayRenderTarget->ClearColor = FLinearColor::Transparent;
	FunctionDisplayRenderTarget->SetShouldClearRenderTargetOnReceiveUpdate(true);
	FunctionDisplayRenderTarget->OnCanvasRenderTargetUpdate.AddUniqueDynamic(this, &APathFinderControlTool::PaintFunctionDisplay);

	FunctionDisplayMaterial1P = UMaterialInstanceDynamic::Create(FunctionDisplayMaterialBase1P, this);
	FunctionDisplayMaterial3P = UMaterialInstanceDynamic::Create(FunctionDisplayMaterialBase3P, this);
	if (FunctionDisplayMaterial1P != nullptr)
	{
		FunctionDisplayMaterial1P->SetTextureParameterValue(PathFinder::ControlToolScreen::TextureParameterName, FunctionDisplayRenderTarget);
	}
	if (FunctionDisplayMaterial3P != nullptr)
	{
		FunctionDisplayMaterial3P->SetTextureParameterValue(PathFinder::ControlToolScreen::TextureParameterName, FunctionDisplayRenderTarget);
	}

	ToolBody->SetMaterial(FunctionDisplayMaterialIndex, FunctionDisplayMaterial3P);
	RegisterFirstPersonMaterials();
	ToolBody->SetMaterial(
		FunctionDisplayMaterialIndex,
		GetInstigatorCameraMode() == ECameraMode::ECM_FirstPerson
			? FunctionDisplayMaterial1P
			: FunctionDisplayMaterial3P);
	RepaintFunctionDisplay();
}

void APathFinderControlTool::InitializeNumericDisplay()
{
	if (GetNetMode() == NM_DedicatedServer || ToolBody == nullptr)
	{
		return;
	}

	UStaticMesh* ToolMesh = ToolBody->GetStaticMesh();
	NumericDisplayMaterialIndex = ToolMesh != nullptr
		? ToolMesh->GetMaterialIndex(TEXT("PF_NumericDisplay_RuntimeScreen"))
		: INDEX_NONE;
	if (NumericDisplayMaterialIndex == INDEX_NONE || NumericDisplayMaterialBase1P == nullptr || NumericDisplayMaterialBase3P == nullptr)
	{
		return;
	}

	NumericDisplayRenderTarget = UCanvasRenderTarget2D::CreateCanvasRenderTarget2D(
		this,
		UCanvasRenderTarget2D::StaticClass(),
		PathFinder::ControlToolScreen::NumericRenderTargetDimension,
		PathFinder::ControlToolScreen::NumericRenderTargetDimension);
	if (NumericDisplayRenderTarget == nullptr)
	{
		return;
	}
	NumericDisplayRenderTarget->ClearColor = FLinearColor::Transparent;
	NumericDisplayRenderTarget->SetShouldClearRenderTargetOnReceiveUpdate(true);
	NumericDisplayRenderTarget->OnCanvasRenderTargetUpdate.AddUniqueDynamic(this, &APathFinderControlTool::PaintNumericDisplay);
	NumericDisplayMaterial1P = UMaterialInstanceDynamic::Create(NumericDisplayMaterialBase1P, this);
	NumericDisplayMaterial3P = UMaterialInstanceDynamic::Create(NumericDisplayMaterialBase3P, this);
	if (NumericDisplayMaterial1P != nullptr)
	{
		NumericDisplayMaterial1P->SetTextureParameterValue(PathFinder::ControlToolScreen::TextureParameterName, NumericDisplayRenderTarget);
	}
	if (NumericDisplayMaterial3P != nullptr)
	{
		NumericDisplayMaterial3P->SetTextureParameterValue(PathFinder::ControlToolScreen::TextureParameterName, NumericDisplayRenderTarget);
	}
	ToolBody->SetMaterial(
		NumericDisplayMaterialIndex,
		GetInstigatorCameraMode() == ECameraMode::ECM_FirstPerson ? NumericDisplayMaterial1P : NumericDisplayMaterial3P);
	RegisterFirstPersonMaterials();
	RepaintNumericDisplay();
}

bool APathFinderControlTool::BuildToolBodyFirstPersonMaterials(
	UMaterialInterface* ScreenMaterial,
	UMaterialInterface* NumericScreenMaterial,
	TArray<UMaterialInterface*>& Materials) const
{
	Materials.Reset();
	const UStaticMesh* ToolMesh = ToolBody != nullptr ? ToolBody->GetStaticMesh() : nullptr;
	if (ToolMesh == nullptr || ScreenMaterial == nullptr || NumericScreenMaterial == nullptr)
	{
		return false;
	}

	const TMap<FName, UMaterialInterface*> MaterialsBySlot{
		{TEXT("M_PathFinderTool_AtlasA"), ToolAtlasMaterialA1P},
		{TEXT("M_PathFinderTool_AtlasB"), ToolAtlasMaterialB1P},
		{TEXT("PF_FunctionDisplay_SmokedGlass"), SmokedGlassMaterial1P},
		{TEXT("PF_FunctionDisplay_RuntimeScreen"), ScreenMaterial},
		{TEXT("PF_NumericDisplay_RuntimeScreen"), NumericScreenMaterial}};
	TSet<FName> ResolvedSlots;
	for (const FStaticMaterial& StaticMaterial : ToolMesh->GetStaticMaterials())
	{
		const FName SlotName = StaticMaterial.MaterialSlotName;
		UMaterialInterface* const* FirstPersonMaterial = MaterialsBySlot.Find(SlotName);
		if (FirstPersonMaterial == nullptr || *FirstPersonMaterial == nullptr || ResolvedSlots.Contains(SlotName))
		{
			Materials.Reset();
			return false;
		}
		ResolvedSlots.Add(SlotName);
		Materials.Add(*FirstPersonMaterial);
	}
	return ResolvedSlots.Num() == MaterialsBySlot.Num();
}

void APathFinderControlTool::RegisterFirstPersonMaterials()
{
	if (ToolBody == nullptr || RockerSwitch == nullptr || SelectorKnob == nullptr || FunctionDisplayMaterialIndex == INDEX_NONE || NumericDisplayMaterialIndex == INDEX_NONE
		|| ToolAtlasMaterialA1P == nullptr || ToolAtlasMaterialB1P == nullptr
		|| SmokedGlassMaterial1P == nullptr || FunctionDisplayMaterialBase1P == nullptr || NumericDisplayMaterialBase1P == nullptr
		|| RockerMaterial1P == nullptr || ZapMaterial1P == nullptr)
	{
		return;
	}

	TArray<UMaterialInterface*> ToolBodyFirstPersonMaterials;
	if (!BuildToolBodyFirstPersonMaterials(
		FunctionDisplayMaterial1P != nullptr ? FunctionDisplayMaterial1P.Get() : FunctionDisplayMaterialBase1P.Get(),
		NumericDisplayMaterial1P != nullptr ? NumericDisplayMaterial1P.Get() : NumericDisplayMaterialBase1P.Get(),
		ToolBodyFirstPersonMaterials))
	{
		return;
	}
	AddFirstPersonComponentAndMaterialsEntry(ToolBody->GetFName(), ToolBodyFirstPersonMaterials);

	AddFirstPersonComponentAndMaterialsEntry(RockerSwitch->GetFName(), {RockerMaterial1P});
	AddFirstPersonComponentAndMaterialsEntry(SelectorKnob->GetFName(), {ToolAtlasMaterialB1P});
	for (UStaticMeshComponent* ZapArcSegment : ZapArcSegments)
	{
		if (ZapArcSegment != nullptr)
		{
			AddFirstPersonComponentAndMaterialsEntry(ZapArcSegment->GetFName(), {ZapMaterial1P});
		}
	}
}

void APathFinderControlTool::RepaintFunctionDisplay()
{
	if (FunctionDisplayRenderTarget != nullptr)
	{
		FunctionDisplayRenderTarget->UpdateResource();
	}
}

void APathFinderControlTool::RepaintNumericDisplay()
{
	if (NumericDisplayRenderTarget != nullptr)
	{
		NumericDisplayRenderTarget->UpdateResource();
	}
}

void APathFinderControlTool::PaintFunctionDisplay(UCanvas* Canvas, const int32 Width, const int32 Height)
{
	if (Canvas == nullptr || FunctionDisplayFont == nullptr || !FSlateApplication::IsInitialized())
	{
		return;
	}

	const auto SplitDisplayRows = [](const FText& DisplayText)
	{
		TArray<FString> Rows;
		DisplayText.ToString().ParseIntoArrayLines(Rows, false);
		if (Rows.Num() > 2)
		{
			FString RemainingRows = Rows[1];
			for (int32 RowIndex = 2; RowIndex < Rows.Num(); ++RowIndex)
			{
				RemainingRows.AppendChar(TEXT(' '));
				RemainingRows += Rows[RowIndex];
			}
			Rows.SetNum(2);
			Rows[1] = MoveTemp(RemainingRows);
		}
		return Rows;
	};
	TArray<FString> Lines = SplitDisplayRows(GetControlModeDisplayText());
	if (Lines.IsEmpty())
	{
		return;
	}

	const FSlateFontInfo FontInfo(FunctionDisplayFont, PathFinder::ControlToolScreen::FontSize);
	const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const TArray<FString> ReferenceLines = SplitDisplayRows(
		PathFinder::ControlTool::Dial::FindDescriptor(EPathFinderControlMode::ReplaceStation)->DisplayText);
	FVector2D ReferenceExtent = FVector2D::ZeroVector;
	for (const FString& ReferenceLine : ReferenceLines)
	{
		const FVector2D Extent = FontMeasure->Measure(ReferenceLine, FontInfo);
		ReferenceExtent.X = FMath::Max(ReferenceExtent.X, Extent.X);
		ReferenceExtent.Y += Extent.Y;
	}
	ReferenceExtent.Y += PathFinder::ControlToolScreen::LineSpacing * FMath::Max(0, ReferenceLines.Num() - 1);
	TArray<FVector2D> LineExtents;
	LineExtents.Reserve(Lines.Num());
	FVector2D TextBlockExtent = FVector2D::ZeroVector;
	for (const FString& Line : Lines)
	{
		const FVector2D LineExtent = FontMeasure->Measure(Line, FontInfo);
		LineExtents.Add(LineExtent);
		TextBlockExtent.X = FMath::Max(TextBlockExtent.X, LineExtent.X);
		TextBlockExtent.Y += LineExtent.Y;
	}
	TextBlockExtent.Y += PathFinder::ControlToolScreen::LineSpacing * FMath::Max(0, Lines.Num() - 1);

	const FVector2D RenderTargetSize(static_cast<double>(Width), static_cast<double>(Height));
	const bool bShowRouteMaintenanceStatus = !RouteMaintenanceStatus.IsEmpty();
	const float TextScale = CalculateVisibleScreenTextScale(RenderTargetSize, ReferenceExtent);
	const FVector2D ScaledBlockExtent = TextBlockExtent * TextScale;
	const UPathFinderPipeXRayComponent* PipeXRay = UPathFinderPipeXRayComponent::Find(Cast<APlayerController>(GetInstigatorController()));
	const FText SubtitleText = GetFunctionDisplaySubtitle(SelectedControlMode, bNetworkTrafficUnlimitedRange, PipeXRay && PipeXRay->IsDetailed());
	const FString Subtitle = SubtitleText.ToString();
	const FVector2D SubtitleExtent = Subtitle.IsEmpty() ? FVector2D::ZeroVector : FontMeasure->Measure(Subtitle, FontInfo);
	const float SubtitleGap = Subtitle.IsEmpty() ? 0.0f : RenderTargetSize.Y * 0.015f;
	const FVector2D VisibleSafeCenter = (PathFinder::ControlToolScreen::VisibleSafeMinimum + PathFinder::ControlToolScreen::VisibleSafeMaximum) * 0.5;
	const double SafeBottom = RenderTargetSize.Y * PathFinder::ControlToolScreen::VisibleSafeMaximum.Y;
	const float DesiredSubtitleScaleY = Subtitle.IsEmpty() ? 0.0f : TextScale * 0.76f;
	const float AvailableSubtitleHeight = Subtitle.IsEmpty()
		? 0.0f
		: FMath::Max(0.0, 2.0 * (SafeBottom - RenderTargetSize.Y * VisibleSafeCenter.Y - ScaledBlockExtent.Y * 0.5) - SubtitleGap);
	const float SubtitleScaleY = Subtitle.IsEmpty() || SubtitleExtent.Y <= 0.0f
		? 0.0f
		: FMath::Min(DesiredSubtitleScaleY, AvailableSubtitleHeight / SubtitleExtent.Y);
	const float SubtitleScaleX = Subtitle.IsEmpty()
		? 0.0f
		: CalculateFunctionDisplayLineScale(RenderTargetSize, SubtitleExtent.X, SubtitleScaleY);
	const float SubtitleHeight = SubtitleExtent.Y * SubtitleScaleY;
	const FVector2D TextBlockPosition = CalculateCenteredScreenTextPosition(RenderTargetSize, ScaledBlockExtent) - FVector2D(0, (SubtitleGap + SubtitleHeight) * 0.5f);

	float LinePositionY = TextBlockPosition.Y;
	for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex)
	{
		const FVector2D LineExtent = LineExtents[LineIndex];
		const float LineScaleX = CalculateFunctionDisplayLineScale(RenderTargetSize, LineExtent.X, TextScale);
		const float LinePositionX = RenderTargetSize.X * 0.5 - LineExtent.X * LineScaleX * 0.5;
		FCanvasTextItem TextItem(
			FVector2D(LinePositionX, LinePositionY),
			FText::FromString(Lines[LineIndex]),
			FontInfo,
			PathFinder::ControlToolScreen::TextColor);
		TextItem.Scale = FVector2D(LineScaleX, TextScale);
		Canvas->DrawItem(TextItem);
		LinePositionY += (LineExtent.Y + PathFinder::ControlToolScreen::LineSpacing) * TextScale;
	}
	const double TitleBottom = TextBlockPosition.Y + ScaledBlockExtent.Y;
	if (!Subtitle.IsEmpty())
	{
		FCanvasTextItem SubtitleItem(FVector2D(RenderTargetSize.X * 0.5 - SubtitleExtent.X * SubtitleScaleX * 0.5, TitleBottom + SubtitleGap), SubtitleText, FontInfo, PathFinder::ControlToolScreen::TextColor);
		SubtitleItem.Scale = FVector2D(SubtitleScaleX, SubtitleScaleY);
		Canvas->DrawItem(SubtitleItem);
	}

	if (!bShowRouteMaintenanceStatus)
	{
		return;
	}

	const double OriginalSize = FMath::Min(RenderTargetSize.X * 0.24, RenderTargetSize.Y * 0.28);
	const double ContentBottom = TitleBottom + SubtitleGap + SubtitleHeight;
	const double Gap = RenderTargetSize.Y * 0.02;
	const double Size = FMath::Min(OriginalSize, FMath::Max(0.0, SafeBottom - ContentBottom - Gap));
	if (Size <= 0.0)
	{
		return;
	}
	const double CenterY = FMath::Clamp(RenderTargetSize.Y * 0.86, ContentBottom + Gap + Size * 0.5, SafeBottom - Size * 0.5);
	const FVector2D Center(RenderTargetSize.X * 0.5, CenterY);
	const bool bSuccess = bRouteMaintenanceSucceeded && !bRouteMaintenanceBusy;
	const bool bBusy = bRouteMaintenanceBusy;
	const UWorld* World = GetWorld();
	const float T = World != nullptr ? FMath::Clamp(static_cast<float>(RouteMaintenanceStatusEndTime - World->GetTimeSeconds()) / RouteMaintenanceStatusFadeSeconds, 0.0f, 1.0f) : 1.0f;
	const float Opacity = T * T * (3.0f - 2.0f * T);
	const auto FadeColor = [Opacity](const FColor& Color)
	{
		return FMath::Lerp(FLinearColor::Black, FLinearColor::FromSRGBColor(Color), Opacity);
	};
	const auto DrawInset = [Canvas, Center, bSuccess, bBusy](const double Extent, const FLinearColor& Color)
	{
		constexpr int32 Rows = 64;
		const double Corner = Extent * (bSuccess ? 0.24 : 0.34);
		const double Step = Extent * 2.0 / Rows;
		for (int32 Row = 0; Row < Rows; ++Row)
		{
			const double Y = -Extent + (Row + 0.5) * Step;
			const double Offset = FMath::Max(0.0, FMath::Abs(Y) - (Extent - Corner));
			const double Cut = bBusy ? Extent * (Extent - Y) / (2.0 * Extent) : bSuccess && Offset > 0.0
				? Corner - FMath::Sqrt(FMath::Max(0.0, Corner * Corner - Offset * Offset)) : Offset;
			Canvas->K2_DrawLine(Center + FVector2D(-Extent + Cut, Y), Center + FVector2D(Extent - Cut, Y), static_cast<float>(Step + 0.5), Color);
		}
	};
	DrawInset(Size * 0.50, FadeColor(FColor(105, 106, 98)));
	DrawInset(Size * 0.46, FadeColor(FColor(28, 31, 29)));
	DrawInset(Size * 0.40, FadeColor(bBusy ? FColor(132, 88, 22) : bSuccess ? FColor(41, 105, 66) : FColor(120, 46, 41)));
	DrawInset(Size * 0.35, FadeColor(bBusy ? FColor(239, 183, 59) : bSuccess ? FColor(96, 190, 128) : FColor(201, 78, 67)));
	const FLinearColor MarkColor = FadeColor(bBusy ? FColor(58, 39, 8) : bSuccess ? FColor(12, 55, 31) : FColor(72, 19, 17));
	const float Thickness = static_cast<float>(Size * 0.09);
	if (bSuccess)
	{
		const FVector2D Joint = Center + FVector2D(-Size * 0.08, Size * 0.15);
		Canvas->K2_DrawLine(Center + FVector2D(-Size * 0.23, 0.0), Joint, Thickness, MarkColor);
		Canvas->K2_DrawLine(Joint, Center + FVector2D(Size * 0.23, -Size * 0.19), Thickness, MarkColor);
	}
	else if (bBusy)
	{
		Canvas->K2_DrawLine(Center + FVector2D(0, -Size * 0.10), Center + FVector2D(0, Size * 0.075), Thickness, MarkColor);
		Canvas->K2_DrawLine(Center + FVector2D(0, Size * 0.16), Center + FVector2D(0, Size * 0.25), static_cast<float>(Size * 0.11), MarkColor);
	}
	else
	{
		Canvas->K2_DrawLine(Center + FVector2D(-Size * 0.18, -Size * 0.18), Center + FVector2D(Size * 0.18, Size * 0.18), Thickness, MarkColor);
		Canvas->K2_DrawLine(Center + FVector2D(Size * 0.18, -Size * 0.18), Center + FVector2D(-Size * 0.18, Size * 0.18), Thickness, MarkColor);
	}
}

void APathFinderControlTool::PaintNumericDisplay(UCanvas* Canvas, const int32 Width, const int32 Height)
{
	if (Canvas == nullptr || Width <= 0 || Height <= 0)
	{
		return;
	}

	uint8 SegmentMasks[4];
	EncodeNumericDisplayValue(NumericDisplayValue, SegmentMasks);
	const float DisplayWidth = static_cast<float>(Width);
	const float DisplayHeight = static_cast<float>(Height);
	const float DigitWidth = DisplayWidth * 0.145f;
	const float DigitHeight = DisplayHeight * 0.72f;
	const float DigitSpacing = DisplayWidth * 0.05f;
	const float TotalDigitWidth = DigitWidth * UE_ARRAY_COUNT(SegmentMasks) + DigitSpacing * (UE_ARRAY_COUNT(SegmentMasks) - 1);
	const float StartX = (DisplayWidth - TotalDigitWidth) * 0.5f;
	const float StartY = (DisplayHeight - DigitHeight) * 0.5f;
	const float DecimalSize = FMath::Max(2.0f, DigitWidth * 0.12f);
	for (int32 Position = 0; Position < UE_ARRAY_COUNT(SegmentMasks); ++Position)
	{
		const float DigitLeft = StartX + Position * (DigitWidth + DigitSpacing);
		PathFinder::ControlTool::DrawSevenSegmentDigit(Canvas, FVector2D(DigitLeft, StartY), DigitWidth, DigitHeight, SegmentMasks[Position]);
		PathFinder::ControlTool::DrawNumericSegment(
			Canvas,
			FVector2D(DigitLeft + DigitWidth - DecimalSize, StartY + DigitHeight - DecimalSize),
			FVector2D(DecimalSize, DecimalSize),
			PathFinder::ControlToolScreen::InactiveNumericSegmentColor);
	}
}

PathFinder::RouteOverlay::EPathFinderVehicleTracingMode APathFinderControlTool::GetWorldRouteVisualizationMode(const EPathFinderControlMode ControlMode)
{
	using PathFinder::RouteOverlay::EPathFinderVehicleTracingMode;
	switch (ControlMode)
	{
	case EPathFinderControlMode::TrafficLoad:
	case EPathFinderControlMode::NetworkUsage:
	case EPathFinderControlMode::NetworkTraffic:
		return EPathFinderVehicleTracingMode::NetworkTraffic;
	case EPathFinderControlMode::ReplaceStation:
	case EPathFinderControlMode::LocateVehicles:
	case EPathFinderControlMode::LocateStation:
	case EPathFinderControlMode::RouteMaintenance:
	case EPathFinderControlMode::Off:
	default:
		return EPathFinderVehicleTracingMode::Off;
	}
}

bool APathFinderControlTool::SetWorldRouteVisualizationMode(const EPathFinderControlMode ControlMode) const
{
	const auto Mode = GetWorldRouteVisualizationMode(ControlMode);
	if (!FPathFinderModule::Get().SetVehicleTracingMode(Mode, GetWorld())) return false;
	return Mode != PathFinder::RouteOverlay::EPathFinderVehicleTracingMode::NetworkTraffic
		|| FPathFinderModule::Get().SetNetworkTrafficUnlimitedRange(bNetworkTrafficUnlimitedRange, GetWorld());
}

void APathFinderControlTool::ShowCurrentSelection() const
{
	ShowNotification(FText::Format(
		NSLOCTEXT("PathFinder", "ControlToolSelection", "Route Filter: {0}"),
		GetControlModeName()));
}

void APathFinderControlTool::ShowNotification(const FText& Message) const
{
	AFGPlayerController* PlayerController = Cast<AFGPlayerController>(GetInstigatorController());
	UFGGameUI* GameUI = PlayerController != nullptr ? PlayerController->GetGameUI() : nullptr;
	if (GameUI != nullptr)
	{
		GameUI->ShowTextNotification(Message);
	}
}

FText APathFinderControlTool::GetControlModeName() const
{
	const PathFinder::ControlTool::Dial::FControlModeDescriptor* Descriptor = PathFinder::ControlTool::Dial::FindDescriptor(SelectedControlMode);
	return Descriptor != nullptr ? Descriptor->Name : FText::GetEmpty();
}

FText APathFinderControlTool::GetControlModeDisplayText() const
{
	const PathFinder::ControlTool::Dial::FControlModeDescriptor* Descriptor = PathFinder::ControlTool::Dial::FindDescriptor(SelectedControlMode);
	return Descriptor != nullptr ? Descriptor->DisplayText : FText::GetEmpty();
}
