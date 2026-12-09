#include "PathFinderConsoleCommands.h"

using namespace PathFinder::Console;
using namespace PathFinder::RouteMap;
using namespace PathFinder::RouteOverlay;
using namespace PathFinder::Routing;
using namespace PathFinder::Vehicle;

#include "Blueprint/UserWidget.h"
#include "Buildables/FGBuildableDockingStation.h"
#include "Components/LineBatchComponent.h"
#include "Components/PanelWidget.h"
#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Engine/CanvasRenderTarget2D.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "FGCharacterPlayer.h"
#include "FGActorRepresentation.h"
#include "FGActorRepresentationManager.h"
#include "FGInventoryComponent.h"
#include "FGInventoryComponentEquipment.h"
#include "FGPlayerController.h"
#include "FGResourceSinkSubsystem.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "PathFinderControlTool.h"
#include "PathFinderControlToolDescriptor.h"
#include "PathFinderInputTrace.h"
#include "PathFinderRouteMaintenanceDiagnostics.h"
#include "PathFinderRouteMapLayerWidget.h"
#include "PathFinderRouteMapSubsystem.h"
#include "PathFinderRouteMapToggleWidget.h"
#include "PathFinderRouteTypes.h"
#include "PathFinderTraceService.h"
#include "PathFinderTracingMembership.h"
#include "PathFinderTracingVehicleJob.h"
#include "PathFinderVehicleContext.h"
#include "PathFinderVehicleLocatorComponent.h"
#include "UI/FGGameUI.h"
#include "Resources/FGItemDescriptor.h"
#include "Resources/FGEquipmentDescriptor.h"
#include "WheeledVehicles/FGDockingStationIdentifier.h"
#include "WheeledVehicles/FGVehiclePathNode.h"
#include "WheeledVehicles/FGVehiclePathSegment.h"
#include "FGSignificanceInterface.h"
#include "WheeledVehicles/FGVehicleSubsystem.h"
#include "WheeledVehicles/FGWheeledVehicle.h"
#include "WheeledVehicles/FGWheeledVehicleIdentifier.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/SWidget.h"

DEFINE_LOG_CATEGORY_STATIC(LogPathFinder, Log, All);

namespace
{
	TWeakObjectPtr<UWorld> LocatorFixtureWorld;
	TWeakObjectPtr<AFGBuildableDockingStation> LocatorFixtureStations[2];
	TWeakObjectPtr<AFGWheeledVehicle> LocatorFixtureVehicles[3];
	bool bLocatorFixtureSpawnAttempted = false;
}

namespace PathFinder::ConsoleCommands
{
	int32 FindCachedSlateChildIndex(UPanelWidget* ParentWidget, UWidget* ChildWidget)
	{
		if (ParentWidget == nullptr || ChildWidget == nullptr)
		{
			return INDEX_NONE;
		}

		TSharedPtr<SWidget> ParentSlateWidget = ParentWidget->GetCachedWidget();
		TSharedPtr<SWidget> ChildSlateWidget = ChildWidget->GetCachedWidget();
		if (!ParentSlateWidget.IsValid() || !ChildSlateWidget.IsValid())
		{
			return INDEX_NONE;
		}

		FChildren* SlateChildren = ParentSlateWidget->GetChildren();
		for (int32 ChildIndex = 0; SlateChildren != nullptr && ChildIndex < SlateChildren->Num(); ++ChildIndex)
		{
			if (&SlateChildren->GetChildAt(ChildIndex).Get() == ChildSlateWidget.Get())
			{
				return ChildIndex;
			}
		}
		return INDEX_NONE;
	}

	FString FormatPathFinderVector(const FVector& Location)
	{
		return FString::Printf(TEXT("X=%.1f Y=%.1f Z=%.1f"), Location.X, Location.Y, Location.Z);
	}

	FString FormatPathFinderMapMeters(const FVector& Location)
	{
		return FString::Printf(TEXT("X=%.1fm Y=%.1fm Z=%.1fm"), Location.X / 100.0, Location.Y / 100.0, Location.Z / 100.0);
	}

	FString FormatPathFinderCompassDirection(const float BearingDegrees)
	{
		static const TCHAR* DirectionNames[] =
		{
			TEXT("north"),
			TEXT("north-northeast"),
			TEXT("northeast"),
			TEXT("east-northeast"),
			TEXT("east"),
			TEXT("east-southeast"),
			TEXT("southeast"),
			TEXT("south-southeast"),
			TEXT("south"),
			TEXT("south-southwest"),
			TEXT("southwest"),
			TEXT("west-southwest"),
			TEXT("west"),
			TEXT("west-northwest"),
			TEXT("northwest"),
			TEXT("north-northwest")
		};

		const int32 DirectionIndex = FMath::RoundToInt(FMath::Fmod(BearingDegrees + 360.0f + 11.25f, 360.0f) / 22.5f) % UE_ARRAY_COUNT(DirectionNames);
		return DirectionNames[DirectionIndex];
	}

	FString FormatPathFinderBearingFromTo(const FVector& FromLocation, const FVector& ToLocation)
	{
		const FVector DeltaCentimeters = ToLocation - FromLocation;
		const double EastMeters = DeltaCentimeters.X / 100.0;
		const double SouthMeters = DeltaCentimeters.Y / 100.0;
		const double NorthMeters = -SouthMeters;
		const double DistanceMeters = FMath::Sqrt((EastMeters * EastMeters) + (SouthMeters * SouthMeters));
		const double BearingDegrees = FMath::Fmod(FMath::RadiansToDegrees(FMath::Atan2(EastMeters, NorthMeters)) + 360.0, 360.0);

		return FString::Printf(TEXT("%.1fm %s (bearing %.1f deg, delta east=%.1fm north=%.1fm, vertical=%.1fm)"),
			DistanceMeters,
			*FormatPathFinderCompassDirection(static_cast<float>(BearingDegrees)),
			BearingDegrees,
			EastMeters,
			NorthMeters,
			DeltaCentimeters.Z / 100.0);
	}

	FString FormatPathFinderWorldDeltaMeters(const FVector& FromLocation, const FVector& ToLocation)
	{
		const FVector DeltaCentimeters = ToLocation - FromLocation;
		return FString::Printf(TEXT("dX=%.1fm dY=%.1fm dZ=%.1fm"),
			DeltaCentimeters.X / 100.0,
			DeltaCentimeters.Y / 100.0,
			DeltaCentimeters.Z / 100.0);
	}

	void DrawPathFinderRuntimeLine(UWorld* World, const FVector& StartLocation, const FVector& EndLocation, const FLinearColor& Color, const float Thickness, const float LifeTime)
	{
		if (World == nullptr)
		{
			return;
		}

		ULineBatchComponent* LineBatcher = World->GetLineBatcher(UWorld::ELineBatcherType::Foreground);
		if (LineBatcher == nullptr)
		{
			LineBatcher = World->GetLineBatcher(UWorld::ELineBatcherType::World);
		}

		if (LineBatcher == nullptr)
		{
			return;
		}

		LineBatcher->DrawLine(StartLocation, EndLocation, Color, SDPG_Foreground, Thickness, LifeTime);
	}

	FString FormatPathFinderIndexList(const TArray<int32>& Indices)
	{
		FString Result = TEXT("[");
		for (int32 Index = 0; Index < Indices.Num(); ++Index)
		{
			if (Index > 0)
			{
				Result += TEXT(",");
			}

			Result += FString::FromInt(Indices[Index]);
		}

		Result += TEXT("]");
		return Result;
	}

	FString FormatPathFinderDisplayName(const FText& Text, const UObject* FallbackObject)
	{
		const FString DisplayName = Text.ToString();
		if (!DisplayName.IsEmpty())
		{
			return DisplayName;
		}

		return GetNameSafe(FallbackObject);
	}

	bool DoesPathFinderStationMatchQuery(AFGDockingStationIdentifier* StationIdentifier, const FString& Query, const bool bQueryIsGuid, const FGuid& QueryGuid)
	{
		if (StationIdentifier == nullptr)
		{
			return false;
		}

		if (bQueryIsGuid)
		{
			return StationIdentifier->GetPathNodeGUID() == QueryGuid;
		}

		return StationIdentifier->GetStationName().ToString().Contains(Query, ESearchCase::IgnoreCase);
	}

	void WritePathFinderConsoleLine(FOutputDevice* Output, const FString& Line)
	{
		if (Output != nullptr)
		{
			Output->Logf(TEXT("%s"), *Line);
		}
	}

	FString FormatPathFinderBool(const bool bValue)
	{
		return bValue ? TEXT("yes") : TEXT("no");
	}

	bool TryParsePathFinderToggle(const FString& Value, bool& bEnabled)
	{
		if (Value.Equals(TEXT("1"), ESearchCase::IgnoreCase) ||
			Value.Equals(TEXT("on"), ESearchCase::IgnoreCase) ||
			Value.Equals(TEXT("true"), ESearchCase::IgnoreCase) ||
			Value.Equals(TEXT("enable"), ESearchCase::IgnoreCase) ||
			Value.Equals(TEXT("enabled"), ESearchCase::IgnoreCase))
		{
			bEnabled = true;
			return true;
		}

		if (Value.Equals(TEXT("0"), ESearchCase::IgnoreCase) ||
			Value.Equals(TEXT("off"), ESearchCase::IgnoreCase) ||
			Value.Equals(TEXT("false"), ESearchCase::IgnoreCase) ||
			Value.Equals(TEXT("disable"), ESearchCase::IgnoreCase) ||
			Value.Equals(TEXT("disabled"), ESearchCase::IgnoreCase))
		{
			bEnabled = false;
			return true;
		}

		return false;
	}

	bool TryParseRouteMapClearColor(const FString& Value, FLinearColor& ClearColor)
	{
		if (Value.Equals(TEXT("transparent"), ESearchCase::IgnoreCase))
		{
			ClearColor = FLinearColor::Transparent;
			return true;
		}
		if (Value.Equals(TEXT("black"), ESearchCase::IgnoreCase))
		{
			ClearColor = FLinearColor::Black;
			return true;
		}
		if (Value.Equals(TEXT("magenta"), ESearchCase::IgnoreCase))
		{
			ClearColor = FLinearColor(1.0f, 0.0f, 1.0f, 1.0f);
			return true;
		}
		return false;
	}

	UPathFinderRouteMapSubsystem* ResolveRouteMapSubsystem(UWorld* World)
	{
		UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
		return GameInstance != nullptr ? GameInstance->GetSubsystem<UPathFinderRouteMapSubsystem>() : nullptr;
	}

	bool TryParseRouteMapTileCoordinates(
		const TArray<FString>& Args,
		const int32 CoordinateOffset,
		UPathFinderRouteMapSubsystem* RouteMapSubsystem,
		int32& TileX,
		int32& TileY,
		int32& TileIndex)
	{
		if (RouteMapSubsystem == nullptr ||
			Args.Num() <= CoordinateOffset + 1 ||
			!LexTryParseString(TileX, *Args[CoordinateOffset]) ||
			!LexTryParseString(TileY, *Args[CoordinateOffset + 1]))
		{
			return false;
		}

		const int32 TileCountPerAxis = RouteMapSubsystem->GetTileCountPerAxis();
		if (TileX < 0 || TileX >= TileCountPerAxis || TileY < 0 || TileY >= TileCountPerAxis)
		{
			return false;
		}
		TileIndex = TileY * TileCountPerAxis + TileX;
		return true;
	}

	bool ReadRouteMapPixel(UCanvasRenderTarget2D* RenderTarget, const FIntPoint& PixelPosition, FColor& PixelColor)
	{
		FTextureRenderTargetResource* RenderTargetResource = RenderTarget != nullptr
			? RenderTarget->GameThread_GetRenderTargetResource()
			: nullptr;
		if (RenderTargetResource == nullptr)
		{
			return false;
		}

		TArray<FColor> PixelData;
		const bool bReadSucceeded = RenderTargetResource->ReadPixels(
			PixelData,
			FReadSurfaceDataFlags(RCM_UNorm),
			FIntRect(PixelPosition, PixelPosition + FIntPoint(1, 1)));
		if (!bReadSucceeded || PixelData.Num() != 1)
		{
			return false;
		}
		PixelColor = PixelData[0];
		return true;
	}

	const FLinearColor PathFinderNetworkAssignedColor = FLinearColor::FromSRGBColor(FColor(242, 101, 17, 235));
	const FLinearColor PathFinderNetworkUnusedColor = FLinearColor::FromSRGBColor(FColor(105, 105, 105, 220));

	FLinearColor GetPathFinderTrafficColor(const int32 Bucket)
	{
		switch (Bucket)
		{
		case 0:
			return PathFinderNetworkUnusedColor;
		case 1:
			return FLinearColor(0.75f, 1.0f, 0.0f, 1.0f);
		case 2:
			return FLinearColor(1.0f, 0.55f, 0.0f, 1.0f);
		default:
			return FLinearColor(1.0f, 0.0f, 0.0f, 1.0f);
		}
	}

	FString FormatPathFinderAutopilotErrorStatus(const EVehicleAutopilotErrorStatus Status)
	{
		switch (Status)
		{
		case EVehicleAutopilotErrorStatus::None:
			return TEXT("none");
		case EVehicleAutopilotErrorStatus::StationUnreachable:
			return TEXT("station unreachable");
		case EVehicleAutopilotErrorStatus::NotOnPath:
			return TEXT("not on path");
		case EVehicleAutopilotErrorStatus::TooFewStations:
			return TEXT("too few stations");
		case EVehicleAutopilotErrorStatus::NoFuel:
			return TEXT("no fuel");
		case EVehicleAutopilotErrorStatus::Deadlocked:
			return TEXT("deadlocked");
		default:
			return TEXT("unknown");
		}
	}

	FString FormatPathFinderDockingStationStatus(const EDockingStationStatus Status)
	{
		switch (Status)
		{
		case EDockingStationStatus::DSS_Operational:
			return TEXT("operational");
		case EDockingStationStatus::DSS_FuelTypeWarning:
			return TEXT("fuel type warning");
		case EDockingStationStatus::DSS_NoPowerWarning:
			return TEXT("no power warning");
		default:
			return TEXT("unknown");
		}
	}

	bool TryResolvePathFinderViewerLocation(UWorld* World, FVector& ViewerLocation)
	{
		APlayerController* PlayerController = World != nullptr ? World->GetFirstPlayerController() : nullptr;
		if (PlayerController == nullptr)
		{
			return false;
		}

		APawn* Pawn = PlayerController->GetPawn();
		if (Pawn != nullptr)
		{
			ViewerLocation = Pawn->GetActorLocation();
			return true;
		}

		FRotator ViewerRotation;
		PlayerController->GetPlayerViewPoint(ViewerLocation, ViewerRotation);
		return true;
	}

	bool TryResolvePathFinderNodeLocation(AFGVehicleSubsystem* VehicleSubsystem, const FGuid& PathNodeGuid, FVector& NodeLocation)
	{
		if (VehicleSubsystem == nullptr)
		{
			return false;
		}

		UFGVehiclePathNetwork* PathNetwork = VehicleSubsystem->FindNetworkByPathNodeGuid(PathNodeGuid);
		if (PathNetwork == nullptr)
		{
			return false;
		}

		const TArray<FVehiclePathNetworkNodeData>& Nodes = PathNetwork->GetPathNodes();
		const int32 NodeIndex = PathNetwork->FindPathNodeIndexByGuid(PathNodeGuid);
		if (!Nodes.IsValidIndex(NodeIndex))
		{
			return false;
		}

		NodeLocation = Nodes[NodeIndex].PathNodeLocation;
		return true;
	}

	void LogPathFinderEndpoint(AFGVehicleSubsystem* VehicleSubsystem, const FGuid& PathNodeGuid, const int32 RouteIndex)
	{
		if (VehicleSubsystem == nullptr)
		{
			UE_LOG(LogPathFinder, Warning, TEXT("  route[%d] guid=%s vehicle subsystem unavailable"), RouteIndex, *PathNodeGuid.ToString());
			return;
		}

		UFGVehiclePathNetwork* PathNetwork = VehicleSubsystem->FindNetworkByPathNodeGuid(PathNodeGuid);
		if (PathNetwork == nullptr)
		{
			UE_LOG(LogPathFinder, Warning, TEXT("  route[%d] guid=%s network=missing"), RouteIndex, *PathNodeGuid.ToString());
			return;
		}

		const TArray<FVehiclePathNetworkNodeData>& Nodes = PathNetwork->GetPathNodes();
		const int32 NodeIndex = PathNetwork->FindPathNodeIndexByGuid(PathNodeGuid);
		const FString LocationText = Nodes.IsValidIndex(NodeIndex) ? FormatPathFinderVector(Nodes[NodeIndex].PathNodeLocation) : TEXT("unknown");
		const FString MapLocationText = Nodes.IsValidIndex(NodeIndex) ? FormatPathFinderMapMeters(Nodes[NodeIndex].PathNodeLocation) : TEXT("unknown");
		AFGDockingStationIdentifier* StationIdentifier = VehicleSubsystem->FindDockingStationIdentifierForPathNodeGuid(PathNodeGuid);
		const FString StationName = StationIdentifier != nullptr ? StationIdentifier->GetStationName().ToString() : TEXT("<none>");
		const FString StationStatus = StationIdentifier != nullptr ? FormatPathFinderDockingStationStatus(StationIdentifier->GetStationStatus()) : TEXT("n/a");

		UE_LOG(LogPathFinder, Log, TEXT("  route[%d] guid=%s network=%d nodeIndex=%d locationCm=(%s) mapMeters=(%s) station=\"%s\" stationStatus=%s"),
			RouteIndex,
			*PathNodeGuid.ToString(),
			PathNetwork->GetNetworkID(),
			NodeIndex,
			*LocationText,
			*MapLocationText,
			*StationName,
			*StationStatus);
	}

	void LogPathFinderNetworkStations(UFGVehiclePathNetwork* PathNetwork)
	{
		if (PathNetwork == nullptr)
		{
			return;
		}

		TArray<AFGDockingStationIdentifier*> StationIdentifiers;
		PathNetwork->PopulateNetworkStations(StationIdentifiers);
		UE_LOG(LogPathFinder, Log, TEXT("Network %d stations: count=%d"), PathNetwork->GetNetworkID(), StationIdentifiers.Num());

		for (int32 StationIndex = 0; StationIndex < StationIdentifiers.Num(); ++StationIndex)
		{
			AFGDockingStationIdentifier* StationIdentifier = StationIdentifiers[StationIndex];
			if (StationIdentifier == nullptr)
			{
				UE_LOG(LogPathFinder, Warning, TEXT("  station[%d] <null>"), StationIndex);
				continue;
			}

			const FGuid PathNodeGuid = StationIdentifier->GetPathNodeGUID();
			const TArray<FVehiclePathNetworkNodeData>& Nodes = PathNetwork->GetPathNodes();
			const int32 NodeIndex = PathNetwork->FindPathNodeIndexByGuid(PathNodeGuid);
			const FString NodeLocationText = Nodes.IsValidIndex(NodeIndex) ? FormatPathFinderVector(Nodes[NodeIndex].PathNodeLocation) : TEXT("unknown");
			const FString NodeMapLocationText = Nodes.IsValidIndex(NodeIndex) ? FormatPathFinderMapMeters(Nodes[NodeIndex].PathNodeLocation) : TEXT("unknown");
			const FString ActorLocationText = FormatPathFinderVector(StationIdentifier->GetRealActorLocation());
			const FString ActorMapLocationText = FormatPathFinderMapMeters(StationIdentifier->GetRealActorLocation());

			UE_LOG(LogPathFinder, Log, TEXT("  station[%d] name=\"%s\" status=%s guid=%s nodeIndex=%d nodeLocationCm=(%s) nodeMapMeters=(%s) actorLocationCm=(%s) actorMapMeters=(%s)"),
				StationIndex,
				*StationIdentifier->GetStationName().ToString(),
				*FormatPathFinderDockingStationStatus(StationIdentifier->GetStationStatus()),
				*PathNodeGuid.ToString(),
				NodeIndex,
				*NodeLocationText,
				*NodeMapLocationText,
				*ActorLocationText,
				*ActorMapLocationText);
		}
	}

	void LogPathFinderSampleDetails(const FPathFinderLegResult& Result, const int32 MaxSamplesToLog)
	{
		const int32 SampleCountToLog = FMath::Min(Result.PaintSamples.Num(), MaxSamplesToLog);
		for (int32 SampleIndex = 0; SampleIndex < SampleCountToLog; ++SampleIndex)
		{
			const FPathFinderPaintSample& PaintSample = Result.PaintSamples[SampleIndex];
			const FString FirstPointText = PaintSample.WorldPoints.Num() > 0 ? FormatPathFinderVector(PaintSample.WorldPoints[0]) : TEXT("unknown");
			const FString LastPointText = PaintSample.WorldPoints.Num() > 0 ? FormatPathFinderVector(PaintSample.WorldPoints.Last()) : TEXT("unknown");

			UE_LOG(LogPathFinder, Log, TEXT("    sample[%d] segment=%d from=%s to=%s distance=%.1f alpha=%.3f points=%d first=(%s) last=(%s)"),
				SampleIndex,
				PaintSample.SegmentIndex,
				*PaintSample.FromNodeGuid.ToString(),
				*PaintSample.ToNodeGuid.ToString(),
				PaintSample.TravelDistance,
				PaintSample.GradientAlpha,
				PaintSample.WorldPoints.Num(),
				*FirstPointText,
				*LastPointText);
		}

		if (Result.PaintSamples.Num() > SampleCountToLog)
		{
			UE_LOG(LogPathFinder, Log, TEXT("    ... %d more samples omitted from log; raise MaxSamplesToLog in code if needed."), Result.PaintSamples.Num() - SampleCountToLog);
		}
	}

	void LogPathFinderGuidPath(UFGVehiclePathNetwork* PathNetwork, const FString& Label, const TArray<FGuid>& PathNodeGuids)
	{
		UE_LOG(LogPathFinder, Log, TEXT("    %s pathNodeCount=%d"), *Label, PathNodeGuids.Num());

		if (PathNetwork == nullptr)
		{
			for (int32 PathNodeIndex = 0; PathNodeIndex < PathNodeGuids.Num(); ++PathNodeIndex)
			{
				UE_LOG(LogPathFinder, Log, TEXT("      [%d] guid=%s network=missing"), PathNodeIndex, *PathNodeGuids[PathNodeIndex].ToString());
			}
			return;
		}

		const TArray<FVehiclePathNetworkNodeData>& Nodes = PathNetwork->GetPathNodes();
		for (int32 PathNodeIndex = 0; PathNodeIndex < PathNodeGuids.Num(); ++PathNodeIndex)
		{
			const FGuid& PathNodeGuid = PathNodeGuids[PathNodeIndex];
			const int32 NetworkNodeIndex = PathNetwork->FindPathNodeIndexByGuid(PathNodeGuid);
			const FString LocationText = Nodes.IsValidIndex(NetworkNodeIndex) ? FormatPathFinderVector(Nodes[NetworkNodeIndex].PathNodeLocation) : TEXT("unknown");
			UE_LOG(LogPathFinder, Log, TEXT("      [%d] guid=%s nodeIndex=%d location=(%s)"),
				PathNodeIndex,
				*PathNodeGuid.ToString(),
				NetworkNodeIndex,
				*LocationText);
		}
	}

