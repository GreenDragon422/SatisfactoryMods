#include "GeographIconPicker.h"
#include "GeographLog.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Overlay.h"
#include "Engine/Texture2D.h"
#include "FGIconDatabaseSubsystem.h"
#include "FGIconLibrary.h"
#include "UObject/EnumProperty.h"
#include "UObject/UnrealType.h"

namespace
{
bool IsEmptyPopupFunction(const UFunction* Function)
{
    return Function && Function->NumParms == 0 && Function->ParmsSize == 0;
}

bool IsAddPopupFunction(const UFunction* Function, const UWidget* Widget)
{
    if (!Function || Function->NumParms != 1 || Function->ParmsSize != sizeof(UWidget*)) return false;
    for (TFieldIterator<FProperty> It(Function); It; ++It)
    {
        FProperty* Property = *It;
        if (!Property->HasAnyPropertyFlags(CPF_Parm)) continue;
        FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property);
        return ObjectProperty && Property->ArrayDim == 1 && Property->GetOffset_ForUFunction() == 0 &&
            !Property->HasAnyPropertyFlags(CPF_OutParm | CPF_ReturnParm | CPF_ReferenceParm) &&
            Widget->IsA(ObjectProperty->PropertyClass);
    }
    return false;
}

bool HasIcon(const UObject* Context, int32 IconID)
{
    AFGIconDatabaseSubsystem* Database = Context ? AFGIconDatabaseSubsystem::Get(Context) : nullptr;
    FIconData IconData;
    return IconID != INDEX_NONE && IsValid(Database) && Database->IsInitialized() &&
        Database->GetIconDataForIconID(IconID, IconData);
}
}

bool UGeographIconPickerHost::Open(UUserWidget* Owner, UUserWidget* Container, int32 Current, TFunction<void(int32)> OnChosen)
{
    if (!Owner || !Container || !WidgetTree || !Owner->GetOwningPlayer())
    {
        UE_LOG(LogGeograph, Warning, TEXT("Icon picker: missing owner, map container, widget tree, or owning player"));
        return false;
    }

    FProperty* RawOverlayProperty = FindFProperty<FProperty>(Container->GetClass(), TEXT("mPopupContainer"));
    FObjectProperty* OverlayProperty = CastField<FObjectProperty>(RawOverlayProperty);
    UOverlay* Overlay = OverlayProperty && OverlayProperty->ArrayDim == 1 && OverlayProperty->PropertyClass->IsChildOf(UOverlay::StaticClass())
        ? Cast<UOverlay>(OverlayProperty->GetObjectPropertyValue_InContainer(Container)) : nullptr;
    UFunction* AddPopup = Container->FindFunction(TEXT("AddPopupWidget"));
    UFunction* ClosePopup = Container->FindFunction(TEXT("ClosePopup"));
    const bool bAddPopupValid = IsAddPopupFunction(AddPopup, this);
    const bool bClosePopupValid = IsEmptyPopupFunction(ClosePopup);
    if (!Overlay || !bAddPopupValid || !bClosePopupValid)
    {
        UE_LOG(LogGeograph, Warning, TEXT("Icon picker: unsupported map popup contract: container=%s, popup container property=%s, declared class=%s, overlay valid=%d, AddPopupWidget valid=%d, ClosePopup valid=%d"),
            *GetNameSafe(Container->GetClass()), RawOverlayProperty ? *RawOverlayProperty->GetClass()->GetName() : TEXT("missing"),
            OverlayProperty ? *GetNameSafe(OverlayProperty->PropertyClass) : TEXT("none"), Overlay != nullptr, bAddPopupValid, bClosePopupValid);
        for (UFunction* Function : { AddPopup, ClosePopup })
        {
            if (!Function) continue;
            UE_LOG(LogGeograph, Warning, TEXT("Icon picker: function %s has %d parameters and %d parameter bytes"),
                *Function->GetName(), Function->NumParms, Function->ParmsSize);
            for (TFieldIterator<FProperty> It(Function); It; ++It)
            {
                FProperty* Property = *It;
                if (!Property->HasAnyPropertyFlags(CPF_Parm)) continue;
                FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property);
                UE_LOG(LogGeograph, Warning, TEXT("Icon picker: parameter %s type=%s object class=%s offset=%d array=%d flags=0x%llx"),
                    *Property->GetName(), *Property->GetClass()->GetName(), ObjectProperty ? *GetNameSafe(ObjectProperty->PropertyClass) : TEXT("none"),
                    Property->GetOffset_ForUFunction(), Property->ArrayDim, static_cast<unsigned long long>(Property->GetPropertyFlags()));
            }
        }
        return false;
    }
    if (Overlay->GetChildrenCount() != 0)
    {
        UE_LOG(LogGeograph, Warning, TEXT("Icon picker: map popup already open"));
        return false;
    }

    UClass* BrowserClass = LoadClass<UUserWidget>(nullptr, TEXT("/Game/FactoryGame/Interface/UI/InGame/ImageBrowser/BPW_ImageBrowser.BPW_ImageBrowser_C"));
    if (!BrowserClass) { UE_LOG(LogGeograph, Warning, TEXT("Icon picker: native browser class unavailable")); return false; }
    Browser = CreateWidget<UUserWidget>(Owner->GetOwningPlayer(), BrowserClass);
    if (!Browser) { UE_LOG(LogGeograph, Warning, TEXT("Icon picker: native browser creation failed")); return false; }

    FIntProperty* Selected = FindFProperty<FIntProperty>(BrowserClass, TEXT("mSelectedImageID"));
    FArrayProperty* Types = FindFProperty<FArrayProperty>(BrowserClass, TEXT("mIconTypes"));
    FMulticastDelegateProperty* SelectedEvent = FindFProperty<FMulticastDelegateProperty>(BrowserClass, TEXT("mOnImageSelected"));
    FMulticastDelegateProperty* CancelEvent = FindFProperty<FMulticastDelegateProperty>(BrowserClass, TEXT("mOnCancel"));
    if (!Selected || Selected->ArrayDim != 1 || !Types || Types->ArrayDim != 1 || !SelectedEvent || !CancelEvent)
    { UE_LOG(LogGeograph, Warning, TEXT("Icon picker: native browser properties unavailable")); return false; }
    UFunction* SelectedHandler = FindFunction(TEXT("ImageSelected"));
    UFunction* CancelHandler = FindFunction(TEXT("Cancelled"));
    if (!SelectedHandler || !CancelHandler || !SelectedEvent->SignatureFunction || !CancelEvent->SignatureFunction ||
        !SelectedEvent->SignatureFunction->IsSignatureCompatibleWith(SelectedHandler) ||
        !CancelEvent->SignatureFunction->IsSignatureCompatibleWith(CancelHandler))
    { UE_LOG(LogGeograph, Warning, TEXT("Icon picker: native browser delegate signatures unsupported")); return false; }
    FNumericProperty* Element = nullptr;
    if (FEnumProperty* Enum = CastField<FEnumProperty>(Types->Inner))
    {
        if (Enum->GetEnum() == StaticEnum<EIconType>()) Element = Enum->GetUnderlyingProperty();
    }
    else if (FByteProperty* Byte = CastField<FByteProperty>(Types->Inner))
    {
        if (Byte->GetIntPropertyEnum() == StaticEnum<EIconType>()) Element = Byte;
    }
    if (!Element || !Element->IsA<FByteProperty>() || Element->GetSize() != 1 || Types->Inner->ArrayDim != 1)
    { UE_LOG(LogGeograph, Warning, TEXT("Icon picker: native icon type array unsupported")); return false; }

    Selected->SetPropertyValue_InContainer(Browser, HasIcon(Owner, Current) ? Current : INDEX_NONE);
    FScriptArrayHelper TypeValues(Types, Types->ContainerPtrToValuePtr<void>(Browser));
    TypeValues.EmptyAndAddValues(2);
    Element->SetIntPropertyValue(TypeValues.GetRawPtr(0), static_cast<uint64>(EIconType::ESIT_Monochrome));
    Element->SetIntPropertyValue(TypeValues.GetRawPtr(1), static_cast<uint64>(EIconType::ESIT_MapStamp));

    FScriptDelegate SelectedDelegate;
    SelectedDelegate.BindUFunction(this, TEXT("ImageSelected"));
    SelectedEvent->AddDelegate(SelectedDelegate, Browser, SelectedEvent->ContainerPtrToValuePtr<void>(Browser));
    FScriptDelegate CancelDelegate;
    CancelDelegate.BindUFunction(this, TEXT("Cancelled"));
    CancelEvent->AddDelegate(CancelDelegate, Browser, CancelEvent->ContainerPtrToValuePtr<void>(Browser));

    OwnerWidget = Owner;
    MapContainer = Container;
    PopupOverlay = Overlay;
    Chosen = MoveTemp(OnChosen);
    WidgetTree->RootWidget = Browser;
    struct FAddPopupParams { UWidget* Widget; } Params{this};
    Container->ProcessEvent(AddPopup, &Params);
    if (GetParent() != Overlay)
    { UE_LOG(LogGeograph, Warning, TEXT("Icon picker: native popup was not attached")); return false; }
    return true;
}

