#include "GeographAreas.h"
#include "GeographLog.h"
#include "GeographAreaValidation.h"

#include "Blueprint/UserWidget.h"
#include "Engine/World.h"
#include "FGPlayerController.h"
#include "Net/UnrealNetwork.h"
#include "Subsystem/SubsystemActorManager.h"

namespace GeographAreaValidation
{
bool CanonicalArea(const FGeographArea& Input, FGeographArea& Output)
{
    Output = Input;
    Output.Name = Input.Name.TrimStartAndEnd();
    if (!Output.Id.IsValid() || Output.Name.IsEmpty() || Output.Name.Len() > 128 ||
        !FMath::IsFinite(Output.Min.X) || !FMath::IsFinite(Output.Min.Y) ||
        !FMath::IsFinite(Output.Max.X) || !FMath::IsFinite(Output.Max.Y) ||
        !FMath::IsFinite(Output.BorderColor.R) || !FMath::IsFinite(Output.BorderColor.G) || !FMath::IsFinite(Output.BorderColor.B) ||
        Output.BorderColor.R < 0.f || Output.BorderColor.R > 1.f || Output.BorderColor.G < 0.f || Output.BorderColor.G > 1.f || Output.BorderColor.B < 0.f || Output.BorderColor.B > 1.f ||
        Output.Min.X < GeographMapBounds::West || Output.Min.Y < GeographMapBounds::North ||
        Output.Max.X > GeographMapBounds::East || Output.Max.Y > GeographMapBounds::South ||
        Output.Min.X >= Output.Max.X || Output.Min.Y >= Output.Max.Y) return false;
    for (TCHAR Character : Output.Name)
        if (Character < 0x20 || (Character >= 0x7f && Character <= 0x9f)) return false;
    if (Output.IconID < 0) Output.IconID = INDEX_NONE;
    Output.BorderColor.A = 1.f;
    return true;
}

void BuildValidAreas(const TArray<FGeographArea>& RawAreas, TArray<FGeographArea>& ValidAreas)
{
    ValidAreas.Reset();
    TSet<FGuid> Seen;
    for (const FGeographArea& Area : RawAreas)
    {
        FGeographArea Canonical;
        if (CanonicalArea(Area, Canonical) && !Seen.Contains(Canonical.Id))
        {
            Seen.Add(Canonical.Id);
            ValidAreas.Add(MoveTemp(Canonical));
        }
    }
}
}

using GeographAreaValidation::CanonicalArea;

AGeographAreas::FStoreAvailable AGeographAreas::OnStoreAvailable;

void AGeographAreas::BeginPlay()
{
    Super::BeginPlay();
    UE_LOG(LogGeograph, Display, TEXT("Areas.BeginPlay authority=%d areas=%d valid=%d"), HasAuthority(), Areas.Num(), ValidAreas.Num());
    OnStoreAvailable.Broadcast(this);
}

AGeographAreas::AGeographAreas()
{
    ReplicationPolicy = ESubsystemReplicationPolicy::SpawnOnServer_Replicate;
    bAlwaysRelevant = true;
}

AGeographAreas* AGeographAreas::Get(const UObject* Context)
{
    UWorld* World = Context ? Context->GetWorld() : nullptr;
    USubsystemActorManager* Manager = World ? World->GetSubsystem<USubsystemActorManager>() : nullptr;
    return Manager ? Manager->GetSubsystemActor<AGeographAreas>() : nullptr;
}

bool AGeographAreas::RequestAdd(const UObject* Context, const FString& Name, FVector2D Min, FVector2D Max, int32 IconID)
{
    if (!FMath::IsFinite(Min.X) || !FMath::IsFinite(Min.Y) || !FMath::IsFinite(Max.X) || !FMath::IsFinite(Max.Y)) return false;
    const FVector2D Lower(FMath::Min(Min.X, Max.X), FMath::Min(Min.Y, Max.Y));
    const FVector2D Upper(FMath::Max(Min.X, Max.X), FMath::Max(Min.Y, Max.Y));
    FGeographArea Area;
    Area.Id = FGuid::NewGuid();
    Area.Name = Name.TrimStartAndEnd();
    Area.Min = Lower;
    Area.Max = Upper;
    Area.IconID = IconID;
    return RequestCreate(Context, Area);
}