	void LogPathFinderReferenceLocation(const FString& Label, const FVector& Location)
	{
		UE_LOG(LogPathFinder, Log, TEXT("%s location: cm=(%s) mapMeters=(%s)"),
			*Label,
			*FormatPathFinderVector(Location),
			*FormatPathFinderMapMeters(Location));
	}

	void LogPathFinderBearingToNode(AFGVehicleSubsystem* VehicleSubsystem, const FVector& ReferenceLocation, const FString& ReferenceLabel, const FString& TargetLabel, const FGuid& PathNodeGuid)
	{
		FVector NodeLocation;
		if (!TryResolvePathFinderNodeLocation(VehicleSubsystem, PathNodeGuid, NodeLocation))
		{
			UE_LOG(LogPathFinder, Warning, TEXT("  %s guid=%s reference=%s bearing=unavailable"),
				*TargetLabel,
				*PathNodeGuid.ToString(),
				*ReferenceLabel);
			return;
		}

		UE_LOG(LogPathFinder, Log, TEXT("  %s guid=%s reference=%s bearing=%s targetMapMeters=(%s)"),
			*TargetLabel,
			*PathNodeGuid.ToString(),
			*ReferenceLabel,
			*FormatPathFinderBearingFromTo(ReferenceLocation, NodeLocation),
			*FormatPathFinderMapMeters(NodeLocation));
	}

	int32 FindPathFinderRouteIndexByGuid(const TArray<FGuid>& RouteNodeGuids, const FGuid& PathNodeGuid)
	{
		for (int32 RouteIndex = 0; RouteIndex < RouteNodeGuids.Num(); ++RouteIndex)
		{
			if (RouteNodeGuids[RouteIndex] == PathNodeGuid)
			{
				return RouteIndex;
			}
		}

		return INDEX_NONE;
	}

	void LogPathFinderNearestRouteEndpoint(AFGVehicleSubsystem* VehicleSubsystem, const TArray<FGuid>& RouteNodeGuids, const FVector& ReferenceLocation, const FString& ReferenceLabel)
	{
		int32 ClosestRouteIndex = INDEX_NONE;
		FGuid ClosestPathNodeGuid;
		FVector ClosestLocation = FVector::ZeroVector;
		float ClosestDistance = TNumericLimits<float>::Max();

		for (int32 RouteIndex = 0; RouteIndex < RouteNodeGuids.Num(); ++RouteIndex)
		{
			FVector NodeLocation;
			if (!TryResolvePathFinderNodeLocation(VehicleSubsystem, RouteNodeGuids[RouteIndex], NodeLocation))
			{
				continue;
			}

			const float Distance = FVector::Dist2D(ReferenceLocation, NodeLocation);
			if (Distance < ClosestDistance)
			{
				ClosestRouteIndex = RouteIndex;
				ClosestPathNodeGuid = RouteNodeGuids[RouteIndex];
				ClosestLocation = NodeLocation;
				ClosestDistance = Distance;
			}
		}

		if (ClosestRouteIndex == INDEX_NONE)
		{
			UE_LOG(LogPathFinder, Warning, TEXT("Nearest route endpoint from %s: unavailable"), *ReferenceLabel);
			return;
		}

		UE_LOG(LogPathFinder, Log, TEXT("Nearest route endpoint from %s: route[%d] guid=%s mapMeters=(%s) bearing=%s"),
			*ReferenceLabel,
			ClosestRouteIndex,
			*ClosestPathNodeGuid.ToString(),
			*FormatPathFinderMapMeters(ClosestLocation),
			*FormatPathFinderBearingFromTo(ReferenceLocation, ClosestLocation));
	}

	void LogPathFinderNearestNetworkNode(UFGVehiclePathNetwork* PathNetwork, const FVector& ReferenceLocation, const FString& ReferenceLabel)
	{
		if (PathNetwork == nullptr)
		{
			UE_LOG(LogPathFinder, Warning, TEXT("Nearest network node from %s: network unavailable"), *ReferenceLabel);
			return;
		}

		const TArray<FVehiclePathNetworkNodeData>& Nodes = PathNetwork->GetPathNodes();
		int32 ClosestNodeIndex = INDEX_NONE;
		float ClosestDistance = TNumericLimits<float>::Max();
		for (int32 NodeIndex = 0; NodeIndex < Nodes.Num(); ++NodeIndex)
		{
			const float Distance = FVector::Dist2D(ReferenceLocation, Nodes[NodeIndex].PathNodeLocation);
			if (Distance < ClosestDistance)
			{
				ClosestNodeIndex = NodeIndex;
				ClosestDistance = Distance;
			}
		}

		if (!Nodes.IsValidIndex(ClosestNodeIndex))
		{
			UE_LOG(LogPathFinder, Warning, TEXT("Nearest network node from %s: unavailable"), *ReferenceLabel);
			return;
		}

		UE_LOG(LogPathFinder, Log, TEXT("Nearest network node from %s: network=%d nodeIndex=%d guid=%s mapMeters=(%s) bearing=%s"),
			*ReferenceLabel,
			PathNetwork->GetNetworkID(),
			ClosestNodeIndex,
			*Nodes[ClosestNodeIndex].PathNodeGuid.ToString(),
			*FormatPathFinderMapMeters(Nodes[ClosestNodeIndex].PathNodeLocation),
			*FormatPathFinderBearingFromTo(ReferenceLocation, Nodes[ClosestNodeIndex].PathNodeLocation));
	}

	void LogPathFinderCurrentRouteState(AFGVehicleSubsystem* VehicleSubsystem, const FPathFinderVehicleContext& Context, const TArray<FGuid>& RouteNodeGuids)
	{
		const FGuid CurrentFromGuid = Context.VehicleIdentifier->GetCurrentFromPathNodeGUID();
		const FGuid CurrentToGuid = Context.VehicleIdentifier->GetCurrentToPathNodeGUID();
		const int32 CurrentFromRouteIndex = FindPathFinderRouteIndexByGuid(RouteNodeGuids, CurrentFromGuid);
		const int32 CurrentToRouteIndex = FindPathFinderRouteIndexByGuid(RouteNodeGuids, CurrentToGuid);
		const int32 TargetWaypointIndex = Context.VehicleIdentifier->GetCurrentTargetWaypointIndex();
		const bool bHasTargetWaypoint = RouteNodeGuids.IsValidIndex(TargetWaypointIndex);

		UE_LOG(LogPathFinder, Log, TEXT("Current route mapping: currentFromRouteIndex=%d currentToRouteIndex=%d targetWaypointIndex=%d targetWaypointGuid=%s"),
			CurrentFromRouteIndex,
			CurrentToRouteIndex,
			TargetWaypointIndex,
			bHasTargetWaypoint ? *RouteNodeGuids[TargetWaypointIndex].ToString() : TEXT("<invalid>"));

		UFGVehiclePathNetwork* CurrentNetwork = VehicleSubsystem != nullptr ? VehicleSubsystem->FindNetworkByPathNodeGuid(CurrentFromGuid) : nullptr;
		if (CurrentNetwork == nullptr)
		{
			CurrentNetwork = RouteNodeGuids.Num() > 0 && VehicleSubsystem != nullptr ? VehicleSubsystem->FindNetworkByPathNodeGuid(RouteNodeGuids[0]) : nullptr;
		}

		if (CurrentNetwork == nullptr)
		{
			UE_LOG(LogPathFinder, Warning, TEXT("Current route mapping: current network unavailable"));
			return;
		}

		const int32 FromNodeIndex = CurrentNetwork->FindPathNodeIndexByGuid(CurrentFromGuid);
		const int32 ToNodeIndex = CurrentNetwork->FindPathNodeIndexByGuid(CurrentToGuid);
		const int32 SegmentIndex = CurrentNetwork->FindPathIndexBetweenPathNodes(FromNodeIndex, ToNodeIndex);
		const TArray<FVehiclePathNetworkSegmentData>& Segments = CurrentNetwork->GetPathSegments();
		const bool bHasCurrentSegment = Segments.IsValidIndex(SegmentIndex);
		const bool bCurrentSegmentTraversable = bHasCurrentSegment && CurrentNetwork->CanVehicleTraverseSegment(Segments[SegmentIndex], Context.VehiclePathPreset);

		UE_LOG(LogPathFinder, Log, TEXT("Current network mapping: network=%d traversabilityChangelist=%d fromNodeIndex=%d toNodeIndex=%d segmentIndex=%d segmentLength=%.1fm traversable=%s"),
			CurrentNetwork->GetNetworkID(),
			CurrentNetwork->GetNetworkPathTraversabilityChangelist(),
			FromNodeIndex,
			ToNodeIndex,
			SegmentIndex,
			bHasCurrentSegment ? Segments[SegmentIndex].SegmentLength / 100.0f : 0.0f,
			*FormatPathFinderBool(bCurrentSegmentTraversable));
	}

	void LogPathFinderNodeNeighborhood(UFGVehiclePathNetwork* PathNetwork, const UFGVehiclePathPreset* VehiclePathPreset, const int32 NodeIndex, const FString& Label, const FVector& VehicleLocation, const FVector& PlayerLocation, const bool bHasPlayerLocation, const int32 MaxSegmentsToLog)
	{
		if (PathNetwork == nullptr)
		{
			return;
		}

		const TArray<FVehiclePathNetworkNodeData>& Nodes = PathNetwork->GetPathNodes();
		const TArray<FVehiclePathNetworkSegmentData>& Segments = PathNetwork->GetPathSegments();
		if (!Nodes.IsValidIndex(NodeIndex))
		{
			UE_LOG(LogPathFinder, Warning, TEXT("    %s neighborhood unavailable: nodeIndex=%d invalid"), *Label, NodeIndex);
			return;
		}

		int32 OutgoingCount = 0;
		int32 IncomingCount = 0;
		for (const FVehiclePathNetworkSegmentData& SegmentData : Segments)
		{
			if (SegmentData.FromNodeIndex == NodeIndex)
			{
				++OutgoingCount;
			}
			if (SegmentData.ToNodeIndex == NodeIndex)
			{
				++IncomingCount;
			}
		}

		UE_LOG(LogPathFinder, Log, TEXT("    %s nodeIndex=%d guid=%s mapMeters=(%s) fromVehicle=%s outgoing=%d incoming=%d loggingLimit=%d"),
			*Label,
			NodeIndex,
			*Nodes[NodeIndex].PathNodeGuid.ToString(),
			*FormatPathFinderMapMeters(Nodes[NodeIndex].PathNodeLocation),
			*FormatPathFinderBearingFromTo(VehicleLocation, Nodes[NodeIndex].PathNodeLocation),
			OutgoingCount,
			IncomingCount,
			MaxSegmentsToLog);

		if (bHasPlayerLocation)
		{
			UE_LOG(LogPathFinder, Log, TEXT("    %s fromPlayer=%s"), *Label, *FormatPathFinderBearingFromTo(PlayerLocation, Nodes[NodeIndex].PathNodeLocation));
		}

		int32 LoggedSegmentCount = 0;
		for (int32 SegmentIndex = 0; SegmentIndex < Segments.Num() && LoggedSegmentCount < MaxSegmentsToLog; ++SegmentIndex)
		{
			const FVehiclePathNetworkSegmentData& SegmentData = Segments[SegmentIndex];
			const bool bOutgoing = SegmentData.FromNodeIndex == NodeIndex;
			const bool bIncoming = SegmentData.ToNodeIndex == NodeIndex;
			if (!bOutgoing && !bIncoming)
			{
				continue;
			}

			const int32 NeighborNodeIndex = bOutgoing ? SegmentData.ToNodeIndex : SegmentData.FromNodeIndex;
			const bool bHasNeighbor = Nodes.IsValidIndex(NeighborNodeIndex);
			const FString NeighborGuidText = bHasNeighbor ? Nodes[NeighborNodeIndex].PathNodeGuid.ToString() : TEXT("<invalid>");
			const FString NeighborMapText = bHasNeighbor ? FormatPathFinderMapMeters(Nodes[NeighborNodeIndex].PathNodeLocation) : TEXT("unknown");
			const FString NeighborBearingText = bHasNeighbor ? FormatPathFinderBearingFromTo(VehicleLocation, Nodes[NeighborNodeIndex].PathNodeLocation) : TEXT("unknown");
			const FString PlayerBearingText = bHasPlayerLocation && bHasNeighbor ? FormatPathFinderBearingFromTo(PlayerLocation, Nodes[NeighborNodeIndex].PathNodeLocation) : TEXT("n/a");
			const bool bTraversable = VehiclePathPreset != nullptr && PathNetwork->CanVehicleTraverseSegment(SegmentData, VehiclePathPreset);

			UE_LOG(LogPathFinder, Log, TEXT("      segment[%d] %s neighborNodeIndex=%d neighborGuid=%s neighborMapMeters=(%s) length=%.1fm traversable=%s mask=%lld virtualLengthCount=%d neighborFromVehicle=%s neighborFromPlayer=%s"),
				SegmentIndex,
				bOutgoing ? TEXT("outgoing") : TEXT("incoming"),
				NeighborNodeIndex,
				*NeighborGuidText,
				*NeighborMapText,
				SegmentData.SegmentLength / 100.0f,
				*FormatPathFinderBool(bTraversable),
				SegmentData.VehicleTraversabilityMask,
				SegmentData.VehicleSegmentVirtualLength.Num(),
				*NeighborBearingText,
				*PlayerBearingText);

			++LoggedSegmentCount;
		}

		if (OutgoingCount + IncomingCount > LoggedSegmentCount)
		{
			UE_LOG(LogPathFinder, Log, TEXT("      ... %d more neighbor segments omitted"), OutgoingCount + IncomingCount - LoggedSegmentCount);
		}
	}
}

using namespace PathFinder::ConsoleCommands;

void FPathFinderConsoleCommands::Register()
{
	IConsoleManager& ConsoleManager = IConsoleManager::Get();
	InputTrace = MakeUnique<FPathFinderInputTrace>();

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.RouteHover"),
		TEXT("Read-only route-hover diagnostics: on, off, snapshot, or call <state|evaluate|candidates|preview>."),
		FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::RouteHoverWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.LocatorFixture"),
		TEXT("Disposable Level_WiremodTutorial only: spawn, status, assign, aimA, aimB, move."),
		FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::LocatorFixtureWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.Help"),
		TEXT("List PathFinder debug commands."),
		FConsoleCommandWithOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::HelpWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.GiveControlTool"),
		TEXT("Add the PathFinder Route Dial prototype to the local player's inventory."),
		FConsoleCommandWithOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::GiveControlToolWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.TriggerControlToolSecondary"),
		TEXT("Trigger the equipped Route Dial through Satisfactory's default SecondaryFire equipment action API."),
		FConsoleCommandWithOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::TriggerControlToolSecondaryWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.ShowVehicleContext"),
		TEXT("Show the current PathFinder vehicle context."),
		FConsoleCommandDelegate::CreateRaw(this, &FPathFinderConsoleCommands::ShowVehicleContext),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.ShowRoute"),
		TEXT("Show directed loop legs for the current vehicle route."),
		FConsoleCommandDelegate::CreateRaw(this, &FPathFinderConsoleCommands::ShowRoute),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.ScanRoute"),
		TEXT("Trace every directed loop leg for the current vehicle route."),
		FConsoleCommandDelegate::CreateRaw(this, &FPathFinderConsoleCommands::ScanRoute),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.FindVehiclesForStation"),
		TEXT("Find vehicles whose route visits a station. Usage: PathFinder.FindVehiclesForStation <station name|guid>"),
		FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::FindVehiclesForStationWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.TrackStationVehicles"),
		TEXT("Live-track vehicles whose route visits a station. Usage: PathFinder.TrackStationVehicles <station name|guid|off>"),
		FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::TrackStationVehiclesWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.VehicleTracing"),
		TEXT("Turn vehicle route tracing overlay on or off. Usage: PathFinder.VehicleTracing <on|off>"),
		FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::SetVehicleTracingWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.ShowNearestTrafficLabel"),
		TEXT("Report the nearest route-load label plane and its alignment with the traffic strip."),
		FConsoleCommandWithOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::ShowNearestTrafficLabelWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.MoveToNearestTrafficLabel"),
		TEXT("Move the player above the nearest route-load label for visual inspection."),
		FConsoleCommandWithOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::MoveToNearestTrafficLabelWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.TraceLeg"),
		TEXT("Trace one directed route leg by index. Usage: PathFinder.TraceLeg 0"),
		FConsoleCommandWithArgsDelegate::CreateRaw(this, &FPathFinderConsoleCommands::TraceLeg),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.InputTrace"),
		TEXT("Toggle PathFinder input/widget trace. Usage: PathFinder.InputTrace 1"),
		FConsoleCommandWithArgsDelegate::CreateRaw(this, &FPathFinderConsoleCommands::SetInputTrace),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.ToggleMap"),
		TEXT("Toggle the local player's map for route-map diagnostics."),
		FConsoleCommandWithOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::ToggleMapWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.RouteMapStatus"),
		TEXT("Report route-map geometry, render target, and live widget state."),
		FConsoleCommandWithOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::ShowRouteMapStatusWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.RouteMapAlphaStatus"),
		TEXT("Sample route-map render-target pixels and report their alpha values."),
		FConsoleCommandWithOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::ShowRouteMapAlphaStatusWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.RouteMapTileStatus"),
		TEXT("Report one route-map tile. Usage: PathFinder.RouteMapTileStatus <tileX> <tileY>"),
		FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::ShowRouteMapTileStatusWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.RouteMapVisibility"),
		TEXT("Set route-map visibility. Usage: PathFinder.RouteMapVisibility <on|off|toggle>"),
		FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::SetRouteMapVisibilityWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.RouteMapLayerOpacity"),
		TEXT("Set PathFinder route-layer opacity. Usage: PathFinder.RouteMapLayerOpacity <0..1>"),
		FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::SetRouteMapLayerOpacityWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.RouteMapLayerOrder"),
		TEXT("Place only the PathFinder route layer relative to the vanilla map. Usage: PathFinder.RouteMapLayerOrder <above-map|below-map|top>"),
		FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::SetRouteMapLayerOrderWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.RouteMapClear"),
		TEXT("Diagnostic render-target clear. Usage: PathFinder.RouteMapClear <transparent|black|magenta>"),
		FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::ClearRouteMapWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.RouteMapClearTile"),
		TEXT("Budgeted clear of one route-map tile. Usage: PathFinder.RouteMapClearTile <tileX> <tileY> <transparent|black|magenta>"),
		FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::ClearRouteMapTileWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.RouteMapClearUnoccupied"),
		TEXT("Budgeted clear of route-map tiles with no route geometry. Usage: PathFinder.RouteMapClearUnoccupied <transparent|black|magenta>"),
		FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::ClearUnoccupiedRouteMapTilesWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.RouteMapRedrawOccupied"),
		TEXT("Enqueue every occupied route-map tile for the normal budgeted redraw worker."),
		FConsoleCommandWithOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::RedrawOccupiedRouteMapTilesWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.RouteMapRedrawTile"),
		TEXT("Enqueue one route-map tile for the normal budgeted redraw worker. Usage: PathFinder.RouteMapRedrawTile <tileX> <tileY>"),
		FConsoleCommandWithArgsAndOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::RedrawRouteMapTileWithOutput),
		ECVF_Default));

	RegisterCommand(ConsoleManager.RegisterConsoleCommand(
		TEXT("PathFinder.Clear"),
		TEXT("Clear PathFinder debug state."),
		FConsoleCommandWithOutputDeviceDelegate::CreateRaw(this, &FPathFinderConsoleCommands::ClearWithOutput),
		ECVF_Default));

	UE_LOG(LogPathFinder, Log, TEXT("PathFinder console commands registered."));
}

FPathFinderConsoleCommands::FPathFinderConsoleCommands()
	: VehicleTracingRouteCache(MakeUnique<FPathFinderTracingMembership>())
{
}

FPathFinderConsoleCommands::~FPathFinderConsoleCommands()
{
	ClearVehicleTracingMembership();
}

void FPathFinderConsoleCommands::ClearVehicleTracingMembership()
{
	VehicleTracingActiveJob.Reset();
	VehicleTracingActiveJobKey.Reset();
	VehicleTracingPendingRemovals.Empty();
	VehicleTracingRemovedVehicleKeys.Empty();
	VehicleTracingSnapshotCursor = 0;
	VehicleTracingSnapshotExpectedCount = INDEX_NONE;
	bVehicleTracingSnapshotComplete = false;
	VehicleTracingRouteCache->Clear();
}

void FPathFinderConsoleCommands::Unregister()
{
	IConsoleManager& ConsoleManager = IConsoleManager::Get();

	StopStationVehicleTracker();
	StopVehicleTracing();
	// StopVehicleTracing can schedule removal work using a raw delegate to this
	// object.  Module shutdown cannot leave that delegate alive after destruction.
	if (VehicleTracingTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(VehicleTracingTickerHandle);
		VehicleTracingTickerHandle.Reset();
	}
	while (RouteOverlayRenderer.HasPendingRemovalWork())
	{
		RouteOverlayRenderer.ProcessPendingRemovalWork(2.0);
	}

	for (IConsoleObject* ConsoleObject : RegisteredCommands)
	{
		if (ConsoleObject != nullptr)
		{
			ConsoleManager.UnregisterConsoleObject(ConsoleObject);
		}
	}

	RegisteredCommands.Empty();
	InputTrace.Reset();
	UE_LOG(LogPathFinder, Log, TEXT("PathFinder console commands unregistered."));
}

