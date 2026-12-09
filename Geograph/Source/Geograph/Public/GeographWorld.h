#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Styling/SlateBrush.h"
#include "GeographAreas.h"
#include "GeographWorld.generated.h"

class APlayerController;
class UProceduralMeshComponent;
class SWidget;
class STextBlock;

GEOGRAPH_API void GeographInstallWorld(APlayerController* Controller);

UCLASS(Transient, NotPlaceable)
class GEOGRAPH_API AGeographWorld : public AActor
{
    GENERATED_BODY()
public:
    AGeographWorld();
    void Initialize(APlayerController* InController);
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    void InvalidateSurface(const FBox& WorldBounds);

private:
    struct FPoint { FVector Position = FVector::ZeroVector; bool bValid = false; bool bDirty = true; };
    struct FBorder
    {
        FGuid Id;
        FVector2D Min = FVector2D::ZeroVector;
        FVector2D Max = FVector2D::ZeroVector;
        FLinearColor Color = FLinearColor(.05f, .9f, 1.f, 1.f);
        TArray<FPoint> Points;
    };
    struct FLocalPoint { int32 BorderIndex; int32 PointIndex; };
    void RebuildBorders();
    void UpdateLocalPoints(const FVector& Camera);
    void UpdateSamples();
    void LogTraceSummary(const TCHAR* Reason);
    void UpdateMesh();
    void UpdateLabel();
    void BindStore();

    UPROPERTY() TObjectPtr<UProceduralMeshComponent> Mesh;
    UPROPERTY() TObjectPtr<APlayerController> Controller;
    UPROPERTY() TObjectPtr<AGeographAreas> Store;
    TArray<FBorder> Borders;
    FDelegateHandle ChangedHandle;
    TSharedPtr<SWidget> LabelWidget;
    TSharedPtr<STextBlock> LabelText;
    TSharedPtr<class SImage> LabelIcon;
    FSlateBrush LabelIconBrush;
    UPROPERTY() TObjectPtr<class UTexture2D> LabelIconTexture;
    int32 LabelIconID = INDEX_NONE;
    bool bLabelIconResolved = false;
    TArray<FLocalPoint> LocalPoints;
    FVector LocalCamera = FVector::ZeroVector;
    float RefreshRemaining = 0.f;
    bool bHasMesh = false;
    bool bMeshDirty = false;
    bool bLocalQueueDirty = true;
    bool bReportedMissingStore = false;
    int32 DiagnosticMeshState = -1;
    int32 DiagnosticHits = 0;
    int32 DiagnosticMisses = 0;
    int32 DiagnosticInvalidHits = 0;
    bool bDiagnosticSample = false;
    int32 DiagnosticTraceState = -1;
    int32 DiagnosticQueueState = -1;
    int32 DiagnosticObservedTraceKinds = 0;
    FVector DiagnosticTracePosition = FVector::ZeroVector;
    FVector DiagnosticTraceImpact = FVector::ZeroVector;
    FString DiagnosticTraceActor;
};
