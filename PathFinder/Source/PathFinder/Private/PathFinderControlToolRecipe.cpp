#include "PathFinderControlToolRecipe.h"

#include "Resources/FGItemDescriptor.h"
#include "UObject/ConstructorHelpers.h"

UPathFinderControlToolRecipe::UPathFinderControlToolRecipe()
{
	mDisplayNameOverride = false;
	mManufacturingMenuPriority = 20.0f;
	mManufactoringDuration = 45.0f;
	mManualManufacturingMultiplier = 1.0f;

	static ConstructorHelpers::FClassFinder<UFGItemDescriptor> PlasticDescriptor(
		TEXT("/Game/FactoryGame/Resource/Parts/Plastic/Desc_Plastic"));
	static ConstructorHelpers::FClassFinder<UFGItemDescriptor> IronPlateDescriptor(
		TEXT("/Game/FactoryGame/Resource/Parts/IronPlate/Desc_IronPlate"));
	static ConstructorHelpers::FClassFinder<UFGItemDescriptor> QuartzCrystalDescriptor(
		TEXT("/Game/FactoryGame/Resource/Parts/QuartzCrystal/Desc_QuartzCrystal"));
	static ConstructorHelpers::FClassFinder<UFGItemDescriptor> ControlToolDescriptor(
		TEXT("/PathFinder2/Desc_PathFinderControlTool"));

	check(PlasticDescriptor.Succeeded());
	check(IronPlateDescriptor.Succeeded());
	check(QuartzCrystalDescriptor.Succeeded());
	check(ControlToolDescriptor.Succeeded());

	mIngredients.Emplace(PlasticDescriptor.Class, 10);
	mIngredients.Emplace(IronPlateDescriptor.Class, 5);
	mIngredients.Emplace(QuartzCrystalDescriptor.Class, 5);
	mProduct.Emplace(ControlToolDescriptor.Class, 1);
	mProducedIn.Emplace(FSoftObjectPath(
		TEXT("/Game/FactoryGame/Buildable/-Shared/WorkBench/BP_WorkshopComponent.BP_WorkshopComponent_C")));
}
