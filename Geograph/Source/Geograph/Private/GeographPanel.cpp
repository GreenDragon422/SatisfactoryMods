#include "GeographPanel.h"
#include "GeographMap.h"
#include "GeographIconPicker.h"
#include "GeographSidebar.h"
#include "GeographUI.h"
#include "FGBlueprintFunctionLibrary.h"
#include "FGPopupWidgetContent.h"
#include "UI/FGPopupWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/PanelWidget.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
#include "Components/WidgetSwitcher.h"
#include "Components/WidgetSwitcherSlot.h"
#include "Components/ScrollBox.h"
#include "Components/Slider.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "UObject/UnrealType.h"
#include "Misc/ConfigCacheIni.h"
#include "Brushes/SlateColorBrush.h"
#include "TimerManager.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"

void Geograph::UI::StyleControls(UWidgetTree* Tree, UButton* PrimaryButton)
{
    if (!Tree)
    {
        return;
    }
    UFont* Font = LoadObject<UFont>(nullptr, TEXT("/Game/FactoryGame/Interface/Font/DescriptionText.DescriptionText"));
    UTexture2D* White = LoadObject<UTexture2D>(nullptr, TEXT("/Game/FactoryGame/Interface/UI/Assets/Shared/01_White.01_White"));
    FSlateBrush Normal;
    Normal.SetResourceObject(White);
    Normal.DrawAs = ESlateBrushDrawType::Image;
    Normal.TintColor = FSlateColor(FLinearColor::FromSRGBColor(FColor(38, 39, 42)));
    FSlateBrush Hovered = Normal;
    Hovered.TintColor = FSlateColor(FLinearColor::FromSRGBColor(FColor(54, 55, 58)));
    FButtonStyle Style;
    Style.SetNormal(Normal);
    Style.SetHovered(Hovered);
    Style.SetPressed(Hovered);
    Style.SetNormalPadding(FMargin(0.f));
    Style.SetPressedPadding(FMargin(0.f));
    TArray<UWidget*> Widgets;
    Tree->GetAllWidgets(Widgets);
    for (UWidget* Widget : Widgets)
    {
        if (UTextBlock* Label = Cast<UTextBlock>(Widget))
        {
            if (Font)
            {
                Label->SetFont(FSlateFontInfo(Font, Label->GetFont().Size));
            }
        }
        if (UButton* Control = Cast<UButton>(Widget))
        {
            FButtonStyle ControlStyle = Style;
            if (Control == PrimaryButton)
            {
                FSlateBrush PrimaryNormal = Normal;
                PrimaryNormal.TintColor = FSlateColor(FLinearColor::FromSRGBColor(FColor(65, 67, 71)));
                FSlateBrush PrimaryHovered = Normal;
                PrimaryHovered.TintColor = FSlateColor(FLinearColor::FromSRGBColor(FColor(85, 87, 91)));
                FSlateBrush PrimaryPressed = Normal;
                PrimaryPressed.TintColor = FSlateColor(FLinearColor::FromSRGBColor(FColor(48, 50, 54)));
                ControlStyle.SetNormal(PrimaryNormal);
                ControlStyle.SetHovered(PrimaryHovered);
                ControlStyle.SetPressed(PrimaryPressed);
            }
            Control->SetStyle(ControlStyle);
            if (UWidget* Content = Control->GetChildAt(0))
            {
                if (UButtonSlot* Slot = Cast<UButtonSlot>(Content->Slot))
                {
                    Slot->SetPadding(Control == PrimaryButton ? FMargin(12.f, 6.f) : FMargin(14.f, 11.f));
                }
            }
        }
    }
}

