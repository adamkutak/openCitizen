#include "SpaceOptions.h"

#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Scalability.h"

namespace
{
	const TCHAR* Section = TEXT("SpaceGame.Options");
}

FSpaceOptions& FSpaceOptions::Get()
{
	static FSpaceOptions Options;
	return Options;
}

FString FSpaceOptions::LightingName(const int32 Level)
{
	return Scalability::GetScalabilityNameFromQualityLevel(FMath::Clamp(Level, 0, Epic)).ToString();
}

void FSpaceOptions::Load()
{
	if (!GConfig)
	{
		return;
	}
	if (!GConfig->GetInt(Section, TEXT("LightingQuality"), Detail, GGameUserSettingsIni))
	{
		// Preserve explicit lower settings. The former top setting was 2.
		int32 Legacy = 2;
		GConfig->GetInt(Section, TEXT("Detail"), Legacy, GGameUserSettingsIni);
		Detail = Legacy >= 2 ? Epic : Legacy;
	}
	GConfig->GetInt(Section, TEXT("RenderScale"), RenderScale, GGameUserSettingsIni);
	GConfig->GetDouble(Section, TEXT("LookSpeed"), LookSpeed, GGameUserSettingsIni);
	GConfig->GetBool(Section, TEXT("InvertLook"), bInvertLook, GGameUserSettingsIni);
	GConfig->GetInt(Section, TEXT("View"), View, GGameUserSettingsIni);
	GConfig->GetBool(Section, TEXT("ReduceFlashing"), bReduceFlashing, GGameUserSettingsIni);
	Detail = FMath::Clamp(Detail, 0, Epic);
	RenderScale = FMath::Clamp(RenderScale, 50, 100);
	LookSpeed = FMath::Clamp(LookSpeed, 0.3, 2.5);
	View = FMath::Clamp(View, 60, 100);
}

void FSpaceOptions::Save() const
{
	if (!GConfig)
	{
		return;
	}
	GConfig->SetInt(Section, TEXT("LightingQuality"), Detail, GGameUserSettingsIni);
	GConfig->SetInt(Section, TEXT("RenderScale"), RenderScale, GGameUserSettingsIni);
	GConfig->SetDouble(Section, TEXT("LookSpeed"), LookSpeed, GGameUserSettingsIni);
	GConfig->SetBool(Section, TEXT("InvertLook"), bInvertLook, GGameUserSettingsIni);
	GConfig->SetInt(Section, TEXT("View"), View, GGameUserSettingsIni);
	GConfig->SetBool(Section, TEXT("ReduceFlashing"), bReduceFlashing, GGameUserSettingsIni);
	GConfig->Flush(false, GGameUserSettingsIni);
}

void FSpaceOptions::Apply() const
{
	// Use Unreal's installed scalability groups. Do not restate their individual
	// console variables here, since higher-priority overrides defeat the groups.
	const int32 Lighting = FMath::Clamp(Detail, 0, Epic);
	Scalability::FQualityLevels Levels = Scalability::GetQualityLevels();
	Levels.GlobalIlluminationQuality = Lighting;
	Levels.ReflectionQuality = Lighting;
	Levels.ShadowQuality = Lighting;
	Scalability::SetQualityLevels(Levels);

	// Picture size is an independent player preference. No lighting change
	// should alter the renderer's input resolution or the TSR history settings.
	if (IConsoleVariable* Size = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage")))
	{
		Size->Set(static_cast<float>(FMath::Clamp(RenderScale, 50, 100)), ECVF_SetByCode);
	}
}
