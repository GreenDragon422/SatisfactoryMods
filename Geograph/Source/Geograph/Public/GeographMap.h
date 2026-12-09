#pragma once

#include "CoreMinimal.h"
#include "Rendering/DrawElements.h"
#include "Blueprint/UserWidget.h"
#include "Styling/SlateBrush.h"
#include "GeographAreas.h"
#include "GeographMap.generated.h"

class UUserWidget;
class UCanvasPanel;
class UBorder;

UCLASS()
class GEOGRAPH_API UGeographMap : public UUserWidget
{
    GENERATED_BODY()
public:
    static UGeographMap* Find(const UObject* Context);
    void SetHeatmap(bool bEnabled);
    void SetHeatmapWholeMap(bool bWholeMap);
    void SetHeatmapOpacity(float Opacity);
    void BeginNewArea();
    bool RenameSelected(const FString& Name);
    bool SetSelectedIcon(int32 IconID);
    bool SetSelectedBorderColor(FLinearColor Color);
    FLinearColor GetSelectionBorderColor() const;
    FGuid GetSelectedId() const { return OriginalArea.Id; }
    bool SelectArea(FGuid Id);
    bool IsPending() const { return bPending; }
    bool IsCreatingArea() const { return bNewArea; }
    bool SaveSelection(const FString& Name, int32 IconID);
    bool DeleteSelection();
    void CancelSelection();
    FString GetSelectionName() const;
    int32 GetSelectionIcon() const;
    FString GetSelectionSummary() const;
    void UpdatePointerPosition(FVector2D Position);
    void SchedulePointerRefresh();
    void SetMapOwner(UUserWidget* Owner) { MapOwner = Owner; }

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    virtual void NativeTick(const FGeometry& Geometry, float DeltaTime) override;
    virtual void NativeOnMouseLeave(const FPointerEvent& Event) override;
    virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
        FSlateWindowElementList& Elements, int32 LayerId, const FWidgetStyle& Style, bool bParentEnabled) const override;
    virtual FReply NativeOnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual FReply NativeOnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual FReply NativeOnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override;
    virtual FReply NativeOnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
    virtual void NativeOnMouseCaptureLost(const FCaptureLostEvent& Event) override;

private:
    void RebuildHitTargets(const FGeometry& Geometry);
    void RefreshPointerAfterSlateTick(float DeltaTime);
    void BindStore();
    void OnAreasChanged();
    void OnMutationResult(FGuid Id, bool bAccepted, const FGeographArea& Current);
    bool CommitArea(const FGeographArea& Updated, bool bCreate);
    void RestoreCurrent();
    friend class UGeographHeatLayer;
    bool bHitTargetsDirty = true;
    FVector2D HitTargetSize = FVector2D::ZeroVector;
    FVector2D HitTargetScale = FVector2D::ZeroVector;
    bool bHeatmap = false;
    bool bHeatmapWholeMap = false;
    float HeatmapOpacity = 0.45f;
    bool bDragging = false;
    bool bDragThresholdPassed = false;
    FVector2D MouseDownScreen = FVector2D::ZeroVector;
    bool bHasSelection = false;
    FVector2D SelectionStart = FVector2D::ZeroVector;
    FVector2D SelectionEnd = FVector2D::ZeroVector;
    FGeographArea OriginalArea;
    FGeographArea PreviousAreaBeforeCreate;
    FVector2D DragStart, DragMin, DragMax;
    int32 DragEdges = 0;
    bool bMoving = false;
    bool bNewArea = false;
    bool bPending = false;
    bool bPendingDelete = false;
    FGuid PendingId;
    FGuid HoverId;
    TSharedPtr<class IInputProcessor> PointerObserver;
    TWeakObjectPtr<UUserWidget> MapOwner;
    FVector2D PointerPosition = FVector2D::ZeroVector;
    bool bPointerOnMap = false;
    mutable bool bNeedInitialPointerPath = true;
    FDelegateHandle PointerRefreshHandle;
    UPROPERTY() TObjectPtr<UCanvasPanel> HitCanvas;
    UPROPERTY() TArray<TObjectPtr<UBorder>> HitTargets;
    TWeakObjectPtr<AGeographAreas> BoundStore;
    mutable bool bSummaryCached = false;
    mutable bool bSummaryFogAvailable = false;
    mutable bool bSummaryBudgetPending = false;
    mutable FVector2D SummaryMin, SummaryMax;
    mutable TWeakObjectPtr<class UGeographTerrain> SummaryTerrain;
    mutable uint64 SummaryHeightRevision = 0;
    mutable TArray<uint8> SummaryFog;
    mutable FString CachedSummary;
    mutable TMap<int32, TSharedPtr<FSlateBrush>> IconBrushes;
};

// Passive sibling beneath the map's foreground overlays; the editor owns its enabled state.
UCLASS()
class GEOGRAPH_API UGeographHeatLayer : public UUserWidget
{
    GENERATED_BODY()
public:
    UGeographHeatLayer(const FObjectInitializer& ObjectInitializer);
    void RequestFogDiagnostics() { bFogDiagnosticsPending = true; bHeatSampleDiagnosticsPending = true; }
private:
    UPROPERTY()
    TObjectPtr<class UMaterialInterface> HeatMaterialAsset;
    UPROPERTY(Transient)
    TObjectPtr<class UMaterialInstanceDynamic> HeatMaterial;
    UPROPERTY(Transient)
    TObjectPtr<class UTexture2D> BoundFogTexture;
    UPROPERTY(Transient)
    FSlateBrush HeatBrush;
    bool bHeatReady = false;
    bool bTriedMaterial = false;
    bool bBoundFourChannelFog = false;
    bool bFogDiagnosticsPending = true;
    int32 HeatStatus = -1;
    mutable int32 DiagnosticPaintState = -1;
    mutable bool bHeatSampleDiagnosticsPending = true;
    mutable bool bHasDiagnosticSelection = false;
    mutable FGuid DiagnosticSelectionId;
    mutable FVector2D DiagnosticSelectionStart, DiagnosticSelectionEnd;
protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    virtual void NativeTick(const FGeometry& Geometry, float DeltaTime) override;
    virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
        FSlateWindowElementList& Elements, int32 LayerId, const FWidgetStyle& Style, bool bParentEnabled) const override;
};

GEOGRAPH_API void GeographInstallMap(UUserWidget* MapWidget);