void UGeographPanel::NativeOnInitialized()
{
    Super::NativeOnInitialized();
    if (!WidgetTree || WidgetTree->RootWidget) return;
    SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    UBorder* Background = WidgetTree->ConstructWidget<UBorder>();
    Background->SetBrush(FSlateColorBrush(FLinearColor::Transparent));
    Background->SetPadding(FMargin(0.f));
    WidgetTree->RootWidget = Background;
    USizeBox* Sized = WidgetTree->ConstructWidget<USizeBox>();
    Background->AddChild(Sized);
    UVerticalBox* Root = WidgetTree->ConstructWidget<UVerticalBox>();
    Sized->AddChild(Root);
    auto MakeButton = [this](UVerticalBox* Parent, const TCHAR* Label, UTextBlock*& OutLabel)
    {
        UButton* Button = WidgetTree->ConstructWidget<UButton>();
        OutLabel = WidgetTree->ConstructWidget<UTextBlock>();
        FSlateFontInfo Font = OutLabel->GetFont();
        Font.Size = 13;
        OutLabel->SetFont(Font);
        OutLabel->SetText(FText::FromString(Label));
        Button->AddChild(OutLabel);
        Parent->AddChildToVerticalBox(Button);
        return Button;
    };
    UTextBlock* Text = WidgetTree->ConstructWidget<UTextBlock>();
    { FSlateFontInfo Font = Text->GetFont(); Font.Size = 16; Text->SetFont(Font); }
    Text->SetText(FText::FromString(TEXT("GeoGraph")));
    Root->AddChildToVerticalBox(Text);
    Controls = WidgetTree->ConstructWidget<UVerticalBox>();
    Root->AddChildToVerticalBox(Controls);
        UButton* Button = MakeButton(Controls, TEXT("Create new area"), Text);
    UButton* NewAreaButton = Button;
    if (UVerticalBoxSlot* NewAreaSlot = Cast<UVerticalBoxSlot>(Button->Slot))
    {
        NewAreaSlot->SetHorizontalAlignment(HAlign_Center);
        NewAreaSlot->SetPadding(FMargin(0.f, 4.f, 0.f, 6.f));
    }
    Button->OnClicked.AddDynamic(this, &UGeographPanel::BeginNewArea);
    Text = WidgetTree->ConstructWidget<UTextBlock>();
    { FSlateFontInfo Font = Text->GetFont(); Font.Size = 12; Text->SetFont(Font); }
    Text->SetText(FText::FromString(TEXT("Select a border; drag edges to resize; Shift+drag to move.")));
    Text->SetAutoWrapText(true);
    Controls->AddChildToVerticalBox(Text);
    SelectedAreaLabel = WidgetTree->ConstructWidget<UTextBlock>();
    { FSlateFontInfo Font = SelectedAreaLabel->GetFont(); Font.Size = 13; SelectedAreaLabel->SetFont(Font); }
    SelectedAreaLabel->SetAutoWrapText(true);
    SelectedAreaLabel->SetText(FText::FromString(TEXT("Selected area: None")));
    Controls->AddChildToVerticalBox(SelectedAreaLabel);
    Button = MakeButton(Controls, TEXT("Terrain heatmap: off"), Text);
    HeatmapLabel = Text;
    Button->OnClicked.AddDynamic(this, &UGeographPanel::ToggleHeatmap);
    if (GConfig) GConfig->GetBool(TEXT("Geograph"), TEXT("HeatmapWholeMap"), bHeatmapWholeMap, GGameUserSettingsIni);
    Button = MakeButton(Controls, bHeatmapWholeMap ? TEXT("Heatmap scope: Whole map") : TEXT("Heatmap scope: Selected area"), Text);
    HeatmapScopeLabel = Text;
    Button->OnClicked.AddDynamic(this, &UGeographPanel::ToggleHeatmapScope);
    if (GConfig) GConfig->GetFloat(TEXT("Geograph"), TEXT("HeatmapOpacity"), HeatmapOpacity, GGameUserSettingsIni);
    HeatmapOpacity = FMath::IsFinite(HeatmapOpacity) ? FMath::Clamp(HeatmapOpacity, 0.f, 1.f) : 0.45f;
    HeatmapOpacityLabel = WidgetTree->ConstructWidget<UTextBlock>();
    { FSlateFontInfo Font = HeatmapOpacityLabel->GetFont(); Font.Size = 12; HeatmapOpacityLabel->SetFont(Font); }
    HeatmapOpacityLabel->SetText(FText::FromString(FString::Printf(TEXT("Heatmap opacity: %d%%"), FMath::RoundToInt(HeatmapOpacity * 100.f))));
    Controls->AddChildToVerticalBox(HeatmapOpacityLabel);
    HeatmapOpacitySlider = WidgetTree->ConstructWidget<USlider>();
    HeatmapOpacitySlider->SetMinValue(0.f);
    HeatmapOpacitySlider->SetMaxValue(1.f);
    HeatmapOpacitySlider->SetValue(HeatmapOpacity);
    HeatmapOpacitySlider->OnValueChanged.AddDynamic(this, &UGeographPanel::SetHeatmapOpacity);
    HeatmapOpacitySlider->OnMouseCaptureEnd.AddDynamic(this, &UGeographPanel::SaveHeatmapOpacity);
    HeatmapOpacitySlider->OnControllerCaptureEnd.AddDynamic(this, &UGeographPanel::SaveHeatmapOpacity);
    Controls->AddChildToVerticalBox(HeatmapOpacitySlider);
    Summary = WidgetTree->ConstructWidget<UTextBlock>();
    { FSlateFontInfo Font = Summary->GetFont(); Font.Size = 12; Summary->SetFont(Font); }
    Summary->SetAutoWrapText(true);
    Controls->AddChildToVerticalBox(Summary);
    SaveControls = WidgetTree->ConstructWidget<UVerticalBox>();
    Controls->AddChildToVerticalBox(SaveControls);
    NameInput = WidgetTree->ConstructWidget<UEditableTextBox>();
    { FSlateFontInfo Font = NameInput->WidgetStyle.TextStyle.Font; Font.Size = 13; NameInput->WidgetStyle.SetFont(Font); }
    NameInput->WidgetStyle.SetForegroundColor(FSlateColor(FLinearColor::Black));
    NameInput->WidgetStyle.SetFocusedForegroundColor(FSlateColor(FLinearColor::Black));
    NameInput->WidgetStyle.TextStyle.SetColorAndOpacity(FSlateColor(FLinearColor::Black));
    NameInput->SetHintText(FText::FromString(TEXT("Area name")));
    NameInput->OnTextCommitted.AddDynamic(this, &UGeographPanel::CommitName);
    UHorizontalBox* IconControls = WidgetTree->ConstructWidget<UHorizontalBox>();
    SaveControls->AddChildToVerticalBox(IconControls);
    Button = WidgetTree->ConstructWidget<UButton>();
    Button->SetToolTipText(FText::FromString(TEXT("Choose area icon")));
    UHorizontalBoxSlot* IconSlot = IconControls->AddChildToHorizontalBox(Button);
    IconSlot->SetVerticalAlignment(VAlign_Center);
    Button->OnClicked.AddDynamic(this, &UGeographPanel::ChooseIcon);
    IconPreviewContainer = WidgetTree->ConstructWidget<USizeBox>();
    IconPreviewContainer->SetWidthOverride(46.f);
    IconPreviewContainer->SetHeightOverride(46.f);
    Button->AddChild(IconPreviewContainer);
    IconPreviewSwitcher = WidgetTree->ConstructWidget<UWidgetSwitcher>();
    IconPreviewContainer->AddChild(IconPreviewSwitcher);
    Text = WidgetTree->ConstructWidget<UTextBlock>();
    { FSlateFontInfo Font = Text->GetFont(); Font.Size = 12; Text->SetFont(Font); }
    Text->SetText(FText::FromString(TEXT("+")));
    Text->SetJustification(ETextJustify::Center);
    IconPreviewSwitcher->AddChild(Text);
    if (UWidgetSwitcherSlot* GlyphSlot = Cast<UWidgetSwitcherSlot>(Text->Slot))
    {
        GlyphSlot->SetHorizontalAlignment(HAlign_Center);
        GlyphSlot->SetVerticalAlignment(VAlign_Center);
    }
    IconPreview = WidgetTree->ConstructWidget<UImage>();
    IconPreviewSwitcher->AddChild(IconPreview);
    Text = WidgetTree->ConstructWidget<UTextBlock>();
    { FSlateFontInfo Font = Text->GetFont(); Font.Size = 12; Text->SetFont(Font); }
    Text->SetText(FText::FromString(TEXT("?")));
    Text->SetJustification(ETextJustify::Center);
    IconPreviewSwitcher->AddChild(Text);
    if (UWidgetSwitcherSlot* GlyphSlot = Cast<UWidgetSwitcherSlot>(Text->Slot))
    {
        GlyphSlot->SetHorizontalAlignment(HAlign_Center);
        GlyphSlot->SetVerticalAlignment(VAlign_Center);
    }
    UHorizontalBoxSlot* NameSlot = IconControls->AddChildToHorizontalBox(NameInput);
    NameSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    NameSlot->SetVerticalAlignment(VAlign_Center);
    Button = MakeButton(SaveControls, TEXT("Border color"), Text);
    BorderColorLabel = Text;
    Button->OnClicked.AddDynamic(this, &UGeographPanel::ChooseBorderColor);
    Button = MakeButton(SaveControls, TEXT("Delete selected area"), Text);
    Button->OnClicked.AddDynamic(this, &UGeographPanel::DeleteArea);
    SaveControls->SetVisibility(ESlateVisibility::Collapsed);
    Status = WidgetTree->ConstructWidget<UTextBlock>();
    { FSlateFontInfo Font = Status->GetFont(); Font.Size = 12; Status->SetFont(Font); }
    Status->SetAutoWrapText(true);
    Controls->AddChildToVerticalBox(Status);
    Geograph::UI::StyleControls(WidgetTree, NewAreaButton);
    if (UButtonSlot* IconButtonSlot = Cast<UButtonSlot>(IconPreviewContainer->Slot)) IconButtonSlot->SetPadding(FMargin(4.f));
    RefreshSummary();
}

