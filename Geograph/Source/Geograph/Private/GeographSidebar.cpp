#include "GeographSidebar.h"
#include "GeographPanel.h"
#include "GeographUI.h"
#include "GeographIconPicker.h"
#include "FGIconDatabaseSubsystem.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/HorizontalBox.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Engine/World.h"
#include "Widgets/Input/SButton.h"

TSharedRef<SWidget> UGeographSidebarButton::RebuildWidget()
{
    TSharedRef<SWidget> Widget = Super::RebuildWidget();
    MyButton->SetOnMouseDoubleClick(FPointerEventHandler::CreateUObject(this, &UGeographSidebarButton::DoubleClick));
    return Widget;
}

FReply UGeographSidebarButton::DoubleClick(const FGeometry& Geometry, const FPointerEvent& Event)
{
    if (Event.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
    if (UGeographSidebarRow* CurrentRow = Row.Get()) CurrentRow->CenterArea();
    return FReply::Handled();
}

void UGeographSidebarRow::NativeOnInitialized()
{
    Super::NativeOnInitialized();
    UGeographSidebarButton* Button = WidgetTree->ConstructWidget<UGeographSidebarButton>();
    Button->Row = this;
    WidgetTree->RootWidget = Button;
    Button->OnClicked.AddDynamic(this, &UGeographSidebarRow::Select);
    UHorizontalBox* Content = WidgetTree->ConstructWidget<UHorizontalBox>();
    Button->AddChild(Content);
    USizeBox* IconSize = WidgetTree->ConstructWidget<USizeBox>();
    IconSize->SetWidthOverride(20.f);
    IconSize->SetHeightOverride(20.f);
    Icon = WidgetTree->ConstructWidget<UImage>();
    IconSize->AddChild(Icon);
    Content->AddChildToHorizontalBox(IconSize);
    Name = WidgetTree->ConstructWidget<UTextBlock>();
    { FSlateFontInfo Font = Name->GetFont(); Font.Size = 12; Name->SetFont(Font); }
    Content->AddChildToHorizontalBox(Name);
    Geograph::UI::StyleControls(WidgetTree);
}

void UGeographSidebarRow::InitializeRow(UGeographPanel* InPanel, const FGeographArea& Area)
{
    Panel = InPanel;
    AreaId = Area.Id;
    Name->SetText(FText::FromString(Area.Name));
    UTexture2D* Texture = GeographResolveIcon(this, Area.IconID);
    Icon->SetVisibility(Texture ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    if (Texture) Icon->SetBrushFromTexture(Texture);
}

void UGeographSidebarRow::Select()
{
    if (UGeographPanel* Owner = Panel.Get()) Owner->SelectSidebarArea(AreaId);
}

void UGeographSidebarRow::CenterArea()
{
    if (UGeographPanel* Owner = Panel.Get()) Owner->CenterSidebarArea(AreaId);
}

void UGeographSidebar::NativeOnInitialized()
{
    Super::NativeOnInitialized();
    UVerticalBox* Root = WidgetTree->ConstructWidget<UVerticalBox>();
    WidgetTree->RootWidget = Root;
    UTextBlock* Heading = WidgetTree->ConstructWidget<UTextBlock>();
    { FSlateFontInfo Font = Heading->GetFont(); Font.Size = 13; Heading->SetFont(Font); }
    Heading->SetText(FText::FromString(TEXT("Areas")));
    Root->AddChildToVerticalBox(Heading);
    Rows = WidgetTree->ConstructWidget<UVerticalBox>();
    Root->AddChildToVerticalBox(Rows);
    Geograph::UI::StyleControls(WidgetTree);
}

void UGeographSidebar::NativeConstruct()
{
    Super::NativeConstruct();
    if (UWorld* World = GetWorld())
        ActorSpawnedHandle = World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateUObject(this, &UGeographSidebar::ActorSpawned));
    AGeographAreas::OnStoreAvailable.AddUObject(this, &UGeographSidebar::StoreAvailable);
    BindStore(AGeographAreas::Get(this));
    BindIcons(AFGIconDatabaseSubsystem::Get(this));
    Rebuild();
}

void UGeographSidebar::NativeDestruct()
{
    if (AGeographAreas* Old = Store.Get()) Old->OnAreasChanged.RemoveAll(this);
    AGeographAreas::OnStoreAvailable.RemoveAll(this);
    if (AFGIconDatabaseSubsystem* Old = IconDatabase.Get()) Old->mOnDatabaseAvailable.RemoveDynamic(this, &UGeographSidebar::IconsAvailable);
    if (UWorld* World = GetWorld()) World->RemoveOnActorSpawnedHandler(ActorSpawnedHandle);
    ActorSpawnedHandle.Reset();
    Store.Reset();
    IconDatabase.Reset();
    Super::NativeDestruct();
}

void UGeographSidebar::ActorSpawned(AActor* Actor)
{
    if (AGeographAreas* Areas = Cast<AGeographAreas>(Actor)) { BindStore(Areas); Rebuild(); }
    if (AFGIconDatabaseSubsystem* Database = Cast<AFGIconDatabaseSubsystem>(Actor)) { BindIcons(Database); Rebuild(); }
}

void UGeographSidebar::StoreAvailable(AGeographAreas* Areas)
{
    if (Areas && Areas->GetWorld() == GetWorld()) { BindStore(Areas); Rebuild(); }
}

void UGeographSidebar::BindStore(AGeographAreas* NewStore)
{
    if (NewStore == Store.Get()) return;
    if (AGeographAreas* Old = Store.Get()) Old->OnAreasChanged.RemoveAll(this);
    Store = NewStore;
    if (NewStore) NewStore->OnAreasChanged.AddUObject(this, &UGeographSidebar::AreasChanged);
}

void UGeographSidebar::BindIcons(AFGIconDatabaseSubsystem* Database)
{
    if (Database == IconDatabase.Get()) return;
    if (AFGIconDatabaseSubsystem* Old = IconDatabase.Get()) Old->mOnDatabaseAvailable.RemoveDynamic(this, &UGeographSidebar::IconsAvailable);
    IconDatabase = Database;
    if (Database) Database->mOnDatabaseAvailable.AddUniqueDynamic(this, &UGeographSidebar::IconsAvailable);
}

void UGeographSidebar::AreasChanged() { Rebuild(); }
void UGeographSidebar::IconsAvailable() { Rebuild(); }

void UGeographSidebar::Rebuild()
{
    Rows->ClearChildren();
    if (AGeographAreas* Current = Store.Get())
        for (const FGeographArea& Area : Current->GetAreas())
            if (UGeographSidebarRow* Row = CreateWidget<UGeographSidebarRow>(this, UGeographSidebarRow::StaticClass()))
            {
                Row->InitializeRow(Panel.Get(), Area);
                Rows->AddChildToVerticalBox(Row);
            }
}
