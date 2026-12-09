#include "PathFinderModule.h"
#include "PathFinderVehicleLocatorComponent.h"
#include "FGActorRepresentation.h"
#include "Representation/FGWheeledVehicleRepresentation.h"
#include "WheeledVehicles/FGVehicleAutopilotComponent.h"
#include "WheeledVehicles/FGWheeledVehicle.h"

#include "FGPlayerController.h"
#include "UI/FGMapWidget.h"
#include "Blueprint/UserWidget.h"
#include "Modules/ModuleManager.h"
#include "Patching/NativeHookManager.h"
#include "PathFinderConsoleCommands.h"
#include "PathFinderRouteMapSubsystem.h"
#include "PathFinderRouteMapLayerWidget.h"
#include "Shared/SatisfactoryMapLayerOrder.h"
#include "PathFinderRouteMapToggleWidget.h"
#include "PathFinderMapLayoutApplied.h"
#include "Engine/Engine.h"

using namespace PathFinder::Console;
using namespace PathFinder::RouteMap;
#include "PathFinderRouteOverlayRenderer.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UI/FGGameUI.h"
#include "WheeledVehicles/FGVehiclePathSegment.h"
#include "WheeledVehicles/FGVehicleSubsystem.h"
#include "WheeledVehicles/FGWheeledVehicleIdentifier.h"

DEFINE_LOG_CATEGORY_STATIC(LogPathFinderModule, Log, All);

namespace PathFinder::Module
{
	FPathFinderModule* ResolvePathFinderModule()
	{
		return FModuleManager::GetModulePtr<FPathFinderModule>(TEXT("PathFinder"));
	}

	UPathFinderRouteMapSubsystem* ResolveRouteMapSubsystem(const UObject* WorldContextObject)
	{
		UWorld* World = WorldContextObject != nullptr ? WorldContextObject->GetWorld() : nullptr;
		UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
		return GameInstance != nullptr
			? GameInstance->GetSubsystem<UPathFinderRouteMapSubsystem>()
			: nullptr;
	}

	void RequestPathSegmentRefresh(AFGVehiclePathSegment* PathSegment)
	{
		UPathFinderRouteMapSubsystem* RouteMapSubsystem = ResolveRouteMapSubsystem(PathSegment);
		if (RouteMapSubsystem != nullptr)
		{
			RouteMapSubsystem->RequestPathSegmentRefresh(PathSegment);
		}
	}

	void RequestPathSegmentRemoval(AFGVehiclePathSegment* PathSegment)
	{
		UPathFinderRouteMapSubsystem* RouteMapSubsystem = ResolveRouteMapSubsystem(PathSegment);
		if (RouteMapSubsystem != nullptr)
		{
			RouteMapSubsystem->RequestPathSegmentRemoval(PathSegment);
		}
	}

	void RequestVehicleRouteRefresh(AFGWheeledVehicleIdentifier* VehicleIdentifier)
	{
		UPathFinderRouteMapSubsystem* RouteMapSubsystem = ResolveRouteMapSubsystem(VehicleIdentifier);
		if (RouteMapSubsystem != nullptr)
		{
			RouteMapSubsystem->RequestVehicleRouteRefresh(VehicleIdentifier);
		}
	}

	void RequestVehicleRemoval(AFGVehicleSubsystem* VehicleSubsystem, AFGWheeledVehicleIdentifier* VehicleIdentifier)
	{
		UPathFinderRouteMapSubsystem* RouteMapSubsystem = ResolveRouteMapSubsystem(VehicleSubsystem);
		if (RouteMapSubsystem != nullptr)
		{
			RouteMapSubsystem->RequestVehicleRemoval(VehicleIdentifier);
		}
	}