void UGeographPanel::NativeConstruct()
{
    Super::NativeConstruct();
    SyncSelection();
    RefreshSummary();
}

void UGeographPanelHost::NativeOnInitialized()
{
    Super::NativeOnInitialized();
    SetVisibility(ESlateVisibility::HitTestInvisible);
}

void UGeographPanelHost::NativeConstruct()
{
    Super::NativeConstruct();
#if WITH_EDITOR
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().SetTimerForNextTick(this, &UGeographPanelHost::DeferredEditorSetup);
    }
#endif
}

#if WITH_EDITOR
void UGeographPanelHost::DeferredEditorSetup()
{
    SetupMapMenu(GetTypedOuter<UUserWidget>());
}
#endif

void UGeographPanelHost::SetupMapMenu(UUserWidget* Container)
{
    if (UUserWidget* PreviousMenu = MapMenu.Get())
    {
        if (FMulticastDelegateProperty* Event = FindFProperty<FMulticastDelegateProperty>(PreviousMenu->GetClass(), TEXT("OnMapMenuInitilized")))
        {
            FScriptDelegate Delegate;
            Delegate.BindUFunction(this, TEXT("EnsureMenu"));
            Event->RemoveDelegate(Delegate, PreviousMenu);
        }
    }
    MapContainer = Container;
    UUserWidget* Menu = Container && Container->WidgetTree ? Cast<UUserWidget>(Container->WidgetTree->FindWidget(TEXT("BPW_MapMenu"))) : nullptr;
    MapMenu = Menu;
    if (Menu)
    {
        FMulticastDelegateProperty* Event = FindFProperty<FMulticastDelegateProperty>(Menu->GetClass(), TEXT("OnMapMenuInitilized"));
        UFunction* Handler = FindFunction(TEXT("EnsureMenu"));
        if (Event && Handler && Event->SignatureFunction && Event->SignatureFunction->IsSignatureCompatibleWith(Handler))
        {
            FScriptDelegate Delegate;
            Delegate.BindUFunction(this, TEXT("EnsureMenu"));
            Event->RemoveDelegate(Delegate, Menu);
            Event->AddDelegate(Delegate, Menu, Event->ContainerPtrToValuePtr<void>(Menu));
        }
    }
    EnsureMenu();
}

void UGeographPanel::NativeDestruct()
{
    ++IconPickerGeneration;
    SaveHeatmapOpacity();
    Super::NativeDestruct();
}

void UGeographPanelHost::NativeDestruct()
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearAllTimersForObject(this);
    }
    if (UUserWidget* Menu = MapMenu.Get())
    {
        if (FMulticastDelegateProperty* Event = FindFProperty<FMulticastDelegateProperty>(Menu->GetClass(), TEXT("OnMapMenuInitilized")))
        {
            FScriptDelegate Delegate;
            Delegate.BindUFunction(this, TEXT("EnsureMenu"));
            Event->RemoveDelegate(Delegate, Menu);
        }
    }
    MapMenu.Reset();
    for (UButton* Button : PeerButtons)
    {
        if (Button)
        {
            Button->OnClicked.RemoveDynamic(this, &UGeographPanelHost::PeerTabClicked);
        }
    }
    PeerButtons.Reset();
    Super::NativeDestruct();
}

