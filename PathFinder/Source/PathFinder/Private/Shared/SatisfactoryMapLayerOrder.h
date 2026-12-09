#pragma once

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Overlay.h"
#include "Components/PanelSlot.h"
#include "Engine/World.h"
#include "Extensions/UserWidgetExtension.h"
#include "Patching/NativeHookManager.h"
#include "UI/FGMapWidget.h"
#include "Widgets/SOverlay.h"

namespace SatisfactoryMapLayout
{
using FRebuildSignature = void (UUserWidget::*)();
using FRebuildHandler = TFunction<void(UUserWidget*)>;
struct FRebuildHookTag {};
FDelegateHandle InstallRebuildHook(FRebuildHookTag, FRebuildHandler&& Handler);
void RemoveRebuildHook(FRebuildHookTag, FDelegateHandle Handle);

// Explicit instantiation permits naming the protected member and avoids the
// intermediate member-pointer constant that triggers an MSVC Shipping ICE.
template<FRebuildSignature Member>
struct FRebuildHookBinding
{
    friend FDelegateHandle InstallRebuildHook(FRebuildHookTag, FRebuildHandler&& Handler)
    {
        using FHook = HookInvoker<FRebuildSignature, Member>;
        FHook::InstallHook(TEXT("UUserWidget::OnWidgetRebuilt"), GetMutableDefault<UFGMapWidget>());
        return FHook::AddHandlerAfter(MoveTemp(Handler));
    }

