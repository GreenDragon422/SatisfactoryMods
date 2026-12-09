#include "PathFinderControlToolDescriptor.h"

#include "Engine/Texture2D.h"
#include "PathFinderControlTool.h"
#include "UObject/ConstructorHelpers.h"

UPathFinderControlToolDescriptor::UPathFinderControlToolDescriptor()
{
	mDisplayName = NSLOCTEXT("PathFinder", "ControlToolName", "PathFinder Tool");
	mDescription = NSLOCTEXT("PathFinder", "ControlToolDescription", "A rugged field instrument for controlling PathFinder vehicle routes and traffic load.");
	mStackSize = EStackSize::SS_ONE;
	mCanBeDiscarded = true;
	mRememberPickUp = false;
	mForm = EResourceForm::RF_SOLID;
	mEquipmentClass = APathFinderControlTool::StaticClass();

	static ConstructorHelpers::FObjectFinder<UTexture2D> ControlToolIcon(
		TEXT("/PathFinder2/T_PathFinderControlToolIcon.T_PathFinderControlToolIcon"));
	mSmallIcon = ControlToolIcon.Object;
	mPersistentBigIcon = ControlToolIcon.Object;
}
