#pragma once

#include "Factories/Factory.h"
#include "AutonFactories.generated.h"

UCLASS()
class UAutonDomainFactory : public UFactory
{
	GENERATED_BODY()
public:
	UAutonDomainFactory();
	virtual UObject* FactoryCreateNew(UClass* Class, UObject* Parent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual bool ShouldShowInNewMenu() const override { return true; }
};

UCLASS()
class UAutonArchetypeFactory : public UFactory
{
	GENERATED_BODY()
public:
	UAutonArchetypeFactory();
	virtual UObject* FactoryCreateNew(UClass* Class, UObject* Parent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual bool ShouldShowInNewMenu() const override { return true; }
};