bool AGeographAreas::AddAuthoritative(const FString& Name, FVector2D Min, FVector2D Max, int32 IconID)
{
    if (!FMath::IsFinite(Min.X) || !FMath::IsFinite(Min.Y) || !FMath::IsFinite(Max.X) || !FMath::IsFinite(Max.Y)) return false;
    const FVector2D Lower(FMath::Min(Min.X, Max.X), FMath::Min(Min.Y, Max.Y));
    const FVector2D Upper(FMath::Max(Min.X, Max.X), FMath::Max(Min.Y, Max.Y));
    FGeographArea Area;
    Area.Id = FGuid::NewGuid();
    Area.Name = Name.TrimStartAndEnd();
    Area.Min = Lower;
    Area.Max = Upper;
    Area.IconID = IconID;
    return CreateAuthoritative(Area);
}

bool AGeographAreas::CreateAuthoritative(const FGeographArea& Area)
{
    FGeographArea Canonical;
    if (!HasAuthority() || !CanonicalArea(Area, Canonical) ||
        Areas.ContainsByPredicate([&](const FGeographArea& Item) { return Item.Id == Canonical.Id; })) { UE_LOG(LogGeograph, Warning, TEXT("Areas.Create rejected")); return false; }
    Areas.Add(Canonical);
    UE_LOG(LogGeograph, Display, TEXT("Areas.Create id=%s"), *Canonical.Id.ToString());
    RefreshValidAreas();
    OnAreasChanged.Broadcast(); ForceNetUpdate(); return true;
}

void AGeographAreas::RefreshValidAreas()
{
    GeographAreaValidation::BuildValidAreas(Areas, ValidAreas);
    UE_LOG(LogGeograph, Display, TEXT("Areas.Validated total=%d valid=%d"), Areas.Num(), ValidAreas.Num());
}

void AGeographAreas::PostLoadGame_Implementation(int32 SaveVersion, int32 GameVersion)
{
    RefreshValidAreas();
    OnAreasChanged.Broadcast();
}

void AGeographAreas::OnRep_Areas() { RefreshValidAreas(); UE_LOG(LogGeograph, Display, TEXT("Areas.Replicated total=%d valid=%d"), Areas.Num(), ValidAreas.Num()); OnAreasChanged.Broadcast(); }

void AGeographAreas::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AGeographAreas, Areas);
}

void UGeographRemoteCallObject::ServerAddArea_Implementation(const FString& Name, FVector2D Min, FVector2D Max, int32 IconID)
{
    if (AGeographAreas* Store = AGeographAreas::Get(GetOwnerPlayerController())) Store->AddAuthoritative(Name, Min, Max, IconID);
}

namespace
{
bool SameArea(const FGeographArea& A, const FGeographArea& B)
{
    return A.Id == B.Id && A.Name == B.Name && A.Min == B.Min && A.Max == B.Max && A.IconID == B.IconID && A.BorderColor == B.BorderColor;
}
AFGPlayerController* LocalController(const UObject* Context)
{
    const UUserWidget* Widget = Cast<UUserWidget>(Context);
    UWorld* World = Context ? Context->GetWorld() : nullptr;
    AFGPlayerController* Controller = Cast<AFGPlayerController>(Widget ? Widget->GetOwningPlayer() : (World ? World->GetFirstPlayerController() : nullptr));
    return Controller && Controller->IsLocalController() ? Controller : nullptr;
}
}