void FPathFinderConsoleCommands::LocatorFixtureWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const
{
	UWorld* World = ResolveWorld();
	APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	if (!World || !Controller || !Pawn || !Controller->IsLocalController() || !Pawn->HasAuthority()
		|| !World->GetMapName().EndsWith(TEXT("Level_WiremodTutorial")))
	{
		Output.Logf(TEXT("LocatorFixture: requires a local authority player in Level_WiremodTutorial."));
		return;
	}
	if (LocatorFixtureWorld.Get() != World)
	{
		LocatorFixtureWorld = World;
		bLocatorFixtureSpawnAttempted = false;
		for (auto& Station : LocatorFixtureStations) Station.Reset();
		for (auto& Vehicle : LocatorFixtureVehicles) Vehicle.Reset();
	}
	if (Args.Num() != 1)
	{
		Output.Logf(TEXT("LocatorFixture: use spawn, status, assign, aimA, aimB, or move. Reload without saving to clean up."));
		return;
	}
	const FString& Action = Args[0];
	if (Action.Equals(TEXT("spawn"), ESearchCase::IgnoreCase))
	{
		if (bLocatorFixtureSpawnAttempted)
		{
			Output.Logf(TEXT("LocatorFixture: spawn already attempted; reload without saving before retrying."));
			return;
		}
		UClass* StationClass = LoadClass<AFGBuildableDockingStation>(nullptr, TEXT("/Game/FactoryGame/Buildable/Factory/TruckStation/Build_TruckStation.Build_TruckStation_C"));
		UClass* VehicleClass = LoadClass<AFGWheeledVehicle>(nullptr, TEXT("/Game/FactoryGame/Buildable/Vehicle/Tractor/BP_Tractor.BP_Tractor_C"));
		if (!StationClass || !VehicleClass)
		{
			Output.Logf(TEXT("LocatorFixture: failed to load native fixture classes."));
			return;
		}
		bLocatorFixtureSpawnAttempted = true;
		const FVector Origin = Pawn->GetActorLocation();
		const FRotator Yaw(0, Controller->GetControlRotation().Yaw, 0);
		const FVector Forward = Yaw.Vector();
		const FVector Right = FRotationMatrix(Yaw).GetUnitAxis(EAxis::Y);
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		LocatorFixtureStations[0] = World->SpawnActor<AFGBuildableDockingStation>(StationClass, Origin + Forward * 2000, Yaw, SpawnParameters);
		LocatorFixtureStations[1] = World->SpawnActor<AFGBuildableDockingStation>(StationClass, Origin + Forward * 2000 + Right * 2500, Yaw, SpawnParameters);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			LocatorFixtureVehicles[Index] = World->SpawnActor<AFGWheeledVehicle>(VehicleClass, Origin + Forward * 4000 + Right * (Index - 1) * 1200 + FVector(0, 0, 200), Yaw, SpawnParameters);
		}
		Output.Logf(TEXT("LocatorFixture: spawn attempted; run status on a later frame. Reload without saving for cleanup."));
		return;
	}
	if (!bLocatorFixtureSpawnAttempted)
	{
		Output.Logf(TEXT("LocatorFixture: no fixture; run spawn first."));
		return;
	}
	if (Action.Equals(TEXT("aimA"), ESearchCase::IgnoreCase) || Action.Equals(TEXT("aimB"), ESearchCase::IgnoreCase))
	{
		const int32 Index = Action.Equals(TEXT("aimA"), ESearchCase::IgnoreCase) ? 0 : 1;
		AFGBuildableDockingStation* Station = LocatorFixtureStations[Index].Get();
		if (!IsValid(Station)) { Output.Logf(TEXT("LocatorFixture: station missing.")); return; }
		FVector Eye; FRotator Rotation;
		Controller->GetPlayerViewPoint(Eye, Rotation);
		Controller->SetControlRotation((Station->GetActorLocation() - Eye).Rotation());
		Output.Logf(TEXT("LocatorFixture: aimed at station %d at %s; confirm actual tool trace."), Index, *Station->GetActorLocation().ToString());
		return;
	}
	if (Action.Equals(TEXT("move"), ESearchCase::IgnoreCase))
	{
		AFGWheeledVehicle* Vehicle = LocatorFixtureVehicles[0].Get();
		if (!IsValid(Vehicle)) { Output.Logf(TEXT("LocatorFixture: vehicle missing.")); return; }
		const FVector Target = Vehicle->GetActorLocation() + FVector(0, 1000, 0);
		const bool bMoved = Vehicle->SetActorLocation(Target, false, nullptr, ETeleportType::TeleportPhysics);
		Output.Logf(TEXT("LocatorFixture: teleport %s; vehicle now %s."), bMoved ? TEXT("succeeded") : TEXT("failed"), *Vehicle->GetActorLocation().ToString());
		return;
	}
	if (!Action.Equals(TEXT("status"), ESearchCase::IgnoreCase) && !Action.Equals(TEXT("assign"), ESearchCase::IgnoreCase))
	{
		Output.Logf(TEXT("LocatorFixture: unknown action."));
		return;
	}
	if (Action.Equals(TEXT("status"), ESearchCase::IgnoreCase))
	{
		if (const UPathFinderVehicleLocatorComponent* Locator = UPathFinderVehicleLocatorComponent::Find(Controller)) Locator->WriteDiagnostics(Output);
		else Output.Logf(TEXT("Locator: component missing"));
		AFGCharacterPlayer* Character = Cast<AFGCharacterPlayer>(Pawn);
		APathFinderControlTool* Tool = Character ? Cast<APathFinderControlTool>(Character->GetEquipmentInSlot(EEquipmentSlot::ES_ARMS)) : nullptr;
		AController* ToolController = IsValid(Tool) ? Tool->GetInstigatorController() : nullptr;
		Output.Logf(TEXT("Locator trace: tool=%s instigatorController=%s local=%d sameController=%d"), *GetNameSafe(Tool), *GetNameSafe(ToolController),
			IsValid(ToolController) && ToolController->IsLocalController(), ToolController == Controller);
		AFGPlayerController* ToolPlayerController = Cast<AFGPlayerController>(ToolController);
		if (IsValid(Tool) && IsValid(ToolPlayerController))
		{
			FVector ViewLocation; FRotator ViewRotation;
			ToolPlayerController->GetPlayerViewPoint(ViewLocation, ViewRotation);
			FHitResult Hit;
			FCollisionQueryParams Params(SCENE_QUERY_STAT(PathFinderReplaceStationAim), true);
			Params.AddIgnoredActor(Tool);
			Params.AddIgnoredActor(ToolPlayerController->GetPawn());
			const bool bHit = World->LineTraceSingleByChannel(Hit, ViewLocation, ViewLocation + ViewRotation.Vector() * 20000.0, ECC_Visibility, Params);
			AActor* HitActor = bHit ? Hit.GetActor() : nullptr;
			Output.Logf(TEXT("Locator trace: hit=%d actor=%s class=%s location=%s"), bHit, *GetNameSafe(HitActor),
				*GetNameSafe(IsValid(HitActor) ? HitActor->GetClass() : nullptr), *Hit.ImpactPoint.ToString());
		}
	}
	AFGVehicleSubsystem* Subsystem = AFGVehicleSubsystem::Get(World);
	AFGActorRepresentationManager* RepresentationManager = AFGActorRepresentationManager::Get(World);
	bool bReady = IsValid(Subsystem);
	FGuid StationGuids[2];
	AFGWheeledVehicleIdentifier* Identifiers[3] = {};
	for (int32 Index = 0; Index < 2; ++Index)
	{
		AFGBuildableDockingStation* Station = LocatorFixtureStations[Index].Get();
		AFGDockingStationIdentifier* Id = IsValid(Station) ? Station->GetStationIdentifier() : nullptr;
		AFGVehiclePathNode* Node = IsValid(Station) ? Station->GetDockingPathNode() : nullptr;
		if (IsValid(Id)) StationGuids[Index] = Id->GetPathNodeGUID();
		const bool bStationReady = IsValid(Id) && IsValid(Node) && StationGuids[Index].IsValid()
			&& Node->GetPathNodeGUID() == StationGuids[Index] && IsValid(Subsystem)
			&& Subsystem->FindDockingStationIdentifierForPathNodeGuid(StationGuids[Index]) == Id;
		bReady &= bStationReady;
		Output.Logf(TEXT("LocatorFixture station %d: actor=%s id=%s node=%s guid=%s ready=%d"), Index, *GetNameSafe(Station), *GetNameSafe(Id), *GetNameSafe(Node), *StationGuids[Index].ToString(), bStationReady);
	}
	for (int32 Index = 0; Index < 3; ++Index)
	{
		AFGWheeledVehicle* Vehicle = LocatorFixtureVehicles[Index].Get();
		Identifiers[Index] = IsValid(Vehicle) ? Vehicle->GetVehicleIdentifier() : nullptr;
		AFGWheeledVehicleIdentifier* Id = Identifiers[Index];
		const bool bVehicleReady = IsValid(Id) && Id->GetOwnerVehicle() == Vehicle && IsValid(Subsystem) && Subsystem->GetAllVehicles().Contains(Id);
		bReady &= bVehicleReady;
		Output.Logf(TEXT("LocatorFixture vehicle %d: actor=%s id=%s ready=%d representation=%d routeCount=%d matchesA=%d matchesB=%d position=%s identifierPosition=%s"), Index, *GetNameSafe(Vehicle), *GetNameSafe(Id), bVehicleReady,
			IsValid(RepresentationManager) && IsValid(Id) && IsValid(RepresentationManager->FindActorRepresentation(Id)), IsValid(Id) ? Id->GetVehicleRoute().Num() : 0,
			IsValid(Id) && StationGuids[0].IsValid() && Id->GetVehicleRoute().Contains(StationGuids[0]), IsValid(Id) && StationGuids[1].IsValid() && Id->GetVehicleRoute().Contains(StationGuids[1]),
			IsValid(Vehicle) ? *Vehicle->GetActorLocation().ToString() : TEXT("missing"), IsValid(Id) ? *Id->GetRealActorLocation().ToString() : TEXT("missing"));
	}
	bReady &= StationGuids[0] != StationGuids[1] && Identifiers[0] != Identifiers[1] && Identifiers[0] != Identifiers[2] && Identifiers[1] != Identifiers[2];
	if (!bReady) { Output.Logf(TEXT("LocatorFixture: not ready; no route changes made by this invocation. Retry status or reload without saving.")); return; }
	if (Action.Equals(TEXT("assign"), ESearchCase::IgnoreCase))
	{
		Identifiers[0]->SetVehicleRoute({StationGuids[0]});
		Identifiers[1]->SetVehicleRoute({StationGuids[0]});
		Identifiers[2]->SetVehicleRoute({StationGuids[1]});
		Output.Logf(TEXT("LocatorFixture: requested routes A, A, B; run status to verify stored routes."));
	}
	else Output.Logf(TEXT("LocatorFixture: ready for assign."));
}

UWorld* FPathFinderConsoleCommands::ResolveWorld() const
{
	if (GEngine == nullptr)
	{
		return nullptr;
	}

	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		UWorld* World = WorldContext.World();
		if (World != nullptr && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE))
		{
			return World;
		}
	}

	return nullptr;
}

void FPathFinderConsoleCommands::RegisterCommand(IConsoleObject* ConsoleObject)
{
	if (ConsoleObject != nullptr)
	{
		RegisteredCommands.Add(ConsoleObject);
	}
}

void FPathFinderConsoleCommands::RouteHoverWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const
{
	const FString Action = Args.Num() > 0 ? Args[0].ToLower() : FString();
	const FString Method = Args.Num() == 2 ? Args[1].ToLower() : FString();
	const bool bCall = Action == TEXT("call") && (Method == TEXT("state") || Method == TEXT("evaluate") || Method == TEXT("candidates") || Method == TEXT("preview"));
	if (!bCall && (Args.Num() != 1 || (Action != TEXT("snapshot") && Action != TEXT("on") && Action != TEXT("off"))))
	{
		Output.Logf(TEXT("Usage: PathFinder.RouteHover <on|off|snapshot|call <state|evaluate|candidates|preview>>"));
		return;
	}
	if (Action == TEXT("on") || Action == TEXT("off"))
	{
		if (Action == TEXT("on")) FPathFinderRouteMaintenanceDiagnostics::BeginHoverCapture();
		APathFinderControlTool::SetHoverDiagnosticsEnabled(Action == TEXT("on"));
		const FString Marker = FString::Printf(TEXT("[RouteHover] action=%s"), *Action);
		FPathFinderRouteMaintenanceDiagnostics::RecordClickLine(Marker);
		Output.Logf(TEXT("RouteHover: %s; log=%s; failures appear in the game log"), *Action, *FPathFinderRouteMaintenanceDiagnostics::GetHoverLogPath());
	}
	UWorld* World = ResolveWorld();
	APlayerController* Controller = World != nullptr ? World->GetFirstPlayerController() : nullptr;
	AFGCharacterPlayer* Character = Controller != nullptr ? Cast<AFGCharacterPlayer>(Controller->GetPawn()) : nullptr;
	APathFinderControlTool* Tool = Character != nullptr ? Cast<APathFinderControlTool>(Character->GetEquipmentInSlot(EEquipmentSlot::ES_ARMS)) : nullptr;
	if ((Action == TEXT("snapshot") || bCall) && !APathFinderControlTool::IsHoverDiagnosticsEnabled()) FPathFinderRouteMaintenanceDiagnostics::BeginHoverCapture();
	if (bCall)
	{
		const FString Begin = FString::Printf(TEXT("[RouteHover] call method=%s begin log=%s"), *Method, *FPathFinderRouteMaintenanceDiagnostics::GetHoverLogPath());
		Output.Logf(TEXT("%s"), *Begin);
		FPathFinderRouteMaintenanceDiagnostics::RecordClickLine(Begin);
	}
	const FString State = FString::Printf(TEXT("[RouteHover] action=%s enabled=%d world=%s controller=%s character=%s tool=%s log=%s"),
		*Action, APathFinderControlTool::IsHoverDiagnosticsEnabled(), *GetNameSafe(World), *GetNameSafe(Controller), *GetNameSafe(Character), *GetNameSafe(Tool), *FPathFinderRouteMaintenanceDiagnostics::GetHoverLogPath());
	Output.Logf(TEXT("%s"), *State);
	FPathFinderRouteMaintenanceDiagnostics::RecordClickLine(State);
	if (bCall)
	{
		const bool bSucceeded = IsValid(Tool) && Tool->WriteHoverProbe(Method, Output);
		const FString End = FString::Printf(TEXT("[RouteHover] call method=%s end invocation=%s%s"), *Method, bSucceeded ? TEXT("completed") : TEXT("unavailable"), IsValid(Tool) ? TEXT("") : TEXT(" (equipped Route Dial unavailable; inspect world/controller/character/tool above)"));
		Output.Logf(TEXT("%s"), *End);
		FPathFinderRouteMaintenanceDiagnostics::RecordClickLine(End);
	}
	else if (IsValid(Tool))
	{
		Tool->WriteHoverSnapshot(Output);
	}
}

void FPathFinderConsoleCommands::Help() const
{
	HelpInternal(nullptr);
}

void FPathFinderConsoleCommands::HelpWithOutput(FOutputDevice& Output) const
{
	HelpInternal(&Output);
}

void FPathFinderConsoleCommands::HelpInternal(FOutputDevice* Output) const
{
	const TCHAR* HelpLines[] =
	{
		TEXT("PathFinder commands:"),
		TEXT("  PathFinder.Help"),
		TEXT("  PathFinder.RouteHover <on|off|snapshot|call <state|evaluate|candidates|preview>>"),
		TEXT("  PathFinder.GiveControlTool"),
		TEXT("  PathFinder.TriggerControlToolSecondary"),
		TEXT("  PathFinder.ShowVehicleContext"),
		TEXT("  PathFinder.ShowRoute"),
		TEXT("  PathFinder.ScanRoute"),
		TEXT("  PathFinder.FindVehiclesForStation <station name|guid>"),
		TEXT("  PathFinder.TrackStationVehicles <station name|guid|off>"),
		TEXT("  PathFinder.VehicleTracing <on|off>"),
		TEXT("  PathFinder.TraceLeg <index>"),
		TEXT("  PathFinder.InputTrace <0|1>"),
		TEXT("  PathFinder.ToggleMap"),
		TEXT("  PathFinder.RouteMapStatus"),
		TEXT("  PathFinder.RouteMapAlphaStatus"),
		TEXT("  PathFinder.RouteMapTileStatus <tileX> <tileY>"),
		TEXT("  PathFinder.RouteMapVisibility <on|off|toggle>"),
		TEXT("  PathFinder.RouteMapLayerOpacity <0..1>"),
		TEXT("  PathFinder.RouteMapLayerOrder <above-map|below-map|top>"),
		TEXT("  PathFinder.RouteMapClear <transparent|black|magenta>"),
		TEXT("  PathFinder.RouteMapClearTile <tileX> <tileY> <transparent|black|magenta>"),
		TEXT("  PathFinder.RouteMapClearUnoccupied <transparent|black|magenta>"),
		TEXT("  PathFinder.RouteMapRedrawTile <tileX> <tileY>"),
		TEXT("  PathFinder.RouteMapRedrawOccupied"),
		TEXT("  PathFinder.Clear")
	};

	for (const TCHAR* HelpLine : HelpLines)
	{
		UE_LOG(LogPathFinder, Log, TEXT("%s"), HelpLine);
		WritePathFinderConsoleLine(Output, HelpLine);
	}
}

void FPathFinderConsoleCommands::GiveControlToolWithOutput(FOutputDevice& Output) const
{
	UWorld* World = ResolveWorld();
	AFGPlayerController* PlayerController = World != nullptr
		? Cast<AFGPlayerController>(World->GetFirstPlayerController())
		: nullptr;
	AFGCharacterPlayer* PlayerCharacter = PlayerController != nullptr
		? Cast<AFGCharacterPlayer>(PlayerController->GetPawn())
		: nullptr;
	UFGInventoryComponent* Inventory = PlayerCharacter != nullptr ? PlayerCharacter->GetInventory() : nullptr;
	if (Inventory == nullptr)
	{
		WritePathFinderConsoleLine(&Output, TEXT("Cannot give Route Dial: local player inventory unavailable."));
		return;
	}

	const FInventoryStack ControlToolStack(1, UPathFinderControlToolDescriptor::StaticClass());
	UFGInventoryComponentEquipment* ArmsInventory = PlayerCharacter->GetEquipmentSlot(EEquipmentSlot::ES_ARMS);
	const int32 AddedToArmsCount = ArmsInventory != nullptr
		? ArmsInventory->AddStack(ControlToolStack, false)
		: 0;
	if (AddedToArmsCount == 1)
	{
		const int32 ControlToolIndex = ArmsInventory->FindFirstIndexWithItemType(UPathFinderControlToolDescriptor::StaticClass());
		if (ControlToolIndex != INDEX_NONE)
		{
			ArmsInventory->SetActiveEquipmentIndex(ControlToolIndex);
		}

		WritePathFinderConsoleLine(&Output, TEXT("PathFinder Route Filter added to the arms equipment inventory and selected."));
		return;
	}

	const int32 AddedItemCount = Inventory->AddStack(ControlToolStack, false);
	if (AddedItemCount == 1)
	{
		WritePathFinderConsoleLine(&Output, TEXT("PathFinder Route Filter added to the player inventory; move it to an arms equipment slot to use it."));
		return;
	}

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.Owner = PlayerCharacter;
	SpawnParameters.Instigator = PlayerCharacter;
	APathFinderControlTool* ControlTool = World->SpawnActor<APathFinderControlTool>(
		APathFinderControlTool::StaticClass(),
		PlayerCharacter->GetActorTransform(),
		SpawnParameters);
	if (ControlTool != nullptr)
	{
		AFGEquipment* ExistingEquipment = PlayerCharacter->GetEquipmentInSlot(EEquipmentSlot::ES_ARMS);
		if (ExistingEquipment != nullptr)
		{
			PlayerCharacter->ClearOverrideEquipment(ExistingEquipment);
		}
		PlayerCharacter->SetOverrideEquipment(ControlTool);
		WritePathFinderConsoleLine(&Output, TEXT("PathFinder Route Filter selected as a temporary equipment override because both inventories are full."));
		return;
	}

	WritePathFinderConsoleLine(&Output, TEXT("Cannot give PathFinder Route Filter: arms equipment and player inventories are full."));
}

void FPathFinderConsoleCommands::TriggerControlToolSecondaryWithOutput(FOutputDevice& Output) const
{
	UWorld* World = ResolveWorld();
	AFGPlayerController* PlayerController = World != nullptr
		? Cast<AFGPlayerController>(World->GetFirstPlayerController())
		: nullptr;
	AFGCharacterPlayer* PlayerCharacter = PlayerController != nullptr
		? Cast<AFGCharacterPlayer>(PlayerController->GetPawn())
		: nullptr;
	APathFinderControlTool* ControlTool = PlayerCharacter != nullptr
		? Cast<APathFinderControlTool>(PlayerCharacter->GetEquipmentInSlot(EEquipmentSlot::ES_ARMS))
		: nullptr;
	if (ControlTool == nullptr)
	{
		WritePathFinderConsoleLine(&Output, TEXT("Cannot trigger Route Dial secondary action: the Route Dial is not equipped."));
		return;
	}

	ControlTool->TriggerDefaultEquipmentActionEvent(
		EDefaultEquipmentAction::SecondaryFire,
		EDefaultEquipmentActionEvent::Pressed);
	ControlTool->TriggerDefaultEquipmentActionEvent(
		EDefaultEquipmentAction::SecondaryFire,
		EDefaultEquipmentActionEvent::Released);
	WritePathFinderConsoleLine(&Output, TEXT("Triggered Route Dial SecondaryFire through the equipment action API."));
}

void FPathFinderConsoleCommands::ShowVehicleContext() const
{
	const FPathFinderVehicleContext Context = FPathFinderVehicleContextResolver::Resolve(ResolveWorld());
	UE_LOG(LogPathFinder, Log, TEXT("Vehicle context: %s"), *Context.ToDebugString());
}

void FPathFinderConsoleCommands::ShowRoute() const
{
	const FPathFinderVehicleContext Context = FPathFinderVehicleContextResolver::Resolve(ResolveWorld());
	if (!Context.IsValid())
	{
		UE_LOG(LogPathFinder, Warning, TEXT("Cannot show route: %s"), *Context.ToDebugString());
		return;
	}

	const TArray<FGuid>& RouteNodeGuids = Context.VehicleIdentifier->GetVehicleRoute();
	const TArray<FPathFinderRouteLeg> Legs = FPathFinderRouteBuilder::BuildLoopLegs(RouteNodeGuids);
	AFGVehicleSubsystem* VehicleSubsystem = AFGVehicleSubsystem::Get(Context.World);
	const FVector VehicleLocation = Context.WheeledVehicle->GetVehicleLocation();
	const bool bHasPlayerLocation = Context.Pawn != nullptr;
	const FVector PlayerLocation = bHasPlayerLocation ? Context.Pawn->GetActorLocation() : FVector::ZeroVector;

	UE_LOG(LogPathFinder, Log, TEXT("Vehicle route has %d endpoints and %d directed loop legs."), RouteNodeGuids.Num(), Legs.Num());
	LogPathFinderReferenceLocation(TEXT("Vehicle"), VehicleLocation);
	if (bHasPlayerLocation)
	{
		LogPathFinderReferenceLocation(TEXT("Player/pawn"), PlayerLocation);
	}

	UE_LOG(LogPathFinder, Log, TEXT("Vehicle route endpoints:"));
	for (int32 RouteIndex = 0; RouteIndex < RouteNodeGuids.Num(); ++RouteIndex)
	{
		LogPathFinderEndpoint(VehicleSubsystem, RouteNodeGuids[RouteIndex], RouteIndex);
		LogPathFinderBearingToNode(VehicleSubsystem, VehicleLocation, TEXT("vehicle"), FString::Printf(TEXT("route[%d]"), RouteIndex), RouteNodeGuids[RouteIndex]);
		if (bHasPlayerLocation)
		{
			LogPathFinderBearingToNode(VehicleSubsystem, PlayerLocation, TEXT("player/pawn"), FString::Printf(TEXT("route[%d]"), RouteIndex), RouteNodeGuids[RouteIndex]);
		}
	}

	LogPathFinderCurrentRouteState(VehicleSubsystem, Context, RouteNodeGuids);
	LogPathFinderNearestRouteEndpoint(VehicleSubsystem, RouteNodeGuids, VehicleLocation, TEXT("vehicle"));
	if (bHasPlayerLocation)
	{
		LogPathFinderNearestRouteEndpoint(VehicleSubsystem, RouteNodeGuids, PlayerLocation, TEXT("player/pawn"));
	}

	UFGVehiclePathNetwork* ReferenceNetwork = VehicleSubsystem != nullptr && RouteNodeGuids.Num() > 0 ? VehicleSubsystem->FindNetworkByPathNodeGuid(RouteNodeGuids[0]) : nullptr;
	if (ReferenceNetwork != nullptr)
	{
		LogPathFinderNearestNetworkNode(ReferenceNetwork, VehicleLocation, TEXT("vehicle"));
		if (bHasPlayerLocation)
		{
			LogPathFinderNearestNetworkNode(ReferenceNetwork, PlayerLocation, TEXT("player/pawn"));
		}
	}

	if (RouteNodeGuids.Num() < 2)
	{
		UE_LOG(LogPathFinder, Warning, TEXT("Vehicle route has fewer than 2 endpoints."));
		return;
	}

	for (const FPathFinderRouteLeg& Leg : Legs)
	{
		UE_LOG(LogPathFinder, Log, TEXT("  %s"), *Leg.ToDebugString());
	}
}

