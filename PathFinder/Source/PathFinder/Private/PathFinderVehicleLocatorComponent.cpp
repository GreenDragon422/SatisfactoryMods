#include "PathFinderVehicleLocatorComponent.h"

#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraRibbonRendererProperties.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "FGActorRepresentation.h"
#include "FGActorRepresentationManager.h"
#include "FGMapCompassSettings.h"
#include "FGPlayerState.h"
#include "HAL/PlatformTime.h"
#include "Misc/OutputDevice.h"
#include "GameFramework/Controller.h"
#include "WheeledVehicles/FGVehicleSubsystem.h"
#include "WheeledVehicles/FGWheeledVehicleIdentifier.h"
#include "WheeledVehicles/FGWheeledVehicle.h"
#include "WheeledVehicles/FGDockingStationIdentifier.h"

DEFINE_LOG_CATEGORY_STATIC(LogPathFinderVehicleLocator, Log, All);
TArray<TWeakObjectPtr<UPathFinderVehicleLocatorComponent>> UPathFinderVehicleLocatorComponent::ActiveLocators;
TMap<TWeakObjectPtr<UFGActorRepresentation>, FVector> UPathFinderVehicleLocatorComponent::ReplicatedPositions;

UPathFinderVehicleLocatorComponent::UPathFinderVehicleLocatorComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

UPathFinderVehicleLocatorComponent* UPathFinderVehicleLocatorComponent::Find(AController* Controller)
{
	return IsValid(Controller) ? Controller->FindComponentByClass<UPathFinderVehicleLocatorComponent>() : nullptr;
}

void UPathFinderVehicleLocatorComponent::WriteDiagnostics(FOutputDevice& Output) const
{
	Output.Logf(TEXT("Locator: station=%s pending=%d/%d selected=%d markers=%d registered=%d tick=%d"),
		*SelectedStation.ToString(), PendingIndex, PendingVehicles.Num(), SelectedVehicles.Num(), Markers.Num(), IsRegistered(), IsComponentTickEnabled());
	int32 Count = 0;
	for (const auto& WeakVehicle : SelectedVehicles)
	{
		if (Count++ >= 8) { Output.Logf(TEXT("Locator: additional selected vehicles omitted")); break; }
		AFGWheeledVehicleIdentifier* Vehicle = WeakVehicle.Get();
		Output.Logf(TEXT("Locator selected: id=%s position=%s"), *GetNameSafe(Vehicle),
			IsValid(Vehicle) ? *Vehicle->GetRealActorLocation().ToString() : TEXT("missing"));
	}
	Count = 0;
	for (const auto& Pair : Markers)
	{
		if (Count++ >= 8) { Output.Logf(TEXT("Locator: additional markers omitted")); break; }
		UNiagaraComponent* Marker = Pair.Value.Effect.Get();
		AFGWheeledVehicleIdentifier* Vehicle = Pair.Value.Vehicle.Get();
		Output.Logf(TEXT("Locator marker: component=%s representation=%s vehicle=%s vehiclePosition=%s valid=%d registered=%d active=%d visible=%d hidden=%d effect=%s location=%s"),
			*GetNameSafe(Marker), *GetNameSafe(Pair.Key.Get()), *GetNameSafe(Vehicle),
			IsValid(Vehicle) ? *Vehicle->GetRealActorLocation().ToString() : TEXT("missing"), IsValid(Marker),
			IsValid(Marker) && Marker->IsRegistered(), IsValid(Marker) && Marker->IsActive(), IsValid(Marker) && Marker->IsVisible(), IsValid(Marker) && Marker->bHiddenInGame,
			*GetNameSafe(IsValid(Marker) ? Marker->GetAsset() : nullptr),
			IsValid(Marker) ? *Marker->GetComponentLocation().ToString() : TEXT("missing"));
		UStaticMeshComponent* Column = Pair.Value.Column.Get();
		Output.Logf(TEXT("Locator column: component=%s valid=%d registered=%d visible=%d owner=%s ownerHidden=%d material=%s location=%s"),
			*GetNameSafe(Column), IsValid(Column), IsValid(Column) && Column->IsRegistered(),
			IsValid(Column) && Column->IsVisible(), *GetNameSafe(IsValid(Column) ? Column->GetOwner() : nullptr),
			IsValid(Column) && IsValid(Column->GetOwner()) && Column->GetOwner()->IsHidden(), *GetNameSafe(IsValid(Column) ? Column->GetMaterial(0) : nullptr),
			IsValid(Column) ? *Column->GetComponentLocation().ToString() : TEXT("missing"));
	}
}

