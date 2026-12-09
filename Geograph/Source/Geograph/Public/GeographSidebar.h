#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "GeographAreas.h"
#include "Components/Button.h"
#include "GeographSidebar.generated.h"

class UGeographPanel;
class UTextBlock;
class UVerticalBox;

UCLASS()
class GEOGRAPH_API UGeographSidebarButton : public UButton
{
    GENERATED_BODY()
public:
    TWeakObjectPtr<class UGeographSidebarRow> Row;
protected:
    virtual TSharedRef<SWidget> RebuildWidget() override;
private:
    FReply DoubleClick(const FGeometry& Geometry, const FPointerEvent& Event);
};

UCLASS()
class GEOGRAPH_API UGeographSidebarRow : public UUserWidget
{
    GENERATED_BODY()
public:
    void InitializeRow(UGeographPanel* InPanel, const FGeographArea& Area);
    void CenterArea();
protected:
    virtual void NativeOnInitialized() override;
private:
    UFUNCTION() void Select();
    TWeakObjectPtr<UGeographPanel> Panel;
    FGuid AreaId;
    UPROPERTY() TObjectPtr<class UImage> Icon;
    UPROPERTY() TObjectPtr<UTextBlock> Name;
};

UCLASS()
class GEOGRAPH_API UGeographSidebar : public UUserWidget
{
    GENERATED_BODY()
public:
    void SetPanel(UGeographPanel* InPanel) { Panel = InPanel; }
protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
private:
    UFUNCTION() void IconsAvailable();
    void ActorSpawned(AActor* Actor);
    void StoreAvailable(AGeographAreas* Areas);
    void BindStore(AGeographAreas* NewStore);
    void BindIcons(class AFGIconDatabaseSubsystem* Database);
    void AreasChanged();
    void Rebuild();
    TWeakObjectPtr<UGeographPanel> Panel;
    TWeakObjectPtr<AGeographAreas> Store;
    TWeakObjectPtr<class AFGIconDatabaseSubsystem> IconDatabase;
    FDelegateHandle ActorSpawnedHandle;
    UPROPERTY() TObjectPtr<UVerticalBox> Rows;
};