void FPathFinderConsoleCommands::ScanRoute() const
{
	const FPathFinderVehicleContext Context = FPathFinderVehicleContextResolver::Resolve(ResolveWorld());
	if (!Context.IsValid())
	{
		UE_LOG(LogPathFinder, Warning, TEXT("Cannot scan route: %s"), *Context.ToDebugString());
		return;
	}

	AFGVehicleSubsystem* VehicleSubsystem = AFGVehicleSubsystem::Get(Context.World);
	const TArray<FGuid>& RouteNodeGuids = Context.VehicleIdentifier->GetVehicleRoute();
	const FVector VehicleLocation = Context.WheeledVehicle->GetVehicleLocation();
	const bool bHasPlayerLocation = Context.Pawn != nullptr;
	const FVector PlayerLocation = bHasPlayerLocation ? Context.Pawn->GetActorLocation() : FVector::ZeroVector;
	UE_LOG(LogPathFinder, Log, TEXT("Vehicle state: name=\"%s\" autopilot=%s autopilotError=%s currentlyDocking=%s currentTargetWaypointIndex=%d routeChangelist=%d currentSegment=%s -> %s"),
		*Context.VehicleIdentifier->GetVehicleName().ToString(),
		*FormatPathFinderBool(Context.VehicleIdentifier->IsAutopilotEnabled()),
		*FormatPathFinderAutopilotErrorStatus(Context.VehicleIdentifier->GetAutopilotErrorStatus()),
		*FormatPathFinderBool(Context.VehicleIdentifier->IsCurrentlyDocking()),
		Context.VehicleIdentifier->GetCurrentTargetWaypointIndex(),
		Context.VehicleIdentifier->GetVehicleRouteChangelist(),
		*Context.VehicleIdentifier->GetCurrentFromPathNodeGUID().ToString(),
		*Context.VehicleIdentifier->GetCurrentToPathNodeGUID().ToString());
	LogPathFinderReferenceLocation(TEXT("Vehicle"), VehicleLocation);
	if (bHasPlayerLocation)
	{
		LogPathFinderReferenceLocation(TEXT("Player/pawn"), PlayerLocation);
	}

	UE_LOG(LogPathFinder, Log, TEXT("Vehicle route endpoints before scan:"));
	for (int32 RouteIndex = 0; RouteIndex < RouteNodeGuids.Num(); ++RouteIndex)
	{
		LogPathFinderEndpoint(VehicleSubsystem, RouteNodeGuids[RouteIndex], RouteIndex);
		LogPathFinderBearingToNode(VehicleSubsystem, VehicleLocation, TEXT("vehicle"), FString::Printf(TEXT("route[%d]"), RouteIndex), RouteNodeGuids[RouteIndex]);
		if (bHasPlayerLocation)
		{
			LogPathFinderBearingToNode(VehicleSubsystem, PlayerLocation, TEXT("player/pawn"), FString::Printf(TEXT("route[%d]"), RouteIndex), RouteNodeGuids[RouteIndex]);
		}
	}

	LogPathFinderCurrentRouteState(VehicleSubsystem, Context, RouteNodeGuids);
	LogPathFinderNearestRouteEndpoint(VehicleSubsystem, RouteNodeGuids, VehicleLocation, TEXT("vehicle"));
	if (bHasPlayerLocation)
	{
		LogPathFinderNearestRouteEndpoint(VehicleSubsystem, RouteNodeGuids, PlayerLocation, TEXT("player/pawn"));
	}

	UFGVehiclePathNetwork* ReferenceNetwork = VehicleSubsystem != nullptr && RouteNodeGuids.Num() > 0 ? VehicleSubsystem->FindNetworkByPathNodeGuid(RouteNodeGuids[0]) : nullptr;
	if (ReferenceNetwork != nullptr)
	{
		LogPathFinderNearestNetworkNode(ReferenceNetwork, VehicleLocation, TEXT("vehicle"));
		if (bHasPlayerLocation)
		{
			LogPathFinderNearestNetworkNode(ReferenceNetwork, PlayerLocation, TEXT("player/pawn"));
		}
	}

	const FPathFinderRouteScanResult ScanResult = FPathFinderTraceService::ScanRoute(Context);
	UE_LOG(LogPathFinder, Log, TEXT("Route scan: legs=%d, detail=%s"), ScanResult.LegResults.Num(), *ScanResult.Detail);

	TSet<int32> LoggedNetworkIds;
	for (const FPathFinderLegResult& Result : ScanResult.LegResults)
	{
		UFGVehiclePathNetwork* PathNetwork = VehicleSubsystem != nullptr ? VehicleSubsystem->FindNetworkByPathNodeGuid(Result.Leg.FromNodeGuid) : nullptr;
		if (PathNetwork != nullptr && !LoggedNetworkIds.Contains(PathNetwork->GetNetworkID()))
		{
			LoggedNetworkIds.Add(PathNetwork->GetNetworkID());
			LogPathFinderNetworkStations(PathNetwork);
		}

		UE_LOG(LogPathFinder, Log, TEXT("  %s status=%s, pathNodes=%d, paintSamples=%d, detail=%s"),
			*Result.Leg.ToDebugString(),
			*FPathFinderRouteBuilder::LegStatusToString(Result.Status),
			Result.PathNodeGuids.Num(),
			Result.PaintSamples.Num(),
			*Result.Detail);
		UE_LOG(LogPathFinder, Log, TEXT("    network=%d nodes=%d segments=%d traversableSegments=%d fromIndex=%d toIndex=%d"),
			Result.NetworkId,
			Result.NetworkNodeCount,
			Result.NetworkSegmentCount,
			Result.TraversableSegmentCount,
			Result.FromNodeIndex,
			Result.ToNodeIndex);
		UE_LOG(LogPathFinder, Log, TEXT("    endpointDegrees from: outgoing=%d incoming=%d; to: outgoing=%d incoming=%d"),
			Result.FromOutgoingSegmentCount,
			Result.FromIncomingSegmentCount,
			Result.ToOutgoingSegmentCount,
			Result.ToIncomingSegmentCount);
		UE_LOG(LogPathFinder, Log, TEXT("    fromLocationKnown=%s fromCm=(%s) fromMapMeters=(%s) toLocationKnown=%s toCm=(%s) toMapMeters=(%s)"),
			*FormatPathFinderBool(Result.bHasFromNodeLocation),
			*FormatPathFinderVector(Result.FromNodeLocation),
			*FormatPathFinderMapMeters(Result.FromNodeLocation),
			*FormatPathFinderBool(Result.bHasToNodeLocation),
			*FormatPathFinderVector(Result.ToNodeLocation),
			*FormatPathFinderMapMeters(Result.ToNodeLocation));
		if (Result.bHasFromNodeLocation)
		{
			UE_LOG(LogPathFinder, Log, TEXT("    fromEndpointFromVehicle=%s"), *FormatPathFinderBearingFromTo(VehicleLocation, Result.FromNodeLocation));
			if (bHasPlayerLocation)
			{
				UE_LOG(LogPathFinder, Log, TEXT("    fromEndpointFromPlayer=%s"), *FormatPathFinderBearingFromTo(PlayerLocation, Result.FromNodeLocation));
			}
		}
		if (Result.bHasToNodeLocation)
		{
			UE_LOG(LogPathFinder, Log, TEXT("    toEndpointFromVehicle=%s"), *FormatPathFinderBearingFromTo(VehicleLocation, Result.ToNodeLocation));
			if (bHasPlayerLocation)
			{
				UE_LOG(LogPathFinder, Log, TEXT("    toEndpointFromPlayer=%s"), *FormatPathFinderBearingFromTo(PlayerLocation, Result.ToNodeLocation));
			}
		}
		UE_LOG(LogPathFinder, Log, TEXT("    independentSearch found=%s visitedNodes=%d relaxedSegments=%d travelDistance=%.1f independentPathNodes=%d"),
			*FormatPathFinderBool(Result.bIndependentSearchFoundPath),
			Result.SearchVisitedNodeCount,
			Result.SearchRelaxedSegmentCount,
			Result.SearchTravelDistance,
			Result.IndependentPathNodeGuids.Num());

		if (Result.bHasClosestNodeLocation)
		{
			UE_LOG(LogPathFinder, Log, TEXT("    closestReachedNode guid=%s locationCm=(%s) mapMeters=(%s) distanceToTarget=%.1f travelDistance=%.1f fromVehicle=%s"),
				*Result.ClosestNodeGuid.ToString(),
				*FormatPathFinderVector(Result.ClosestNodeLocation),
				*FormatPathFinderMapMeters(Result.ClosestNodeLocation),
				Result.ClosestNodeDistanceToTarget,
				Result.ClosestNodeTravelDistance,
				*FormatPathFinderBearingFromTo(VehicleLocation, Result.ClosestNodeLocation));
			if (bHasPlayerLocation)
			{
				UE_LOG(LogPathFinder, Log, TEXT("    closestReachedNodeFromPlayer=%s"), *FormatPathFinderBearingFromTo(PlayerLocation, Result.ClosestNodeLocation));
			}
		}

		if (Result.Status != EPathFinderLegStatus::Reachable || !Result.bIndependentSearchFoundPath)
		{
			UE_LOG(LogPathFinder, Log, TEXT("    suspectNeighborhoods: logging from/to/closest nodes because status=%s independentFound=%s"),
				*FPathFinderRouteBuilder::LegStatusToString(Result.Status),
				*FormatPathFinderBool(Result.bIndependentSearchFoundPath));
			LogPathFinderNodeNeighborhood(PathNetwork, Context.VehiclePathPreset, Result.FromNodeIndex, TEXT("fromNode"), VehicleLocation, PlayerLocation, bHasPlayerLocation, 12);
			LogPathFinderNodeNeighborhood(PathNetwork, Context.VehiclePathPreset, Result.ToNodeIndex, TEXT("toNode"), VehicleLocation, PlayerLocation, bHasPlayerLocation, 12);
			if (Result.bHasClosestNodeLocation && PathNetwork != nullptr)
			{
				LogPathFinderNodeNeighborhood(PathNetwork, Context.VehiclePathPreset, PathNetwork->FindPathNodeIndexByGuid(Result.ClosestNodeGuid), TEXT("closestReachedNode"), VehicleLocation, PlayerLocation, bHasPlayerLocation, 12);
			}
		}

		LogPathFinderGuidPath(PathNetwork, TEXT("engine"), Result.PathNodeGuids);
		LogPathFinderGuidPath(PathNetwork, TEXT("independent"), Result.IndependentPathNodeGuids);
		LogPathFinderSampleDetails(Result, TNumericLimits<int32>::Max());
	}

}

void FPathFinderConsoleCommands::FindVehiclesForStation(const TArray<FString>& Args) const
{
	FindVehiclesForStationInternal(Args, nullptr);
}

void FPathFinderConsoleCommands::FindVehiclesForStationWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const
{
	FindVehiclesForStationInternal(Args, &Output);
}

void FPathFinderConsoleCommands::FindVehiclesForStationInternal(const TArray<FString>& Args, FOutputDevice* Output) const
{
	const FString Query = FString::Join(Args, TEXT(" ")).TrimStartAndEnd();
	if (Query.IsEmpty())
	{
		UE_LOG(LogPathFinder, Warning, TEXT("Usage: PathFinder.FindVehiclesForStation <station name|guid>"));
		WritePathFinderConsoleLine(Output, TEXT("Usage: PathFinder.FindVehiclesForStation <station name|guid>"));
		return;
	}

	UWorld* World = ResolveWorld();
	AFGVehicleSubsystem* VehicleSubsystem = AFGVehicleSubsystem::Get(World);
	if (VehicleSubsystem == nullptr)
	{
		UE_LOG(LogPathFinder, Warning, TEXT("Cannot find vehicles for station: vehicle subsystem unavailable."));
		WritePathFinderConsoleLine(Output, TEXT("Cannot find vehicles for station: vehicle subsystem unavailable."));
		return;
	}

	FGuid QueryGuid;
	const bool bQueryIsGuid = FGuid::Parse(Query, QueryGuid);
	TMap<FGuid, AFGDockingStationIdentifier*> MatchingStationsByGuid;

	const TArray<AFGDockingStationIdentifier*>& DockingStations = VehicleSubsystem->GetDockingStations();
	for (AFGDockingStationIdentifier* StationIdentifier : DockingStations)
	{
		if (!DoesPathFinderStationMatchQuery(StationIdentifier, Query, bQueryIsGuid, QueryGuid))
		{
			continue;
		}

		MatchingStationsByGuid.Add(StationIdentifier->GetPathNodeGUID(), StationIdentifier);
	}

	const TArray<AFGWheeledVehicleIdentifier*>& VehicleIdentifiers = VehicleSubsystem->GetAllVehicles();
	FVector ViewerLocation = FVector::ZeroVector;
	const bool bHasViewerLocation = TryResolvePathFinderViewerLocation(World, ViewerLocation);
	UE_LOG(LogPathFinder, Log, TEXT("FindVehiclesForStation query=\"%s\" queryIsGuid=%s stationMatches=%d vehiclesScanned=%d"),
		*Query,
		*FormatPathFinderBool(bQueryIsGuid),
		MatchingStationsByGuid.Num(),
		VehicleIdentifiers.Num());
	WritePathFinderConsoleLine(Output, FString::Printf(TEXT("FindVehiclesForStation query=\"%s\" queryIsGuid=%s stationMatches=%d vehiclesScanned=%d"),
		*Query,
		*FormatPathFinderBool(bQueryIsGuid),
		MatchingStationsByGuid.Num(),
		VehicleIdentifiers.Num()));
	if (bHasViewerLocation)
	{
		WritePathFinderConsoleLine(Output, FString::Printf(TEXT("  fromYouReference mapMeters=(%s)"), *FormatPathFinderMapMeters(ViewerLocation)));
	}

	for (const TPair<FGuid, AFGDockingStationIdentifier*>& StationMatch : MatchingStationsByGuid)
	{
		AFGDockingStationIdentifier* StationIdentifier = StationMatch.Value;
		UFGVehiclePathNetwork* PathNetwork = VehicleSubsystem->FindNetworkByPathNodeGuid(StationMatch.Key);
		const int32 NodeIndex = PathNetwork != nullptr ? PathNetwork->FindPathNodeIndexByGuid(StationMatch.Key) : INDEX_NONE;
		FVector StationNodeLocation = FVector::ZeroVector;
		const bool bHasStationNodeLocation = TryResolvePathFinderNodeLocation(VehicleSubsystem, StationMatch.Key, StationNodeLocation);
		const FString StationNodeLocationText = bHasStationNodeLocation ? FormatPathFinderMapMeters(StationNodeLocation) : TEXT("unknown");
		const FString StationActorLocationText = StationIdentifier != nullptr ? FormatPathFinderMapMeters(StationIdentifier->GetRealActorLocation()) : TEXT("unknown");

		UE_LOG(LogPathFinder, Log, TEXT("  matchedStation name=\"%s\" guid=%s status=%s network=%d nodeIndex=%d nodeMapMeters=(%s) actorMapMeters=(%s)"),
			StationIdentifier != nullptr ? *StationIdentifier->GetStationName().ToString() : TEXT("<missing>"),
			*StationMatch.Key.ToString(),
			StationIdentifier != nullptr ? *FormatPathFinderDockingStationStatus(StationIdentifier->GetStationStatus()) : TEXT("n/a"),
			PathNetwork != nullptr ? PathNetwork->GetNetworkID() : INDEX_NONE,
			NodeIndex,
			*StationNodeLocationText,
			*StationActorLocationText);
		WritePathFinderConsoleLine(Output, FString::Printf(TEXT("  matchedStation name=\"%s\" guid=%s network=%d nodeIndex=%d nodeMapMeters=(%s)"),
			StationIdentifier != nullptr ? *StationIdentifier->GetStationName().ToString() : TEXT("<missing>"),
			*StationMatch.Key.ToString(),
			PathNetwork != nullptr ? PathNetwork->GetNetworkID() : INDEX_NONE,
			NodeIndex,
			*StationNodeLocationText));
	}

	if (MatchingStationsByGuid.Num() == 0 && !bQueryIsGuid)
	{
		UE_LOG(LogPathFinder, Warning, TEXT("No docking stations matched query=\"%s\". Try a fuller station name or a route endpoint GUID from PathFinder.ShowRoute."), *Query);
		WritePathFinderConsoleLine(Output, FString::Printf(TEXT("No docking stations matched query=\"%s\". Try a fuller station name or a route endpoint GUID from PathFinder.ShowRoute."), *Query));
		return;
	}

	int32 MatchingVehicleCount = 0;
	int32 MatchingRouteEndpointCount = 0;
	for (AFGWheeledVehicleIdentifier* VehicleIdentifier : VehicleIdentifiers)
	{
		if (VehicleIdentifier == nullptr)
		{
			continue;
		}

		const TArray<FGuid>& VehicleRoute = VehicleIdentifier->GetVehicleRoute();
		TMap<FGuid, TArray<int32>> RouteIndicesByMatchedStationGuid;
		TMap<FGuid, AFGDockingStationIdentifier*> RouteStationByGuid;

		for (int32 RouteIndex = 0; RouteIndex < VehicleRoute.Num(); ++RouteIndex)
		{
			const FGuid& RoutePathNodeGuid = VehicleRoute[RouteIndex];
			AFGDockingStationIdentifier* StationIdentifier = VehicleSubsystem->FindDockingStationIdentifierForPathNodeGuid(RoutePathNodeGuid);
			const bool bMatchesKnownStation = StationIdentifier != nullptr && MatchingStationsByGuid.Contains(StationIdentifier->GetPathNodeGUID());
			const bool bMatchesRawGuid = bQueryIsGuid && RoutePathNodeGuid == QueryGuid;
			if (!bMatchesKnownStation && !bMatchesRawGuid)
			{
				continue;
			}

			const FGuid MatchedStationGuid = StationIdentifier != nullptr ? StationIdentifier->GetPathNodeGUID() : RoutePathNodeGuid;
			RouteIndicesByMatchedStationGuid.FindOrAdd(MatchedStationGuid).Add(RouteIndex);
			RouteStationByGuid.Add(MatchedStationGuid, StationIdentifier);
			++MatchingRouteEndpointCount;
		}

		if (RouteIndicesByMatchedStationGuid.Num() == 0)
		{
			continue;
		}

		++MatchingVehicleCount;
		for (const TPair<FGuid, TArray<int32>>& RouteMatch : RouteIndicesByMatchedStationGuid)
		{
			AFGDockingStationIdentifier* StationIdentifier = nullptr;
			if (AFGDockingStationIdentifier** StationIdentifierPtr = RouteStationByGuid.Find(RouteMatch.Key))
			{
				StationIdentifier = *StationIdentifierPtr;
			}

			FVector StationLocation = FVector::ZeroVector;
			const bool bHasStationLocation = TryResolvePathFinderNodeLocation(VehicleSubsystem, RouteMatch.Key, StationLocation);
			AFGWheeledVehicle* OwnerVehicle = VehicleIdentifier->GetOwnerVehicle();
			const bool bHasOwnerVehicle = OwnerVehicle != nullptr;
			const FVector VehicleLocation = bHasOwnerVehicle ? OwnerVehicle->GetActorLocation() : VehicleIdentifier->GetRealActorLocation();
			const FString BearingText = bHasStationLocation ? FormatPathFinderBearingFromTo(StationLocation, VehicleLocation) : TEXT("unavailable");
			const FString PlayerBearingText = bHasViewerLocation ? FormatPathFinderBearingFromTo(ViewerLocation, VehicleLocation) : TEXT("unavailable");
			const FString DeltaText = bHasStationLocation ? FormatPathFinderWorldDeltaMeters(StationLocation, VehicleLocation) : TEXT("unavailable");
			UFGVehiclePathNetwork* PathNetwork = VehicleSubsystem->FindNetworkByPathNodeGuid(RouteMatch.Key);
			const int32 NodeIndex = PathNetwork != nullptr ? PathNetwork->FindPathNodeIndexByGuid(RouteMatch.Key) : INDEX_NONE;

			UE_LOG(LogPathFinder, Log, TEXT("  vehicle=\"%s\" class=%s station=\"%s\" stationGuid=%s routeIndices=%s routeEndpoints=%d autopilot=%s autopilotError=%s currentlyDocking=%s currentTargetWaypointIndex=%d currentSegment=%s -> %s ownerReplicated=%s vehicleMapMeters=(%s) stationMapMeters=(%s) stationNetwork=%d stationNodeIndex=%d fromYou=%s fromStation=%s worldDelta=(%s)"),
				*FormatPathFinderDisplayName(VehicleIdentifier->GetVehicleName(), VehicleIdentifier),
				*GetNameSafe(VehicleIdentifier->GetVehicleClass()),
				StationIdentifier != nullptr ? *StationIdentifier->GetStationName().ToString() : TEXT("<missing station>"),
				*RouteMatch.Key.ToString(),
				*FormatPathFinderIndexList(RouteMatch.Value),
				VehicleRoute.Num(),
				*FormatPathFinderBool(VehicleIdentifier->IsAutopilotEnabled()),
				*FormatPathFinderAutopilotErrorStatus(VehicleIdentifier->GetAutopilotErrorStatus()),
				*FormatPathFinderBool(VehicleIdentifier->IsCurrentlyDocking()),
				VehicleIdentifier->GetCurrentTargetWaypointIndex(),
				*VehicleIdentifier->GetCurrentFromPathNodeGUID().ToString(),
				*VehicleIdentifier->GetCurrentToPathNodeGUID().ToString(),
				*FormatPathFinderBool(bHasOwnerVehicle),
				*FormatPathFinderMapMeters(VehicleLocation),
				bHasStationLocation ? *FormatPathFinderMapMeters(StationLocation) : TEXT("unknown"),
				PathNetwork != nullptr ? PathNetwork->GetNetworkID() : INDEX_NONE,
				NodeIndex,
				*PlayerBearingText,
				*BearingText,
				*DeltaText);
			WritePathFinderConsoleLine(Output, FString::Printf(TEXT("  vehicle=\"%s\" station=\"%s\" routeIndices=%s vehicleMapMeters=(%s) fromYou=%s fromStation=%s"),
				*FormatPathFinderDisplayName(VehicleIdentifier->GetVehicleName(), VehicleIdentifier),
				StationIdentifier != nullptr ? *StationIdentifier->GetStationName().ToString() : TEXT("<missing station>"),
				*FormatPathFinderIndexList(RouteMatch.Value),
				*FormatPathFinderMapMeters(VehicleLocation),
				*PlayerBearingText,
				*BearingText));
		}
	}

	UE_LOG(LogPathFinder, Log, TEXT("FindVehiclesForStation summary: query=\"%s\" matchingVehicles=%d matchingRouteEndpoints=%d"),
		*Query,
		MatchingVehicleCount,
		MatchingRouteEndpointCount);
	WritePathFinderConsoleLine(Output, FString::Printf(TEXT("FindVehiclesForStation summary: query=\"%s\" matchingVehicles=%d matchingRouteEndpoints=%d"),
		*Query,
		MatchingVehicleCount,
		MatchingRouteEndpointCount));

	if (MatchingVehicleCount == 0)
	{
		UE_LOG(LogPathFinder, Warning, TEXT("No vehicles have a route endpoint matching query=\"%s\"."), *Query);
		WritePathFinderConsoleLine(Output, FString::Printf(TEXT("No vehicles have a route endpoint matching query=\"%s\"."), *Query));
	}
}