void UGeographPanel::NativeTick(const FGeometry& Geometry, float DeltaTime)
{
    Super::NativeTick(Geometry, DeltaTime);
    SyncSelection();
    if ((SummaryElapsed += DeltaTime) >= 0.25f)
    {
        SummaryElapsed = 0.f;
        RefreshSummary();
    }
}

void UGeographPanelHost::EnsureMenu()
{
    UUserWidget* Container = MapContainer.Get();
    UWidgetTree* Tree = Container ? Container->WidgetTree : nullptr;
    UWidget* VanillaMenu = Tree ? Tree->FindWidget(TEXT("BPW_MapMenu")) : nullptr;
    UCanvasPanelSlot* SourceSlot = VanillaMenu ? Cast<UCanvasPanelSlot>(VanillaMenu->Slot) : nullptr;
    UPanelWidget* MenuParent = VanillaMenu ? VanillaMenu->GetParent() : nullptr;
    if (!Tree || !SourceSlot || !MenuParent)
    {
        return;
    }
    if (!MenuRoot)
    {
        UBorder* Background = Tree->ConstructWidget<UBorder>(UBorder::StaticClass(), MakeUniqueObjectName(Tree, UBorder::StaticClass(), TEXT("GeographMenu")));
        Background->SetBrushColor(FLinearColor::FromSRGBColor(FColor(24, 25, 27, 245)));
        Background->SetPadding(FMargin(22.f, 18.f));
        UScrollBox* Scroll = Tree->ConstructWidget<UScrollBox>();
        Background->AddChild(Scroll);
        UVerticalBox* Content = Tree->ConstructWidget<UVerticalBox>();
        Scroll->AddChild(Content);
        Panel = CreateWidget<UGeographPanel>(Container, UGeographPanel::StaticClass());
        Sidebar = CreateWidget<UGeographSidebar>(Container, UGeographSidebar::StaticClass());
        if (!Panel || !Sidebar)
        {
            return;
        }
        Panel->SetMapContainer(Container);
        Sidebar->SetPanel(Panel);
        Content->AddChildToVerticalBox(Panel);
        Content->AddChildToVerticalBox(Sidebar);
        UCanvasPanelSlot* MenuSlot = Cast<UCanvasPanelSlot>(MenuParent->AddChild(Background));
        if (!MenuSlot)
        {
            Background->RemoveFromParent();
            return;
        }
        MenuSlot->SetLayout(SourceSlot->GetLayout());
        MenuSlot->SetPosition(SourceSlot->GetPosition());
        MenuSlot->SetSize(SourceSlot->GetSize());
        MenuSlot->SetAutoSize(SourceSlot->GetAutoSize());
        MenuSlot->SetZOrder(SourceSlot->GetZOrder());
        MenuRoot = Background;
        MenuRoot->SetVisibility(ESlateVisibility::Collapsed);
    }
    if (!Tab)
    {
        UHorizontalBox* Row = Cast<UHorizontalBox>(Tree->FindWidget(TEXT("MenuShowHideButtonHBox")));
        if (!Row)
        {
            Row = Cast<UHorizontalBox>(Tree->FindWidget(TEXT("PathFinderMenuShowHideButtonHBox")));
        }
        if (!Row)
        {
            UWidget* VanillaTab = Tree->FindWidget(TEXT("ShowHideButton"));
            UCanvasPanelSlot* OldSlot = VanillaTab ? Cast<UCanvasPanelSlot>(VanillaTab->Slot) : nullptr;
            int32 Index = INDEX_NONE;
            UPanelWidget* Parent = VanillaTab ? UWidgetTree::FindWidgetParent(VanillaTab, Index) : nullptr;
            if (!OldSlot || !Parent || Index == INDEX_NONE)
            {
                return;
            }
            const FAnchorData Layout = OldSlot->GetLayout();
            const FVector2D Position = OldSlot->GetPosition();
            const FVector2D Size = OldSlot->GetSize();
            const bool bAutoSize = OldSlot->GetAutoSize();
            const int32 ZOrder = OldSlot->GetZOrder();
            Parent->RemoveChildAt(Index);
            Row = Tree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("PathFinderMenuShowHideButtonHBox"));
            UCanvasPanelSlot* NewSlot = Cast<UCanvasPanelSlot>(Parent->InsertChildAt(Index, Row));
            if (!NewSlot)
            {
                if (UCanvasPanelSlot* Restored = Cast<UCanvasPanelSlot>(Parent->InsertChildAt(Index, VanillaTab)))
                {
                    Restored->SetLayout(Layout);
                    Restored->SetPosition(Position);
                    Restored->SetSize(Size);
                    Restored->SetAutoSize(bAutoSize);
                    Restored->SetZOrder(ZOrder);
                }
                return;
            }
            NewSlot->SetLayout(Layout);
            NewSlot->SetPosition(Position);
            NewSlot->SetSize(Size);
            NewSlot->SetAutoSize(bAutoSize);
            NewSlot->SetZOrder(ZOrder);
            Row->AddChild(VanillaTab);
        }
        UClass* ButtonClass = LoadClass<UUserWidget>(nullptr, TEXT("/Game/FactoryGame/Interface/UI/InGame/-Shared/Widget_StandardButton.Widget_StandardButton_C"));
        UUserWidget* NewTab = ButtonClass ? Tree->ConstructWidget<UUserWidget>(ButtonClass, MakeUniqueObjectName(Tree, ButtonClass, TEXT("GeographMenuTab"))) : nullptr;
        if (!NewTab)
        {
            return;
        }
        if (FTextProperty* Text = FindFProperty<FTextProperty>(NewTab->GetClass(), TEXT("mText")))
        {
            *Text->ContainerPtrToValuePtr<FText>(NewTab) = NSLOCTEXT("Geograph", "MenuTab", "Geograph");
        }
        NewTab->TakeWidget();
        UButton* Button = NewTab->WidgetTree ? Cast<UButton>(NewTab->WidgetTree->FindWidget(TEXT("mButton"))) : nullptr;
        UHorizontalBoxSlot* TabSlot = Button ? Row->AddChildToHorizontalBox(NewTab) : nullptr;
        if (!TabSlot)
        {
            return;
        }
        TabSlot->SetPadding(FMargin(10.f, 0.f, 0.f, 0.f));
        Tab = NewTab;
        TabButton = Button;
        TabButton->OnClicked.AddDynamic(this, &UGeographPanelHost::ToggleMenu);
    }
    BindPeerTabs();
}