bool AGeographAreas::RequestCreate(const UObject* Context, const FGeographArea& Area)
{
    FGeographArea Canonical;
    if (!CanonicalArea(Area, Canonical)) return false;
    AFGPlayerController* Controller = LocalController(Context);
    AGeographAreas* Store = Get(Controller);
    if (!Store) return false;
    if (Controller->HasAuthority()) return Store->CreateAuthoritative(Canonical);
    if (UGeographRemoteCallObject* RCO = Controller->GetRemoteCallObjectOfClass<UGeographRemoteCallObject>())
    { RCO->ServerCreateArea(Canonical); return true; }
    return false;
}

bool AGeographAreas::RequestUpdate(const UObject* Context, const FGeographArea& Expected, const FGeographArea& Updated)
{
    FGeographArea CanonicalExpected, CanonicalUpdated;
    if (!CanonicalArea(Expected, CanonicalExpected) || !CanonicalArea(Updated, CanonicalUpdated) || CanonicalExpected.Id != CanonicalUpdated.Id) return false;
    AFGPlayerController* Controller = LocalController(Context);
    AGeographAreas* Store = Get(Controller);
    if (!Store) return false;
    if (Controller->HasAuthority()) return Store->UpdateAuthoritative(CanonicalExpected, CanonicalUpdated);
    if (UGeographRemoteCallObject* RCO = Controller->GetRemoteCallObjectOfClass<UGeographRemoteCallObject>())
    { RCO->ServerUpdateArea(CanonicalExpected, CanonicalUpdated); return true; }
    return false;
}

bool AGeographAreas::RequestDelete(const UObject* Context, const FGeographArea& Expected)
{
    FGeographArea CanonicalExpected;
    if (!CanonicalArea(Expected, CanonicalExpected)) return false;
    AFGPlayerController* Controller = LocalController(Context);
    AGeographAreas* Store = Get(Controller);
    if (!Store) return false;
    if (Controller->HasAuthority()) return Store->DeleteAuthoritative(CanonicalExpected);
    if (UGeographRemoteCallObject* RCO = Controller->GetRemoteCallObjectOfClass<UGeographRemoteCallObject>())
    { RCO->ServerDeleteArea(CanonicalExpected); return true; }
    return false;
}

bool AGeographAreas::UpdateAuthoritative(const FGeographArea& Expected, const FGeographArea& Updated)
{
    FGeographArea CanonicalExpected, CanonicalUpdated;
    if (!HasAuthority()) { UE_LOG(LogGeograph, Warning, TEXT("Areas.UpdateRejected reason=no_authority")); return false; }
    if (!CanonicalArea(Expected, CanonicalExpected)) { UE_LOG(LogGeograph, Warning, TEXT("Areas.UpdateRejected reason=invalid_expected")); return false; }
    if (!CanonicalArea(Updated, CanonicalUpdated)) { UE_LOG(LogGeograph, Warning, TEXT("Areas.UpdateRejected reason=invalid_updated")); return false; }
    if (CanonicalExpected.Id != CanonicalUpdated.Id) { UE_LOG(LogGeograph, Warning, TEXT("Areas.UpdateRejected reason=id_mismatch")); return false; }
    const FGeographArea* Current = ValidAreas.FindByPredicate([&](const FGeographArea& Item) { return Item.Id == CanonicalExpected.Id; });
    if (!Current) { UE_LOG(LogGeograph, Warning, TEXT("Areas.UpdateRejected reason=not_found id=%s"), *CanonicalExpected.Id.ToString()); return false; }
    if (!SameArea(*Current, CanonicalExpected)) { UE_LOG(LogGeograph, Warning, TEXT("Areas.UpdateRejected reason=stale id=%s"), *CanonicalExpected.Id.ToString()); return false; }
    const int32 Index = Areas.IndexOfByPredicate([&](const FGeographArea& Item) { FGeographArea Canonical; return CanonicalArea(Item, Canonical) && Canonical.Id == CanonicalExpected.Id; });
    if (Index == INDEX_NONE) { UE_LOG(LogGeograph, Warning, TEXT("Areas.UpdateRejected reason=storage_missing id=%s"), *CanonicalExpected.Id.ToString()); return false; }
    Areas[Index] = CanonicalUpdated;
    UE_LOG(LogGeograph, Display, TEXT("Areas.Update id=%s"), *CanonicalUpdated.Id.ToString());
    RefreshValidAreas();
    OnAreasChanged.Broadcast(); ForceNetUpdate(); return true;
}