void FPathFinderConsoleCommands::TrackStationVehicles(const TArray<FString>& Args)
{
	TrackStationVehiclesInternal(Args, nullptr);
}

void FPathFinderConsoleCommands::TrackStationVehiclesWithOutput(const TArray<FString>& Args, FOutputDevice& Output)
{
	TrackStationVehiclesInternal(Args, &Output);
}

void FPathFinderConsoleCommands::TrackStationVehiclesInternal(const TArray<FString>& Args, FOutputDevice* Output)
{
	const FString Query = FString::Join(Args, TEXT(" ")).TrimStartAndEnd();
	if (Query.IsEmpty())
	{
		if (bStationVehicleTrackerEnabled)
		{
			UE_LOG(LogPathFinder, Log, TEXT("PathFinder station vehicle tracker is active: query=\"%s\""), *StationVehicleTrackerQuery);
			WritePathFinderConsoleLine(Output, FString::Printf(TEXT("PathFinder station vehicle tracker is active: query=\"%s\""), *StationVehicleTrackerQuery));
			return;
		}

		UE_LOG(LogPathFinder, Warning, TEXT("Usage: PathFinder.TrackStationVehicles <station name|guid|off>"));
		WritePathFinderConsoleLine(Output, TEXT("Usage: PathFinder.TrackStationVehicles <station name|guid|off>"));
		return;
	}

	if (Query.Equals(TEXT("off"), ESearchCase::IgnoreCase) ||
		Query.Equals(TEXT("stop"), ESearchCase::IgnoreCase) ||
		Query.Equals(TEXT("0"), ESearchCase::IgnoreCase) ||
		Query.Equals(TEXT("false"), ESearchCase::IgnoreCase))
	{
		StopStationVehicleTracker();
		UE_LOG(LogPathFinder, Log, TEXT("PathFinder station vehicle tracker stopped."));
		UE_LOG(LogPathFinder, Log, TEXT("ok"));
		WritePathFinderConsoleLine(Output, TEXT("PathFinder station vehicle tracker stopped."));
		WritePathFinderConsoleLine(Output, TEXT("ok"));
		return;
	}

	StationVehicleTrackerQuery = Query;
	StationVehicleTrackerLastMatchCount = INDEX_NONE;
	bStationVehicleTrackerEnabled = true;

	if (!StationVehicleTrackerTickerHandle.IsValid())
	{
		StationVehicleTrackerTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FPathFinderConsoleCommands::TickStationVehicleTracker),
			0.25f);
	}

	UE_LOG(LogPathFinder, Log, TEXT("PathFinder station vehicle tracker started: query=\"%s\""), *StationVehicleTrackerQuery);
	UE_LOG(LogPathFinder, Log, TEXT("ok"));
	WritePathFinderConsoleLine(Output, FString::Printf(TEXT("PathFinder station vehicle tracker started: query=\"%s\""), *StationVehicleTrackerQuery));
	WritePathFinderConsoleLine(Output, TEXT("Run PathFinder.FindVehiclesForStation with the same query for an immediate console snapshot."));
	WritePathFinderConsoleLine(Output, TEXT("ok"));
	TickStationVehicleTracker(0.0f);
}

bool FPathFinderConsoleCommands::TickStationVehicleTracker(float DeltaSeconds)
{
	if (!bStationVehicleTrackerEnabled)
	{
		return false;
	}

	UWorld* World = ResolveWorld();
	AFGVehicleSubsystem* VehicleSubsystem = AFGVehicleSubsystem::Get(World);
	if (World == nullptr || VehicleSubsystem == nullptr)
	{
		return true;
	}

	FGuid QueryGuid;
	const bool bQueryIsGuid = FGuid::Parse(StationVehicleTrackerQuery, QueryGuid);
	TMap<FGuid, AFGDockingStationIdentifier*> MatchingStationsByGuid;

	const TArray<AFGDockingStationIdentifier*>& DockingStations = VehicleSubsystem->GetDockingStations();
	for (AFGDockingStationIdentifier* StationIdentifier : DockingStations)
	{
		if (!DoesPathFinderStationMatchQuery(StationIdentifier, StationVehicleTrackerQuery, bQueryIsGuid, QueryGuid))
		{
			continue;
		}

		MatchingStationsByGuid.Add(StationIdentifier->GetPathNodeGUID(), StationIdentifier);
	}

	int32 MatchingVehicleCount = 0;
	int32 MatchingRouteEndpointCount = 0;
	FVector ViewerLocation = FVector::ZeroVector;
	const bool bHasViewerLocation = TryResolvePathFinderViewerLocation(World, ViewerLocation);
	if (MatchingStationsByGuid.Num() == 0 && !bQueryIsGuid)
	{
		return true;
	}

	const TArray<AFGWheeledVehicleIdentifier*>& VehicleIdentifiers = VehicleSubsystem->GetAllVehicles();
	for (AFGWheeledVehicleIdentifier* VehicleIdentifier : VehicleIdentifiers)
	{
		if (VehicleIdentifier == nullptr)
		{
			continue;
		}

		const TArray<FGuid>& VehicleRoute = VehicleIdentifier->GetVehicleRoute();
		for (int32 RouteIndex = 0; RouteIndex < VehicleRoute.Num(); ++RouteIndex)
		{
			const FGuid& RoutePathNodeGuid = VehicleRoute[RouteIndex];
			AFGDockingStationIdentifier* StationIdentifier = VehicleSubsystem->FindDockingStationIdentifierForPathNodeGuid(RoutePathNodeGuid);
			const bool bMatchesKnownStation = StationIdentifier != nullptr && MatchingStationsByGuid.Contains(StationIdentifier->GetPathNodeGUID());
			const bool bMatchesQueryStation = StationIdentifier != nullptr && DoesPathFinderStationMatchQuery(StationIdentifier, StationVehicleTrackerQuery, bQueryIsGuid, QueryGuid);
			const bool bMatchesRawGuid = bQueryIsGuid && RoutePathNodeGuid == QueryGuid;
			if (!bMatchesKnownStation && !bMatchesQueryStation && !bMatchesRawGuid)
			{
				continue;
			}

			FVector StationLocation = FVector::ZeroVector;
			if (!TryResolvePathFinderNodeLocation(VehicleSubsystem, RoutePathNodeGuid, StationLocation))
			{
				continue;
			}

			AFGWheeledVehicle* OwnerVehicle = VehicleIdentifier->GetOwnerVehicle();
			const bool bHasOwnerVehicle = OwnerVehicle != nullptr;
			const FVector VehicleLocation = bHasOwnerVehicle ? OwnerVehicle->GetActorLocation() : VehicleIdentifier->GetRealActorLocation();

			if (bHasViewerLocation)
			{
				DrawPathFinderRuntimeLine(World, ViewerLocation + FVector(0.0, 0.0, 120.0), VehicleLocation + FVector(0.0, 0.0, 180.0), FLinearColor(0.0f, 1.0f, 1.0f, 1.0f), 14.0f, 0.45f);
			}
			DrawPathFinderRuntimeLine(World, StationLocation + FVector(0.0, 0.0, 180.0), VehicleLocation + FVector(0.0, 0.0, 160.0), FLinearColor(0.0f, 1.0f, 0.1f, 1.0f), 6.0f, 0.45f);

			++MatchingVehicleCount;
			++MatchingRouteEndpointCount;
			break;
		}
	}

	if (StationVehicleTrackerLastMatchCount != MatchingVehicleCount)
	{
		UE_LOG(LogPathFinder, Log, TEXT("PathFinder station vehicle tracker query=\"%s\" stationMatches=%d matchingVehicles=%d matchingRouteEndpoints=%d"),
			*StationVehicleTrackerQuery,
			MatchingStationsByGuid.Num(),
			MatchingVehicleCount,
			MatchingRouteEndpointCount);
		StationVehicleTrackerLastMatchCount = MatchingVehicleCount;
	}

	return true;
}

void FPathFinderConsoleCommands::StopStationVehicleTracker()
{
	bStationVehicleTrackerEnabled = false;
	StationVehicleTrackerQuery.Empty();
	StationVehicleTrackerLastMatchCount = INDEX_NONE;

	if (StationVehicleTrackerTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(StationVehicleTrackerTickerHandle);
		StationVehicleTrackerTickerHandle.Reset();
	}
}

void FPathFinderConsoleCommands::SetVehicleTracingWithOutput(const TArray<FString>& Args, FOutputDevice& Output)
{
	SetVehicleTracingInternal(Args, &Output);
}

void FPathFinderConsoleCommands::SetVehicleTracingMode(const EPathFinderVehicleTracingMode Mode, UWorld* World)
{
	ApplyVehicleTracingMode(Mode, nullptr, World);
}

bool FPathFinderConsoleCommands::SetNetworkTrafficUnlimitedRange(const bool bUnlimited, UWorld* World)
{
	APlayerController* Player = World != nullptr ? World->GetFirstPlayerController() : nullptr;
	if (!bNetworkTrafficTracingEnabled || World == nullptr || VehicleTracingBoundWorld.Get() != World
		|| Player == nullptr || Player->GetPawn() == nullptr || AFGVehicleSubsystem::Get(World) == nullptr) return false;
	if (bNetworkTrafficUnlimitedRange != bUnlimited)
	{
		bNetworkTrafficUnlimitedRange = bUnlimited;
		RouteOverlayRenderer.SetUnlimitedRange(bUnlimited);
		ResetVehicleTracingRenderWork();
		bVehicleTracingRenderSnapshotComplete = false;
		NextVehicleTracingRefreshSeconds = 0.0;
	}
	return true;
}

void FPathFinderConsoleCommands::NotifyVehicleRouteChanged(AFGWheeledVehicleIdentifier* VehicleIdentifier)
{
	if (!bVehicleTracingEnabled || VehicleIdentifier == nullptr)
	{
		return;
	}

	UWorld* World = VehicleIdentifier->GetWorld();
	if (World == nullptr || VehicleTracingBoundWorld.Get() != World || VehicleTracingWorld.Get() != World)
	{
		return;
	}

	VehicleTracingPendingVehicleRefreshes.Add(VehicleIdentifier);
	if (VehicleTracingActiveJob && VehicleTracingActiveJobKey.IsSet()
		&& VehicleTracingActiveJobKey.GetValue() == TObjectKey<AFGWheeledVehicleIdentifier>(VehicleIdentifier))
	{
		VehicleTracingActiveJob->Cancel();
	}
	bVehicleTracingRenderSnapshotComplete = false;
}

void FPathFinderConsoleCommands::NotifyVehicleRemoved(AFGWheeledVehicleIdentifier* VehicleIdentifier)
{
	if (!bVehicleTracingEnabled || VehicleIdentifier == nullptr || VehicleIdentifier->GetWorld() == nullptr
		|| VehicleIdentifier->GetWorld() != VehicleTracingBoundWorld.Get())
	{
		return;
	}
	const FString PreviousSegment = VehicleTracingSegmentOccupancy.GetVehicleSegment(VehicleIdentifier);
	VehicleTracingSegmentOccupancy.RemoveVehicle(VehicleIdentifier);
	VehicleTracingLoadHistory.SetSegmentCount(PreviousSegment, VehicleTracingSegmentOccupancy.GetVehicleCount(PreviousSegment));
	if (VehicleIdentifier != nullptr)
	{
		VehicleTracingPendingVehicleRefreshes.Remove(VehicleIdentifier);
		const TObjectKey<AFGWheeledVehicleIdentifier> Key(VehicleIdentifier);
		VehicleTracingPendingRemovals.Add(Key);
		VehicleTracingRemovedVehicleKeys.Add(Key);
		if (VehicleTracingActiveJob && VehicleTracingActiveJobKey.IsSet() && VehicleTracingActiveJobKey.GetValue() == Key)
		{
			VehicleTracingActiveJob->Cancel();
		}
		ScheduleVehicleTracingRouteRebuild();
	}
}

void FPathFinderConsoleCommands::NotifyVehiclePathSegmentChanged(AFGVehiclePathSegment* SegmentActor)
{
	if (!bVehicleTracingEnabled || SegmentActor == nullptr)
	{
		return;
	}

	UWorld* World = SegmentActor->GetWorld();
	if (World == nullptr || VehicleTracingBoundWorld.Get() != World || VehicleTracingWorld.Get() != World)
	{
		return;
	}

	RouteOverlayRenderer.InvalidateVehiclePathSegment(SegmentActor);
	ScheduleVehicleTracingRouteRebuild();
}

void FPathFinderConsoleCommands::NotifyVehiclePathSegmentRemoved(AFGVehiclePathSegment* SegmentActor)
{
	if (!bVehicleTracingEnabled || SegmentActor == nullptr)
	{
		return;
	}

	UWorld* World = SegmentActor->GetWorld();
	if (World == nullptr || VehicleTracingBoundWorld.Get() != World || VehicleTracingWorld.Get() != World)
	{
		return;
	}

	RouteOverlayRenderer.RemoveVehiclePathSegment(SegmentActor);
	ScheduleVehicleTracingRouteRebuild();
}

void FPathFinderConsoleCommands::NotifyVehicleSegmentChanged(
	AFGWheeledVehicleIdentifier* VehicleIdentifier,
	const FGuid& FromPathNodeGuid,
	const FGuid& ToPathNodeGuid)
{
	if (!bVehicleTracingEnabled || bNetworkUsageTracingEnabled)
	{
		return;
	}
	if (VehicleIdentifier == nullptr)
	{
		return;
	}

	UWorld* World = VehicleIdentifier->GetWorld();
	if (World == nullptr || VehicleTracingBoundWorld.Get() != World)
	{
		return;
	}
	if (VehicleTracingWorld.Get() != World)
	{
		VehicleTracingLoadHistory.Clear();
		ClearVehicleTracingMembership();
		VehicleTracingSegmentOccupancy.Clear();
		VehicleTracingWorld = World;
		bVehicleTracingRouteMembershipChanged = false;
		bVehicleTracingRouteCacheInitialized = false;
		bVehicleTracingRouteRebuildRequested = false;
		VehicleTracingWorkPhase = 0;
		VehicleTracingPendingVehicleRefreshes.Empty();
		VehicleTracingInitialRefreshVehicles.Empty();
		VehicleTracingInitialRefreshCursor = 0;
		ResetVehicleTracingRenderWork();
		RouteOverlayRenderer.Clear();
	}
	const FString SegmentKey = FromPathNodeGuid.IsValid() && ToPathNodeGuid.IsValid()
		? FPathFinderVehicleRouteCache::MakeSegmentKey(FromPathNodeGuid, ToPathNodeGuid)
		: FString();
	const FString PreviousSegment = VehicleTracingSegmentOccupancy.GetVehicleSegment(VehicleIdentifier);
	if (VehicleTracingSegmentOccupancy.UpdateVehicle(VehicleIdentifier, SegmentKey))
	{
		VehicleTracingLoadHistory.SetSegmentCount(PreviousSegment, VehicleTracingSegmentOccupancy.GetVehicleCount(PreviousSegment));
		VehicleTracingLoadHistory.SetSegmentCount(SegmentKey, VehicleTracingSegmentOccupancy.GetVehicleCount(SegmentKey));
	}
}

void FPathFinderConsoleCommands::SetVehicleTracingInternal(const TArray<FString>& Args, FOutputDevice* Output)
{
	if (Args.Num() < 1)
	{
		UE_LOG(LogPathFinder, Log, TEXT("Vehicle tracing overlay is %s."), bVehicleTracingEnabled ? TEXT("enabled") : TEXT("disabled"));
		WritePathFinderConsoleLine(Output, FString::Printf(TEXT("Vehicle tracing overlay is %s."), bVehicleTracingEnabled ? TEXT("enabled") : TEXT("disabled")));
		WriteVehicleTracingStatus(Output);
		return;
	}

	const bool bNetworkUsageRequested = Args[0].Equals(TEXT("network"), ESearchCase::IgnoreCase);
	bool bEnabled = bNetworkUsageRequested;
	if (!bNetworkUsageRequested && !TryParsePathFinderToggle(Args[0], bEnabled))
	{
		UE_LOG(LogPathFinder, Warning, TEXT("Usage: PathFinder.VehicleTracing <on|off|network>"));
		WritePathFinderConsoleLine(Output, TEXT("Usage: PathFinder.VehicleTracing <on|off|network>"));
		return;
	}

	const EPathFinderVehicleTracingMode Mode = !bEnabled
		? EPathFinderVehicleTracingMode::Off
		: bNetworkUsageRequested
			? EPathFinderVehicleTracingMode::NetworkUsage
			: EPathFinderVehicleTracingMode::TrafficLoad;
	ApplyVehicleTracingMode(Mode, Output, ResolveWorld());
}

void FPathFinderConsoleCommands::ApplyVehicleTracingMode(const EPathFinderVehicleTracingMode Mode, FOutputDevice* Output, UWorld* World)
{
	if (Mode == EPathFinderVehicleTracingMode::Off)
	{
		StopVehicleTracing();
		UE_LOG(LogPathFinder, Log, TEXT("PathFinder vehicle tracing overlay disabled."));
		UE_LOG(LogPathFinder, Log, TEXT("ok"));
		WritePathFinderConsoleLine(Output, TEXT("PathFinder vehicle tracing overlay disabled."));
		WritePathFinderConsoleLine(Output, TEXT("ok"));
		return;
	}

	const bool bNetworkUsageRequested = Mode == EPathFinderVehicleTracingMode::NetworkUsage;
	const bool bNetworkTrafficRequested = Mode == EPathFinderVehicleTracingMode::NetworkTraffic;
	RouteOverlayRenderer.SetUnlimitedRange(bNetworkTrafficRequested && bNetworkTrafficUnlimitedRange);
	if (bVehicleTracingEnabled && (bNetworkUsageTracingEnabled != bNetworkUsageRequested || bNetworkTrafficTracingEnabled != bNetworkTrafficRequested || VehicleTracingBoundWorld.Get() != World))
	{
		VehicleTracingLoadHistory.Clear();
		ClearVehicleTracingMembership();
		VehicleTracingSegmentOccupancy.Clear();
		VehicleTracingWorld.Reset();
		bVehicleTracingRouteMembershipChanged = false;
		bVehicleTracingRouteCacheInitialized = false;
		bVehicleTracingRouteRebuildRequested = false;
		VehicleTracingPendingVehicleRefreshes.Empty();
		VehicleTracingWorkPhase = 0;
		VehicleTracingInitialRefreshVehicles.Empty();
		VehicleTracingInitialRefreshCursor = 0;
		ResetVehicleTracingRenderWork();
		RouteOverlayRenderer.Clear();
	}
	VehicleTracingBoundWorld = World;
	if (bNetworkTrafficRequested)
	{
		LastNetworkTrafficDiagnosticState.Reset();
		ResetVehicleTracingRenderWork();
		RouteOverlayRenderer.BeginVehiclePathSegmentIndex(World, true);
	}

	bool bStartedTicker = false;
	if (!VehicleTracingTickerHandle.IsValid())
	{
		VehicleTracingTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FPathFinderConsoleCommands::TickVehicleTracing),
			0.0f);
		bStartedTicker = true;
	}

	bVehicleTracingEnabled = true;
	bNetworkUsageTracingEnabled = bNetworkUsageRequested;
	bNetworkTrafficTracingEnabled = bNetworkTrafficRequested;
	AFGVehicleSubsystem* VehicleSubsystem = World != nullptr ? AFGVehicleSubsystem::Get(World) : nullptr;
	APlayerController* PlayerController = World != nullptr ? World->GetFirstPlayerController() : nullptr;
	if (bNetworkTrafficRequested)
	{
		WriteNetworkTrafficDiagnostic(TEXT("activation"), World, PlayerController, VehicleSubsystem != nullptr);
	}
	const FString MaterialProbeLine = RouteOverlayRenderer.DescribeMaterialProbe();
	const FString PrerequisiteLine = FString::Printf(
		TEXT("PathFinder vehicle tracing prerequisites: world=%s player=%s vehicleSubsystem=%s trackedVehicles=%d"),
		World != nullptr ? TEXT("ok") : TEXT("missing"),
		PlayerController != nullptr ? TEXT("ok") : TEXT("missing"),
		VehicleSubsystem != nullptr ? TEXT("ok") : TEXT("missing"),
		VehicleTracingSegmentOccupancy.GetTrackedVehicleCount());
	UE_LOG(LogPathFinder, Log, TEXT("PathFinder vehicle tracing init: ticker=%s frame-driven activation targetSliceMs=2"), bStartedTicker ? TEXT("started") : TEXT("already-active"));
	UE_LOG(LogPathFinder, Log, TEXT("%s"), *MaterialProbeLine);
	UE_LOG(LogPathFinder, Log, TEXT("%s"), *PrerequisiteLine);
	UE_LOG(LogPathFinder, Log, TEXT("PathFinder vehicle tracing overlay enabled. Activation and teardown are frame-driven; live sampling remains every 500 ms over a 60 second rolling window."));
	UE_LOG(LogPathFinder, Log, TEXT("ok"));
	WritePathFinderConsoleLine(Output, FString::Printf(TEXT("PathFinder vehicle tracing init: ticker=%s frame-driven activation targetSliceMs=2"), bStartedTicker ? TEXT("started") : TEXT("already-active")));
	WritePathFinderConsoleLine(Output, MaterialProbeLine);
	WritePathFinderConsoleLine(Output, PrerequisiteLine);
	WriteVehicleTracingStatus(Output);
	WritePathFinderConsoleLine(Output, TEXT("PathFinder vehicle tracing overlay enabled. Activation and teardown are frame-driven; live sampling remains every 500 ms over a 60 second rolling window."));
	WritePathFinderConsoleLine(Output, TEXT("ok"));
}

