#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "PathFinderVehicleTracingMode.h"

namespace PathFinder::Console
{
	class FPathFinderConsoleCommands;
}

class AFGWheeledVehicleIdentifier;
class AFGVehiclePathSegment;
class UWorld;

class PATHFINDER_API FPathFinderModule final : public IModuleInterface
{
public:
	virtual ~FPathFinderModule() override;

	static FPathFinderModule& Get();

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	bool SetVehicleTracingMode(PathFinder::RouteOverlay::EPathFinderVehicleTracingMode Mode, UWorld* World);
	bool SetNetworkTrafficUnlimitedRange(bool bUnlimited, UWorld* World);
	void NotifyVehicleRouteChanged(AFGWheeledVehicleIdentifier* VehicleIdentifier);
	void NotifyVehicleRemoved(AFGWheeledVehicleIdentifier* VehicleIdentifier);
	void NotifyVehicleSegmentChanged(AFGWheeledVehicleIdentifier* VehicleIdentifier, const FGuid& FromPathNodeGuid, const FGuid& ToPathNodeGuid);
	void NotifyVehiclePathSegmentChanged(AFGVehiclePathSegment* SegmentActor);
	void NotifyVehiclePathSegmentRemoved(AFGVehiclePathSegment* SegmentActor);

private:
	FDelegateHandle MapLayerOrderHandle;
	TUniquePtr<PathFinder::Console::FPathFinderConsoleCommands> ConsoleCommands;
};