UPathFinderVehicleLocatorComponent* UPathFinderVehicleLocatorComponent::GetOrCreate(AController* Controller)
{
	if (!IsValid(Controller) || !Controller->IsLocalController()) return nullptr;
	if (UPathFinderVehicleLocatorComponent* Existing = Find(Controller)) return Existing;
	UPathFinderVehicleLocatorComponent* Locator = NewObject<UPathFinderVehicleLocatorComponent>(Controller);
	Controller->AddInstanceComponent(Locator);
	Locator->RegisterComponent();
	return Locator;
}

void UPathFinderVehicleLocatorComponent::BeginPlay()
{
	Super::BeginPlay();
	ActiveLocators.Add(this);
}

void UPathFinderVehicleLocatorComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	ClearSelection();
	if (AFGActorRepresentationManager* Manager = RepresentationManager.Get())
	{
		Manager->mOnActorRepresentationAdded.RemoveDynamic(this, &UPathFinderVehicleLocatorComponent::OnRepresentationAdded);
		Manager->mOnActorRepresentationRemoved.RemoveDynamic(this, &UPathFinderVehicleLocatorComponent::OnRepresentationRemoved);
	}
	ActiveLocators.Remove(this);
	Super::EndPlay(Reason);
}

void UPathFinderVehicleLocatorComponent::ClearSelection()
{
	CancelPendingCompletion();
	SetComponentTickEnabled(false);
	SelectedStation.Invalidate();
	PendingVehicles.Reset();
	PendingStationGuids.Reset();
	PendingIndex = 0;
	SelectedVehicles.Reset();
	SelectedVehicle.Reset();
	SelectedRepresentations.Reset();
	for (auto& Pair : Markers) DisposeMarker(Pair.Value);
	Markers.Reset();
	for (auto& Pair : StationMarkers)
	{
		if (AFGDockingStationIdentifier* Station = Pair.Key.Get()) Station->OnDestroyed.RemoveDynamic(this, &UPathFinderVehicleLocatorComponent::OnStationDestroyed);
		DisposeMarker(Pair.Value);
	}
	StationMarkers.Reset();
}

void UPathFinderVehicleLocatorComponent::CancelPendingCompletion()
{
	PendingCompletion = {};
}

void UPathFinderVehicleLocatorComponent::SelectStation(const FGuid& StationGuid, TFunction<void(bool)> Completion)
{
	for (auto It = ReplicatedPositions.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid()) It.RemoveCurrent();
	}
	const bool bClear = SelectedStation == StationGuid;
	ClearSelection();
	if (bClear || !StationGuid.IsValid())
	{
		if (Completion) Completion(bClear && StationGuid.IsValid());
		return;
	}
	if (!RepresentationManager.IsValid())
	{
		RepresentationManager = AFGActorRepresentationManager::Get(GetWorld());
		if (AFGActorRepresentationManager* Manager = RepresentationManager.Get())
		{
			Manager->mOnActorRepresentationAdded.AddDynamic(this, &UPathFinderVehicleLocatorComponent::OnRepresentationAdded);
			Manager->mOnActorRepresentationRemoved.AddDynamic(this, &UPathFinderVehicleLocatorComponent::OnRepresentationRemoved);
		}
	}
	AFGVehicleSubsystem* Vehicles = AFGVehicleSubsystem::Get(GetWorld());
	if (!IsValid(Vehicles) || !RepresentationManager.IsValid())
	{
		UE_LOG(LogPathFinderVehicleLocator, Warning, TEXT("Vehicle locator: vehicle or representation manager unavailable"));
		if (Completion) Completion(false);
		return;
	}
	SelectedStation = StationGuid;
	for (AFGWheeledVehicleIdentifier* Vehicle : Vehicles->GetAllVehicles())
	{
		if (IsValid(Vehicle)) PendingVehicles.Add(Vehicle);
	}
	if (PendingVehicles.IsEmpty())
	{
		if (Completion) Completion(false);
		return;
	}
	PendingCompletion = MoveTemp(Completion);
	SetComponentTickEnabled(true);
}