	void RegisterRouteMapInvalidationHooks()
	{
		SUBSCRIBE_METHOD_AFTER(AFGVehicleSubsystem::AddPathSegment, [](AFGVehicleSubsystem* Self, AFGVehiclePathSegment* PathSegment)
		{
			(void)Self;
			RequestPathSegmentRefresh(PathSegment);
			if (FPathFinderModule* PathFinderModule = ResolvePathFinderModule())
			{
				PathFinderModule->NotifyVehiclePathSegmentChanged(PathSegment);
			}
		});
		SUBSCRIBE_METHOD(AFGVehicleSubsystem::RemovePathSegment, [](auto& Scope, AFGVehicleSubsystem* Self, AFGVehiclePathSegment* PathSegment)
		{
			(void)Scope;
			(void)Self;
			RequestPathSegmentRemoval(PathSegment);
			if (FPathFinderModule* PathFinderModule = ResolvePathFinderModule())
			{
				PathFinderModule->NotifyVehiclePathSegmentRemoved(PathSegment);
			}
		});
		SUBSCRIBE_METHOD_AFTER(AFGVehiclePathSegment::SetSplinePointsAndValidatePath, [](AFGVehiclePathSegment* Self, const TArray<FSplinePointData>& SplinePointData)
		{
			(void)SplinePointData;
			RequestPathSegmentRefresh(Self);
			if (FPathFinderModule* PathFinderModule = ResolvePathFinderModule())
			{
				PathFinderModule->NotifyVehiclePathSegmentChanged(Self);
			}
		});
		SUBSCRIBE_METHOD_AFTER(AFGWheeledVehicleIdentifier::SetVehicleRoute, [](AFGWheeledVehicleIdentifier* Self, const TArray<FGuid>& NewVehicleRoute)
		{
			(void)NewVehicleRoute;
			RequestVehicleRouteRefresh(Self);
			if (FPathFinderModule* PathFinderModule = ResolvePathFinderModule())
			{
				PathFinderModule->NotifyVehicleRouteChanged(Self);
			}
		});
		SUBSCRIBE_METHOD_AFTER(AFGWheeledVehicleIdentifier::SetCurrentVehicleSegment, [](AFGWheeledVehicleIdentifier* Self, const FGuid& FromPathNodeGuid, const FGuid& ToPathNodeGuid)
		{
			if (FPathFinderModule* PathFinderModule = ResolvePathFinderModule())
			{
				PathFinderModule->NotifyVehicleSegmentChanged(Self, FromPathNodeGuid, ToPathNodeGuid);
			}
		});
		SUBSCRIBE_METHOD_AFTER(AFGVehicleSubsystem::AddVehicle, [](AFGVehicleSubsystem* Self, AFGWheeledVehicleIdentifier* VehicleIdentifier)
		{
			(void)Self;
			RequestVehicleRouteRefresh(VehicleIdentifier);
			if (FPathFinderModule* PathFinderModule = ResolvePathFinderModule())
			{
				PathFinderModule->NotifyVehicleRouteChanged(VehicleIdentifier);
			}
		});
		SUBSCRIBE_METHOD_AFTER(AFGVehicleSubsystem::RemoveVehicle, [](AFGVehicleSubsystem* Self, AFGWheeledVehicleIdentifier* VehicleIdentifier)
		{
			UPathFinderVehicleLocatorComponent::NotifyVehicleRemoved(VehicleIdentifier);
			RequestVehicleRemoval(Self, VehicleIdentifier);
			if (FPathFinderModule* PathFinderModule = ResolvePathFinderModule())
			{
				PathFinderModule->NotifyVehicleRemoved(VehicleIdentifier);
			}
		});
	}

}

using namespace PathFinder::Module;

FPathFinderModule::~FPathFinderModule() = default;

FPathFinderModule& FPathFinderModule::Get()
{
	return FModuleManager::LoadModuleChecked<FPathFinderModule>(TEXT("PathFinder"));
}