void FPathFinderConsoleCommands::WriteVehicleTracingStatus(FOutputDevice* Output) const
{
	WritePathFinderConsoleLine(Output, FString::Printf(
		TEXT("PathFinder vehicle tracing initialization: vehicles=%d/%d complete=%s rebuildPending=%s vehicleRefreshes=%d indexedSegments=%d indexPending=%s render=%d/%d"),
		VehicleTracingInitialRefreshCursor, VehicleTracingInitialRefreshVehicles.Num(),
		bVehicleTracingRouteCacheInitialized ? TEXT("true") : TEXT("false"),
		bVehicleTracingRouteRebuildRequested ? TEXT("true") : TEXT("false"),
		VehicleTracingPendingVehicleRefreshes.Num(),
		RouteOverlayRenderer.GetVehiclePathSegmentKeys().Num(),
		RouteOverlayRenderer.HasPendingVehiclePathSegmentIndexWork() ? TEXT("true") : TEXT("false"),
		VehicleTracingRenderCursor, VehicleTracingRenderKeyCount));
	if (!bVehicleTracingHasTicked)
	{
		WritePathFinderConsoleLine(Output, TEXT("PathFinder vehicle tracing last tick: not-yet-run"));
		return;
	}

	WritePathFinderConsoleLine(Output, FString::Printf(
		TEXT("PathFinder vehicle tracing latest: world=%s player=%s vehicleSubsystem=%s completedJobs=%d assignedSegments=%d candidateSegments=%d drawAttempts=%d drawnSegments=%d failedDraws=%d activeRenderStates=%d sliceMs=%.3f maxSliceMs=%.3f activationSnapshotMs=%.3f"),
		bLastVehicleTracingHadWorld ? TEXT("ok") : TEXT("missing"),
		bLastVehicleTracingHadPlayer ? TEXT("ok") : TEXT("missing"),
		bLastVehicleTracingHadVehicleSubsystem ? TEXT("ok") : TEXT("missing"),
		LastVehicleTracingVehiclesScanned,
		VehicleTracingRouteCache->GetRouteSegmentKeys().Num(),
		LastVehicleTracingCandidateSegments,
		LastVehicleTracingDrawAttempts,
		LastVehicleTracingDrawnSegments,
		LastVehicleTracingFailedDraws,
		LastVehicleTracingActiveRenderStates,
		LastVehicleTracingSliceMilliseconds,
		MaxVehicleTracingSliceMilliseconds,
		LastVehicleTracingInitialSnapshotMilliseconds));
}

void FPathFinderConsoleCommands::ShowNearestTrafficLabelWithOutput(FOutputDevice& Output) const
{
	UWorld* World = ResolveWorld();
	APlayerController* PlayerController = World != nullptr ? World->GetFirstPlayerController() : nullptr;
	APawn* PlayerPawn = PlayerController != nullptr ? PlayerController->GetPawn() : nullptr;
	if (PlayerPawn == nullptr)
	{
		WritePathFinderConsoleLine(&Output, TEXT("trafficLabel unavailable: player pawn missing"));
		return;
	}

	FPathFinderRouteOverlayRenderer::FLabelGeometry LabelGeometry;
	if (!RouteOverlayRenderer.GetNearestLabelGeometry(PlayerPawn->GetActorLocation(), LabelGeometry))
	{
		WritePathFinderConsoleLine(&Output, TEXT("trafficLabel unavailable: no rendered route labels"));
		return;
	}

	const double FlatDot = FMath::Abs(FVector::DotProduct(
		LabelGeometry.TextPlaneNormal.GetSafeNormal(),
		FVector::UpVector));
	const double ParallelDot = FMath::Abs(FVector::DotProduct(
		LabelGeometry.TextDirection.GetSafeNormal(),
		LabelGeometry.StripDirection.GetSafeNormal()));
	WritePathFinderConsoleLine(&Output, FString::Printf(
		TEXT("trafficLabel segment=%s distanceCm=%.3f location=%s rotation=%s planeNormal=%s textDirection=%s stripDirection=%s flatDot=%.6f parallelDot=%.6f flat=%s parallel=%s"),
		*LabelGeometry.SegmentKey,
		LabelGeometry.DistanceCentimeters,
		*LabelGeometry.Location.ToCompactString(),
		*LabelGeometry.Rotation.ToCompactString(),
		*LabelGeometry.TextPlaneNormal.ToCompactString(),
		*LabelGeometry.TextDirection.ToCompactString(),
		*LabelGeometry.StripDirection.ToCompactString(),
		FlatDot,
		ParallelDot,
		FlatDot >= 0.999 ? TEXT("true") : TEXT("false"),
		ParallelDot >= 0.999 ? TEXT("true") : TEXT("false")));
}

void FPathFinderConsoleCommands::MoveToNearestTrafficLabelWithOutput(FOutputDevice& Output) const
{
	UWorld* World = ResolveWorld();
	APlayerController* PlayerController = World != nullptr ? World->GetFirstPlayerController() : nullptr;
	APawn* PlayerPawn = PlayerController != nullptr ? PlayerController->GetPawn() : nullptr;
	if (PlayerPawn == nullptr)
	{
		WritePathFinderConsoleLine(&Output, TEXT("trafficLabel move failed: player pawn missing"));
		return;
	}

	FPathFinderRouteOverlayRenderer::FLabelGeometry LabelGeometry;
	if (!RouteOverlayRenderer.GetNearestLabelGeometry(PlayerPawn->GetActorLocation(), LabelGeometry))
	{
		WritePathFinderConsoleLine(&Output, TEXT("trafficLabel move failed: no rendered route labels"));
		return;
	}

	const FVector ViewLocation = LabelGeometry.Location
		- (LabelGeometry.StripDirection.GetSafeNormal() * 500.0)
		+ (FVector::UpVector * 350.0);
	const FRotator ViewRotation = (LabelGeometry.Location - ViewLocation).Rotation();
	PlayerPawn->SetActorLocationAndRotation(
		ViewLocation,
		ViewRotation,
		false,
		nullptr,
		ETeleportType::TeleportPhysics);
	if (PlayerController != nullptr)
	{
		PlayerController->SetControlRotation(ViewRotation);
	}

	WritePathFinderConsoleLine(&Output, FString::Printf(
		TEXT("trafficLabel player moved segment=%s location=%s rotation=%s"),
		*LabelGeometry.SegmentKey,
		*ViewLocation.ToCompactString(),
		*ViewRotation.ToCompactString()));
}

void FPathFinderConsoleCommands::ResetVehicleTracingRenderWork()
{
	bVehicleTracingRenderWorkActive = false;
	VehicleTracingRenderCursor = 0;
	VehicleTracingRenderKeyCount = 0;
	VehicleTracingPruneCursor = 0;
	VehicleTracingPruneEnd = INDEX_NONE;
}

void FPathFinderConsoleCommands::ScheduleVehicleTracingRouteRebuild()
{
	bVehicleTracingRouteRebuildRequested = true;
	bVehicleTracingRenderSnapshotComplete = false;
	if (VehicleTracingActiveJob)
	{
		VehicleTracingActiveJob->Cancel();
	}
}

static bool TryGetNetworkTrafficDistance(AFGVehiclePathSegment* Segment, const FVector& PlayerLocation, double& DistanceSquared, bool bUnlimited)
{
	if (!IsValid(Segment))
	{
		return false;
	}
	const float Range = IFGSignificanceInterface::Execute_GetSignificanceRange(Segment);
	USplineComponent* Spline = Segment->GetSplineComponent();
	if ((!bUnlimited && (!FMath::IsFinite(Range) || Range <= 0.0f)) || Spline == nullptr || Spline->GetNumberOfSplinePoints() < 2)
	{
		return false;
	}
	const double RangeSquared = static_cast<double>(Range) * Range;
	if (!bUnlimited && Spline->Bounds.GetBox().ComputeSquaredDistanceToPoint(PlayerLocation) > RangeSquared)
	{
		return false;
	}
	const FVector Closest = Spline->FindLocationClosestToWorldLocation(PlayerLocation, ESplineCoordinateSpace::World);
	DistanceSquared = FVector::DistSquared(PlayerLocation, Closest);
	return FMath::IsFinite(DistanceSquared) && (bUnlimited || DistanceSquared <= RangeSquared);
}

bool FPathFinderConsoleCommands::TickVehicleTracingRenderWork(UWorld* World, APlayerController* PlayerController, const FPathFinderVehicleRouteCacheUpdateResult& RouteCacheResult, const double TickStartSeconds)
{
	const auto RemainingSliceMilliseconds = [TickStartSeconds]()
	{
		return FMath::Max(0.0, 2.0 - (FPlatformTime::Seconds() - TickStartSeconds) * 1000.0);
	};
	const auto CandidateLess = [](const FNetworkTrafficCandidate& A, const FNetworkTrafficCandidate& B)
	{
		return A.DistanceSquared == B.DistanceSquared ? A.Key < B.Key : A.DistanceSquared < B.DistanceSquared;
	};

	const bool bRenderNetworkUsage = bNetworkUsageTracingEnabled || bNetworkTrafficTracingEnabled;
	const TArray<FString>& SourceSegmentKeys = bRenderNetworkUsage
		? RouteOverlayRenderer.GetVehiclePathSegmentKeys()
		: VehicleTracingRouteCache->GetRouteSegmentKeys();
	if (!bVehicleTracingRenderWorkActive || bVehicleTracingRenderWorkIsNetwork != bRenderNetworkUsage
		|| bVehicleTracingRenderWorkIsTraffic != bNetworkTrafficTracingEnabled)
	{
		bVehicleTracingRenderWorkActive = true;
		bVehicleTracingRenderWorkIsNetwork = bRenderNetworkUsage;
		bVehicleTracingRenderWorkIsTraffic = bNetworkTrafficTracingEnabled;
		NetworkTrafficScanKeys.Reset();
		NetworkTrafficCandidates.Reset();
		NetworkTrafficScanCursor = 0;
		bNetworkTrafficScanComplete = false;
		const APawn* Pawn = PlayerController != nullptr ? PlayerController->GetPawn() : nullptr;
		bNetworkTrafficHasScanLocation = Pawn != nullptr;
		if (bNetworkTrafficTracingEnabled && Pawn != nullptr)
		{
			NetworkTrafficScanLocation = Pawn->GetActorLocation();
			NetworkTrafficScanKeys = SourceSegmentKeys;
		}
		bVehicleTracingRenderSnapshotComplete = bVehicleTracingRouteCacheInitialized
			&& !bVehicleTracingRouteRebuildRequested && VehicleTracingPendingVehicleRefreshes.IsEmpty()
			&& VehicleTracingPendingRemovals.IsEmpty() && !VehicleTracingActiveJob
			&& !RouteOverlayRenderer.HasPendingVehiclePathSegmentIndexWork();
		VehicleTracingRenderCursor = 0;
		VehicleTracingRenderKeyCount = SourceSegmentKeys.Num();
		VehicleTracingPruneCursor = 0;
		VehicleTracingPruneEnd = INDEX_NONE;
		LastVehicleTracingDrawAttempts = 0;
		LastVehicleTracingDrawnSegments = 0;
		LastVehicleTracingFailedDraws = 0;
		LastVehicleTracingDrawnHiddenOwners = 0;
	}

	if (bNetworkTrafficTracingEnabled && !bNetworkTrafficScanComplete)
	{
		while (NetworkTrafficScanCursor < NetworkTrafficScanKeys.Num() && RemainingSliceMilliseconds() > 0.0)
		{
			const FString& Key = NetworkTrafficScanKeys[NetworkTrafficScanCursor++];
			double DistanceSquared = 0.0;
			if (TryGetNetworkTrafficDistance(RouteOverlayRenderer.FindVehiclePathSegment(Key), NetworkTrafficScanLocation, DistanceSquared, bNetworkTrafficUnlimitedRange))
			{
				RouteOverlayRenderer.RefreshSegmentRange(Key);
				NetworkTrafficCandidates.HeapPush(FNetworkTrafficCandidate{Key, DistanceSquared}, CandidateLess);
			}
			else
			{
				RouteOverlayRenderer.RemoveSegment(Key);
			}
		}
		if (NetworkTrafficScanCursor < NetworkTrafficScanKeys.Num())
		{
			return true;
		}
		bNetworkTrafficScanComplete = true;
		VehicleTracingRenderKeyCount = NetworkTrafficCandidates.Num();
	}

	const TMap<FString, int32>& RouteSegmentReferenceCounts = VehicleTracingRouteCache->GetRouteSegmentReferenceCounts();
	const TMap<FString, FPathFinderPaintSample>& PaintSamplesBySegmentKey = VehicleTracingRouteCache->GetPaintSamplesBySegmentKey();
	while ((bNetworkTrafficTracingEnabled ? !NetworkTrafficCandidates.IsEmpty() : VehicleTracingRenderCursor < FMath::Min(VehicleTracingRenderKeyCount, SourceSegmentKeys.Num())) && RemainingSliceMilliseconds() > 0.0)
	{
		FString SegmentKey;
		if (bNetworkTrafficTracingEnabled)
		{
			FNetworkTrafficCandidate Candidate;
			NetworkTrafficCandidates.HeapPop(Candidate, CandidateLess, EAllowShrinking::No);
			SegmentKey = MoveTemp(Candidate.Key);
			++VehicleTracingRenderCursor;
		}
		else
		{
			SegmentKey = SourceSegmentKeys[VehicleTracingRenderCursor++];
		}
		if (bNetworkTrafficTracingEnabled)
		{
			const APawn* Pawn = PlayerController != nullptr ? PlayerController->GetPawn() : nullptr;
			double DistanceSquared = 0.0;
			if (Pawn == nullptr || !TryGetNetworkTrafficDistance(RouteOverlayRenderer.FindVehiclePathSegment(SegmentKey), Pawn->GetActorLocation(), DistanceSquared, bNetworkTrafficUnlimitedRange))
			{
				RouteOverlayRenderer.RemoveSegment(SegmentKey);
				continue;
			}
		}
		bool bDrawn = false;
		if (bRenderNetworkUsage)
		{
			AFGVehiclePathSegment* SegmentActor = RouteOverlayRenderer.FindVehiclePathSegment(SegmentKey);
			if (SegmentActor != nullptr)
			{
				AFGVehiclePathNode* EndNode = SegmentActor->GetEndNode();
				const FString ReverseKey = EndNode != nullptr
					? FPathFinderVehicleRouteCache::MakeSegmentKey(EndNode->GetPathNodeGUID(), SegmentActor->GetStartPathNodeGuid()) : FString();
				const bool bUseReverse = !ReverseKey.IsEmpty() && RouteOverlayRenderer.FindVehiclePathSegment(ReverseKey) == nullptr;
				const bool bAssigned = RouteSegmentReferenceCounts.Contains(SegmentKey)
					|| (bUseReverse && RouteSegmentReferenceCounts.Contains(ReverseKey));
				const float Load = bNetworkTrafficTracingEnabled && bAssigned
					? VehicleTracingLoadHistory.GetLoad(SegmentKey) + (bUseReverse ? VehicleTracingLoadHistory.GetLoad(ReverseKey) : 0.0f) : 0.0f;
				const FLinearColor SegmentColor = bNetworkTrafficTracingEnabled
					? (bAssigned ? (Load <= 0.0f ? FLinearColor::Green : GetPathFinderTrafficColor(FPathFinderTrafficLoadWindow::CalculateTrafficBucket(Load))) : PathFinderNetworkUnusedColor)
					: (bAssigned ? PathFinderNetworkAssignedColor : PathFinderNetworkUnusedColor);
				const FString Label = bNetworkTrafficTracingEnabled && bAssigned
					? FPathFinderTrafficLoadWindow::FormatAverageOccupancyText(Load) : FString();
				++LastVehicleTracingDrawAttempts;
				if (RouteOverlayRenderer.UpdateSegmentColor(SegmentKey, SegmentColor))
				{
					RouteOverlayRenderer.UpdateSegmentLabel(SegmentKey, Label);
					bDrawn = true;
				}
				else
				{
					bDrawn = RouteOverlayRenderer.DrawPathSegment(SegmentActor, SegmentKey, SegmentColor, true, Label);
				}
				if (bDrawn && SegmentActor->IsHidden())
				{
					++LastVehicleTracingDrawnHiddenOwners;
				}
			}
		}
		else if (const FPathFinderPaintSample* PaintSample = PaintSamplesBySegmentKey.Find(SegmentKey))
		{
			const float Load = VehicleTracingLoadHistory.GetLoad(SegmentKey);
			const int32 Bucket = FPathFinderTrafficLoadWindow::CalculateTrafficBucket(Load);
			const FString LoadText = FPathFinderTrafficLoadWindow::FormatAverageOccupancyText(Load);
			++LastVehicleTracingDrawAttempts;
			if (RouteOverlayRenderer.UpdateSegmentColor(SegmentKey, GetPathFinderTrafficColor(Bucket)))
			{
				RouteOverlayRenderer.UpdateSegmentLabel(SegmentKey, LoadText);
				bDrawn = true;
			}
			else
			{
				bDrawn = RouteOverlayRenderer.DrawPaintSample(World, SegmentKey, *PaintSample, GetPathFinderTrafficColor(Bucket), true, LoadText);
			}
		}

		if (bDrawn)
		{
			++LastVehicleTracingDrawnSegments;
		}
		else
		{
			++LastVehicleTracingFailedDraws;
		}
	}

	RouteOverlayRenderer.ProcessPendingRemovalWork(RemainingSliceMilliseconds());
	if (bNetworkTrafficTracingEnabled ? NetworkTrafficCandidates.IsEmpty() : VehicleTracingRenderCursor >= FMath::Min(VehicleTracingRenderKeyCount, SourceSegmentKeys.Num()))
	{
		const bool bCanPrune = bVehicleTracingRenderSnapshotComplete && bVehicleTracingRouteCacheInitialized
			&& !bVehicleTracingRouteRebuildRequested && VehicleTracingPendingVehicleRefreshes.IsEmpty()
			&& VehicleTracingPendingRemovals.IsEmpty() && !VehicleTracingActiveJob
			&& !RouteOverlayRenderer.HasPendingVehiclePathSegmentIndexWork();
		if (bCanPrune || (bNetworkTrafficTracingEnabled && bNetworkTrafficHasScanLocation))
		{
			const bool bPruneComplete = RouteOverlayRenderer.PruneStep(
				VehicleTracingPruneCursor,
				VehicleTracingPruneEnd,
				TickStartSeconds + 0.002,
				[this, bRenderNetworkUsage, bCanPrune, PlayerController](const FString& SegmentKey)
				{
					if (bNetworkTrafficTracingEnabled)
					{
						AFGVehiclePathSegment* Segment = RouteOverlayRenderer.FindVehiclePathSegment(SegmentKey);
						if (Segment == nullptr)
						{
							return !bCanPrune;
						}
						const APawn* Pawn = PlayerController != nullptr ? PlayerController->GetPawn() : nullptr;
						double DistanceSquared = 0.0;
						return Pawn == nullptr || TryGetNetworkTrafficDistance(Segment, Pawn->GetActorLocation(), DistanceSquared, bNetworkTrafficUnlimitedRange);
					}
					if (bRenderNetworkUsage)
					{
						return RouteOverlayRenderer.FindVehiclePathSegment(SegmentKey) != nullptr;
					}
					return VehicleTracingRouteCache->GetRouteSegmentReferenceCounts().Contains(SegmentKey);
				});
			if (!bPruneComplete)
			{
				LastVehicleTracingCandidateSegments = VehicleTracingRenderKeyCount;
				LastVehicleTracingActiveRenderStates = RouteOverlayRenderer.GetRenderStateCount();
				LastVehicleTracingSliceMilliseconds = (FPlatformTime::Seconds() - TickStartSeconds) * 1000.0;
				MaxVehicleTracingSliceMilliseconds = FMath::Max(MaxVehicleTracingSliceMilliseconds, LastVehicleTracingSliceMilliseconds);
				return true;
			}
		}
		else if (VehicleTracingPruneEnd != INDEX_NONE)
		{
			VehicleTracingPruneCursor = 0;
			VehicleTracingPruneEnd = INDEX_NONE;
		}
		RouteOverlayRenderer.FlushQueuedLabelUpdates();
		bVehicleTracingRenderWorkActive = false;
		VehicleTracingPruneCursor = 0;
		VehicleTracingPruneEnd = INDEX_NONE;
		NextVehicleTracingRefreshSeconds = FPlatformTime::Seconds() + 0.5;
	}

	bVehicleTracingHasTicked = true;
	bLastVehicleTracingHadWorld = true;
	bLastVehicleTracingHadPlayer = PlayerController != nullptr;
	bLastVehicleTracingHadVehicleSubsystem = true;
	LastVehicleTracingCandidateSegments = VehicleTracingRenderKeyCount;
	LastVehicleTracingActiveRenderStates = RouteOverlayRenderer.GetRenderStateCount();
	LastVehicleTracingSliceMilliseconds = (FPlatformTime::Seconds() - TickStartSeconds) * 1000.0;
	MaxVehicleTracingSliceMilliseconds = FMath::Max(MaxVehicleTracingSliceMilliseconds, LastVehicleTracingSliceMilliseconds);
	if (bNetworkTrafficTracingEnabled && !bVehicleTracingRenderWorkActive && PlayerController != nullptr
		&& bVehicleTracingRouteCacheInitialized && !RouteOverlayRenderer.HasPendingVehiclePathSegmentIndexWork())
	{
		WriteNetworkTrafficDiagnostic(TEXT("complete"), World, PlayerController, true);
	}
	return true;
}

