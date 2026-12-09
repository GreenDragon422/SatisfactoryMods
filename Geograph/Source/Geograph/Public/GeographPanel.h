#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "GeographPanel.generated.h"

class UButton;
class UEditableTextBox;
class UImage;
class UWidgetSwitcher;
class UGeographMap;
class UGeographSidebar;
class UFGPopupWidgetContent;
class USizeBox;
class USlider;
class UTextBlock;
class UVerticalBox;

UCLASS()
class GEOGRAPH_API UGeographPanel : public UUserWidget
{
    GENERATED_BODY()
public:
    void SetMapContainer(UUserWidget* Container) { MapContainer = Container; }
    bool SelectSidebarArea(FGuid Id);
    void CenterSidebarArea(FGuid Id);

protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    virtual void NativeTick(const FGeometry& Geometry, float DeltaTime) override;

private:
    UFUNCTION() void ToggleHeatmap();
    UFUNCTION() void ToggleHeatmapScope();
    UFUNCTION() void SetHeatmapOpacity(float Value);
    UFUNCTION() void SaveHeatmapOpacity();
    UFUNCTION() void BeginNewArea();
    UFUNCTION() void CommitName(const FText& Text, ETextCommit::Type CommitMethod);
    UFUNCTION() void ChooseIcon();
    UFUNCTION() void ChooseBorderColor();
    UFUNCTION() void BorderColorPickerClosed(bool ConfirmClicked);
    UFUNCTION() void DeleteArea();
    void RefreshSummary();
    void RefreshIconPreview();
    void SyncSelection();
    TWeakObjectPtr<UUserWidget> MapContainer;
    TWeakObjectPtr<UGeographMap> ActiveMap;
    UPROPERTY() TObjectPtr<UVerticalBox> Controls;
    UPROPERTY() TObjectPtr<UVerticalBox> SaveControls;
    UPROPERTY() TObjectPtr<UEditableTextBox> NameInput;
    UPROPERTY() TObjectPtr<UTextBlock> HeatmapLabel;
    UPROPERTY() TObjectPtr<UTextBlock> HeatmapScopeLabel;
    UPROPERTY() TObjectPtr<UTextBlock> SelectedAreaLabel;
    UPROPERTY() TObjectPtr<UTextBlock> HeatmapOpacityLabel;
    UPROPERTY() TObjectPtr<USlider> HeatmapOpacitySlider;
    UPROPERTY() TObjectPtr<UTextBlock> Summary;
    UPROPERTY() TObjectPtr<UTextBlock> Status;
    UPROPERTY() TObjectPtr<UTextBlock> BorderColorLabel;
    UPROPERTY() TObjectPtr<UImage> IconPreview;
    UPROPERTY() TObjectPtr<USizeBox> IconPreviewContainer;
    UPROPERTY() TObjectPtr<UWidgetSwitcher> IconPreviewSwitcher;
    UPROPERTY() TObjectPtr<UFGPopupWidgetContent> BorderColorPickerContent;
    bool bHeatmap = false;
    bool bHeatmapWholeMap = false;
    float HeatmapOpacity = 0.45f;
    bool bSynchronizing = false;
    bool bWasPending = false;
    FGuid DisplayedId;
    FGuid BorderColorPickerAreaId;
    FLinearColor BorderColorPickerStartColor = FLinearColor::Transparent;
    TWeakObjectPtr<UGeographMap> BorderColorPickerMap;
    int32 PendingIcon = INDEX_NONE;
    uint32 IconPickerGeneration = 0;
    float SummaryElapsed = 0.f;
};

UCLASS()
class GEOGRAPH_API UGeographPanelHost : public UUserWidget
{
    GENERATED_BODY()
public:
    void SetupMapMenu(UUserWidget* Container);
    void OpenMenu();
    void OpenArea(FGuid Id);
    bool OwnsMap(const class UGeographMap* Map) const;
protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
private:
#if WITH_EDITOR
    void DeferredEditorSetup();
#endif
    UFUNCTION() void EnsureMenu();
    UFUNCTION() void BindPeerTabs();
    UFUNCTION() void ToggleMenu();
    UFUNCTION() void PeerTabClicked();
    TWeakObjectPtr<UUserWidget> MapContainer;
    TWeakObjectPtr<UUserWidget> MapMenu;
    UPROPERTY() TObjectPtr<UGeographPanel> Panel;
    UPROPERTY() TObjectPtr<UGeographSidebar> Sidebar;
    UPROPERTY() TObjectPtr<UWidget> MenuRoot;
    UPROPERTY() TObjectPtr<UUserWidget> Tab;
    UPROPERTY() TObjectPtr<UButton> TabButton;
    UPROPERTY() TArray<TObjectPtr<UButton>> PeerButtons;
    bool bChangingMenu = false;
};