void FPathFinderModule::StartupModule()
{
#if !WITH_EDITOR
	if (GIsClient && !IsRunningDedicatedServer())
	{
		MapLayerOrderHandle = SatisfactoryMapLayout::Install(UPathFinderMapLayoutApplied::StaticClass(),
			[](UUserWidget* Container) { UPathFinderRouteMapToggleWidget::AttachToMapContainer(Container); });
	}
	RegisterRouteMapInvalidationHooks();
	SUBSCRIBE_METHOD_VIRTUAL_AFTER(UFGActorRepresentation::UpdateActorLocationAndRotation, GetMutableDefault<UFGWheeledVehicleRepresentation>(), [](UFGActorRepresentation* Self)
	{
		UPathFinderVehicleLocatorComponent::NotifyMovement(Self, Self->GetActorLocation());
	});
	SUBSCRIBE_METHOD_VIRTUAL_AFTER(UFGActorRepresentation::UpdateActorLocationAndRotationFromReplication, GetMutableDefault<UFGWheeledVehicleRepresentation>(), [](UFGActorRepresentation* Self, const FVector& Location, const FRotator& Rotation)
	{
		(void)Rotation;
		UPathFinderVehicleLocatorComponent::NotifyReplicatedMovement(Self, Location);
	});
	SUBSCRIBE_METHOD_AFTER(UFGVehicleAutopilotComponent::PostTickAutopilotComponent_GameThread, [](UFGVehicleAutopilotComponent* Self, const FVehicleAutopilotComponentSimData& SimData)
	{
		(void)SimData;
		UPathFinderVehicleLocatorComponent::NotifyVehicleMovement(Cast<AFGWheeledVehicle>(Self->GetOwner()));
	});
	SUBSCRIBE_METHOD_VIRTUAL_AFTER(AFGWheeledVehicle::OnIsSimulatedChanged, GetMutableDefault<AFGWheeledVehicle>(), [](AFGWheeledVehicle* Self)
	{
		UPathFinderVehicleLocatorComponent::NotifyVehicleMovement(Self);
	});
	SUBSCRIBE_METHOD_VIRTUAL_AFTER(UUserWidget::Initialize, GetMutableDefault<UFGMapWidget>(), [](const bool& bInitialized, UUserWidget* Self)
	{
		if (bInitialized && Cast<UFGMapWidget>(Self) != nullptr)
		{
			UPathFinderRouteMapLayerWidget::AttachToMapWidget(Self);
		}
	});
	FString PathFinderContentPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("Mods/PathFinder2/Content/")));
	FPaths::MakeStandardFilename(PathFinderContentPath);
	if (!PathFinderContentPath.EndsWith(TEXT("/")))
	{
		PathFinderContentPath += TEXT("/");
	}
	FPackageName::RegisterMountPoint(TEXT("/PathFinder2/"), PathFinderContentPath);
	UE_LOG(LogPathFinderModule, Log, TEXT("PathFinder content mount registered: root=/PathFinder2/ path=%s"), *PathFinderContentPath);
	UE_LOG(LogPathFinderModule, Log, TEXT("%s"), *PathFinder::RouteOverlay::FPathFinderRouteOverlayRenderer::DescribeRouteOverlayMaterialProbe());
#endif
	ConsoleCommands = MakeUnique<FPathFinderConsoleCommands>();
	ConsoleCommands->Register();
}

void FPathFinderModule::ShutdownModule()
{
#if !WITH_EDITOR
	if (MapLayerOrderHandle.IsValid())
	{
		SatisfactoryMapLayout::Uninstall(MapLayerOrderHandle);
		MapLayerOrderHandle.Reset();
	}
#endif
	if (ConsoleCommands.IsValid())
	{
		ConsoleCommands->Unregister();
		ConsoleCommands.Reset();
	}
}

bool FPathFinderModule::SetVehicleTracingMode(const PathFinder::RouteOverlay::EPathFinderVehicleTracingMode Mode, UWorld* World)
{
	if (!ConsoleCommands.IsValid())
	{
		UE_LOG(LogPathFinderModule, Warning, TEXT("Cannot set vehicle tracing mode because the PathFinder tracing controller is unavailable."));
		return false;
	}

	ConsoleCommands->SetVehicleTracingMode(Mode, World);
	return true;
}

bool FPathFinderModule::SetNetworkTrafficUnlimitedRange(bool bUnlimited, UWorld* World)
{
	return ConsoleCommands.IsValid() && ConsoleCommands->SetNetworkTrafficUnlimitedRange(bUnlimited, World);
}

void FPathFinderModule::NotifyVehicleRouteChanged(AFGWheeledVehicleIdentifier* VehicleIdentifier)
{
	if (ConsoleCommands.IsValid())
	{
		ConsoleCommands->NotifyVehicleRouteChanged(VehicleIdentifier);
	}
}

void FPathFinderModule::NotifyVehicleRemoved(AFGWheeledVehicleIdentifier* VehicleIdentifier)
{
	if (ConsoleCommands.IsValid())
	{
		ConsoleCommands->NotifyVehicleRemoved(VehicleIdentifier);
	}
}

void FPathFinderModule::NotifyVehicleSegmentChanged(AFGWheeledVehicleIdentifier* VehicleIdentifier, const FGuid& FromPathNodeGuid, const FGuid& ToPathNodeGuid)
{
	if (ConsoleCommands.IsValid())
	{
		ConsoleCommands->NotifyVehicleSegmentChanged(VehicleIdentifier, FromPathNodeGuid, ToPathNodeGuid);
	}
}

void FPathFinderModule::NotifyVehiclePathSegmentChanged(AFGVehiclePathSegment* SegmentActor)
{
	if (ConsoleCommands.IsValid())
	{
		ConsoleCommands->NotifyVehiclePathSegmentChanged(SegmentActor);
	}
}

void FPathFinderModule::NotifyVehiclePathSegmentRemoved(AFGVehiclePathSegment* SegmentActor)
{
	if (ConsoleCommands.IsValid())
	{
		ConsoleCommands->NotifyVehiclePathSegmentRemoved(SegmentActor);
	}
}

IMPLEMENT_MODULE(FPathFinderModule, PathFinder)