void UGeographPanelHost::BindPeerTabs()
{
    UUserWidget* Container = MapContainer.Get();
    UWidgetTree* Tree = Container ? Container->WidgetTree : nullptr;
    if (!Tree)
    {
        return;
    }
    UHorizontalBox* Row = Cast<UHorizontalBox>(Tree->FindWidget(TEXT("MenuShowHideButtonHBox")));
    if (!Row)
    {
        Row = Cast<UHorizontalBox>(Tree->FindWidget(TEXT("PathFinderMenuShowHideButtonHBox")));
    }
    if (!Row)
    {
        return;
    }
    for (UWidget* Child : Row->GetAllChildren())
    {
        UUserWidget* Peer = Cast<UUserWidget>(Child);
        if (!Peer || Peer == Tab || !Peer->WidgetTree)
        {
            continue;
        }
        UButton* Button = Cast<UButton>(Peer->WidgetTree->FindWidget(TEXT("mButton")));
        if (!Button)
        {
            UUserWidget* Standard = Cast<UUserWidget>(Peer->WidgetTree->FindWidget(TEXT("PathFinderRouteStandardButton")));
            Button = Standard && Standard->WidgetTree ? Cast<UButton>(Standard->WidgetTree->FindWidget(TEXT("mButton"))) : nullptr;
        }
        if (Button && !PeerButtons.Contains(Button))
        {
            PeerButtons.Add(Button);
            Button->OnClicked.AddDynamic(this, &UGeographPanelHost::PeerTabClicked);
        }
    }
}

void UGeographPanelHost::PeerTabClicked()
{
    if (!bChangingMenu && MenuRoot)
    {
        MenuRoot->SetVisibility(ESlateVisibility::Collapsed);
    }
}

void UGeographPanelHost::ToggleMenu()
{
    if (!MenuRoot || bChangingMenu)
    {
        return;
    }
    if (MenuRoot->GetVisibility() != ESlateVisibility::Collapsed)
    {
        MenuRoot->SetVisibility(ESlateVisibility::Collapsed);
        return;
    }
    OpenMenu();
}

bool UGeographPanelHost::OwnsMap(const UGeographMap* Map) const
{
    return Map && UGeographMap::Find(MapContainer.Get()) == Map;
}

void UGeographPanelHost::OpenArea(FGuid Id)
{
    if (!Panel || !Id.IsValid()) return;
    if (Panel->SelectSidebarArea(Id)) OpenMenu();
}

void UGeographPanelHost::OpenMenu()
{
    if (!MenuRoot || bChangingMenu) return;
    if (MenuRoot->GetVisibility() != ESlateVisibility::Collapsed) return;
    BindPeerTabs();
    TGuardValue<bool> Guard(bChangingMenu, true);
    UUserWidget* Container = MapContainer.Get();
    UWidgetTree* Tree = Container ? Container->WidgetTree : nullptr;
    UWidget* Vanilla = Tree ? Tree->FindWidget(TEXT("BPW_MapMenu")) : nullptr;
    UPanelWidget* Parent = Vanilla ? Vanilla->GetParent() : nullptr;
    const TCHAR* PeerMenuNames[] = { TEXT("BPW_MapMenu"), TEXT("CartographMenu"), TEXT("PathFinderRouteMapMenu") };
    const TCHAR* PeerTabNames[] = { TEXT("ShowHideButton"), TEXT("CartographMenuShowHideButton"), TEXT("PathFinderRouteMapTab") };
    for (int32 Index = 0; Index < 3; ++Index)
    {
        UWidget* PeerMenu = Tree ? Tree->FindWidget(PeerMenuNames[Index]) : nullptr;
        if (!PeerMenu && Parent)
        {
            for (UWidget* Child : Parent->GetAllChildren())
            {
                if (Child && Child->GetName() == PeerMenuNames[Index])
                {
                    PeerMenu = Child;
                    break;
                }
            }
        }
        if (!PeerMenu || PeerMenu->GetVisibility() == ESlateVisibility::Collapsed)
        {
            continue;
        }
        UUserWidget* PeerTab = Tree ? Cast<UUserWidget>(Tree->FindWidget(PeerTabNames[Index])) : nullptr;
        UHorizontalBox* Row = Cast<UHorizontalBox>(Tree->FindWidget(TEXT("MenuShowHideButtonHBox")));
        if (!Row)
        {
            Row = Cast<UHorizontalBox>(Tree->FindWidget(TEXT("PathFinderMenuShowHideButtonHBox")));
        }
        if (!PeerTab && Row)
        {
            for (UWidget* Child : Row->GetAllChildren())
            {
                if (Child && Child->GetName() == PeerTabNames[Index])
                {
                    PeerTab = Cast<UUserWidget>(Child);
                    break;
                }
            }
        }
        UButton* Button = PeerTab && PeerTab->WidgetTree ? Cast<UButton>(PeerTab->WidgetTree->FindWidget(TEXT("mButton"))) : nullptr;
        if (!Button && PeerTab && PeerTab->WidgetTree)
        {
            UUserWidget* Standard = Cast<UUserWidget>(PeerTab->WidgetTree->FindWidget(TEXT("PathFinderRouteStandardButton")));
            Button = Standard && Standard->WidgetTree ? Cast<UButton>(Standard->WidgetTree->FindWidget(TEXT("mButton"))) : nullptr;
        }
        if (Button)
        {
            Button->OnClicked.Broadcast();
        }
    }
    MenuRoot->SetVisibility(ESlateVisibility::Visible);
}