void UPathFinderVehicleLocatorComponent::SelectVehicle(AFGWheeledVehicleIdentifier* Vehicle, TFunction<void(bool)> Completion)
{
	const bool bClear = SelectedVehicle.Get() == Vehicle && IsValid(Vehicle);
	ClearSelection();
	if (bClear || !IsValid(Vehicle))
	{
		if (Completion) Completion(bClear);
		return;
	}
	AFGVehicleSubsystem* Vehicles = AFGVehicleSubsystem::Get(GetWorld());
	if (!IsValid(Vehicles))
	{
		UE_LOG(LogPathFinderVehicleLocator, Warning, TEXT("Vehicle locator: vehicle subsystem unavailable"));
		if (Completion) Completion(false);
		return;
	}
	SelectedVehicle = Vehicle;
	PendingStationGuids = Vehicle->GetVehicleRoute();
	PendingIndex = 0;
	PendingCompletion = MoveTemp(Completion);
	if (PendingStationGuids.IsEmpty())
	{
		SelectedVehicle.Reset();
		TFunction<void(bool)> PendingCallback = MoveTemp(PendingCompletion);
		if (PendingCallback) PendingCallback(false);
		return;
	}
	SetComponentTickEnabled(SelectedVehicle.IsValid());
}

bool UPathFinderVehicleLocatorComponent::RouteMatches(const TArray<FGuid>& Route, const FGuid& StationGuid)
{
	return StationGuid.IsValid() && Route.Contains(StationGuid);
}

void UPathFinderVehicleLocatorComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	const bool bStationBatch = !PendingStationGuids.IsEmpty();
	AFGActorRepresentationManager* Manager = bStationBatch ? nullptr : RepresentationManager.Get();
	AFGVehicleSubsystem* Vehicles = bStationBatch ? AFGVehicleSubsystem::Get(GetWorld()) : nullptr;
	if ((bStationBatch && (!SelectedVehicle.IsValid() || !IsValid(Vehicles))) || (!bStationBatch && !Manager))
	{
		TFunction<void(bool)> Completion = MoveTemp(PendingCompletion);
		ClearSelection();
		if (Completion) Completion(false);
		return;
	}
	const int32 PendingCount = bStationBatch ? PendingStationGuids.Num() : PendingVehicles.Num();
	const int32 EndIndex = FMath::Min(PendingIndex + 32, PendingCount);
	const double BatchDeadlineSeconds = FPlatformTime::Seconds() + 0.001;
	for (; PendingIndex < EndIndex; ++PendingIndex)
	{
		// One marker creation may exceed the budget; stop before starting the next work item.
		if (FPlatformTime::Seconds() >= BatchDeadlineSeconds) break;
		if (bStationBatch)
		{
			const FGuid StationGuid = PendingStationGuids[PendingIndex];
			if (StationGuid.IsValid())
			{
				AFGDockingStationIdentifier* Station = Vehicles->FindDockingStationIdentifierForPathNodeGuid(StationGuid);
				if (IsValid(Station) && !StationMarkers.Contains(Station))
				{
					FMarker Marker;
					if (SpawnMarker(Station->GetRealActorLocation(), nullptr, Marker))
					{
						StationMarkers.Add(Station, MoveTemp(Marker));
						Station->OnDestroyed.AddDynamic(this, &UPathFinderVehicleLocatorComponent::OnStationDestroyed);
					}
				}
			}
		}
		else
		{
			AFGWheeledVehicleIdentifier* Vehicle = PendingVehicles[PendingIndex].Get();
			if (Vehicle && RouteMatches(Vehicle->GetVehicleRoute(), SelectedStation) && !SelectedVehicles.Contains(Vehicle))
			{
				SelectedVehicles.Add(Vehicle);
				AddMarker(Manager->FindActorRepresentation(Vehicle), Vehicle);
			}
		}
	}
	if (PendingIndex >= PendingCount)
	{
		const bool bSuccess = bStationBatch ? !StationMarkers.IsEmpty() : !SelectedVehicles.IsEmpty();
		PendingVehicles.Reset();
		PendingStationGuids.Reset();
		if (!bSuccess) SelectedVehicle.Reset();
		SetComponentTickEnabled(false);
		TFunction<void(bool)> Completion = MoveTemp(PendingCompletion);
		if (Completion) Completion(bSuccess);
	}
}