void FPathFinderConsoleCommands::WriteNetworkTrafficDiagnostic(const TCHAR* Phase, UWorld* World, APlayerController* PlayerController, bool bHasSubsystem)
{
	const int32 IndexedSegments = RouteOverlayRenderer.GetVehiclePathSegmentKeys().Num();
	const FString State = FString::Printf(TEXT("%s|%s|%s|%d|%d|%d|%d|%d"), Phase, *GetNameSafe(World), *GetNameSafe(PlayerController),
		bHasSubsystem, IndexedSegments, LastVehicleTracingDrawnSegments, LastVehicleTracingFailedDraws, LastVehicleTracingDrawnHiddenOwners);
	if (State == LastNetworkTrafficDiagnosticState)
	{
		return;
	}
	const double CurrentTimeSeconds = FPlatformTime::Seconds();
	if (FCString::Stricmp(Phase, TEXT("complete")) == 0 && LastNetworkTrafficCompleteWriteSeconds > 0.0
		&& CurrentTimeSeconds - LastNetworkTrafficCompleteWriteSeconds < 5.0)
	{
		return;
	}
	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Logs"));
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Path = FPaths::Combine(Directory, TEXT("PathFinderNetworkTrafficStatus.txt"));
	const FString Status = FString::Printf(
		TEXT("utc=%s build=%s mode=network-traffic phase=%s world=%s player=%s subsystem=%s initialized=%d indexed=%d indexPending=%d candidates=%d attempts=%d drawn=%d failed=%d drawnHiddenOwners=%d renderStates=%d\n%s\n"),
		*FDateTime::UtcNow().ToIso8601(), ANSI_TO_TCHAR(__DATE__ " " __TIME__), Phase, *GetNameSafe(World), *GetNameSafe(PlayerController),
		bHasSubsystem ? TEXT("ok") : TEXT("missing"), bVehicleTracingRouteCacheInitialized,
		IndexedSegments, RouteOverlayRenderer.HasPendingVehiclePathSegmentIndexWork(),
		LastVehicleTracingCandidateSegments, LastVehicleTracingDrawAttempts, LastVehicleTracingDrawnSegments,
		LastVehicleTracingFailedDraws, LastVehicleTracingDrawnHiddenOwners, LastVehicleTracingActiveRenderStates,
		*RouteOverlayRenderer.DescribeMaterialProbe());
	if (!FFileHelper::SaveStringToFile(Status, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		UE_LOG(LogPathFinder, Warning, TEXT("Unable to write Network Traffic status to %s"), *Path);
		return;
	}
	LastNetworkTrafficDiagnosticState = State;
	if (FCString::Stricmp(Phase, TEXT("complete")) == 0)
	{
		LastNetworkTrafficCompleteWriteSeconds = CurrentTimeSeconds;
	}
}

bool FPathFinderConsoleCommands::TickVehicleTracing(float DeltaSeconds)
{
	const double TickStartSeconds = FPlatformTime::Seconds();
	constexpr double TargetSliceMilliseconds = 2.0;
	const auto RemainingSliceMilliseconds = [TickStartSeconds]()
	{
		return FMath::Max(0.0, TargetSliceMilliseconds - (FPlatformTime::Seconds() - TickStartSeconds) * 1000.0);
	};
	const double PendingRemovalBudgetMilliseconds = RemainingSliceMilliseconds();
	if (PendingRemovalBudgetMilliseconds > 0.0)
	{
		RouteOverlayRenderer.ProcessPendingRemovalWork(PendingRemovalBudgetMilliseconds);
	}
	if (!bVehicleTracingEnabled)
	{
		if (RouteOverlayRenderer.HasPendingRemovalWork())
		{
			return true;
		}
		VehicleTracingTickerHandle.Reset();
		return false;
	}
	const double CurrentTimeSeconds = TickStartSeconds;
	if (!bNetworkUsageTracingEnabled)
	{
		VehicleTracingLoadHistory.Tick(CurrentTimeSeconds, VehicleTracingSegmentOccupancy);
	}
	if (bVehicleTracingRouteCacheInitialized
		&& !bVehicleTracingRouteRebuildRequested
		&& VehicleTracingPendingVehicleRefreshes.IsEmpty()
		&& VehicleTracingPendingRemovals.IsEmpty()
		&& !VehicleTracingActiveJob
		&& CurrentTimeSeconds < NextVehicleTracingRefreshSeconds
		&& !bVehicleTracingRenderWorkActive
		&& !RouteOverlayRenderer.HasPendingVehiclePathSegmentIndexWork())
	{
		if (bNetworkTrafficTracingEnabled)
		{
			UWorld* World = VehicleTracingBoundWorld.Get();
			APlayerController* PlayerController = World != nullptr ? World->GetFirstPlayerController() : nullptr;
			if (World != nullptr && PlayerController != nullptr)
			{
				WriteNetworkTrafficDiagnostic(TEXT("complete"), World, PlayerController, true);
			}
		}
		return true;
	}

	UWorld* World = VehicleTracingBoundWorld.Get();
	if (World == nullptr)
	{
		if (bNetworkTrafficTracingEnabled) WriteNetworkTrafficDiagnostic(TEXT("missing-world"), nullptr, nullptr, false);
		bVehicleTracingHasTicked = true;
		bLastVehicleTracingHadWorld = false;
		bLastVehicleTracingHadPlayer = false;
		bLastVehicleTracingHadVehicleSubsystem = false;
		LastVehicleTracingVehiclesScanned = 0;
		LastVehicleTracingValidRoutes = 0;
		LastVehicleTracingRouteLegs = 0;
		LastVehicleTracingPaintSamples = 0;
		LastVehicleTracingCandidateSegments = 0;
		LastVehicleTracingDrawAttempts = 0;
		LastVehicleTracingDrawnSegments = 0;
		LastVehicleTracingFailedDraws = 0;
		VehicleTracingLoadHistory.Clear();
		ClearVehicleTracingMembership();
		VehicleTracingSegmentOccupancy.Clear();
		VehicleTracingWorld.Reset();
		bVehicleTracingRouteMembershipChanged = false;
		bVehicleTracingRouteCacheInitialized = false;
		bVehicleTracingRouteRebuildRequested = false;
		VehicleTracingPendingVehicleRefreshes.Empty();
		VehicleTracingInitialRefreshVehicles.Empty();
		VehicleTracingInitialRefreshCursor = 0;
		RouteOverlayRenderer.Clear();
		LastVehicleTracingActiveRenderStates = RouteOverlayRenderer.GetRenderStateCount();
		return true;
	}

	AFGVehicleSubsystem* VehicleSubsystem = AFGVehicleSubsystem::Get(World);
	if (VehicleSubsystem == nullptr)
	{
		if (bNetworkTrafficTracingEnabled) WriteNetworkTrafficDiagnostic(TEXT("missing-subsystem"), World, World->GetFirstPlayerController(), false);
		bVehicleTracingHasTicked = true;
		bLastVehicleTracingHadWorld = true;
		bLastVehicleTracingHadPlayer = World->GetFirstPlayerController() != nullptr;
		bLastVehicleTracingHadVehicleSubsystem = false;
		LastVehicleTracingVehiclesScanned = 0;
		LastVehicleTracingValidRoutes = 0;
		LastVehicleTracingRouteLegs = 0;
		LastVehicleTracingPaintSamples = 0;
		LastVehicleTracingCandidateSegments = 0;
		LastVehicleTracingDrawAttempts = 0;
		LastVehicleTracingDrawnSegments = 0;
		LastVehicleTracingFailedDraws = 0;
		VehicleTracingLoadHistory.Clear();
		ClearVehicleTracingMembership();
		VehicleTracingSegmentOccupancy.Clear();
		VehicleTracingWorld.Reset();
		bVehicleTracingRouteMembershipChanged = false;
		bVehicleTracingRouteCacheInitialized = false;
		bVehicleTracingRouteRebuildRequested = false;
		VehicleTracingPendingVehicleRefreshes.Empty();
		VehicleTracingInitialRefreshVehicles.Empty();
		VehicleTracingInitialRefreshCursor = 0;
		RouteOverlayRenderer.Clear();
		LastVehicleTracingActiveRenderStates = RouteOverlayRenderer.GetRenderStateCount();
		return true;
	}

	APlayerController* PlayerController = World->GetFirstPlayerController();
	if (bNetworkTrafficTracingEnabled && PlayerController == nullptr)
	{
		WriteNetworkTrafficDiagnostic(TEXT("missing-player"), World, nullptr, true);
	}
	FPathFinderVehicleRouteCacheUpdateResult RouteCacheResult;
	if (VehicleTracingWorld.Get() != World)
	{
		VehicleTracingLoadHistory.Clear();
		ClearVehicleTracingMembership();
		VehicleTracingSegmentOccupancy.Clear();
		VehicleTracingWorld = World;
		bVehicleTracingRouteMembershipChanged = false;
		bVehicleTracingRouteCacheInitialized = false;
		bVehicleTracingRouteRebuildRequested = false;
		VehicleTracingPendingVehicleRefreshes.Empty();
		VehicleTracingInitialRefreshVehicles.Empty();
		VehicleTracingInitialRefreshCursor = 0;
		ResetVehicleTracingRenderWork();
	}
	RouteOverlayRenderer.BeginVehiclePathSegmentIndex(World, false, bNetworkTrafficTracingEnabled);
	const int32 WorkPhase = VehicleTracingWorkPhase;
	VehicleTracingWorkPhase = (VehicleTracingWorkPhase + 1) % 3;
	if (WorkPhase == 0 && RouteOverlayRenderer.HasPendingVehiclePathSegmentIndexWork())
	{
		RouteOverlayRenderer.ProcessVehiclePathSegmentIndexWork(RemainingSliceMilliseconds());
	}
	if (WorkPhase == 1)
	{
		const double Deadline = TickStartSeconds + 0.00175;
		if (bVehicleTracingRouteCacheInitialized && bVehicleTracingRouteRebuildRequested && !VehicleTracingActiveJob)
		{
			bVehicleTracingRouteRebuildRequested = false;
			bVehicleTracingRouteCacheInitialized = false;
			bVehicleTracingSnapshotComplete = false;
			VehicleTracingSnapshotCursor = 0;
			VehicleTracingSnapshotExpectedCount = INDEX_NONE;
			LastVehicleTracingInitialSnapshotMilliseconds = 0.0;
			VehicleTracingInitialRefreshVehicles.Empty();
			VehicleTracingInitialRefreshCursor = 0;
		}
		const TArray<AFGWheeledVehicleIdentifier*>& Vehicles = VehicleSubsystem->GetAllVehicles();
		if (!bVehicleTracingRouteCacheInitialized && VehicleTracingSnapshotExpectedCount != INDEX_NONE
			&& Vehicles.Num() != VehicleTracingSnapshotExpectedCount)
		{
			bVehicleTracingRouteRebuildRequested = true;
		}
		if (!bVehicleTracingRouteCacheInitialized && !bVehicleTracingSnapshotComplete)
		{
			const double SnapshotStart = FPlatformTime::Seconds();
			if (VehicleTracingSnapshotExpectedCount == INDEX_NONE)
			{
				VehicleTracingSnapshotExpectedCount = Vehicles.Num();
			}
			if (Vehicles.Num() != VehicleTracingSnapshotExpectedCount)
			{
				bVehicleTracingRouteRebuildRequested = true;
			}
			while (VehicleTracingSnapshotCursor < Vehicles.Num() && FPlatformTime::Seconds() < Deadline)
			{
				VehicleTracingInitialRefreshVehicles.Add(Vehicles[VehicleTracingSnapshotCursor++]);
			}
			LastVehicleTracingInitialSnapshotMilliseconds += (FPlatformTime::Seconds() - SnapshotStart) * 1000.0;
			bVehicleTracingSnapshotComplete = VehicleTracingSnapshotCursor >= Vehicles.Num();
		}
		while (FPlatformTime::Seconds() < Deadline)
		{
			if (VehicleTracingActiveJob)
			{
				bVehicleTracingRouteMembershipChanged = true;
				if (!VehicleTracingActiveJob->Step(Deadline)) break;
				VehicleTracingActiveJob.Reset();
				VehicleTracingActiveJobKey.Reset();
				++LastVehicleTracingVehiclesScanned;
				continue;
			}
			if (!VehicleTracingPendingRemovals.IsEmpty())
			{
				auto It = VehicleTracingPendingRemovals.CreateIterator();
				const TObjectKey<AFGWheeledVehicleIdentifier> Key = *It;
				It.RemoveCurrent();
				VehicleTracingActiveJobKey = Key;
				VehicleTracingActiveJob = MakeUnique<FPathFinderTracingVehicleJob>(*VehicleTracingRouteCache, Key);
				continue;
			}
			AFGWheeledVehicleIdentifier* Vehicle = nullptr;
			if (!bVehicleTracingRouteCacheInitialized && bVehicleTracingSnapshotComplete && VehicleTracingInitialRefreshCursor < VehicleTracingInitialRefreshVehicles.Num())
			{
				Vehicle = VehicleTracingInitialRefreshVehicles[VehicleTracingInitialRefreshCursor++].Get();
			}
			else if (bVehicleTracingRouteCacheInitialized && !VehicleTracingPendingVehicleRefreshes.IsEmpty())
			{
				auto It = VehicleTracingPendingVehicleRefreshes.CreateIterator();
				Vehicle = It->Get();
				It.RemoveCurrent();
			}
			else break;
			if (IsValid(Vehicle) && !VehicleTracingRemovedVehicleKeys.Contains(TObjectKey<AFGWheeledVehicleIdentifier>(Vehicle)))
			{
				VehicleTracingActiveJobKey = TObjectKey<AFGWheeledVehicleIdentifier>(Vehicle);
				VehicleTracingActiveJob = MakeUnique<FPathFinderTracingVehicleJob>(*VehicleTracingRouteCache, Vehicle, false);
			}
		}
		if (!bVehicleTracingRouteCacheInitialized && bVehicleTracingSnapshotComplete && !VehicleTracingActiveJob
			&& VehicleTracingPendingRemovals.IsEmpty() && VehicleTracingInitialRefreshCursor >= VehicleTracingInitialRefreshVehicles.Num())
		{
			bVehicleTracingRouteCacheInitialized = true;
		}
	}
	if (RemainingSliceMilliseconds() <= 0.0 || (!bVehicleTracingRenderWorkActive && CurrentTimeSeconds < NextVehicleTracingRefreshSeconds))
	{
		LastVehicleTracingSliceMilliseconds = (FPlatformTime::Seconds() - TickStartSeconds) * 1000.0;
		MaxVehicleTracingSliceMilliseconds = FMath::Max(MaxVehicleTracingSliceMilliseconds, LastVehicleTracingSliceMilliseconds);
		return true;
	}
	RouteCacheResult.bRouteMembershipChanged |= bVehicleTracingRouteMembershipChanged;
	bVehicleTracingRouteMembershipChanged = false;
	return TickVehicleTracingRenderWork(World, PlayerController, RouteCacheResult, TickStartSeconds);

}

void FPathFinderConsoleCommands::StopVehicleTracing()
{
	ResetVehicleTracingRenderWork();
	bVehicleTracingEnabled = false;
	bNetworkUsageTracingEnabled = false;
	bNetworkTrafficTracingEnabled = false;
	bVehicleTracingHasTicked = false;
	bLastVehicleTracingHadWorld = false;
	bLastVehicleTracingHadPlayer = false;
	bLastVehicleTracingHadVehicleSubsystem = false;
	VehicleTracingLoadHistory.Clear();
	ClearVehicleTracingMembership();
	VehicleTracingSegmentOccupancy.Clear();
	VehicleTracingWorld.Reset();
	VehicleTracingBoundWorld.Reset();
	bVehicleTracingRouteMembershipChanged = false;
	bVehicleTracingRouteCacheInitialized = false;
	bVehicleTracingRouteRebuildRequested = false;
	VehicleTracingPendingVehicleRefreshes.Empty();
	VehicleTracingWorkPhase = 0;
	VehicleTracingInitialRefreshVehicles.Empty();
	VehicleTracingInitialRefreshCursor = 0;
	RouteOverlayRenderer.Clear();
	LastVehicleTracingVehiclesScanned = 0;
	LastVehicleTracingValidRoutes = 0;
	LastVehicleTracingRouteLegs = 0;
	LastVehicleTracingPaintSamples = 0;
	LastVehicleTracingCandidateSegments = 0;
	LastVehicleTracingDrawAttempts = 0;
	LastVehicleTracingDrawnSegments = 0;
	LastVehicleTracingFailedDraws = 0;
	LastVehicleTracingActiveRenderStates = 0;
	LastVehicleTracingInitialSnapshotMilliseconds = 0.0;

	if (VehicleTracingTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(VehicleTracingTickerHandle);
		VehicleTracingTickerHandle.Reset();
	}
	if (RouteOverlayRenderer.HasPendingRemovalWork())
	{
		VehicleTracingTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FPathFinderConsoleCommands::TickVehicleTracing),
			0.0f);
	}
}

void FPathFinderConsoleCommands::TraceLeg(const TArray<FString>& Args) const
{
	if (Args.Num() < 1)
	{
		UE_LOG(LogPathFinder, Warning, TEXT("Usage: PathFinder.TraceLeg <index>"));
		return;
	}

	int32 LegIndex = INDEX_NONE;
	if (!LexTryParseString(LegIndex, *Args[0]))
	{
		UE_LOG(LogPathFinder, Warning, TEXT("Invalid leg index: %s"), *Args[0]);
		return;
	}

	const FPathFinderVehicleContext Context = FPathFinderVehicleContextResolver::Resolve(ResolveWorld());
	if (!Context.IsValid())
	{
		UE_LOG(LogPathFinder, Warning, TEXT("Cannot trace leg: %s"), *Context.ToDebugString());
		return;
	}

	const TArray<FPathFinderRouteLeg> Legs = FPathFinderRouteBuilder::BuildLoopLegs(Context.VehicleIdentifier->GetVehicleRoute());
	if (!Legs.IsValidIndex(LegIndex))
	{
		UE_LOG(LogPathFinder, Warning, TEXT("Leg index %d is outside the route leg range 0..%d."), LegIndex, Legs.Num() - 1);
		return;
	}

	const FPathFinderLegResult Result = FPathFinderTraceService::TraceLeg(Context, Legs[LegIndex]);
	const FVector VehicleLocation = Context.WheeledVehicle->GetVehicleLocation();
	const bool bHasPlayerLocation = Context.Pawn != nullptr;
	const FVector PlayerLocation = bHasPlayerLocation ? Context.Pawn->GetActorLocation() : FVector::ZeroVector;
	UE_LOG(LogPathFinder, Log, TEXT("Trace leg %d: %s, status=%s, pathNodes=%d, paintSamples=%d, detail=%s"),
		LegIndex,
		*Result.Leg.ToDebugString(),
		*FPathFinderRouteBuilder::LegStatusToString(Result.Status),
		Result.PathNodeGuids.Num(),
		Result.PaintSamples.Num(),
		*Result.Detail);
	UE_LOG(LogPathFinder, Log, TEXT("  from=(%s) to=(%s) independentSearchFound=%s visitedNodes=%d relaxedSegments=%d closestReached=(%s)"),
		*FormatPathFinderVector(Result.FromNodeLocation),
		*FormatPathFinderVector(Result.ToNodeLocation),
		*FormatPathFinderBool(Result.bIndependentSearchFoundPath),
		Result.SearchVisitedNodeCount,
		Result.SearchRelaxedSegmentCount,
		*FormatPathFinderVector(Result.ClosestNodeLocation));
	LogPathFinderReferenceLocation(TEXT("Vehicle"), VehicleLocation);
	if (bHasPlayerLocation)
	{
		LogPathFinderReferenceLocation(TEXT("Player/pawn"), PlayerLocation);
	}
	if (Result.bHasFromNodeLocation)
	{
		UE_LOG(LogPathFinder, Log, TEXT("  fromEndpointFromVehicle=%s"), *FormatPathFinderBearingFromTo(VehicleLocation, Result.FromNodeLocation));
		if (bHasPlayerLocation)
		{
			UE_LOG(LogPathFinder, Log, TEXT("  fromEndpointFromPlayer=%s"), *FormatPathFinderBearingFromTo(PlayerLocation, Result.FromNodeLocation));
		}
	}
	if (Result.bHasToNodeLocation)
	{
		UE_LOG(LogPathFinder, Log, TEXT("  toEndpointFromVehicle=%s"), *FormatPathFinderBearingFromTo(VehicleLocation, Result.ToNodeLocation));
		if (bHasPlayerLocation)
		{
			UE_LOG(LogPathFinder, Log, TEXT("  toEndpointFromPlayer=%s"), *FormatPathFinderBearingFromTo(PlayerLocation, Result.ToNodeLocation));
		}
	}
	if (Result.bHasClosestNodeLocation)
	{
		UE_LOG(LogPathFinder, Log, TEXT("  closestReachedNodeFromVehicle=%s"), *FormatPathFinderBearingFromTo(VehicleLocation, Result.ClosestNodeLocation));
		if (bHasPlayerLocation)
		{
			UE_LOG(LogPathFinder, Log, TEXT("  closestReachedNodeFromPlayer=%s"), *FormatPathFinderBearingFromTo(PlayerLocation, Result.ClosestNodeLocation));
		}
	}
	if (Result.Status != EPathFinderLegStatus::Reachable || !Result.bIndependentSearchFoundPath)
	{
		AFGVehicleSubsystem* VehicleSubsystem = AFGVehicleSubsystem::Get(Context.World);
		UFGVehiclePathNetwork* PathNetwork = VehicleSubsystem != nullptr ? VehicleSubsystem->FindNetworkByPathNodeGuid(Result.Leg.FromNodeGuid) : nullptr;
		UE_LOG(LogPathFinder, Log, TEXT("  suspectNeighborhoods: logging from/to/closest nodes because status=%s independentFound=%s"),
			*FPathFinderRouteBuilder::LegStatusToString(Result.Status),
			*FormatPathFinderBool(Result.bIndependentSearchFoundPath));
		LogPathFinderNodeNeighborhood(PathNetwork, Context.VehiclePathPreset, Result.FromNodeIndex, TEXT("fromNode"), VehicleLocation, PlayerLocation, bHasPlayerLocation, 12);
		LogPathFinderNodeNeighborhood(PathNetwork, Context.VehiclePathPreset, Result.ToNodeIndex, TEXT("toNode"), VehicleLocation, PlayerLocation, bHasPlayerLocation, 12);
		if (Result.bHasClosestNodeLocation && PathNetwork != nullptr)
		{
			LogPathFinderNodeNeighborhood(PathNetwork, Context.VehiclePathPreset, PathNetwork->FindPathNodeIndexByGuid(Result.ClosestNodeGuid), TEXT("closestReachedNode"), VehicleLocation, PlayerLocation, bHasPlayerLocation, 12);
		}
	}
}

void FPathFinderConsoleCommands::SetInputTrace(const TArray<FString>& Args)
{
	if (Args.Num() < 1)
	{
		const bool bInputTraceEnabled = InputTrace.IsValid() && InputTrace->IsEnabled();
		UE_LOG(LogPathFinder, Log, TEXT("Input trace is %s."), bInputTraceEnabled ? TEXT("enabled") : TEXT("disabled"));
		return;
	}

	int32 EnabledValue = 0;
	if (!LexTryParseString(EnabledValue, *Args[0]))
	{
		UE_LOG(LogPathFinder, Warning, TEXT("Usage: PathFinder.InputTrace <0|1>"));
		return;
	}

	if (!InputTrace.IsValid())
	{
		InputTrace = MakeUnique<FPathFinderInputTrace>();
	}

	InputTrace->SetEnabled(EnabledValue != 0);
	UE_LOG(LogPathFinder, Log, TEXT("ok"));
}