bool UGeographPanel::SelectSidebarArea(FGuid Id)
{
    UGeographMap* Map = UGeographMap::Find(MapContainer.Get());
    if (!Map || !Map->SelectArea(Id)) return false;
    SyncSelection();
    RefreshSummary();
    return true;
}

void UGeographPanel::CenterSidebarArea(FGuid Id)
{
    AGeographAreas* Store = AGeographAreas::Get(this);
    UGeographMap* Layer = UGeographMap::Find(MapContainer.Get());
    UUserWidget* Map = Layer ? Layer->GetTypedOuter<UUserWidget>() : nullptr;
    if (!Store || !Map || !Id.IsValid()) return;
    const FGeographArea* Area = Store->GetAreas().FindByPredicate([Id](const FGeographArea& Item) { return Item.Id == Id; });
    UFunction* Scroll = Map->FindFunction(TEXT("ScrollToWorldPosition"));
    FStructProperty* Position = Scroll ? FindFProperty<FStructProperty>(Scroll, TEXT("WorldLocation")) : nullptr;
    if (!Area || !Scroll || !Position || Position->Struct != TBaseStructure<FVector>::Get() ||
        !Position->HasAnyPropertyFlags(CPF_Parm) || Position->HasAnyPropertyFlags(CPF_OutParm | CPF_ReferenceParm) ||
        Position->GetOffset_ForUFunction() != 0 || Scroll->NumParms != 1 || Scroll->ParmsSize != sizeof(FVector)) return;
    const FVector2D Midpoint = (Area->Min + Area->Max) * 0.5;
    FVector Location(Midpoint.X, Midpoint.Y, 0.0);
    Map->ProcessEvent(Scroll, &Location);
}

void UGeographPanel::RefreshSummary()
{
    if (!Summary) return;
    UGeographMap* Map = UGeographMap::Find(MapContainer.Get());
    const FString Value = Map ? Map->GetSelectionSummary() : TEXT("Map unavailable.");
    if (!Summary->GetText().ToString().Equals(Value)) Summary->SetText(FText::FromString(Value));
}

void UGeographPanel::BeginNewArea()
{
    UGeographMap* Map = UGeographMap::Find(MapContainer.Get());
    if (!Map) { Status->SetText(FText::FromString(TEXT("Map unavailable."))); return; }
    if (Map->IsPending()) { Status->SetText(FText::FromString(TEXT("Waiting for area changes."))); return; }
    Map->BeginNewArea();
    Status->SetText(FText::FromString(TEXT("Drag on the map to create an area.")));
}

void UGeographPanel::ToggleHeatmap()
{
    UGeographMap* Map = UGeographMap::Find(MapContainer.Get());
    if (!Map) { Status->SetText(FText::FromString(TEXT("Map unavailable."))); return; }
    bHeatmap = !bHeatmap;
    Map->SetHeatmap(bHeatmap);
    HeatmapLabel->SetText(FText::FromString(bHeatmap ? TEXT("Terrain heatmap: on") : TEXT("Terrain heatmap: off")));
    Status->SetText(FText::GetEmpty());
}

void UGeographPanel::ToggleHeatmapScope()
{
    bHeatmapWholeMap = !bHeatmapWholeMap;
    HeatmapScopeLabel->SetText(FText::FromString(bHeatmapWholeMap ? TEXT("Heatmap scope: Whole map") : TEXT("Heatmap scope: Selected area")));
    if (UGeographMap* Map = UGeographMap::Find(MapContainer.Get())) Map->SetHeatmapWholeMap(bHeatmapWholeMap);
    if (GConfig)
    {
        GConfig->SetBool(TEXT("Geograph"), TEXT("HeatmapWholeMap"), bHeatmapWholeMap, GGameUserSettingsIni);
        GConfig->Flush(false, GGameUserSettingsIni);
    }
}

void UGeographPanel::SetHeatmapOpacity(float Value)
{
    HeatmapOpacity = FMath::IsFinite(Value) ? FMath::Clamp(Value, 0.f, 1.f) : 0.45f;
    HeatmapOpacityLabel->SetText(FText::FromString(FString::Printf(TEXT("Heatmap opacity: %d%%"), FMath::RoundToInt(HeatmapOpacity * 100.f))));
    if (UGeographMap* Map = UGeographMap::Find(MapContainer.Get())) Map->SetHeatmapOpacity(HeatmapOpacity);
}