void UPathFinderVehicleLocatorComponent::OnRepresentationAdded(UFGActorRepresentation* Representation)
{
	AFGActorRepresentationManager* Manager = RepresentationManager.Get();
	if (!Manager || !IsValid(Representation)) return;
	for (const auto& Vehicle : SelectedVehicles)
	{
		if (Vehicle.IsValid() && Manager->FindActorRepresentation(Vehicle.Get()) == Representation)
		{
			AddMarker(Representation, Vehicle.Get());
			break;
		}
	}
}

void UPathFinderVehicleLocatorComponent::OnRepresentationRemoved(UFGActorRepresentation* Representation)
{
	ReplicatedPositions.Remove(Representation);
	SelectedRepresentations.Remove(Representation);
	RemoveMarker(Representation);
}

void UPathFinderVehicleLocatorComponent::AddMarker(UFGActorRepresentation* Representation, AFGWheeledVehicleIdentifier* Vehicle)
{
	if (!IsValid(Representation) || Markers.Contains(Representation)) return;
	SelectedRepresentations.Add(Representation, Vehicle);
	AFGWheeledVehicle* OwnerVehicle = IsValid(Vehicle) ? Vehicle->GetOwnerVehicle() : nullptr;
	FVector VehiclePosition;
	const FVector* VehiclePositionPtr = nullptr;
	if (IsValid(OwnerVehicle))
	{
		VehiclePosition = OwnerVehicle->GetVehicleLocation();
		VehiclePositionPtr = &VehiclePosition;
	}
	FVector Position;
	if (!ResolveMarkerPosition(VehiclePositionPtr, ReplicatedPositions.Find(Representation), Position)) return;
	FMarker NewMarker;
	if (SpawnMarker(Position, Vehicle, NewMarker)) Markers.Add(Representation, MoveTemp(NewMarker));
}

bool UPathFinderVehicleLocatorComponent::SpawnMarker(const FVector& Position, AFGWheeledVehicleIdentifier* Vehicle, FMarker& OutMarker)
{
	UNiagaraSystem* System = UFGMapCompassSettings::Get()->GetHighlightedMarkerNiagaraSystem();
	bool bExpectedEmitter = false;
	if (IsValid(System))
	{
		for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
		{
			if (Handle.GetName() != FName(TEXT("StaticBeam"))) continue;
			const FVersionedNiagaraEmitterData* Data = Handle.GetEmitterData();
			if (Handle.IsValid() && Handle.GetIsEnabled() && Data)
			{
				for (const UNiagaraRendererProperties* Renderer : Data->GetRenderers())
					if (IsValid(Renderer) && Renderer->IsA<UNiagaraRibbonRendererProperties>()) bExpectedEmitter = true;
			}
		}
	}
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/PathFinder2/M_VehicleLocatorBeam.M_VehicleLocatorBeam"));
	AController* Controller = Cast<AController>(GetOwner());
	AFGPlayerState* PlayerState = IsValid(Controller) ? Controller->GetPlayerState<AFGPlayerState>() : nullptr;
	if (!bExpectedEmitter || !IsValid(Mesh) || !IsValid(Material) || !IsValid(PlayerState))
	{
		UE_LOG(LogPathFinderVehicleLocator, Warning, TEXT("Vehicle locator: expected native ribbon, cylinder, beam material or player color unavailable"));
		return false;
	}
	UNiagaraComponent* Effect = UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, System, Position, FRotator::ZeroRotator, FVector::OneVector, false, false, ENCPoolMethod::None, false);
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags |= RF_Transient;
	AActor* MarkerActor = GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), Position, FRotator::ZeroRotator, SpawnParameters);
	USceneComponent* Anchor = IsValid(MarkerActor) ? NewObject<USceneComponent>(MarkerActor) : nullptr;
	UStaticMeshComponent* Column = IsValid(MarkerActor) ? NewObject<UStaticMeshComponent>(MarkerActor) : nullptr;
	UMaterialInstanceDynamic* BeamMaterial = IsValid(Column) ? UMaterialInstanceDynamic::Create(Material, Column) : nullptr;
	if (!IsValid(Effect) || !Effect->IsRegistered() || Effect->IsActive() || !IsValid(MarkerActor) || !IsValid(Anchor) || !IsValid(Column) || !IsValid(BeamMaterial))
	{
		UE_LOG(LogPathFinderVehicleLocator, Warning, TEXT("Vehicle locator: could not create inactive particle effect and column"));
		if (IsValid(Effect)) Effect->DestroyComponent();
		if (IsValid(MarkerActor)) MarkerActor->Destroy();
		return false;
	}
	const FLinearColor Color = PlayerState->GetPingColor();
	Effect->SetEmitterEnable(FName(TEXT("StaticBeam")), false);
	Effect->SetVariableLinearColor(FName(TEXT("User.Cd")), Color);
	BeamMaterial->SetVectorParameterValue(FName(TEXT("BeamColor")), Color);
	MarkerActor->SetActorHiddenInGame(false);
	MarkerActor->SetActorEnableCollision(false);
	MarkerActor->SetActorTickEnabled(false);
	MarkerActor->AddInstanceComponent(Anchor);
	MarkerActor->SetRootComponent(Anchor);
	Anchor->SetMobility(EComponentMobility::Movable);
	Anchor->SetAbsolute(false, true, true);
	Anchor->RegisterComponent();
	MarkerActor->AddInstanceComponent(Column);
	Column->SetMobility(EComponentMobility::Movable);
	Column->SetStaticMesh(Mesh);
	Column->SetMaterial(0, BeamMaterial);
	Column->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Column->SetCastShadow(false);
	Column->SetComponentTickEnabled(false);
	Column->SetupAttachment(Anchor);
	Column->SetRelativeScale3D(FVector(1.0, 1.0, 4000.0));
	// Keep the mesh bottom at the vehicle, even if its local origin is not centered.
	Column->SetRelativeLocation(FVector(0, 0, -Mesh->GetBounds().GetBox().Min.Z * 4000.0));
	Column->RegisterComponent();
	if (!Anchor->IsRegistered() || !Column->IsRegistered())
	{
		UE_LOG(LogPathFinderVehicleLocator, Warning, TEXT("Vehicle locator: column registration failed"));
		Effect->DestroyComponent(); MarkerActor->Destroy();
		return false;
	}
	FMarker NewMarker{Effect, MarkerActor, Column, Anchor, Vehicle};
	UpdateMarker(NewMarker, Position);
	Effect->SetAbsolute(false, true, true);
	Effect->AttachToComponent(Anchor, FAttachmentTransformRules::KeepWorldTransform);
	Effect->Activate(true);
	if (!Effect->IsActive())
	{
		UE_LOG(LogPathFinderVehicleLocator, Warning, TEXT("Vehicle locator: particle effect did not activate"));
		Effect->DestroyComponent(); MarkerActor->Destroy();
		return false;
	}
	OutMarker = MoveTemp(NewMarker);
	return true;
}