void FPathFinderConsoleCommands::ShowRouteMapStatusWithOutput(FOutputDevice& Output) const
{
	UWorld* World = ResolveWorld();
	if (World == nullptr)
	{
		WritePathFinderConsoleLine(&Output, TEXT("RouteMapStatus world=unavailable"));
		return;
	}

	UGameInstance* GameInstance = World->GetGameInstance();
	UPathFinderRouteMapSubsystem* RouteMapSubsystem = GameInstance != nullptr
		? GameInstance->GetSubsystem<UPathFinderRouteMapSubsystem>()
		: nullptr;
	if (RouteMapSubsystem == nullptr)
	{
		WritePathFinderConsoleLine(&Output, FString::Printf(TEXT("RouteMapStatus world=%s subsystem=unavailable"), *World->GetName()));
		return;
	}

	const FIntPoint RenderTargetSize = RouteMapSubsystem->GetRenderTargetSize();
	const FString RenderTargetText = RenderTargetSize == FIntPoint::ZeroValue
		? TEXT("absent")
		: FString::Printf(TEXT("%dx%d"), RenderTargetSize.X, RenderTargetSize.Y);
	WritePathFinderConsoleLine(&Output, FString::Printf(
		TEXT("RouteMapStatus world=%s visible=%s initialPopulationRequested=%s redrawPending=%s segments=%d points=%d pendingRefreshes=%d pendingRemovals=%d pendingDirtyTiles=%d pendingInitializationClears=%d pendingDiagnosticClears=%d renderTarget=%s"),
		*World->GetName(),
		*FormatPathFinderBool(RouteMapSubsystem->IsRouteLayerVisible()),
		*FormatPathFinderBool(RouteMapSubsystem->IsInitialPopulationRequested()),
		*FormatPathFinderBool(RouteMapSubsystem->IsRedrawPending()),
		RouteMapSubsystem->GetRouteSegmentCount(),
		RouteMapSubsystem->GetRoutePointCount(),
		RouteMapSubsystem->GetPendingRefreshCount(),
		RouteMapSubsystem->GetPendingRemovalCount(),
		RouteMapSubsystem->GetPendingDirtyTileCount(),
		RouteMapSubsystem->GetPendingInitializationTileClearCount(),
		RouteMapSubsystem->GetPendingDiagnosticTileClearCount(),
		*RenderTargetText));

	int32 LayerWidgetCount = 0;
	for (TObjectIterator<UPathFinderRouteMapLayerWidget> LayerWidgetIterator; LayerWidgetIterator; ++LayerWidgetIterator)
	{
		UPathFinderRouteMapLayerWidget* LayerWidget = *LayerWidgetIterator;
		if (!IsValid(LayerWidget) || LayerWidget->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || LayerWidget->GetWorld() != World)
		{
			continue;
		}

		++LayerWidgetCount;
		UPanelWidget* ParentWidget = LayerWidget->GetParent();
		WritePathFinderConsoleLine(&Output, FString::Printf(
			TEXT("  layer name=%s parent=%s umgIndex=%d slateIndex=%d parentChildren=%d visibility=%d visible=%s cached=%s inViewport=%s"),
			*LayerWidget->GetName(),
			ParentWidget != nullptr ? *ParentWidget->GetName() : TEXT("none"),
			ParentWidget != nullptr ? ParentWidget->GetChildIndex(LayerWidget) : INDEX_NONE,
			FindCachedSlateChildIndex(ParentWidget, LayerWidget),
			ParentWidget != nullptr ? ParentWidget->GetChildrenCount() : 0,
			static_cast<int32>(LayerWidget->GetVisibility()),
			*FormatPathFinderBool(LayerWidget->IsVisible()),
			*FormatPathFinderBool(LayerWidget->GetCachedWidget().IsValid()),
			*FormatPathFinderBool(LayerWidget->IsInViewport())));
	}

	int32 ToggleWidgetCount = 0;
	for (TObjectIterator<UPathFinderRouteMapToggleWidget> ToggleWidgetIterator; ToggleWidgetIterator; ++ToggleWidgetIterator)
	{
		UPathFinderRouteMapToggleWidget* ToggleWidget = *ToggleWidgetIterator;
		if (!IsValid(ToggleWidget) || ToggleWidget->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || ToggleWidget->GetWorld() != World)
		{
			continue;
		}

		++ToggleWidgetCount;
		UPanelWidget* ParentWidget = ToggleWidget->GetParent();
		WritePathFinderConsoleLine(&Output, FString::Printf(
			TEXT("  toggle name=%s parent=%s visibility=%d visible=%s cached=%s inViewport=%s"),
			*ToggleWidget->GetName(),
			ParentWidget != nullptr ? *ParentWidget->GetName() : TEXT("none"),
			static_cast<int32>(ToggleWidget->GetVisibility()),
			*FormatPathFinderBool(ToggleWidget->IsVisible()),
			*FormatPathFinderBool(ToggleWidget->GetCachedWidget().IsValid()),
			*FormatPathFinderBool(ToggleWidget->IsInViewport())));
	}

	WritePathFinderConsoleLine(&Output, FString::Printf(TEXT("RouteMapStatus widgets layers=%d toggles=%d"), LayerWidgetCount, ToggleWidgetCount));

	int32 VanillaMapWidgetCount = 0;
	for (TObjectIterator<UUserWidget> MapWidgetIterator; MapWidgetIterator; ++MapWidgetIterator)
	{
		UUserWidget* MapWidget = *MapWidgetIterator;
		if (!IsValid(MapWidget) || MapWidget->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || MapWidget->GetWorld() != World || MapWidget->GetClass()->GetName() != TEXT("Widget_Map_C"))
		{
			continue;
		}

		++VanillaMapWidgetCount;
		UWidget* MapTargetWidget = MapWidget->GetWidgetFromName(TEXT("mMap"));
		UPanelWidget* MapTargetPanel = Cast<UPanelWidget>(MapTargetWidget);
		UPanelWidget* MapTargetParent = MapTargetWidget != nullptr ? MapTargetWidget->GetParent() : nullptr;
		WritePathFinderConsoleLine(&Output, FString::Printf(
			TEXT("  vanillaMap name=%s cached=%s visible=%s mMapClass=%s mMapIsPanel=%s mMapAllowsMultiple=%s mMapParent=%s mMapParentClass=%s mMapUmgIndex=%d mMapSlateIndex=%d"),
			*MapWidget->GetName(),
			*FormatPathFinderBool(MapWidget->GetCachedWidget().IsValid()),
			*FormatPathFinderBool(MapWidget->IsVisible()),
			MapTargetWidget != nullptr ? *MapTargetWidget->GetClass()->GetName() : TEXT("none"),
			*FormatPathFinderBool(MapTargetPanel != nullptr),
			*FormatPathFinderBool(MapTargetPanel != nullptr && MapTargetPanel->CanHaveMultipleChildren()),
			MapTargetParent != nullptr ? *MapTargetParent->GetName() : TEXT("none"),
			MapTargetParent != nullptr ? *MapTargetParent->GetClass()->GetName() : TEXT("none"),
			MapTargetParent != nullptr ? MapTargetParent->GetChildIndex(MapTargetWidget) : INDEX_NONE,
			FindCachedSlateChildIndex(MapTargetParent, MapTargetWidget)));
	}
	WritePathFinderConsoleLine(&Output, FString::Printf(TEXT("RouteMapStatus vanillaMapWidgets=%d"), VanillaMapWidgetCount));
}

void FPathFinderConsoleCommands::ShowRouteMapAlphaStatusWithOutput(FOutputDevice& Output) const
{
	UWorld* World = ResolveWorld();
	UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
	UPathFinderRouteMapSubsystem* RouteMapSubsystem = GameInstance != nullptr
		? GameInstance->GetSubsystem<UPathFinderRouteMapSubsystem>()
		: nullptr;
	UCanvasRenderTarget2D* RenderTarget = RouteMapSubsystem != nullptr ? RouteMapSubsystem->AcquireRenderTarget() : nullptr;
	FTextureRenderTargetResource* RenderTargetResource = RenderTarget != nullptr
		? RenderTarget->GameThread_GetRenderTargetResource()
		: nullptr;
	if (RenderTargetResource == nullptr)
	{
		WritePathFinderConsoleLine(&Output, TEXT("RouteMapAlphaStatus renderTarget=unavailable"));
		return;
	}

	const int32 MaximumX = RenderTarget->SizeX - 1;
	const int32 MaximumY = RenderTarget->SizeY - 1;
	const TArray<FIntPoint> SamplePoints =
	{
		FIntPoint(0, 0),
		FIntPoint(MaximumX / 2, 0),
		FIntPoint(MaximumX, 0),
		FIntPoint(0, MaximumY / 2),
		FIntPoint(MaximumX / 2, MaximumY / 2),
		FIntPoint(MaximumX, MaximumY / 2),
		FIntPoint(0, MaximumY),
		FIntPoint(MaximumX / 2, MaximumY),
		FIntPoint(MaximumX, MaximumY)
	};

	FString SampleText;
	for (const FIntPoint& SamplePoint : SamplePoints)
	{
		FColor PixelColor;
		const bool bReadSucceeded = ReadRouteMapPixel(RenderTarget, SamplePoint, PixelColor);
		if (!SampleText.IsEmpty())
		{
			SampleText.Append(TEXT(" "));
		}
		SampleText.Append(bReadSucceeded
			? FString::Printf(TEXT("(%d,%d)=rgba(%d,%d,%d,%d)"), SamplePoint.X, SamplePoint.Y, PixelColor.R, PixelColor.G, PixelColor.B, PixelColor.A)
			: FString::Printf(TEXT("(%d,%d)=read-failed"), SamplePoint.X, SamplePoint.Y));
	}
	WritePathFinderConsoleLine(&Output, FString::Printf(TEXT("RouteMapAlphaStatus %s"), *SampleText));
}

void FPathFinderConsoleCommands::ShowRouteMapTileStatusWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const
{
	UPathFinderRouteMapSubsystem* RouteMapSubsystem = ResolveRouteMapSubsystem(ResolveWorld());
	int32 TileX = INDEX_NONE;
	int32 TileY = INDEX_NONE;
	int32 TileIndex = INDEX_NONE;
	if (Args.Num() != 2 || !TryParseRouteMapTileCoordinates(Args, 0, RouteMapSubsystem, TileX, TileY, TileIndex))
	{
		WritePathFinderConsoleLine(&Output, TEXT("Usage: PathFinder.RouteMapTileStatus <tileX> <tileY>"));
		return;
	}

	UCanvasRenderTarget2D* RenderTarget = RouteMapSubsystem->AcquireRenderTarget();
	const int32 TileCountPerAxis = RouteMapSubsystem->GetTileCountPerAxis();
	const int32 TileWidth = RenderTarget != nullptr ? RenderTarget->SizeX / TileCountPerAxis : 0;
	const FIntPoint CenterPixel(
		TileX * TileWidth + TileWidth / 2,
		TileY * TileWidth + TileWidth / 2);
	FColor PixelColor;
	const bool bReadSucceeded = ReadRouteMapPixel(RenderTarget, CenterPixel, PixelColor);
	WritePathFinderConsoleLine(&Output, bReadSucceeded
		? FString::Printf(
			TEXT("RouteMapTileStatus tile=(%d,%d) index=%d segments=%d center=(%d,%d) rgba=(%d,%d,%d,%d)"),
			TileX,
			TileY,
			TileIndex,
			RouteMapSubsystem->GetTileSegmentCount(TileIndex),
			CenterPixel.X,
			CenterPixel.Y,
			PixelColor.R,
			PixelColor.G,
			PixelColor.B,
			PixelColor.A)
		: FString::Printf(TEXT("RouteMapTileStatus tile=(%d,%d) index=%d read-failed"), TileX, TileY, TileIndex));
}

void FPathFinderConsoleCommands::SetRouteMapVisibilityWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const
{
	UWorld* World = ResolveWorld();
	UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
	UPathFinderRouteMapSubsystem* RouteMapSubsystem = GameInstance != nullptr
		? GameInstance->GetSubsystem<UPathFinderRouteMapSubsystem>()
		: nullptr;
	if (RouteMapSubsystem == nullptr || Args.Num() != 1)
	{
		WritePathFinderConsoleLine(&Output, TEXT("Usage: PathFinder.RouteMapVisibility <on|off|toggle>"));
		return;
	}

	if (Args[0].Equals(TEXT("toggle"), ESearchCase::IgnoreCase))
	{
		RouteMapSubsystem->ToggleRouteLayerVisibility();
	}
	else
	{
		bool bVisible = false;
		if (!TryParsePathFinderToggle(Args[0], bVisible))
		{
			WritePathFinderConsoleLine(&Output, TEXT("Usage: PathFinder.RouteMapVisibility <on|off|toggle>"));
			return;
		}
		RouteMapSubsystem->SetRouteLayerVisible(bVisible);
	}
	WritePathFinderConsoleLine(&Output, FString::Printf(TEXT("RouteMapVisibility visible=%s"), *FormatPathFinderBool(RouteMapSubsystem->IsRouteLayerVisible())));
}

void FPathFinderConsoleCommands::SetRouteMapLayerOpacityWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const
{
	float Opacity = 0.0f;
	if (Args.Num() != 1 || !LexTryParseString(Opacity, *Args[0]) || Opacity < 0.0f || Opacity > 1.0f)
	{
		WritePathFinderConsoleLine(&Output, TEXT("Usage: PathFinder.RouteMapLayerOpacity <0..1>"));
		return;
	}

	UWorld* World = ResolveWorld();
	int32 UpdatedLayerCount = 0;
	for (TObjectIterator<UPathFinderRouteMapLayerWidget> LayerWidgetIterator; LayerWidgetIterator; ++LayerWidgetIterator)
	{
		UPathFinderRouteMapLayerWidget* LayerWidget = *LayerWidgetIterator;
		if (IsValid(LayerWidget) &&
			!LayerWidget->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) &&
			LayerWidget->GetWorld() == World)
		{
			LayerWidget->SetRenderOpacity(Opacity);
			++UpdatedLayerCount;
		}
	}
	WritePathFinderConsoleLine(&Output, FString::Printf(TEXT("RouteMapLayerOpacity opacity=%.3f layers=%d"), Opacity, UpdatedLayerCount));
}

void FPathFinderConsoleCommands::SetRouteMapLayerOrderWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const
{
	const bool bPlaceAboveMap = Args.Num() == 1 && Args[0].Equals(TEXT("above-map"), ESearchCase::IgnoreCase);
	const bool bPlaceBelowMap = Args.Num() == 1 && Args[0].Equals(TEXT("below-map"), ESearchCase::IgnoreCase);
	const bool bPlaceAtTop = Args.Num() == 1 && Args[0].Equals(TEXT("top"), ESearchCase::IgnoreCase);
	if (!bPlaceAboveMap && !bPlaceBelowMap && !bPlaceAtTop)
	{
		WritePathFinderConsoleLine(&Output, TEXT("Usage: PathFinder.RouteMapLayerOrder <above-map|below-map|top>"));
		return;
	}

	UWorld* World = ResolveWorld();
	int32 UpdatedLayerCount = 0;
	for (TObjectIterator<UPathFinderRouteMapLayerWidget> LayerWidgetIterator; LayerWidgetIterator; ++LayerWidgetIterator)
	{
		UPathFinderRouteMapLayerWidget* LayerWidget = *LayerWidgetIterator;
		UPanelWidget* ParentWidget = IsValid(LayerWidget) && LayerWidget->GetWorld() == World ? LayerWidget->GetParent() : nullptr;
		if (ParentWidget == nullptr)
		{
			continue;
		}

		int32 VanillaMapIndex = INDEX_NONE;
		for (int32 ChildIndex = 0; ChildIndex < ParentWidget->GetChildrenCount(); ++ChildIndex)
		{
			UWidget* Child = ParentWidget->GetChildAt(ChildIndex);
			if (Child != nullptr && Child->GetName() == TEXT("mMap"))
			{
				VanillaMapIndex = ChildIndex;
				break;
			}
		}
		if (VanillaMapIndex == INDEX_NONE)
		{
			continue;
		}

		const int32 CurrentLayerIndex = ParentWidget->GetChildIndex(LayerWidget);
		const int32 DestinationIndex = bPlaceAtTop
			? ParentWidget->GetChildrenCount() - 1
			: bPlaceAboveMap
				? (CurrentLayerIndex < VanillaMapIndex ? VanillaMapIndex : VanillaMapIndex + 1)
				: (CurrentLayerIndex < VanillaMapIndex ? VanillaMapIndex - 1 : VanillaMapIndex);
		ParentWidget->ShiftChild(DestinationIndex, LayerWidget);
		++UpdatedLayerCount;
	}
	WritePathFinderConsoleLine(&Output, FString::Printf(
		TEXT("RouteMapLayerOrder order=%s layers=%d"),
		*Args[0].ToLower(),
		UpdatedLayerCount));
}

void FPathFinderConsoleCommands::ClearRouteMapWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const
{
	FLinearColor ClearColor;
	if (Args.Num() != 1 || !TryParseRouteMapClearColor(Args[0], ClearColor))
	{
		WritePathFinderConsoleLine(&Output, TEXT("Usage: PathFinder.RouteMapClear <transparent|black|magenta>"));
		return;
	}

	UWorld* World = ResolveWorld();
	UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
	UPathFinderRouteMapSubsystem* RouteMapSubsystem = GameInstance != nullptr
		? GameInstance->GetSubsystem<UPathFinderRouteMapSubsystem>()
		: nullptr;
	UCanvasRenderTarget2D* RenderTarget = RouteMapSubsystem != nullptr ? RouteMapSubsystem->AcquireRenderTarget() : nullptr;
	if (World == nullptr || RenderTarget == nullptr)
	{
		WritePathFinderConsoleLine(&Output, TEXT("RouteMapClear renderTarget=unavailable"));
		return;
	}

	UKismetRenderingLibrary::ClearRenderTarget2D(World, RenderTarget, ClearColor);
	WritePathFinderConsoleLine(&Output, FString::Printf(TEXT("RouteMapClear color=%s"), *Args[0].ToLower()));
}

void FPathFinderConsoleCommands::ClearRouteMapTileWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const
{
	UPathFinderRouteMapSubsystem* RouteMapSubsystem = ResolveRouteMapSubsystem(ResolveWorld());
	int32 TileX = INDEX_NONE;
	int32 TileY = INDEX_NONE;
	int32 TileIndex = INDEX_NONE;
	FLinearColor ClearColor;
	if (Args.Num() != 3 ||
		!TryParseRouteMapTileCoordinates(Args, 0, RouteMapSubsystem, TileX, TileY, TileIndex) ||
		!TryParseRouteMapClearColor(Args[2], ClearColor))
	{
		WritePathFinderConsoleLine(&Output, TEXT("Usage: PathFinder.RouteMapClearTile <tileX> <tileY> <transparent|black|magenta>"));
		return;
	}

	if (RouteMapSubsystem->AcquireRenderTarget() == nullptr)
	{
		WritePathFinderConsoleLine(&Output, TEXT("RouteMapClearTile renderTarget=unavailable"));
		return;
	}
	RouteMapSubsystem->RequestTileClear(TileIndex, ClearColor);
	WritePathFinderConsoleLine(&Output, FString::Printf(
		TEXT("RouteMapClearTile tile=(%d,%d) color=%s queuedDiagnosticClears=%d"),
		TileX,
		TileY,
		*Args[2].ToLower(),
		RouteMapSubsystem->GetPendingDiagnosticTileClearCount()));
}

void FPathFinderConsoleCommands::ClearUnoccupiedRouteMapTilesWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const
{
	FLinearColor ClearColor;
	if (Args.Num() != 1 || !TryParseRouteMapClearColor(Args[0], ClearColor))
	{
		WritePathFinderConsoleLine(&Output, TEXT("Usage: PathFinder.RouteMapClearUnoccupied <transparent|black|magenta>"));
		return;
	}

	UWorld* World = ResolveWorld();
	UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
	UPathFinderRouteMapSubsystem* RouteMapSubsystem = GameInstance != nullptr
		? GameInstance->GetSubsystem<UPathFinderRouteMapSubsystem>()
		: nullptr;
	if (RouteMapSubsystem == nullptr || RouteMapSubsystem->AcquireRenderTarget() == nullptr)
	{
		WritePathFinderConsoleLine(&Output, TEXT("RouteMapClearUnoccupied renderTarget=unavailable"));
		return;
	}

	RouteMapSubsystem->RequestUnoccupiedTileClear(ClearColor);
	WritePathFinderConsoleLine(&Output, FString::Printf(
		TEXT("RouteMapClearUnoccupied color=%s queuedTiles=%d"),
		*Args[0].ToLower(),
		RouteMapSubsystem->GetPendingDiagnosticTileClearCount()));
}

void FPathFinderConsoleCommands::RedrawRouteMapTileWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const
{
	UPathFinderRouteMapSubsystem* RouteMapSubsystem = ResolveRouteMapSubsystem(ResolveWorld());
	int32 TileX = INDEX_NONE;
	int32 TileY = INDEX_NONE;
	int32 TileIndex = INDEX_NONE;
	if (Args.Num() != 2 || !TryParseRouteMapTileCoordinates(Args, 0, RouteMapSubsystem, TileX, TileY, TileIndex))
	{
		WritePathFinderConsoleLine(&Output, TEXT("Usage: PathFinder.RouteMapRedrawTile <tileX> <tileY>"));
		return;
	}

	if (RouteMapSubsystem->AcquireRenderTarget() == nullptr)
	{
		WritePathFinderConsoleLine(&Output, TEXT("RouteMapRedrawTile renderTarget=unavailable"));
		return;
	}
	RouteMapSubsystem->RequestTileRedraw(TileIndex);
	WritePathFinderConsoleLine(&Output, FString::Printf(
		TEXT("RouteMapRedrawTile tile=(%d,%d) queuedDirtyTiles=%d"),
		TileX,
		TileY,
		RouteMapSubsystem->GetPendingDirtyTileCount()));
}

void FPathFinderConsoleCommands::RedrawOccupiedRouteMapTilesWithOutput(FOutputDevice& Output) const
{
	UWorld* World = ResolveWorld();
	UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
	UPathFinderRouteMapSubsystem* RouteMapSubsystem = GameInstance != nullptr
		? GameInstance->GetSubsystem<UPathFinderRouteMapSubsystem>()
		: nullptr;
	if (RouteMapSubsystem == nullptr || RouteMapSubsystem->AcquireRenderTarget() == nullptr)
	{
		WritePathFinderConsoleLine(&Output, TEXT("RouteMapRedrawOccupied renderTarget=unavailable"));
		return;
	}

	RouteMapSubsystem->RequestOccupiedTileRedraw();
	WritePathFinderConsoleLine(&Output, FString::Printf(
		TEXT("RouteMapRedrawOccupied queuedTiles=%d"),
		RouteMapSubsystem->GetPendingDirtyTileCount()));
}

void FPathFinderConsoleCommands::ToggleMapWithOutput(FOutputDevice& Output) const
{
	UWorld* World = ResolveWorld();
	AFGPlayerController* PlayerController = World != nullptr
		? Cast<AFGPlayerController>(World->GetFirstPlayerController())
		: nullptr;
	if (PlayerController == nullptr)
	{
		WritePathFinderConsoleLine(&Output, TEXT("Cannot toggle map: local player controller unavailable."));
		return;
	}

	UFunction* ToggleMapFunction = PlayerController->FindFunction(TEXT("ToggleMap"));
	if (ToggleMapFunction == nullptr)
	{
		WritePathFinderConsoleLine(&Output, TEXT("Cannot toggle map: ToggleMap function unavailable."));
		return;
	}

	PlayerController->ProcessEvent(ToggleMapFunction, nullptr);
	WritePathFinderConsoleLine(&Output, TEXT("Map toggled."));
}

void FPathFinderConsoleCommands::Clear()
{
	StopStationVehicleTracker();
	StopVehicleTracing();
	UE_LOG(LogPathFinder, Log, TEXT("PathFinder debug state cleared."));
}

void FPathFinderConsoleCommands::ClearWithOutput(FOutputDevice& Output)
{
	Clear();
	WritePathFinderConsoleLine(&Output, TEXT("PathFinder debug state cleared."));
}
