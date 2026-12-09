#pragma once

#include "CoreMinimal.h"
#include "FGSaveInterface.h"
#include "FGRemoteCallObject.h"
#include "Subsystem/ModSubsystem.h"
#include "GeographAreas.generated.h"

namespace GeographMapBounds
{
    constexpr double West = -324698.832031;
    constexpr double East = 425301.832031;
    constexpr double North = -375000.0;
    constexpr double South = 375000.0;
}

USTRUCT(BlueprintType)
struct GEOGRAPH_API FGeographArea
{
    GENERATED_BODY()

    UPROPERTY(SaveGame) FGuid Id;
    UPROPERTY(SaveGame) FString Name;
    UPROPERTY(SaveGame) FVector2D Min = FVector2D::ZeroVector;
    UPROPERTY(SaveGame) FVector2D Max = FVector2D::ZeroVector;
    UPROPERTY(SaveGame) int32 IconID = INDEX_NONE;
    UPROPERTY(SaveGame) FLinearColor BorderColor = FLinearColor(.05f, .9f, 1.f, 1.f);
};

DECLARE_MULTICAST_DELEGATE(FGeographAreasChanged);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FGeographMutationResult, FGuid, bool, const FGeographArea&);

UCLASS()
class GEOGRAPH_API AGeographAreas : public AModSubsystem, public IFGSaveInterface
{
    GENERATED_BODY()
public:
    AGeographAreas();
    DECLARE_MULTICAST_DELEGATE_OneParam(FStoreAvailable, AGeographAreas*);
    static FStoreAvailable OnStoreAvailable;
    virtual void BeginPlay() override;
    static AGeographAreas* Get(const UObject* Context);
    static bool RequestCreate(const UObject* Context, const FGeographArea& Area);
    static bool RequestAdd(const UObject* Context, const FString& Name, FVector2D Min, FVector2D Max, int32 IconID);
    static bool RequestUpdate(const UObject* Context, const FGeographArea& Expected, const FGeographArea& Updated);
    static bool RequestDelete(const UObject* Context, const FGeographArea& Expected);
    const TArray<FGeographArea>& GetAreas() const { return ValidAreas; }
    FGeographAreasChanged OnAreasChanged;
    FGeographMutationResult OnMutationResult;
    virtual bool ShouldSave_Implementation() const override { return true; }
    virtual void PostLoadGame_Implementation(int32 SaveVersion, int32 GameVersion) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    bool AddAuthoritative(const FString& Name, FVector2D Min, FVector2D Max, int32 IconID);
    bool CreateAuthoritative(const FGeographArea& Area);
    bool UpdateAuthoritative(const FGeographArea& Expected, const FGeographArea& Updated);
    bool DeleteAuthoritative(const FGeographArea& Expected);
private:
    UPROPERTY(SaveGame, ReplicatedUsing=OnRep_Areas)
    TArray<FGeographArea> Areas;
    TArray<FGeographArea> ValidAreas;
    void RefreshValidAreas();
    UFUNCTION() void OnRep_Areas();
};

UCLASS()
class GEOGRAPH_API UGeographRemoteCallObject : public UFGRemoteCallObject
{
    GENERATED_BODY()
public:
    UFUNCTION(Server, Reliable) void ServerAddArea(const FString& Name, FVector2D Min, FVector2D Max, int32 IconID);
    UFUNCTION(Server, Reliable) void ServerCreateArea(const FGeographArea& Area);
    UFUNCTION(Server, Reliable) void ServerUpdateArea(const FGeographArea& Expected, const FGeographArea& Updated);
    UFUNCTION(Server, Reliable) void ServerDeleteArea(const FGeographArea& Expected);
    UFUNCTION(Client, Reliable) void ClientAreaMutationResult(FGuid Id, bool bAccepted, const FGeographArea& Current);
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
private:
    UPROPERTY(Replicated) bool bGeographReplicated = true;
};