void UPathFinderVehicleLocatorComponent::RemoveMarker(UFGActorRepresentation* Representation)
{
	if (FMarker* Marker = Markers.Find(Representation))
	{
		DisposeMarker(*Marker);
		Markers.Remove(Representation);
	}
}

void UPathFinderVehicleLocatorComponent::DisposeMarker(FMarker& Marker)
{
	if (UNiagaraComponent* Effect = Marker.Effect.Get()) Effect->DestroyComponent();
	if (AActor* MarkerActor = Marker.MarkerActor.Get()) MarkerActor->Destroy();
}

void UPathFinderVehicleLocatorComponent::UpdateMarker(FMarker& Marker, const FVector& Position)
{
	USceneComponent* Anchor = Marker.Anchor.Get();
	if (!IsValid(Anchor)) return;
	AFGWheeledVehicleIdentifier* Vehicle = Marker.Vehicle.Get();
	AFGWheeledVehicle* OwnerVehicle = IsValid(Vehicle) ? Vehicle->GetOwnerVehicle() : nullptr;
	USceneComponent* Root = IsValid(OwnerVehicle) ? OwnerVehicle->GetRootComponent() : nullptr;
	if (ShouldAttachMarker(IsValid(OwnerVehicle), IsValid(OwnerVehicle) && OwnerVehicle->IsSimulated(), IsValid(Root)))
	{
		if (Anchor->GetAttachParent() != Root) Anchor->AttachToComponent(Root, FAttachmentTransformRules::KeepWorldTransform);
	}
	else
	{
		if (Anchor->GetAttachParent()) Anchor->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
	}
	Anchor->SetWorldLocation(IsValid(OwnerVehicle) ? OwnerVehicle->GetVehicleLocation() : Position);
	if (UNiagaraComponent* Effect = Marker.Effect.Get()) Effect->SetWorldLocation(Anchor->GetComponentLocation());
}