    friend void RemoveRebuildHook(FRebuildHookTag, FDelegateHandle Handle)
    {
        using FHook = HookInvoker<FRebuildSignature, Member>;
        FHook::RemoveHandler(TEXT("UUserWidget::OnWidgetRebuilt"), Handle);
    }
};
template struct FRebuildHookBinding<&UUserWidget::OnWidgetRebuilt>;

struct FMove
{
    UWidget* Widget;
    int32 Destination;
    int32 ZOrder = 0;
};

inline int32 Rank(const UWidget* Widget, const UWidget* Base, const UWidget* Markers)
{
    if (!Widget) return INDEX_NONE;
    if (Widget == Base) return 0;
    if (Widget == Markers) return 4;
    const FName Name = Widget->GetFName();
    const FName ClassName = Widget->GetClass()->GetFName();
    if (Name == TEXT("GeographHeatLayer") || ClassName == TEXT("GeographHeatLayer")) return 1;
    if (Name == TEXT("FactoryAtlasLayer") || Name == TEXT("BuildingVisualizationLayer") ||
        ClassName == TEXT("FactoryAtlasLayer") || ClassName == TEXT("BuildingVisualizationLayer")) return 2;
    if (Name == TEXT("PathFinderRouteMapLayer") || ClassName == TEXT("PathFinderRouteMapLayerWidget")) return 3;
    if (Name == TEXT("GeographMap") || ClassName == TEXT("GeographMap")) return 5;
    return INDEX_NONE;
}

// Unknown children are represented by nullptr and retain their relative order.
inline bool PlanOrder(TArray<UWidget*> Planned, const UWidget* Base, const UWidget* Markers, TArray<FMove>& Moves)
{
    for (const int32 OwnedRank : {1, 3, 5})
    {
        UWidget* Owned = nullptr;
        for (UWidget* Widget : Planned)
        {
            if (Rank(Widget, Base, Markers) == OwnedRank)
            {
                if (Owned) return false;
                Owned = Widget;
            }
        }
        if (!Owned) continue;
        const int32 From = Planned.IndexOfByKey(Owned);
        int32 Lower = INDEX_NONE;
        int32 Upper = Planned.Num();
        for (int32 Index = 0; Index < Planned.Num(); ++Index)
        {
            const int32 OtherRank = Rank(Planned[Index], Base, Markers);
            if (OtherRank != INDEX_NONE && OtherRank < OwnedRank) Lower = FMath::Max(Lower, Index);
            if (OtherRank > OwnedRank) Upper = FMath::Min(Upper, Index);
        }
        if (From > Lower && From < Upper) continue;
        Planned.RemoveAt(From);
        if (Lower > From) --Lower;
        const int32 Destination = Lower + 1;
        Planned.Insert(Owned, Destination);
        Moves.Add({Owned, Destination});
    }
    int32 LastRank = INDEX_NONE;
    for (UWidget* Widget : Planned)
    {
        const int32 CurrentRank = Rank(Widget, Base, Markers);
        if (CurrentRank == INDEX_NONE) continue;
        if (CurrentRank < LastRank) return false;
        LastRank = CurrentRank;
    }
    return true;
}

inline int32 FindLiveWidget(TPanelChildren<SOverlay::FOverlaySlot>& Children, const SWidget* Widget)
{
    int32 Found = INDEX_NONE;
    for (int32 Index = 0; Index < Children.Num(); ++Index)
    {
        if (&Children.GetChildAt(Index).Get() == Widget)
        {
            if (Found != INDEX_NONE) return INDEX_NONE;
            Found = Index;
        }
    }
    return Found;
}

inline void MoveLiveWidget(TPanelChildren<SOverlay::FOverlaySlot>& Children, const FMove& Move)
{
    const int32 From = FindLiveWidget(Children, Move.Widget->GetCachedWidget().Get());
    SOverlay::FOverlaySlot* Slot = &Children[From];
    Slot->SetZOrder(Move.ZOrder);
    const int32 Current = FindLiveWidget(Children, Move.Widget->GetCachedWidget().Get());
    if (Current != Move.Destination) Children.Move(Current, Move.Destination);
}

inline void Apply(UUserWidget* Map, TSubclassOf<UUserWidgetExtension> MarkerClass)
{
    if (!Cast<UFGMapWidget>(Map) || !MarkerClass || !Map->GetWorld() ||
        Map->GetWorld()->GetNetMode() == NM_DedicatedServer || !Map->WidgetTree) return;

    for (const UUserWidgetExtension* Extension : Map->GetExtensions(UUserWidgetExtension::StaticClass()))
    {
        const FName Name = Extension->GetClass()->GetFName();
        if (Name == TEXT("GeographMapLayoutApplied") || Name == TEXT("PathFinderMapLayoutApplied")) return;
    }

    UWidget* Base = Map->WidgetTree->FindWidget(TEXT("mMap"));
    UWidget* Markers = Map->WidgetTree->FindWidget(TEXT("mMapObjectPanel"));
    UOverlay* Overlay = Base ? Cast<UOverlay>(Base->GetParent()) : nullptr;
    if (!Overlay || !Markers || Markers->GetParent() != Overlay)
    {
        UE_LOG(LogTemp, Warning, TEXT("Map layout skipped: mMap or mMapObjectPanel is not a direct overlay child"));
        return;
    }

    TSharedPtr<SWidget> Cached = Overlay->GetCachedWidget();
    if (!Cached.IsValid() || Cached->GetType() != TEXT("SOverlay"))
    {
        UE_LOG(LogTemp, Warning, TEXT("Map layout skipped: live map overlay unavailable"));
        return;
    }
    auto* Slate = static_cast<SOverlay*>(Cached.Get());
    auto* Children = static_cast<TPanelChildren<SOverlay::FOverlaySlot>*>(Slate->GetChildren());
    const TArray<UPanelSlot*>& Original = Overlay->GetSlots();
    if (!Children) return;

    TArray<UWidget*> StoredOrder;
    TArray<UWidget*> LiveOrder;
    TArray<int32> LiveZ;
    LiveOrder.Init(nullptr, Children->Num());
    for (int32 Index = 0; Index < Children->Num(); ++Index)
    {
        const int32 Z = (*Children)[Index].GetZOrder();
        if (Index > 0 && Z < LiveZ.Last())
        {
            UE_LOG(LogTemp, Warning, TEXT("Map layout skipped: live overlay Z order is unsorted"));
            return;
        }
        LiveZ.Add(Z);
    }
    for (UPanelSlot* Slot : Original)
    {
        UWidget* Widget = Slot ? Slot->Content : nullptr;
        const bool Recognized = Rank(Widget, Base, Markers) != INDEX_NONE;
        StoredOrder.Add(Recognized ? Widget : nullptr);
        if (!Recognized) continue;
        TSharedPtr<SWidget> WidgetSlate = Widget->GetCachedWidget();
        const int32 LiveIndex = WidgetSlate.IsValid() ? FindLiveWidget(*Children, WidgetSlate.Get()) : INDEX_NONE;
        if (Widget->Slot != Slot || LiveIndex == INDEX_NONE || LiveOrder[LiveIndex])
        {
            UE_LOG(LogTemp, Warning, TEXT("Map layout skipped: recognized layer %s has no unique live slot"), *Widget->GetName());
            return;
        }
        LiveOrder[LiveIndex] = Widget;
    }
    if (!StoredOrder.Contains(Base) || !StoredOrder.Contains(Markers))
    {
        UE_LOG(LogTemp, Warning, TEXT("Map layout skipped: mMap or mMapObjectPanel is missing from overlay slots"));
        return;
    }

    TArray<FMove> StoredMoves;
    TArray<FMove> LiveMoves;
    if (!PlanOrder(StoredOrder, Base, Markers, StoredMoves) ||
        !PlanOrder(LiveOrder, Base, Markers, LiveMoves))
    {
        UE_LOG(LogTemp, Warning, TEXT("Map layout skipped: recognized layers have conflicting anchors"));
        return;
    }

    // Plan Z values before changing either representation. SetZOrder may reorder
    // the live slot, so each move is followed by an explicit equal-Z placement.
    for (FMove& Move : LiveMoves)
    {
        const int32 From = LiveOrder.IndexOfByKey(Move.Widget);
        LiveOrder.RemoveAt(From);
        LiveZ.RemoveAt(From);
        const int32 Neighbor = Move.Destination > 0 ? Move.Destination - 1 : 0;
        if (!LiveZ.IsValidIndex(Neighbor) || LiveZ[Neighbor] < 0)
        {
            UE_LOG(LogTemp, Warning, TEXT("Map layout skipped: no usable Z order for %s"), *Move.Widget->GetName());
            return;
        }
        Move.ZOrder = LiveZ[Neighbor];
        LiveOrder.Insert(Move.Widget, Move.Destination);
        LiveZ.Insert(Move.ZOrder, Move.Destination);
    }

    if (!Map->AddExtension(MarkerClass)) return;
    for (const FMove& Move : StoredMoves) Overlay->ShiftChild(Move.Destination, Move.Widget);
    for (const FMove& Move : LiveMoves) MoveLiveWidget(*Children, Move);
    Slate->Invalidate(EInvalidateWidgetReason::ChildOrder);
    FString Order;
    for (UPanelSlot* Slot : Overlay->GetSlots())
    {
        if (!Slot || Rank(Slot->Content, Base, Markers) == INDEX_NONE) continue;
        if (!Order.IsEmpty()) Order += TEXT(", ");
        Order += Slot->Content->GetName();
    }
    UE_LOG(LogTemp, Log, TEXT("Map layout applied map=%s order=[%s]"), *Map->GetPathName(), *Order);
}

inline FDelegateHandle Install(TSubclassOf<UUserWidgetExtension> MarkerClass, void (*MenuCallback)(UUserWidget*))
{
    if (!MarkerClass) return FDelegateHandle();
    const auto AfterRebuild = [MarkerClass, MenuCallback](UUserWidget* Self)
    {
            Apply(Self, MarkerClass);
            if (!MenuCallback || !Self || !Self->GetWorld() || Self->GetWorld()->GetNetMode() == NM_DedicatedServer) return;
            static TWeakObjectPtr<UClass> ContainerClass;
            if (!ContainerClass.IsValid())
            {
                ContainerClass = FindObject<UClass>(nullptr, TEXT("/Game/FactoryGame/Interface/UI/Minimap/Widget_MapContainer.Widget_MapContainer_C"));
            }
            if (ContainerClass.IsValid() && Self->IsA(ContainerClass.Get())) MenuCallback(Self);
    };
    return InstallRebuildHook(FRebuildHookTag{}, FRebuildHandler(AfterRebuild));
}

inline void Uninstall(FDelegateHandle Handle)
{
    if (Handle.IsValid()) RemoveRebuildHook(FRebuildHookTag{}, Handle);
}
}
