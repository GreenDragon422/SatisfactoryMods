#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Texture2D.h"
#include "Equipment/FGEquipment.h"
#include "FGRecipe.h"
#include "Misc/AutomationTest.h"
#include "PathFinderControlTool.h"
#include "PathFinderControlToolDescriptor.h"
#include "PathFinderControlToolRecipe.h"
#include "Resources/FGEquipmentDescriptor.h"
#include "Resources/FGItemDescriptor.h"
#include "UObject/UnrealType.h"

namespace PathFinder::ControlTool::Tests
{
	const FItemAmount* FindIngredient(
		const TArray<FItemAmount>& Ingredients,
		const TSubclassOf<UFGItemDescriptor> ItemClass)
	{
		return Ingredients.FindByPredicate(
			[ItemClass](const FItemAmount& Ingredient)
			{
				return Ingredient.ItemClass == ItemClass;
			});
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderControlToolItemDefinitionTest,
	"PathFinder.ControlTool.ItemDefinition",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderControlToolItemDefinitionTest::RunTest(const FString& Parameters)
{
	const TSubclassOf<UFGRecipe> RecipeClass = LoadClass<UFGRecipe>(
		nullptr,
		TEXT("/PathFinder2/Recipe_PathFinderControlTool.Recipe_PathFinderControlTool_C"));
	const TSubclassOf<UFGItemDescriptor> ControlToolDescriptor = LoadClass<UFGItemDescriptor>(
		nullptr,
		TEXT("/PathFinder2/Desc_PathFinderControlTool.Desc_PathFinderControlTool_C"));
	const UFGRecipe* Recipe = RecipeClass != nullptr ? RecipeClass->GetDefaultObject<UFGRecipe>() : nullptr;
	UTexture2D* SmallIcon = ControlToolDescriptor != nullptr
		? UFGItemDescriptor::GetSmallIcon(ControlToolDescriptor)
		: nullptr;
	UTexture2D* BigIcon = ControlToolDescriptor != nullptr
		? UFGItemDescriptor::GetBigIcon(ControlToolDescriptor)
		: nullptr;

	bool bPassed = true;
	bPassed &= TestNotNull(TEXT("The Blueprint PathFinder control-tool recipe class should load."), RecipeClass.Get());
	bPassed &= TestNotNull(TEXT("The Blueprint PathFinder control-tool descriptor class should load."), ControlToolDescriptor.Get());
	if (RecipeClass != nullptr)
	{
		bPassed &= TestTrue(
			TEXT("The Blueprint recipe should derive from the native PathFinder recipe."),
			RecipeClass->IsChildOf(UPathFinderControlToolRecipe::StaticClass()));
	}
	if (ControlToolDescriptor != nullptr)
	{
		bPassed &= TestTrue(
			TEXT("The Blueprint descriptor should derive from the native PathFinder descriptor."),
			ControlToolDescriptor->IsChildOf(UPathFinderControlToolDescriptor::StaticClass()));
		const UFGEquipmentDescriptor* EquipmentDescriptor = ControlToolDescriptor->GetDefaultObject<UFGEquipmentDescriptor>();
		const TSubclassOf<AFGEquipment> EquipmentClass = EquipmentDescriptor != nullptr
			? EquipmentDescriptor->mEquipmentClass
			: nullptr;
		bPassed &= TestNotNull(
			TEXT("The Blueprint descriptor should expose equipment defaults."),
			EquipmentDescriptor);
		bPassed &= TestNotNull(
			TEXT("The Blueprint descriptor should resolve an equipment actor class."),
			EquipmentClass.Get());
		if (EquipmentClass != nullptr)
		{
			bPassed &= TestTrue(
				TEXT("The Blueprint descriptor should resolve the PathFinder control-tool actor."),
				EquipmentClass->IsChildOf(APathFinderControlTool::StaticClass()));
			bPassed &= TestEqual(
				TEXT("The Blueprint descriptor should resolve the Blueprint PathFinder control-tool actor."),
				EquipmentClass->GetPathName(),
				FString(TEXT("/PathFinder2/BP_PathFinderControlTool.BP_PathFinderControlTool_C")));
			const AFGEquipment* EquipmentDefault = EquipmentClass->GetDefaultObject<AFGEquipment>();
			bPassed &= TestNotNull(
				TEXT("The Blueprint PathFinder control-tool actor should expose equipment defaults."),
				EquipmentDefault);
			if (EquipmentDefault != nullptr)
			{
				bPassed &= TestEqual(
					TEXT("The Blueprint PathFinder control-tool actor should use the Object Scanner arm family."),
					EquipmentDefault->GetArmsAnimation(),
					EArmEquipment::AE_Generic1Hand);

				const TFunction<void(const TCHAR*, const TCHAR*)> TestPosePath = [this, &bPassed, EquipmentClass, EquipmentDefault](
					const TCHAR* PropertyName,
					const TCHAR* ExpectedPath)
				{
					const FObjectPropertyBase* PoseProperty = FindFProperty<FObjectPropertyBase>(
						EquipmentClass.Get(),
						PropertyName);
					const UObject* PoseAsset = PoseProperty != nullptr
						? PoseProperty->GetObjectPropertyValue_InContainer(EquipmentDefault)
						: nullptr;
					bPassed &= TestNotNull(PropertyName, PoseAsset);
					if (PoseAsset != nullptr)
					{
						bPassed &= TestEqual(PropertyName, PoseAsset->GetPathName(), FString(ExpectedPath));
					}
				};

				TestPosePath(
					TEXT("mIdlePoseAnimation"),
					TEXT("/Game/FactoryGame/Character/Player/Animation/FirstPerson/ObjectScannerIdle_01.ObjectScannerIdle_01"));
				TestPosePath(
					TEXT("mIdlePoseAnimation3p"),
					TEXT("/Game/FactoryGame/Character/Player/Animation/ThirdPerson/ObjectScannerIdle_01.ObjectScannerIdle_01"));
				TestPosePath(
					TEXT("mCrouchPoseAnimation3p"),
					TEXT("/Game/FactoryGame/Character/Player/Animation/ThirdPerson/CrouchMedkitPose_01.CrouchMedkitPose_01"));
				TestPosePath(
					TEXT("mSlidePoseAnimation3p"),
					TEXT("/Game/FactoryGame/Character/Player/Animation/ThirdPerson/SlideMedkitPose_01.SlideMedkitPose_01"));
				TestPosePath(
					TEXT("mAttachmentIdleAO"),
					TEXT("/Game/FactoryGame/Character/Player/Animation/ThirdPerson/Idle_AO.Idle_AO"));
			}
		}
	}
	bPassed &= TestNotNull(TEXT("The PathFinder control-tool recipe should exist."), Recipe);
	if (Recipe != nullptr)
	{
		const TArray<FItemAmount>& Ingredients = Recipe->GetIngredients();
		const TSubclassOf<UFGItemDescriptor> PlasticDescriptor = LoadClass<UFGItemDescriptor>(
			nullptr,
			TEXT("/Game/FactoryGame/Resource/Parts/Plastic/Desc_Plastic.Desc_Plastic_C"));
		const TSubclassOf<UFGItemDescriptor> IronPlateDescriptor = LoadClass<UFGItemDescriptor>(
			nullptr,
			TEXT("/Game/FactoryGame/Resource/Parts/IronPlate/Desc_IronPlate.Desc_IronPlate_C"));
		const TSubclassOf<UFGItemDescriptor> QuartzCrystalDescriptor = LoadClass<UFGItemDescriptor>(
			nullptr,
			TEXT("/Game/FactoryGame/Resource/Parts/QuartzCrystal/Desc_QuartzCrystal.Desc_QuartzCrystal_C"));

		bPassed &= TestEqual(TEXT("The control-tool recipe should have three ingredients."), Ingredients.Num(), 3);
		bPassed &= TestNotNull(TEXT("The Plastic descriptor should load."), PlasticDescriptor.Get());
		bPassed &= TestNotNull(TEXT("The Iron Plate descriptor should load."), IronPlateDescriptor.Get());
		bPassed &= TestNotNull(TEXT("The Quartz Crystal descriptor should load."), QuartzCrystalDescriptor.Get());

		const FItemAmount* PlasticIngredient = PathFinder::ControlTool::Tests::FindIngredient(Ingredients, PlasticDescriptor);
		const FItemAmount* IronPlateIngredient = PathFinder::ControlTool::Tests::FindIngredient(Ingredients, IronPlateDescriptor);
		const FItemAmount* QuartzCrystalIngredient = PathFinder::ControlTool::Tests::FindIngredient(Ingredients, QuartzCrystalDescriptor);
		bPassed &= TestNotNull(TEXT("The control-tool recipe should require Plastic."), PlasticIngredient);
		bPassed &= TestNotNull(TEXT("The control-tool recipe should require Iron Plates."), IronPlateIngredient);
		bPassed &= TestNotNull(TEXT("The control-tool recipe should require Quartz Crystals."), QuartzCrystalIngredient);
		if (PlasticIngredient != nullptr)
		{
			bPassed &= TestEqual(TEXT("The control-tool recipe should require 10 Plastic."), PlasticIngredient->Amount, 10);
		}
		if (IronPlateIngredient != nullptr)
		{
			bPassed &= TestEqual(TEXT("The control-tool recipe should require 5 Iron Plates."), IronPlateIngredient->Amount, 5);
		}
		if (QuartzCrystalIngredient != nullptr)
		{
			bPassed &= TestEqual(TEXT("The control-tool recipe should require 5 Quartz Crystals."), QuartzCrystalIngredient->Amount, 5);
		}

		bPassed &= TestEqual(TEXT("The control-tool recipe should produce one item stack."), Recipe->GetProducts().Num(), 1);
		if (Recipe->GetProducts().Num() == 1)
		{
			bPassed &= TestEqual(TEXT("The control-tool recipe should produce the Blueprint PathFinder control tool."), Recipe->GetProducts()[0].ItemClass, ControlToolDescriptor);
			bPassed &= TestEqual(TEXT("The control-tool recipe should produce one PathFinder control tool."), Recipe->GetProducts()[0].Amount, 1);
		}
	}

	bPassed &= TestNotNull(TEXT("The PathFinder control tool should have a small inventory icon."), SmallIcon);
	bPassed &= TestNotNull(TEXT("The PathFinder control tool should have a persistent large icon."), BigIcon);
	if (ControlToolDescriptor != nullptr)
	{
		bPassed &= TestEqual(
			TEXT("The PathFinder control tool should occupy one inventory slot."),
			UFGItemDescriptor::GetStackSize(ControlToolDescriptor),
			1);
	}

	if (SmallIcon != nullptr)
	{
		bPassed &= TestEqual(TEXT("The small icon should use the PathFinder tool artwork."), SmallIcon->GetPathName(), FString(TEXT("/PathFinder2/T_PathFinderControlToolIcon.T_PathFinderControlToolIcon")));
	}
	if (BigIcon != nullptr)
	{
		bPassed &= TestEqual(TEXT("The large icon should use the PathFinder tool artwork."), BigIcon->GetPathName(), FString(TEXT("/PathFinder2/T_PathFinderControlToolIcon.T_PathFinderControlToolIcon")));
	}
	return bPassed;
}

#endif