void UGeographIconPickerHost::ImageSelected(UObject* Object, int32 ImageID)
{
    TFunction<void(int32)> Callback = MoveTemp(Chosen);
    const bool bOwnerValid = OwnerWidget.IsValid() && HasIcon(OwnerWidget.Get(), ImageID);
    Close();
    if (bOwnerValid && Callback) Callback(ImageID);
}

void UGeographIconPickerHost::Cancelled()
{
    Chosen = nullptr;
    Close();
}

void UGeographIconPickerHost::Close()
{
    UUserWidget* Container = MapContainer.Get();
    if (Container && PopupOverlay.IsValid() && GetParent() == PopupOverlay.Get())
    {
        UFunction* Function = Container->FindFunction(TEXT("ClosePopup"));
        if (IsEmptyPopupFunction(Function)) Container->ProcessEvent(Function, nullptr);
        else RemoveFromParent();
    }
}

bool GeographOpenIconPicker(UUserWidget* Owner, UUserWidget* Container, int32 Current, TFunction<void(int32)> OnChosen)
{
    if (!Owner || !Owner->GetOwningPlayer()) return false;
    UGeographIconPickerHost* Host = CreateWidget<UGeographIconPickerHost>(Owner->GetOwningPlayer());
    return Host && Host->Open(Owner, Container, Current, MoveTemp(OnChosen));
}

UTexture2D* GeographResolveIcon(const UObject* Context, int32 IconID)
{
    AFGIconDatabaseSubsystem* Database = Context ? AFGIconDatabaseSubsystem::Get(Context) : nullptr;
    FIconData IconData;
    return IconID != INDEX_NONE && IsValid(Database) && Database->IsInitialized() && Database->GetIconDataForIconID(IconID, IconData)
        ? Cast<UTexture2D>(IconData.Texture.LoadSynchronous()) : nullptr;
}