void UPathFinderVehicleLocatorComponent::OnStationDestroyed(AActor* StationActor)
{
	if (!StationActor) return;
	const TWeakObjectPtr<AFGDockingStationIdentifier> DestroyedStation(Cast<AFGDockingStationIdentifier>(StationActor));
	for (auto It = StationMarkers.CreateIterator(); It; ++It)
	{
		if (It.Key() != DestroyedStation) continue;
		DisposeMarker(It.Value());
		It.RemoveCurrent();
		break;
	}
}

bool UPathFinderVehicleLocatorComponent::ResolveMarkerPosition(const FVector* VehiclePosition, const FVector* ReplicatedPosition, FVector& OutPosition)
{
	const FVector* Position = VehiclePosition ? VehiclePosition : ReplicatedPosition;
	if (!Position) return false;
	OutPosition = *Position;
	return true;
}

bool UPathFinderVehicleLocatorComponent::ShouldAttachMarker(bool bHasVehicle, bool bSimulated, bool bHasRoot)
{
	return bHasVehicle && !bSimulated && bHasRoot;
}

void UPathFinderVehicleLocatorComponent::NotifyReplicatedMovement(UFGActorRepresentation* Representation, const FVector& Location)
{
	if (!IsValid(Representation)) return;
	ReplicatedPositions.Add(Representation, Location);
	NotifyMovement(Representation, Location);
}

void UPathFinderVehicleLocatorComponent::NotifyMovement(UFGActorRepresentation* Representation, const FVector& Location)
{
	for (const auto& WeakLocator : ActiveLocators)
	{
		if (UPathFinderVehicleLocatorComponent* Locator = WeakLocator.Get())
		{
			if (FMarker* Marker = Locator->Markers.Find(Representation))
			{
				Locator->UpdateMarker(*Marker, Location);
			}
			else if (const TWeakObjectPtr<AFGWheeledVehicleIdentifier>* Vehicle = Locator->SelectedRepresentations.Find(Representation))
			{
				Locator->AddMarker(Representation, Vehicle->Get());
			}
		}
	}
}

void UPathFinderVehicleLocatorComponent::NotifyVehicleMovement(AFGWheeledVehicle* Vehicle)
{
	if (!IsValid(Vehicle)) return;
	AFGWheeledVehicleIdentifier* Identifier = Vehicle->GetVehicleIdentifier();
	if (!IsValid(Identifier)) return;
	for (const auto& WeakLocator : ActiveLocators)
	{
		UPathFinderVehicleLocatorComponent* Locator = WeakLocator.Get();
		if (!Locator || !Locator->SelectedVehicles.Contains(Identifier)) continue;
		AFGActorRepresentationManager* Manager = Locator->RepresentationManager.Get();
		UFGActorRepresentation* Representation = Manager ? Manager->FindActorRepresentation(Identifier) : nullptr;
		if (!IsValid(Representation)) continue;
		if (FMarker* Marker = Locator->Markers.Find(Representation)) Locator->UpdateMarker(*Marker, Vehicle->GetVehicleLocation());
		else Locator->AddMarker(Representation, Identifier);
	}
}

void UPathFinderVehicleLocatorComponent::NotifyVehicleRemoved(AFGWheeledVehicleIdentifier* Vehicle)
{
	if (!Vehicle) return;
	const TWeakObjectPtr<AFGWheeledVehicleIdentifier> RemovedVehicle(Vehicle);
	for (const auto& WeakLocator : ActiveLocators)
	{
		if (UPathFinderVehicleLocatorComponent* Locator = WeakLocator.Get())
		{
			if (Locator->SelectedVehicle == RemovedVehicle) Locator->ClearSelection();
			Locator->SelectedVehicles.Remove(Vehicle);
			for (auto It = Locator->SelectedRepresentations.CreateIterator(); It; ++It)
			{
				if (It.Value() == RemovedVehicle) It.RemoveCurrent();
			}
			for (int32 Index = Locator->PendingIndex; Index < Locator->PendingVehicles.Num(); ++Index)
			{
				if (Locator->PendingVehicles[Index] == RemovedVehicle) Locator->PendingVehicles[Index].Reset();
			}
			TArray<TWeakObjectPtr<UFGActorRepresentation>> ToRemove;
			for (const auto& Pair : Locator->Markers)
			{
				if (Pair.Value.Vehicle == RemovedVehicle) ToRemove.Add(Pair.Key);
			}
			for (const auto& Representation : ToRemove) Locator->RemoveMarker(Representation.Get());
		}
	}
}