void UGeographPanel::SaveHeatmapOpacity()
{
    if (!GConfig) return;
    GConfig->SetFloat(TEXT("Geograph"), TEXT("HeatmapOpacity"), HeatmapOpacity, GGameUserSettingsIni);
    GConfig->Flush(false, GGameUserSettingsIni);
}

void UGeographPanel::SyncSelection()
{
    TGuardValue<bool> Guard(bSynchronizing, true);
    UGeographMap* Map = ActiveMap.Get();
    if (!IsValid(Map) || !Map->GetParent())
    {
        Map = UGeographMap::Find(MapContainer.Get());
    }
    if (Map != ActiveMap.Get())
    {
        ActiveMap = Map;
        if (Map)
        {
            Map->SetHeatmap(bHeatmap);
            Map->SetHeatmapWholeMap(bHeatmapWholeMap);
            Map->SetHeatmapOpacity(HeatmapOpacity);
        }
    }
    const FGuid Id = Map ? Map->GetSelectedId() : FGuid();
    const bool bPending = Map && Map->IsPending();
    const bool bPendingFinished = bWasPending && !bPending;
    bWasPending = bPending;
    const bool bChanged = Id != DisplayedId;
    if (bChanged) { DisplayedId = Id; ++IconPickerGeneration; Status->SetText(FText::GetEmpty()); }
    const FString SelectedText = Id.IsValid() && Map
        ? FString::Printf(TEXT("Selected area: %s"), *Map->GetSelectionName()) : TEXT("Selected area: None");
    if (SelectedAreaLabel->GetText().ToString() != SelectedText) SelectedAreaLabel->SetText(FText::FromString(SelectedText));
    SaveControls->SetVisibility(Id.IsValid() ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    SaveControls->SetIsEnabled(Map && !bPending && !Map->IsCreatingArea());
    if (!Map) { Status->SetText(FText::FromString(TEXT("Map unavailable."))); return; }
    if (bPending) Status->SetText(FText::FromString(TEXT("Waiting for area changes.")));
    else if (Status->GetText().ToString() == TEXT("Waiting for area changes.") ||
             Status->GetText().ToString() == TEXT("Map unavailable.")) Status->SetText(FText::GetEmpty());
    if (!Id.IsValid()) return;
    const FLinearColor Color = Map->GetSelectionBorderColor();
    const FColor Swatch = Color.ToFColor(true);
    BorderColorLabel->SetText(FText::FromString(FString::Printf(TEXT("Border color: #%02X%02X%02X"), Swatch.R, Swatch.G, Swatch.B)));
    BorderColorLabel->SetColorAndOpacity(FSlateColor(Color));
    if (bChanged || (!NameInput->HasKeyboardFocus() && !NameInput->HasFocusedDescendants() &&
        (bPendingFinished || NameInput->GetText().ToString() != Map->GetSelectionName())))
    {
        const FString Name = Map->GetSelectionName();
        if (NameInput->GetText().ToString() != Name) NameInput->SetText(FText::FromString(Name));
    }
    const int32 Icon = Map->GetSelectionIcon();
    if (bChanged || Icon != PendingIcon) { PendingIcon = Icon; RefreshIconPreview(); }
}

void UGeographPanel::CommitName(const FText& Text, ETextCommit::Type CommitMethod)
{
    UGeographMap* Map = UGeographMap::Find(MapContainer.Get());
    if (bSynchronizing || !Map || !DisplayedId.IsValid() || Map->GetSelectedId() != DisplayedId || Map->IsPending()) return;
    if (CommitMethod != ETextCommit::OnEnter && CommitMethod != ETextCommit::OnUserMovedFocus) return;
    if (Text.ToString() == Map->GetSelectionName()) return;
    if (!Map->RenameSelected(Text.ToString()))
    {
        Status->SetText(FText::FromString(TEXT("Could not rename area. Use a name of 1–128 characters.")));
        NameInput->SetText(FText::FromString(Map->GetSelectionName()));
    }
}

void UGeographPanel::ChooseIcon()
{
    TWeakObjectPtr<UGeographPanel> WeakThis(this);
    const uint32 Generation = ++IconPickerGeneration;
    const FGuid Id = DisplayedId;
    if (!GeographOpenIconPicker(this, MapContainer.Get(), PendingIcon, [WeakThis, Generation, Id](int32 IconID)
    {
        if (UGeographPanel* Panel = WeakThis.Get())
        {
            UGeographMap* Map = UGeographMap::Find(Panel->MapContainer.Get());
            if (Panel->IconPickerGeneration == Generation && Map && Id.IsValid() && Map->GetSelectedId() == Id && !Map->IsPending())
            {
                if (!Map->SetSelectedIcon(IconID)) Panel->Status->SetText(FText::FromString(TEXT("Could not update the area icon.")));
                Panel->SyncSelection();
            }
        }
    })) Status->SetText(FText::FromString(TEXT("Icon picker unavailable.")));
}

void UGeographPanel::ChooseBorderColor()
{
    UGeographMap* Map = UGeographMap::Find(MapContainer.Get());
    if (!Map || !DisplayedId.IsValid() || Map->GetSelectedId() != DisplayedId || Map->IsPending() || BorderColorPickerContent) return;

    APlayerController* PlayerController = GetOwningPlayer();
    UClass* PickerClass = StaticLoadClass(UFGPopupWidgetContent::StaticClass(), nullptr,
        TEXT("/Game/FactoryGame/Interface/UI/InGame/ColorPicker/BPW_ColorPickerPopup.BPW_ColorPickerPopup_C"));
    if (!PlayerController || !PickerClass || !PickerClass->IsChildOf(UFGPopupWidgetContent::StaticClass()))
    {
        Status->SetText(FText::FromString(TEXT("Border color picker unavailable.")));
        return;
    }

    FStructProperty* StartColorProperty = FindFProperty<FStructProperty>(PickerClass, TEXT("mStartColor"));
    if (!StartColorProperty || StartColorProperty->Struct != TBaseStructure<FLinearColor>::Get() ||
        !StartColorProperty->HasAnyPropertyFlags(CPF_ExposeOnSpawn))
    {
        Status->SetText(FText::FromString(TEXT("Border color picker has an unsupported contract.")));
        return;
    }

    UFGPopupWidgetContent* Content = CreateWidget<UFGPopupWidgetContent>(this, PickerClass);
    if (!Content)
    {
        Status->SetText(FText::FromString(TEXT("Border color picker unavailable.")));
        return;
    }

    const FLinearColor InitialColor = Map->GetSelectionBorderColor();
    StartColorProperty->SetValue_InContainer(Content, &InitialColor);
    BorderColorPickerContent = Content;
    BorderColorPickerMap = Map;
    BorderColorPickerAreaId = DisplayedId;
    BorderColorPickerStartColor = InitialColor;

    FPopupClosed CloseDelegate;
    CloseDelegate.BindDynamic(this, &UGeographPanel::BorderColorPickerClosed);
    UFGBlueprintFunctionLibrary::AddPopupWithContent(PlayerController,
        FText::FromString(TEXT("Choose border color")), FText::GetEmpty(), CloseDelegate,
        Content, FKey(), PID_OK_CANCEL, this);
}

void UGeographPanel::BorderColorPickerClosed(bool ConfirmClicked)
{
    UFGPopupWidgetContent* Content = BorderColorPickerContent;
    UGeographMap* SnapshotMap = BorderColorPickerMap.Get();
    const FGuid AreaId = BorderColorPickerAreaId;
    const FLinearColor StartColor = BorderColorPickerStartColor;

    BorderColorPickerContent = nullptr;
    BorderColorPickerMap.Reset();
    BorderColorPickerAreaId.Invalidate();
    BorderColorPickerStartColor = FLinearColor::Transparent;

    if (!ConfirmClicked || !Content || !SnapshotMap || !AreaId.IsValid()) return;
    UGeographMap* CurrentMap = UGeographMap::Find(MapContainer.Get());
    if (CurrentMap != SnapshotMap || CurrentMap->GetSelectedId() != AreaId || CurrentMap->IsPending() ||
        CurrentMap->GetSelectionBorderColor() != StartColor) return;

    UFunction* GetColorFunction = Content->FindFunction(TEXT("GetColor"));
    FStructProperty* OutputColorProperty = GetColorFunction
        ? FindFProperty<FStructProperty>(GetColorFunction, TEXT("Color"))
        : nullptr;
    bool bOnlyColorOutput = GetColorFunction && OutputColorProperty &&
        OutputColorProperty->Struct == TBaseStructure<FLinearColor>::Get() &&
        OutputColorProperty->HasAllPropertyFlags(CPF_Parm | CPF_OutParm) &&
        !OutputColorProperty->HasAnyPropertyFlags(CPF_ReturnParm);
    int32 ParameterCount = 0;
    if (GetColorFunction)
    {
        for (TFieldIterator<FProperty> It(GetColorFunction); It; ++It)
        {
            if ((*It)->HasAnyPropertyFlags(CPF_Parm))
            {
                ++ParameterCount;
                if (*It != OutputColorProperty) bOnlyColorOutput = false;
            }
        }
    }
    if (!bOnlyColorOutput || ParameterCount != 1)
    {
        Status->SetText(FText::FromString(TEXT("Border color picker has an unsupported contract.")));
        return;
    }

    struct FGetColorParams
    {
        FLinearColor Color = FLinearColor::Transparent;
    } Params;
    if (GetColorFunction->ParmsSize != sizeof(FGetColorParams) ||
        OutputColorProperty->GetOffset_ForInternal() != STRUCT_OFFSET(FGetColorParams, Color))
    {
        Status->SetText(FText::FromString(TEXT("Border color picker has an unsupported contract.")));
        return;
    }
    Content->ProcessEvent(GetColorFunction, &Params);
    FLinearColor SelectedColor = FLinearColor::Transparent;
    OutputColorProperty->CopyCompleteValue(&SelectedColor, &Params.Color);

    if (!CurrentMap->SetSelectedBorderColor(SelectedColor))
        Status->SetText(FText::FromString(TEXT("Could not update the border color.")));
    SyncSelection();
}

void UGeographPanel::RefreshIconPreview()
{
    UTexture2D* Texture = GeographResolveIcon(this, PendingIcon);
    if (IconPreview)
    {
        if (Texture)
        {
            IconPreview->SetBrushFromTexture(Texture, false);
            IconPreviewSwitcher->SetActiveWidgetIndex(1);
        }
        else
        {
            IconPreview->SetBrush(FSlateBrush());
            IconPreviewSwitcher->SetActiveWidgetIndex(PendingIcon == INDEX_NONE ? 0 : 2);
        }
    }
}

void UGeographPanel::DeleteArea()
{
    UGeographMap* Map = UGeographMap::Find(MapContainer.Get());
    if (!Map || !Map->DeleteSelection())
    {
        Status->SetText(FText::FromString(TEXT("Select a saved area before deleting.")));
        return;
    }
    ++IconPickerGeneration;
    SyncSelection();
    if (Map->IsPending()) Status->SetText(FText::FromString(TEXT("Waiting for area changes.")));
}
