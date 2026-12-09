#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "PathFinderVehicleLocatorComponent.generated.h"

class AController;
class AFGActorRepresentationManager;
class AFGWheeledVehicleIdentifier;
class AFGWheeledVehicle;
class AFGDockingStationIdentifier;
class UFGActorRepresentation;
class UNiagaraComponent;

/** Local controller-owned vehicle markers that survive equipment holstering. */
UCLASS()
class UPathFinderVehicleLocatorComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UPathFinderVehicleLocatorComponent();
	static UPathFinderVehicleLocatorComponent* Find(AController* Controller);
	static UPathFinderVehicleLocatorComponent* GetOrCreate(AController* Controller);
	// Called by the module's native representation and vehicle removal hooks.
	static void NotifyMovement(UFGActorRepresentation* Representation, const FVector& Location);
	static void NotifyReplicatedMovement(UFGActorRepresentation* Representation, const FVector& Location);
	static void NotifyVehicleMovement(AFGWheeledVehicle* Vehicle);
	static bool ResolveMarkerPosition(const FVector* VehiclePosition, const FVector* ReplicatedPosition, FVector& OutPosition);
	static bool ShouldAttachMarker(bool bHasVehicle, bool bSimulated, bool bHasRoot);
	static void NotifyVehicleRemoved(AFGWheeledVehicleIdentifier* Vehicle);
	static bool RouteMatches(const TArray<FGuid>& Route, const FGuid& StationGuid);
	// Selects the current fleet in batches; route changes do not refresh the selection.
	// Selecting the same station again clears it; selecting another replaces it.
	void SelectStation(const FGuid& StationGuid, TFunction<void(bool)> Completion = {});
	void SelectVehicle(AFGWheeledVehicleIdentifier* Vehicle, TFunction<void(bool)> Completion);
	bool IsStationSelected(const FGuid& StationGuid) const { return SelectedStation == StationGuid; }
	void CancelPendingCompletion();
	void ClearSelection();
	void WriteDiagnostics(FOutputDevice& Output) const;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;

private:
	struct FMarker;
	UFUNCTION() void OnRepresentationAdded(UFGActorRepresentation* Representation);
	UFUNCTION() void OnRepresentationRemoved(UFGActorRepresentation* Representation);
	void AddMarker(UFGActorRepresentation* Representation, AFGWheeledVehicleIdentifier* Vehicle);
	bool SpawnMarker(const FVector& Position, AFGWheeledVehicleIdentifier* Vehicle, FMarker& OutMarker);
	void RemoveMarker(UFGActorRepresentation* Representation);
	UFUNCTION() void OnStationDestroyed(AActor* StationActor);
	static TArray<TWeakObjectPtr<UPathFinderVehicleLocatorComponent>> ActiveLocators;
	static TMap<TWeakObjectPtr<UFGActorRepresentation>, FVector> ReplicatedPositions;
	TWeakObjectPtr<AFGActorRepresentationManager> RepresentationManager;
	TSet<TWeakObjectPtr<AFGWheeledVehicleIdentifier>> SelectedVehicles;
	TMap<TWeakObjectPtr<UFGActorRepresentation>, TWeakObjectPtr<AFGWheeledVehicleIdentifier>> SelectedRepresentations;
	TArray<TWeakObjectPtr<AFGWheeledVehicleIdentifier>> PendingVehicles;
	TArray<FGuid> PendingStationGuids;
	TWeakObjectPtr<AFGWheeledVehicleIdentifier> SelectedVehicle;
	TFunction<void(bool)> PendingCompletion;
	struct FMarker
	{
		TWeakObjectPtr<UNiagaraComponent> Effect;
		TWeakObjectPtr<AActor> MarkerActor;
		TWeakObjectPtr<class UStaticMeshComponent> Column;
		TWeakObjectPtr<class USceneComponent> Anchor;
		TWeakObjectPtr<AFGWheeledVehicleIdentifier> Vehicle;
	};
	void UpdateMarker(FMarker& Marker, const FVector& Position);
	TMap<TWeakObjectPtr<UFGActorRepresentation>, FMarker> Markers;
	TMap<TWeakObjectPtr<AFGDockingStationIdentifier>, FMarker> StationMarkers;
	FGuid SelectedStation;
	int32 PendingIndex = 0;
	void DisposeMarker(FMarker& Marker);
};