bool AGeographAreas::DeleteAuthoritative(const FGeographArea& Expected)
{
    FGeographArea CanonicalExpected;
    if (!HasAuthority()) { UE_LOG(LogGeograph, Warning, TEXT("Areas.DeleteRejected reason=no_authority")); return false; }
    if (!CanonicalArea(Expected, CanonicalExpected)) { UE_LOG(LogGeograph, Warning, TEXT("Areas.DeleteRejected reason=invalid_expected")); return false; }
    const FGeographArea* Current = ValidAreas.FindByPredicate([&](const FGeographArea& Item) { return Item.Id == CanonicalExpected.Id; });
    if (!Current) { UE_LOG(LogGeograph, Warning, TEXT("Areas.DeleteRejected reason=not_found id=%s"), *CanonicalExpected.Id.ToString()); return false; }
    if (!SameArea(*Current, CanonicalExpected)) { UE_LOG(LogGeograph, Warning, TEXT("Areas.DeleteRejected reason=stale id=%s"), *CanonicalExpected.Id.ToString()); return false; }
    Areas.RemoveAll([&](const FGeographArea& Item) { return Item.Id == CanonicalExpected.Id; });
    UE_LOG(LogGeograph, Display, TEXT("Areas.Delete id=%s"), *CanonicalExpected.Id.ToString());
    RefreshValidAreas(); OnAreasChanged.Broadcast(); ForceNetUpdate(); return true;
}

void UGeographRemoteCallObject::ServerUpdateArea_Implementation(const FGeographArea& Expected, const FGeographArea& Updated)
{
    AGeographAreas* Store = AGeographAreas::Get(GetOwnerPlayerController());
    const bool bAccepted = Store && Store->UpdateAuthoritative(Expected, Updated);
    const FGeographArea* Current = Store ? Store->GetAreas().FindByPredicate([&](const FGeographArea& Item) { return Item.Id == Expected.Id; }) : nullptr;
    ClientAreaMutationResult(Expected.Id, bAccepted, Current ? *Current : FGeographArea());
}
void UGeographRemoteCallObject::ServerDeleteArea_Implementation(const FGeographArea& Expected)
{
    AGeographAreas* Store = AGeographAreas::Get(GetOwnerPlayerController());
    const bool bAccepted = Store && Store->DeleteAuthoritative(Expected);
    const FGeographArea* Current = Store ? Store->GetAreas().FindByPredicate([&](const FGeographArea& Item) { return Item.Id == Expected.Id; }) : nullptr;
    ClientAreaMutationResult(Expected.Id, bAccepted, Current ? *Current : FGeographArea());
}

void UGeographRemoteCallObject::ServerCreateArea_Implementation(const FGeographArea& Area)
{
    AGeographAreas* Store = AGeographAreas::Get(GetOwnerPlayerController());
    const bool bAccepted = Store && Store->CreateAuthoritative(Area);
    const FGeographArea* Current = Store ? Store->GetAreas().FindByPredicate([&](const FGeographArea& Item) { return Item.Id == Area.Id; }) : nullptr;
    ClientAreaMutationResult(Area.Id, bAccepted, Current ? *Current : FGeographArea());
}

void UGeographRemoteCallObject::ClientAreaMutationResult_Implementation(FGuid Id, bool bAccepted, const FGeographArea& Current)
{
    if (!Id.IsValid()) return;
    FGeographArea Canonical;
    if (!CanonicalArea(Current, Canonical) || Canonical.Id != Id) Canonical = FGeographArea();
    if (AGeographAreas* Store = AGeographAreas::Get(GetOwnerPlayerController())) Store->OnMutationResult.Broadcast(Id, bAccepted, Canonical);
}

void UGeographRemoteCallObject::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UGeographRemoteCallObject, bGeographReplicated);
}
