/*=============================================================================
	UnTexReplace.cpp: Sharper textures drawn in place of retail ones.
=============================================================================*/

#include "EnginePrivate.h"
#include "UnFoliagePrivate.h"

#define HDTEXTURES_DIR	TEXT("../HDTextures/")
#define HDTEXTURES_INI	TEXT("../HDTextures/hdtextures.ini")

struct FTextureReplacement
{
	FString				Path,
						File;
	FFoliageTexture*	Texture;
	UBOOL				Tried,
						Foliage;	// A leaf card of the Foliage folder, drawn with Improved Foliage only.
};

static void LoadReplacements(TMap<FName,FTextureReplacement>& Replacements,const TCHAR* Section,const TCHAR* Ini,const TCHAR* Dir,UBOOL Foliage)
{
	TMultiMap<FString,FString>* Rows = GConfig->GetSectionPrivate(Section,0,1,Ini);
	if( !Rows )
		return;
	for( TMultiMap<FString,FString>::TIterator It(*Rows); It; ++It )
	{
		// A name hash rejects nearly every texture before GetPathName is built.
		INT Dot = It.Key().InStr(TEXT("."),1);
		FTextureReplacement Entry;
		Entry.Path		= It.Key();
		Entry.File		= FString(Dir) + It.Value();
		Entry.Texture	= NULL;
		Entry.Tried		= 0;
		Entry.Foliage	= Foliage;
		Replacements.Set(FName(*It.Key().Mid(Dot + 1)),Entry);
	}
}

FTexture* FindTextureReplacement(UTexture* Texture,UBOOL ImprovedFoliage)
{
	guard(FindTextureReplacement);

	static TMap<FName,FTextureReplacement>* Replacements = NULL;
	if( !Replacements )
	{
		Replacements = new TMap<FName,FTextureReplacement>;
		LoadReplacements(*Replacements,TEXT("Textures"),HDTEXTURES_INI,HDTEXTURES_DIR,0);
		LoadReplacements(*Replacements,TEXT("Leaves"),FOLIAGE_INI,FOLIAGE_DIR,1);
	}

	FTextureReplacement* Entry = Replacements->Find(Texture->GetFName());
	// The path check keeps a texture of the same name in another package retail.
	if( !Entry || (Entry->Foliage && !ImprovedFoliage) || Entry->Path != Texture->GetPathName() )
		return NULL;
	if( !Entry->Tried )
	{
		Entry->Tried = 1;
		const TCHAR* Option = Entry->Foliage ? TEXT("Foliage") : TEXT("HDTextures");
		FFoliageTexture* Loaded = new FFoliageTexture;
		if( Loaded->Load(*Entry->File) )
		{
			Entry->Texture = Loaded;
			debugf(TEXT("%s: %s draws %s"),Option,*Entry->Path,*Entry->File);
		}
		else
		{
			debugf(NAME_Warning,TEXT("%s: %s is missing or not a DXT DDS file"),Option,*Entry->File);
			delete Loaded;
		}
	}
	return Entry->Texture;

	unguard;
}
