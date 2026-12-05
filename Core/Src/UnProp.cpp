/*=============================================================================
	UnClsPrp.cpp: FProperty implementation
	Copyright 1997-1999 Epic Games, Inc. All Rights Reserved.

	Revision history:
		* Created by Tim Sweeney
=============================================================================*/

#include "CorePrivate.h"


//!!fix hardcoded lengths
/*-----------------------------------------------------------------------------
	Helpers.
-----------------------------------------------------------------------------*/

//
// Parse a hex digit.
//
static INT HexDigit( TCHAR c )
{
	if( c>='0' && c<='9' )
		return c - '0';
	else if( c>='a' && c<='f' )
		return c + 10 - 'a';
	else if( c>='A' && c<='F' )
		return c + 10 - 'A';
	else
		return 0;
}

//
// Parse a token.
//
const TCHAR* ReadToken( const TCHAR* Buffer, TCHAR* String, INT MaxLength, UBOOL DottedNames=0 )
{
	guard(ReadToken);
	INT Count=0;
	if( *Buffer == 0x22 )
	{
		// Get quoted string.
		Buffer++;
		while( *Buffer && *Buffer!=0x22 && *Buffer!=13 && *Buffer!=10 && Count<MaxLength-1 )
		{
			if( *Buffer != '\\' )
			{
				String[Count++] = *Buffer++;
			}
			else if( *++Buffer=='\\' )
			{
				String[Count++] = '\\';
				Buffer++;
			}
			else
			{
				String[Count++] = HexDigit(Buffer[0])*16 + HexDigit(Buffer[1]);
				Buffer += 2;
			}
		}
		if( Count==MaxLength-1 )
		{
			debugf( NAME_Warning, TEXT("ReadToken: Quoted string too long") );
			return NULL;
		}
		if( *Buffer++!=0x22 )
		{
			GWarn->Logf( NAME_Warning, TEXT("ReadToken: Bad quoted string") );
			return NULL;
		}
	}
	else if( appIsAlnum( *Buffer ) )
	{
		// Get identifier.
		while
		(	(appIsAlnum(*Buffer) || *Buffer=='_' || *Buffer=='-' || (DottedNames && *Buffer=='.' ))
		&&	Count<MaxLength-1 )
			String[Count++] = *Buffer++;
		if( Count==MaxLength-1 )
		{
			debugf( NAME_Warning, TEXT("ReadToken: Alphanumeric overflow") );
			return NULL;
		}
	}
	else
	{
		// Get just one.
		String[Count++] = *Buffer;
	}
	String[Count] = 0;
	return Buffer;
	unguard;
}

/*-----------------------------------------------------------------------------
	UProperty implementation.
-----------------------------------------------------------------------------*/

//
// Constructors.
//
UProperty::UProperty()
:	UField( NULL )
,	ArrayDim( 1 )
,	NextRef( NULL )
{}
UProperty::UProperty( ECppProperty, INT InOffset, const TCHAR* InCategory, DWORD InFlags )
:	UField( NULL )
,	ArrayDim( 1 )
,	PropertyFlags( InFlags )
,	Category( InCategory )
,	Offset( InOffset )
,	NextRef( NULL )
{
	GetOuterUField()->AddCppProperty( this );
}
void UProperty::CleanupDestroyed( BYTE* Data ) const {}

//
// Serializer.
//
void UProperty::Serialize( FArchive& Ar )
{
	FGuardObj Guard(TEXT("UProperty::Serialize"), this);
	Super::Serialize( Ar );

	// Archive the basic info.
	Ar << ArrayDim << PropertyFlags << Category;
	if( PropertyFlags & CPF_Net )
		Ar << RepOffset;
	if( PropertyFlags & CPF_CommentString )	// MC: Support Property Comments fully;
		Ar << CommentString;
	if( Ar.IsLoading() )
	{
		Offset = 0;
		ConstructorLinkNext = NULL;
		// The flag keeps a string or array out of construction and destruction, which is only right for a
		// member the C++ class handles itself. The compiler accepts it on any variable.
		if( (PropertyFlags & CPF_Native) && Ar.LoadingPackage() && !GIsEditor )
		{
			UClass* Owner = GetOwnerClass();
			if( !Owner || !(Owner->GetFlags() & RF_Native) )
			{
				debugf( TEXT("Dropped the native flag of %s"), GetFullName() );
				PropertyFlags &= ~CPF_Native;
			}
		}
	}
}

//
// Export this class property to an output
// device as a C++ header file.
//
void UProperty::ExportCpp( FOutputDevice& Out, UBOOL IsLocal, UBOOL IsParm, UBOOL IsEvent, UBOOL IsStruct ) const
{
	FGuardObj Guard(TEXT("UProperty::ExportCpp"), this);
	TCHAR ArrayStr[80] = TEXT("");
	if
	(	IsParm
	&&	IsA(UStrProperty::StaticClass())
	&&	!(PropertyFlags & CPF_OutParm) )
		Out.Log( TEXT("const ") );
	ExportCppItem( Out, IsEvent || IsStruct );
	if( ArrayDim != 1 )
		appSprintf( ArrayStr, TEXT("[%i]"), ArrayDim );
	if( IsA(UBoolProperty::StaticClass()) )
	{
		if( ArrayDim==1 && !IsLocal && !IsParm )
			Out.Logf( TEXT(" %s%s:1"), GetName(), ArrayStr );
		else if( IsParm && (PropertyFlags & CPF_OutParm) )
			Out.Logf( TEXT("& %s%s"), GetName(), ArrayStr );
		else
			Out.Logf( TEXT(" %s%s"), GetName(), ArrayStr );
	}
	else if( IsA(UStrProperty::StaticClass()) )
	{
		if( IsParm && ArrayDim>1 )
			Out.Logf( TEXT("* %s"), GetName() );
		else if( IsParm )
			Out.Logf( TEXT("& %s"), GetName() );
		else if( IsLocal )
			Out.Logf( TEXT(" %s"), GetName() );
		else if( IsStruct )
			Out.Logf( TEXT(" %s%s"), GetName(), ArrayStr );
		else
			Out.Logf( TEXT("NoInit %s%s"), GetName(), ArrayStr );
	}
	else
	{
		if( IsParm && ArrayDim>1 )
			Out.Logf( TEXT("* %s"), GetName() );
		else if( IsParm && (PropertyFlags & CPF_OutParm) )
			Out.Logf( TEXT("& %s%s"), GetName(), ArrayStr );
		else
			Out.Logf( TEXT(" %s%s"), GetName(), ArrayStr );
	}
}

//
// Export the contents of a property.
//
UBOOL UProperty::ExportText
(
	INT		Index,
	FString&	ValueStr,
	BYTE*	Data,
	BYTE*	Delta,
	INT		PortFlags
) const
{
	FGuardObj Guard(TEXT("UProperty::ExportText"), this);
	ValueStr.Empty();

	// rjp --
	if ( (PortFlags & PPF_LocalizedOnly) && !IsLocalized() )
		return 0;
	// -- rjp

	if( Data==Delta || !Matches(Data,Delta,Index) )
	{
		ExportTextItem
		(
			ValueStr,
			Data + Offset + Index * ElementSize,
			Delta ? (Delta + Offset + Index * ElementSize) : NULL,
			PortFlags
		);
		return 1;
	}
	else return 0;
}

//
// Copy a unique instance of a value.
//
void UProperty::CopySingleValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardobjSlow(UProperty::CopySingleValue);
	appMemcpy( Dest, Src, ElementSize );
	unguardSlow;
}

//
// Destroy a value.
//
void UProperty::DestroyValue( void* Dest ) const
{}

//
// Net serialization.
//
UBOOL UProperty::NetSerializeItem( FArchive& Ar, UPackageMap* Map, void* Data ) const
{
	guardobjSlow(UProperty::NetSerializeItem);
	SerializeItem( Ar, Data, 0 );
	return 1;
	unguardSlow;
}

UBOOL UProperty::IsLocalized() const // rjp
{
	return PropertyFlags & CPF_Localized;
}

// Native properties hold raw pointers and containers. The System paths decide where packages load from and
// size fixed path buffers, so script must not set them.
UBOOL UProperty::IsTextWritable()
{
	return !(PropertyFlags & CPF_Native) && !GetOwnerClass()->IsChildOf(USystem::StaticClass());
}

//
// Return whether the property should be exported.
//
UBOOL UProperty::Port() const
{
	return 
	(	GetSize()
	&&	(Category!=NAME_None || !(PropertyFlags & (CPF_Transient | CPF_Native)))
	&&	GetFName()!=NAME_Class 
	&& !(PropertyFlags & CPF_NoExport));
}

//
// Return type id for encoding properties in .u files.
//
BYTE UProperty::GetID() const
{
	return GetClass()->GetFName().GetIndex();
}

//
// Copy a complete value.
//
void UProperty::CopyCompleteValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardobjSlow(UProperty::CopyCompleteValue);
	for( INT i=0; i<ArrayDim; i++ )
		CopySingleValue( (BYTE*)Dest+i*ElementSize, (BYTE*)Src+i*ElementSize, SuperObject, InstanceSubobjects );
	unguardSlow;
}

//
// Link property loaded from file.
//
void UProperty::Link( FArchive& Ar, UProperty* Prev )
{}
const TCHAR* UProperty::LinkError( FArchive& Ar )
{
	return NULL;
}

IMPLEMENT_CLASS(UProperty);

/*-----------------------------------------------------------------------------
	UByteProperty.
-----------------------------------------------------------------------------*/

void UByteProperty::Link( FArchive& Ar, UProperty* Prev )
{
	FGuardObj Guard(TEXT("UByteProperty::Link"), this);
	Super::Link( Ar, Prev );
	ElementSize = sizeof(BYTE);
	Offset      = Align( GetOuterUField()->GetPropertiesSize(), sizeof(BYTE) );
}
void UByteProperty::CopySingleValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardSlow(UByteProperty::CopySingleValue);
	*(BYTE*)Dest = *(BYTE*)Src;
	unguardSlow;
}
void UByteProperty::CopyCompleteValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardSlow(UByteProperty::CopyCompleteValue);
	if( ArrayDim==1 )
		*(BYTE*)Dest = *(BYTE*)Src;
	else
		appMemcpy( Dest, Src, ArrayDim );
	unguardSlow;
}
UBOOL UByteProperty::Identical( const void* A, const void* B ) const
{
	guardobjSlow(UByteProperty::Identical);
	return *(BYTE*)A == (B ? *(BYTE*)B : 0);
	unguardSlow;
}
void UByteProperty::SerializeItem( FArchive& Ar, void* Value, INT MaxReadBytes ) const
{
	guardobjSlow(UByteProperty::SerializeItem);
	Ar << *(BYTE*)Value;
	unguardSlow;
}
UBOOL UByteProperty::NetSerializeItem( FArchive& Ar, UPackageMap* Map, void* Data ) const
{
	guardobjSlow(UByteProperty::NetSerializeItem);
	Ar.SerializeBits( Data, Enum ? appCeilLogTwo(Enum->Names.Num()) : 8 );
	return 1;
	unguardSlow;
}
void UByteProperty::Serialize( FArchive& Ar )
{
	FGuardObj Guard(TEXT("UByteProperty::Serialize"), this);
	Super::Serialize( Ar );
	Ar << Enum;
}
void UByteProperty::ExportCppItem( FOutputDevice& Out, UBOOL IsParam ) const
{
	FGuardObj Guard(TEXT("UByteProperty::ExportCppItem"), this);
	Out.Log( TEXT("BYTE") );
}
void UByteProperty::ExportTextItem( FString& ValueStr, BYTE* PropertyValue, BYTE* DefaultValue, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UByteProperty::ExportTextItem"), this);
	if( Enum )
		ValueStr += *PropertyValue < Enum->Names.Num() ? *Enum->Names(*PropertyValue) : TEXT("(INVALID)");
	else
		ValueStr += FString::Printf( TEXT("%i"), *PropertyValue );
}
const TCHAR* UByteProperty::ImportText( const TCHAR* Buffer, BYTE* Data, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UByteProperty::ImportText"), this);
	TCHAR Temp[1024];
	if( Enum )
	{
		Buffer = ReadToken( Buffer, Temp, ARRAY_COUNT(Temp) );
		if( !Buffer )
			return NULL;
		FName EnumName = FName( Temp, FNAME_Find );
		if( EnumName != NAME_None )
		{
			INT EnumIndex=0;
			if( Enum->Names.FindItem( EnumName, EnumIndex ) )
			{
				*(BYTE*)Data = EnumIndex;
				return Buffer;
			}
		}
	}
	if( appIsDigit(*Buffer) )
	{
		*(BYTE*)Data = appAtoi( Buffer );
		while( *Buffer>='0' && *Buffer<='9' )
			Buffer++;
	}
	else
	{
		return NULL;
	}
	return Buffer;
}
UBOOL UByteProperty::HasValue( const BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UByteProperty::HasValue"), this);
	return *(BYTE*)Data != 0;
}

void UByteProperty::ClearValue( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UByteProperty::ClearValue"), this);

	check(Data);
	*(BYTE*)Data = 0;
}

IMPLEMENT_CLASS(UByteProperty);

/*-----------------------------------------------------------------------------
	UIntProperty.
-----------------------------------------------------------------------------*/

void UIntProperty::Link( FArchive& Ar, UProperty* Prev )
{
	FGuardObj Guard(TEXT("UIntProperty::Link"), this);
	Super::Link( Ar, Prev );
	ElementSize = sizeof(INT);

	Offset      = Align( GetOuterUField()->GetPropertiesSize(), sizeof(INT) );
}
void UIntProperty::CopySingleValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardSlow(UIntProperty::CopySingleValue);
	*(INT*)Dest = *(INT*)Src;
	unguardSlow;
}
void UIntProperty::CopyCompleteValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardSlow(UIntProperty::CopyCompleteValue);
	if( ArrayDim==1 )
		*(INT*)Dest = *(INT*)Src;
	else
		for( INT i=0; i<ArrayDim; i++ )
			((INT*)Dest)[i] = ((INT*)Src)[i];
	unguardSlow;
}
UBOOL UIntProperty::Identical( const void* A, const void* B ) const
{
	guardobjSlow(UIntProperty::Identical);
	return *(INT*)A == (B ? *(INT*)B : 0);
	unguardSlow;
}
void UIntProperty::SerializeItem( FArchive& Ar, void* Value, INT MaxReadBytes ) const
{
	guardobjSlow(UIntProperty::SerializeItem);
	Ar << *(INT*)Value;
	unguardSlow;
}
UBOOL UIntProperty::NetSerializeItem( FArchive& Ar, UPackageMap* Map, void* Data ) const
{
	guardSlow(UIntProperty::NetSerializeItem);
	Ar << *(INT*)Data;
	return 1;
	unguardSlow;
}
void UIntProperty::ExportCppItem( FOutputDevice& Out, UBOOL IsParam ) const
{
	FGuardObj Guard(TEXT("UIntProperty::ExportCppItem"), this);
	Out.Log( TEXT("INT") );
}
void UIntProperty::ExportTextItem( FString& ValueStr, BYTE* PropertyValue, BYTE* DefaultValue, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UIntProperty::ExportTextItem"), this);
	ValueStr += FString::Printf( TEXT("%i"), *(INT *)PropertyValue );
}
const TCHAR* UIntProperty::ImportText( const TCHAR* Buffer, BYTE* Data, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UIntProperty::ImportText"), this);
	if( *Buffer=='-' || (*Buffer>='0' && *Buffer<='9') )
		*(INT*)Data = appAtoi( Buffer );
	while( *Buffer=='-' || (*Buffer>='0' && *Buffer<='9') )
		Buffer++;
	return Buffer;
}
UBOOL UIntProperty::HasValue( const BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UIntProperty::HasValue"), this);
	return *(INT*)Data != 0;
}

void UIntProperty::ClearValue( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UIntProperty::ClearValue"), this);
	*(INT*)Data = 0;
}

IMPLEMENT_CLASS(UIntProperty);

/*-----------------------------------------------------------------------------
	UPointerProperty.
-----------------------------------------------------------------------------*/

void UPointerProperty::Link( FArchive& Ar, UProperty* Prev )
{
	FGuardObj Guard(TEXT("UPointerProperty::Link"), this);
	Super::Link( Ar, Prev );
	ElementSize = sizeof(PTRINT);
    // Native classes are built under #pragma pack(4), so script offsets must match that layout.
	Offset      = Align( GetOuterUField()->GetPropertiesSize(), 4);

    PropertyFlags |= CPF_Transient;
}
void UPointerProperty::CopySingleValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardSlow(UPointerProperty::CopySingleValue);
	*(PTRINT*)Dest = *(PTRINT*)Src;
	unguardSlow;
}
void UPointerProperty::CopyCompleteValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardSlow(UPointerProperty::CopyCompleteValue);
	if( ArrayDim==1 )
		*(PTRINT*)Dest = *(PTRINT*)Src;
	else
		for( INT i=0; i<ArrayDim; i++ )
			((PTRINT*)Dest)[i] = ((PTRINT*)Src)[i];
	unguardSlow;
}
UBOOL UPointerProperty::Identical( const void* A, const void* B ) const
{
	guardobjSlow(UPointerProperty::Identical);
	return *(PTRINT*)A == (B ? *(PTRINT*)B : 0);
	unguardSlow;
}
void UPointerProperty::SerializeItem( FArchive& Ar, void* Value, INT MaxReadBytes ) const
{
	guardobjSlow(UPointerProperty::SerializeItem);
	Ar << *(INT*)Value;
	unguardSlow;
}
UBOOL UPointerProperty::NetSerializeItem( FArchive& Ar, UPackageMap* Map, void* Data ) const
{
	guardSlow(UPointerProperty::NetSerializeItem);
	Ar << *(INT*)Data;
	return 1;
	unguardSlow;
}
void UPointerProperty::ExportCppItem( FOutputDevice& Out, UBOOL IsParam ) const
{
	FGuardObj Guard(TEXT("UPointerProperty::ExportCppItem"), this);
	Out.Log( TEXT("PTRINT") );
}
void UPointerProperty::ExportTextItem( FString& ValueStr, BYTE* PropertyValue, BYTE* DefaultValue, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UPointerProperty::ExportTextItem"), this);
	ValueStr += FString::Printf( TEXT("%I64u"), (QWORD)*(PTRINT*)PropertyValue );
}
const TCHAR* UPointerProperty::ImportText( const TCHAR* Buffer, BYTE* Data, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UPointerProperty::ImportText"), this);
	// A pointer taken from text would let script and the console aim native code anywhere.
	while( *Buffer=='-' || (*Buffer>='0' && *Buffer<='9') )
		Buffer++;
	return Buffer;
}
UBOOL UPointerProperty::HasValue( const BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UPointerProperty::HasValue"), this);
	return *(PTRINT *)Data != 0;
}

void UPointerProperty::ClearValue( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UPointerProperty::ClearValue"), this);
	*(PTRINT*)Data = 0;
}

IMPLEMENT_CLASS(UPointerProperty);

/*-----------------------------------------------------------------------------
	UDelegateProperty.
-----------------------------------------------------------------------------*/

void UDelegateProperty::Link( FArchive& Ar, UProperty* Prev )
{
	FGuardObj Guard(TEXT("UDelegateProperty::Link"), this);
	Super::Link( Ar, Prev );
	ElementSize = sizeof(FScriptDelegate);
	Offset      = Align( GetOuterUField()->GetPropertiesSize(), sizeof(INT) );
	PropertyFlags |= CPF_NeedCtorLink;
}
void UDelegateProperty::CopySingleValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardSlow(UDelegateProperty::CopySingleValue);
	*(FScriptDelegate*)Dest = *(FScriptDelegate*)Src;
	unguardSlow;
}
void UDelegateProperty::CopyCompleteValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardSlow(UDelegateProperty::CopyCompleteValue);

 
/*	rjp --
	SuperObject will always be the top-level class/object.  When instancing subobjects,
	SuperObject is the class that contains the instanced subobject.  Here we must decide
	if this delegate is being assigned inside a subobject definition, or at the class level.
*/
	if( SuperObject && appStricmp(SuperObject->GetName(), TEXT("None")) != 0 )
	{
		// Haven't seen arrays of delegates yet, so ArrayDim should always be 1.
		if( ArrayDim==1)
		{
			/*
				The source object always points to the object where the delegate assignment
				occurs.  If the delegate assignment is not in default properties, Cls will
				be none.
			*/
			UClass* Cls = Cast<UClass>(((FScriptDelegate*)Src)->Object);

			// Assign the function name.  This will be valid for inherited classes.
			((FScriptDelegate*)Dest)->FunctionName = ((FScriptDelegate*)Src)->FunctionName;

			/*
				DestObject will always be the object containing the delegate.  If a delegate
				is being assigned to a function in the same class, we want the new delegate's
				object pointer to point to DestObject.  Otherwise, we still have some work to
				do.
			*/
			UObject* DestObject = (UObject*)(((BYTE*)Dest) - Offset);
			if (Cls)
			{
				/* 
					The delgate was assigned in default properties.
					If SuperObject->IsA(Cls), we are assigning the delegate to a function
					in the top level class. Both of the following would qualify:
					ex:
					defaultproperties
					{
						OnChange=InternalOnChange
						Begin Object Class=moCheckBox Name=SomeCheckBox
							OnChange=InternalOnChange
						End Object
					}
				*/
				if (SuperObject->IsA(Cls))
					((FScriptDelegate*)Dest)->Object = SuperObject;

				/*
					This is the really tricky one.  We are instancing a subobject which assigns
					a delegate in its default properties block, and we aren't overriding that
					delegate assignment in our subobject definition.  
					
					This could also happen when a subobject we're instancing has its own instanced
					subobjects that assign delegates in default properties.
				*/
				else if (DestObject && DestObject->IsA(Cls) && ((FScriptDelegate*)Src)->FunctionName != NAME_None)
					((FScriptDelegate*)Dest)->Object = DestObject;

				else ((FScriptDelegate*)Dest)->Object = ((FScriptDelegate*)Src)->Object;
			}
			else
			{
				/*
					The delegate assignment is occuring somewhere in script.  However,
					it is still possible for the source delegate's object to be pointing at
					the default instanced object, so let's assign the new delegate's object
					to DestObject, but only if the delegate is actually assigned to a function!
				*/
				if (DestObject && ((FScriptDelegate*)Src)->FunctionName != NAME_None)
					((FScriptDelegate*)Dest)->Object = DestObject;

				// Either we don't have an object, or we don't have a function.  Either way,
				// assign the delegate to the source object, which should always be NULL, if
				// we're here.
				else ((FScriptDelegate*)Dest)->Object = ((FScriptDelegate*)Src)->Object;
			}
		}
		else
		{
			/*
				If we somehow have an array of delegates, just do the same procedure
				as above for each element.
			*/
			for( INT i=0; i<ArrayDim; i++ )
			{
				UClass* Cls = Cast<UClass>(((FScriptDelegate*)Src)[i].Object);			
				((FScriptDelegate*)Dest)[i].FunctionName = ((FScriptDelegate*)Src)[i].FunctionName;

				// I don't know if this notation actually works correctly. I cannot test for arrays
				// of delegates.
				UObject* DestObject = (UObject*)((((BYTE*)Dest)[i]) - (Offset + (i * sizeof(PTRINT))));
				if (Cls)
				{
					if (SuperObject->IsA(Cls))
						((FScriptDelegate*)Dest)[i].Object = SuperObject;

					else if (DestObject && DestObject->IsA(Cls) && ((FScriptDelegate*)Src)[i].FunctionName != NAME_None)
						((FScriptDelegate*)Dest)[i].Object = DestObject;

					else ((FScriptDelegate*)Dest)[i].Object = ((FScriptDelegate*)Src)[i].Object;
				}

				else
				{
					if (DestObject && ((FScriptDelegate*)Src)[i].FunctionName != NAME_None)
						((FScriptDelegate*)Dest)[i].Object = DestObject;

					else ((FScriptDelegate*)Dest)[i].Object = ((FScriptDelegate*)Src)[i].Object;
				}
			
			}
		}
	}
	else
	{
		/*	-- rjp
			We do not have a SuperObject if we are initializing the ClassDefaultObject during the
			initial loading of the package.  Assign the delegate to the default value.
		*/
		if( ArrayDim==1 )
			*(FScriptDelegate*)Dest = *(FScriptDelegate*)Src;
		else
			for( INT i=0; i<ArrayDim; i++ )
				((FScriptDelegate*)Dest)[i] = ((FScriptDelegate*)Src)[i];
	}
	unguardSlow;
}
UBOOL UDelegateProperty::Identical( const void* A, const void* B ) const
{
	guardobjSlow(UDelegateProperty::Identical);
	FScriptDelegate* DA = (FScriptDelegate*)A;
	FScriptDelegate* DB = (FScriptDelegate*)B;
	if( !DB )
		return DA->Object==NULL;
	return (DA->Object == DB->Object && DA->FunctionName == DB->FunctionName);
	unguardSlow;
}
void UDelegateProperty::SerializeItem( FArchive& Ar, void* Value, INT MaxReadBytes ) const
{
	guardobjSlow(UDelegateProperty::SerializeItem);
	Ar << *(FScriptDelegate*)Value;
	unguardSlow;
}
UBOOL UDelegateProperty::NetSerializeItem( FArchive& Ar, UPackageMap* Map, void* Data ) const
{
	guardSlow(UDelegateProperty::NetSerializeItem);
	Ar << *(FScriptDelegate*)Data;
	return 1;
	unguardSlow;
}
void UDelegateProperty::ExportCppItem( FOutputDevice& Out, UBOOL IsParam ) const
{
	FGuardObj Guard(TEXT("UDelegateProperty::ExportCppItem"), this);
	Out.Log( TEXT("FScriptDelegate") );
}
void UDelegateProperty::ExportTextItem( FString& ValueStr, BYTE* PropertyValue, BYTE* DefaultValue, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UDelegateProperty::ExportTextItem"), this);
	UObject* Obj = (*(FScriptDelegate*)PropertyValue).Object;
	ValueStr += Obj ? Obj->GetName() : TEXT("None");
	ValueStr += TEXT(".");
	ValueStr += Obj ? *(*(FScriptDelegate*)PropertyValue).FunctionName : TEXT("None");
}
const TCHAR* UDelegateProperty::ImportText( const TCHAR* Buffer, BYTE* PropertyValue, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UDelegateProperty::ImportText"), this);
	TCHAR ObjName[NAME_SIZE];
	TCHAR FuncName[NAME_SIZE];
	// Get object name
	INT i;
	for( i=0; *Buffer && *Buffer != '.'; Buffer++ )
		if( i<NAME_SIZE-1 )
			ObjName[i++] = *Buffer;
	ObjName[i] = '\0';
	// Get function name
	if( *Buffer )
	{
		Buffer++;
		for( i=0; *Buffer; Buffer++ )
			if( i<NAME_SIZE-1 )
				FuncName[i++] = *Buffer;
		FuncName[i] = '\0';                
	}
	else
		FuncName[0] = '\0';
	UObject* Object = StaticFindObject( UObject::StaticClass(), ANY_PACKAGE, ObjName );
	UFunction* Func = NULL;
	if( Object )
	{
        UClass* Cls = Cast<UClass>(Object);
		if( !Cls )
			Cls = Object->GetClass();
		// Check function params.
		Func = FindField<UFunction>( Cls, FuncName );
		if( Func )
		{
			// Find the delegate UFunction to check params
			checkSlow(appStrlen(GetName()) > 2 );
			appStrcpy( FuncName, &(GetName())[2] );
			check(appStrlen(FuncName) > 10 );
			FuncName[appStrlen(FuncName)-10] = '\0';	//!! hackish   GetName() is something like __DelegateName__Delegate
            UFunction* Delegate = FindField<UFunction>( CastChecked<UClass>(GetOuter()), FuncName );
			check(Delegate);
			// check return type and params
			if(	Func->NumParms == Delegate->NumParms )
			{
				INT Count=0;
				for( TFieldFlagIterator<UProperty,CLASS_IsAUProperty> It1(Func),It2(Delegate); Count<Delegate->NumParms; ++It1,++It2,++Count )
				{
					if( It1->GetClass()!=It2->GetClass() || (It1->PropertyFlags&CPF_OutParm)!=(It2->PropertyFlags&CPF_OutParm) )
					{
						Func = NULL;
						break;
					}
				}
			}
			else
				Func = NULL;
		}
	}
	(*(FScriptDelegate*)PropertyValue).Object		= Func ? Object				: NULL;
	(*(FScriptDelegate*)PropertyValue).FunctionName = Func ? Func->GetFName()	: NAME_None;
	return Buffer;
}
void UDelegateProperty::Serialize( FArchive& Ar )
{
	FGuardObj Guard(TEXT("UDelegateProperty::Serialize"), this);
	Super::Serialize( Ar );
	Ar << Function;
}
void UDelegateProperty::CleanupDestroyed( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UDelegateProperty::CleanupDestroyed"), this);
	for(int i=0; i<ArrayDim; i++)
	{
		FScriptDelegate* Delegate = (FScriptDelegate*)(Data+i*ElementSize);
		if(Delegate->Object)
		{
			check(Delegate->Object->IsValid());
			if( Delegate->Object->IsPendingKill() )
			{
				Delegate->Object->Modify();
				Delegate->Object = NULL;
				Delegate->FunctionName = NAME_None;
			}
		}
	}
}
UBOOL UDelegateProperty::HasValue( const BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UDelegateProperty::HasValue"), this);
	return (*(FScriptDelegate*)Data).Object != NULL && (*(FScriptDelegate*)Data).FunctionName != NAME_None;
}

void UDelegateProperty::ClearValue( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UDelegateProperty::ClearValue"), this);

	(*(FScriptDelegate*)Data).Object = NULL;
	(*(FScriptDelegate*)Data).FunctionName = NAME_None;
}

IMPLEMENT_CLASS(UDelegateProperty);

/*-----------------------------------------------------------------------------
	UBoolProperty.
-----------------------------------------------------------------------------*/

void UBoolProperty::Link( FArchive& Ar, UProperty* Prev )
{
	FGuardObj Guard(TEXT("UBoolProperty::Link"), this);
	Super::Link( Ar, Prev );
	UBoolProperty* PrevBool = Cast<UBoolProperty>( Prev );
	if( GetOuterUField()->MergeBools() && PrevBool && NEXT_BITFIELD(PrevBool->BitMask) )
	{
		Offset  = Prev->Offset;
		BitMask = NEXT_BITFIELD(PrevBool->BitMask);
	}
	else
	{
		Offset  = Align(GetOuterUField()->GetPropertiesSize(),sizeof(BITFIELD));
		BitMask = FIRST_BITFIELD;
	}

	ElementSize = sizeof(BITFIELD);
}
void UBoolProperty::Serialize( FArchive& Ar )
{
	FGuardObj Guard(TEXT("UBoolProperty::Serialize"), this);
	Super::Serialize( Ar );
	if( !Ar.IsLoading() && !Ar.IsSaving() )
		Ar << BitMask;
}
void UBoolProperty::ExportCppItem( FOutputDevice& Out, UBOOL IsParam ) const
{
	FGuardObj Guard(TEXT("UBoolProperty::ExportCppItem"), this);
	Out.Log( TEXT("BITFIELD") );
}
void UBoolProperty::ExportTextItem( FString& ValueStr, BYTE* PropertyValue, BYTE* DefaultValue, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UBoolProperty::ExportTextItem"), this);
	TCHAR* Temp
	=	(TCHAR*) ((PortFlags & PPF_Localized)
	?	(((*(BITFIELD*)PropertyValue) & BitMask) ? GTrue  : GFalse )
	:	(((*(BITFIELD*)PropertyValue) & BitMask) ? TEXT("True") : TEXT("False")));
	ValueStr += Temp;
}
const TCHAR* UBoolProperty::ImportText( const TCHAR* Buffer, BYTE* Data, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UBoolProperty::ImportText"), this);
	TCHAR Temp[1024];
	Buffer = ReadToken( Buffer, Temp, ARRAY_COUNT(Temp) );
	if( !Buffer )
		return NULL;
	if( appStricmp(Temp,TEXT("1"))==0 || appStricmp(Temp,TEXT("True"))==0 || appStricmp(Temp,GTrue)==0 )
	{
		*(BITFIELD*)Data |= BitMask;
	}
	else if( appStricmp(Temp,TEXT("0"))==0 || appStricmp(Temp,TEXT("False"))==0  || appStricmp(Temp,GFalse)==0 )
	{
		*(BITFIELD*)Data &= ~BitMask;
	}
	else
	{
		return NULL;
	}
	return Buffer;
}
UBOOL UBoolProperty::Identical( const void* A, const void* B ) const
{
	guardobjSlow(UBoolProperty::Identical);
	return ((*(BITFIELD*)A ^ (B ? *(BITFIELD*)B : 0)) & BitMask) == 0;
	unguardSlow;
}
void UBoolProperty::SerializeItem( FArchive& Ar, void* Value, INT MaxReadBytes ) const
{
	guardobjSlow(UBoolProperty::SerializeItem);
	BYTE B = (*(BITFIELD*)Value & BitMask) ? 1 : 0;
	Ar << B;
	if( B ) *(BITFIELD*)Value |=  BitMask;
	else    *(BITFIELD*)Value &= ~BitMask;
	unguardSlow;
}
UBOOL UBoolProperty::NetSerializeItem( FArchive& Ar, UPackageMap* Map, void* Data ) const
{
	guardobjSlow(UByteProperty::NetSerializeItem);
	BYTE Value = ((*(BITFIELD*)Data & BitMask)!=0);
	Ar.SerializeBits( &Value, 1 );
	if( Value )
		*(BITFIELD*)Data |= BitMask;
	else
		*(BITFIELD*)Data &= ~BitMask;
	return 1;
	unguardSlow;
}
void UBoolProperty::CopySingleValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardobjSlow(UProperty::CopySingleValue);
	*(BITFIELD*)Dest = (*(BITFIELD*)Dest & ~BitMask) | (*(BITFIELD*)Src & BitMask);
	unguardSlow;
}
UBOOL UBoolProperty::HasValue( const BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UBoolProperty::HasValue"), this);
	return *(BITFIELD*)Data & BitMask;
}

void UBoolProperty::ClearValue( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UBoolProperty::ClearValue"), this);
	*(BITFIELD*)Data &= ~BitMask;
}

IMPLEMENT_CLASS(UBoolProperty);

/*-----------------------------------------------------------------------------
	UFloatProperty.
-----------------------------------------------------------------------------*/

void UFloatProperty::Link( FArchive& Ar, UProperty* Prev )
{
	FGuardObj Guard(TEXT("UFloatProperty::Link"), this);
	Super::Link( Ar, Prev );
	ElementSize = sizeof(FLOAT);
	Offset      = Align( GetOuterUField()->GetPropertiesSize(), sizeof(FLOAT) );
}
void UFloatProperty::CopySingleValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardSlow(UFloatProperty::CopySingleValue);
	*(FLOAT*)Dest = *(FLOAT*)Src;
	unguardSlow;
}
void UFloatProperty::CopyCompleteValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardSlow(UFloatProperty::CopyCompleteValue);
	if( ArrayDim==1 )
		*(FLOAT*)Dest = *(FLOAT*)Src;
	else
		for( INT i=0; i<ArrayDim; i++ )
			((FLOAT*)Dest)[i] = ((FLOAT*)Src)[i];
	unguardSlow;
}
UBOOL UFloatProperty::Identical( const void* A, const void* B ) const
{
	guardobjSlow(UFloatProperty::Identical);
	return *(FLOAT*)A == (B ? *(FLOAT*)B : 0);
	unguardSlow;
}
void UFloatProperty::SerializeItem( FArchive& Ar, void* Value, INT MaxReadBytes ) const
{
	guardobjSlow(UFloatProperty::SerializeItem);
	Ar << *(FLOAT*)Value;
	unguardSlow;
}
UBOOL UFloatProperty::NetSerializeItem( FArchive& Ar, UPackageMap* Map, void* Data ) const
{
	guardSlow(UFloatProperty::NetSerializeItem);
	Ar << *(FLOAT*)Data;
	// Script compares against NaN as false either way, which turns the speed check off for good.
	if( Ar.IsLoading() && !isfinite(*(FLOAT*)Data) )
		*(FLOAT*)Data = 0.f;
	return 1;
	unguardSlow;
}
void UFloatProperty::ExportCppItem( FOutputDevice& Out, UBOOL IsParam ) const
{
	FGuardObj Guard(TEXT("UFloatProperty::ExportCppItem"), this);
	Out.Log( TEXT("FLOAT") );
}
void UFloatProperty::ExportTextItem( FString& ValueStr, BYTE* PropertyValue, BYTE* DefaultValue, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UFloatProperty::ExportTextItem"), this);
	ValueStr += FString::Printf( TEXT("%f"), *(FLOAT*)PropertyValue );
}
const TCHAR* UFloatProperty::ImportText( const TCHAR* Buffer, BYTE* Data, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UFloatProperty::ImportText"), this);
	*(FLOAT*)Data = appAtof(Buffer);
	while( *Buffer && *Buffer!=',' && *Buffer!=')' && *Buffer!=13 && *Buffer!=10 )
		Buffer++;
	return Buffer;
}
UBOOL UFloatProperty::HasValue( const BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UFloatProperty::HasValue"), this);
	return *(FLOAT*)Data != 0.f;
}

void UFloatProperty::ClearValue( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UFloatProperty::ClearValue"), this);
	*(FLOAT*)Data = 0.f;
}

IMPLEMENT_CLASS(UFloatProperty);

/*-----------------------------------------------------------------------------
	UObjectProperty.
-----------------------------------------------------------------------------*/

void UObjectProperty::CleanupDestroyed( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UObjectProperty::CleanupDestroyed"), this);
	for(int i=0; i<ArrayDim; i++)
	{
		UObject*& Obj=*(UObject**)(Data+i*ElementSize);
		if(Obj)
		{
			check(Obj->IsValid());
			if( Obj->IsPendingKill() )
			{
				Obj->Modify();
				Obj = NULL;
			}
		}
	}
}
void UObjectProperty::Link( FArchive& Ar, UProperty* Prev )
{
	FGuardObj Guard(TEXT("UObjectProperty::Link"), this);
	Super::Link( Ar, Prev );
	// A class the client does not load reads as None.
	if( !PropertyClass && !GIsEditor )
		PropertyClass = UObject::StaticClass();
	ElementSize = sizeof(UObject*);
    // Native classes are built under #pragma pack(4), so script offsets must match that layout.
	Offset      = Align( GetOuterUField()->GetPropertiesSize(), 4);
	if( ((PropertyFlags & CPF_EditInline) && (PropertyFlags & CPF_ExportObject)) || (PropertyFlags & CPF_Automated) )
		PropertyFlags |= CPF_NeedCtorLink;
}
void UObjectProperty::CopySingleValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardSlow(UObjectProperty::CopySingleValue);
	*(UObject**)Dest = *(UObject**)Src;
	unguardSlow;
}
void UObjectProperty::CopyCompleteValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardSlow(UObjectProperty::CopyCompleteValue);

	//!! Don't instance subobjects if running UCC MAKE.
	if( InstanceSubobjects && !(GIsEditor&&GIsUCC) && (PropertyFlags & CPF_NeedCtorLink) && SuperObject )
	{
		for( INT i=0; i<ArrayDim; i++ )
		{
			if( ((UObject**)Src)[i] )
			{
				UClass* Cls = ((UObject**)Src)[i]->GetClass();
				((UObject**)Dest)[i] = StaticConstructObject( Cls, SuperObject->GetOuter(), NAME_None, 0, ((UObject**)Src)[i], GError, SuperObject ); 
			}
			else
				((UObject**)Dest)[i] = ((UObject**)Src)[i];
		}
	}
	else
	{
		for( INT i=0; i<ArrayDim; i++ )
			((UObject**)Dest)[i] = ((UObject**)Src)[i];
	}
	unguardSlow;
}
UBOOL UObjectProperty::Identical( const void* A, const void* B ) const
{
	guardobjSlow(UObjectProperty::Identical);
	return *(UObject**)A == (B ? *(UObject**)B : NULL);
	unguardSlow;
}
void UObjectProperty::SerializeItem( FArchive& Ar, void* Value, INT MaxReadBytes ) const
{
	guardobjSlow(UObjectProperty::SerializeItem);
	UObject*& Object = *(UObject**)Value;
	Ar << Object;
	// Native code trusts the declared class, so a package must not put another one here.
	if( Ar.IsLoading() && Object && PropertyClass && !Object->IsA(PropertyClass) )
	{
		debugf( NAME_Warning, TEXT("%s holds %s, expecting %s"), GetFullName(), Object->GetFullName(), PropertyClass->GetName() );
		Object = NULL;
	}
	unguardSlow;
}
UBOOL UObjectProperty::NetSerializeItem( FArchive& Ar, UPackageMap* Map, void* Data ) const
{
	guardobjSlow(UByteProperty::NetSerializeItem);
	return Map->SerializeObject( Ar, PropertyClass, *(UObject**)Data );
	unguardSlow;
}
void UObjectProperty::Serialize( FArchive& Ar )
{
	FGuardObj Guard(TEXT("UObjectProperty::Serialize"), this);
	//!! HACKish: Propagate autoinstance property flag.  Needs to be here as it's the only time
	//            PropertyClass is guaranteed to be completely compiled.
	if( Ar.IsSaving() && (PropertyClass->ClassFlags&CLASS_AutoInstancedProps) )
		PropertyFlags |= CPF_EditInline | CPF_ExportObject;
	Super::Serialize( Ar );
	Ar << PropertyClass;	
}
void UObjectProperty::ExportCppItem( FOutputDevice& Out, UBOOL IsParam ) const
{
	FGuardObj Guard(TEXT("UObjectProperty::ExportCppItem"), this);
	Out.Logf( TEXT("class %s*"), PropertyClass->GetNameCPP() );
}
void UObjectProperty::ExportTextItem( FString& ValueStr, BYTE* PropertyValue, BYTE* DefaultValue, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UObjectProperty::ExportTextItem"), this);
	UObject* Temp = *(UObject **)PropertyValue;
	if( Temp != NULL )
	{
		// Always includes the class, because ImportText() won't load an object that isn't in memory without it.
		ValueStr += Temp->GetClass()->GetName();
		ValueStr += TEXT("'");
		ValueStr += Temp->GetPathName();
		ValueStr += TEXT("'");
	}
	else
		ValueStr += TEXT("None");
}
CORE_API UObject* (*GImportStandIn)( UObject* Object, UClass* Wanted ) = NULL;

const TCHAR* UObjectProperty::ImportText( const TCHAR* InBuffer, BYTE* Data, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UObjectProperty::ImportText"), this);
    const TCHAR* Buffer = InBuffer; // gam
	TCHAR Temp[1024], Other[1024];
	Buffer = ReadToken( Buffer, Temp, ARRAY_COUNT(Temp), 1 );
	if( !Buffer )
	{
		return NULL;
	}
	if( appStricmp( Temp, TEXT("None") )==0 )
	{
		*(UObject**)Data = NULL;
	}
	else
	{
		while( *Buffer == ' ' )
			Buffer++;
		if( *Buffer++ != '\'' )
		{
			Buffer--;
			*(UObject**)Data = StaticFindObject( PropertyClass, ANY_PACKAGE, Temp );
			if( !*(UObject**)Data )
            {
                // gam ---
                if( PortFlags & PPF_CheckReferences )
					GWarn->Logf( NAME_Error, TEXT("%s: unresolved reference to '%s'"), GetFullName(), InBuffer );
                // --- gam
				return NULL;
            }
		}
		else
		{
			Buffer = ReadToken( Buffer, Other, ARRAY_COUNT(Temp), 1 );
			if( !Buffer )
				return NULL;
			if( *Buffer++ != '\'' )
				return NULL;
			UClass* ObjectClass = FindObject<UClass>( ANY_PACKAGE, Temp );
			if( !ObjectClass )
            {
                // gam ---
                if( PortFlags & PPF_CheckReferences )
					GWarn->Logf( NAME_Error, TEXT("%s: unresolved cast in '%s'"), GetFullName(), InBuffer );
                // --- gam
				return NULL;
            }

			// Try the find the object.
			*(UObject**)Data = StaticFindObject( ObjectClass, ANY_PACKAGE, Other );

			// If we can't find it, try to load it.
			if( !*(UObject**)Data )
				*(UObject**)Data = StaticLoadObject( ObjectClass, NULL, Other, NULL, LOAD_NoWarn, NULL );

            // gam --- 
            if( *(UObject**)Data && !(*(UObject**)Data)->IsA(PropertyClass) )
			{
				if( PortFlags & PPF_CheckReferences )
					GWarn->Logf( NAME_Error, TEXT("%s: bad cast in '%s'"), GetFullName(), InBuffer );
				*(UObject**)Data = GImportStandIn ? GImportStandIn( *(UObject**)Data, PropertyClass ) : NULL;
			}
            // --- gam

			// If we couldn't find it or load it, we'll have to do without it.
			if( !*(UObject**)Data )
            {
                // gam ---
                if( PortFlags & PPF_CheckReferences )
					GWarn->Logf( NAME_Error, TEXT("%s: unresolved reference to '%s'"), GetFullName(), InBuffer );
                // --- gam
				return NULL;
            }
		}
	}
	return Buffer;
}
UBOOL UObjectProperty::HasValue( const BYTE* Data ) const
{
	guard(UObjectProperty::HasValue);
	return *(UObject**)Data != NULL;
	unguard;
}

void UObjectProperty::ClearValue( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UObjectProperty::ClearValue"), this);
	*(UObject**)Data = NULL;
}

IMPLEMENT_CLASS(UObjectProperty);

/*-----------------------------------------------------------------------------
	UClassProperty.
-----------------------------------------------------------------------------*/

void UClassProperty::Serialize( FArchive& Ar )
{
	FGuardObj Guard(TEXT("UClassProperty::Serialize"), this);
	Super::Serialize( Ar );
	Ar << MetaClass;
	if( !MetaClass && Ar.IsLoading() && !GIsEditor )
		MetaClass = UObject::StaticClass();
	check(MetaClass);
}
const TCHAR* UClassProperty::ImportText( const TCHAR* Buffer, BYTE* Data, INT PortFlags ) const
{
	guard(UClassProperty::ImportText);
	const TCHAR* Result = UObjectProperty::ImportText( Buffer, Data, PortFlags );
	if( Result )
	{
		// Validate metaclass.
		UClass*& C = *(UClass**)Data;
		if( C && (C->GetClass()!=UClass::StaticClass() || !C->IsChildOf(MetaClass)) )
			C = NULL;
	}
	return Result;
	unguard;
}
// The package map only checks for UClass, a forged class outside MetaClass makes script read past its defaults.
UBOOL UClassProperty::NetSerializeItem( FArchive& Ar, UPackageMap* Map, void* Data ) const
{
	guardobjSlow(UClassProperty::NetSerializeItem);
	UBOOL Result = UObjectProperty::NetSerializeItem( Ar, Map, Data );
	UClass*& C = *(UClass**)Data;
	if( Ar.IsLoading() && C && !C->IsChildOf(MetaClass) )
		C = NULL;
	return Result;
	unguardSlow;
}
UBOOL UClassProperty::HasValue( const BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UClassProperty::HasValue"), this);
	return *(UClass**)Data != NULL;
}

void UClassProperty::ClearValue( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UClassProperty::ClearValue"), this);
	*(UClass**)Data = NULL;
}

IMPLEMENT_CLASS(UClassProperty);

/*-----------------------------------------------------------------------------
	UNameProperty.
-----------------------------------------------------------------------------*/

void UNameProperty::Link( FArchive& Ar, UProperty* Prev )
{
	FGuardObj Guard(TEXT("UNameProperty::Link"), this);
	Super::Link( Ar, Prev );
	ElementSize = sizeof(FName);
	Offset      = Align( GetOuterUField()->GetPropertiesSize(), sizeof(FName) );
}
void UNameProperty::CopySingleValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardSlow(UNameProperty::CopySingleValue);
	*(FName*)Dest = *(FName*)Src;
	unguardSlow;
}
void UNameProperty::CopyCompleteValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardSlow(UNameProperty::CopyCompleteValue);
	if( ArrayDim==1 )
		*(FName*)Dest = *(FName*)Src;
	else
		for( INT i=0; i<ArrayDim; i++ )
			((FName*)Dest)[i] = ((FName*)Src)[i];
	unguardSlow;
}
UBOOL UNameProperty::Identical( const void* A, const void* B ) const
{
	guardobjSlow(UNameProperty::Identical);
	return *(FName*)A == (B ? *(FName*)B : FName(NAME_None));
	unguardSlow;
}
void UNameProperty::SerializeItem( FArchive& Ar, void* Value, INT MaxReadBytes ) const
{
	guardobjSlow(UNameProperty::SerializeItem);
	Ar << *(FName*)Value;
	unguardSlow;
}
void UNameProperty::ExportCppItem( FOutputDevice& Out, UBOOL IsParam ) const
{
	FGuardObj Guard(TEXT("UNameProperty::ExportCppItem"), this);
	Out.Log( TEXT("FName") );
}
void UNameProperty::ExportTextItem( FString& ValueStr, BYTE* PropertyValue, BYTE* DefaultValue, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UNameProperty::ExportTextItem"), this);
	FName Temp = *(FName*)PropertyValue;
	if( !(PortFlags & PPF_Delimited) )
		ValueStr += *Temp;
	else if ( HasValue(PropertyValue) ) // rjp
		ValueStr += FString(TEXT("\"")) + *Temp + TEXT("\"");
}
const TCHAR* UNameProperty::ImportText( const TCHAR* Buffer, BYTE* Data, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UNameProperty::ImportText"), this);
	TCHAR Temp[1024];

#if PLATFORM_64BITS && (defined __GNUC__)
    // Works around gcc on 64-bit Linux corrupting memory in ReadToken unless the input is copied first.
    TCHAR x[1024];
    appStrncpy( x, Buffer, ARRAY_COUNT(x) );
	const TCHAR* End = ReadToken( x, Temp, ARRAY_COUNT(Temp) );
	Buffer = End ? Buffer + (End - x) : NULL;
#else
	Buffer = ReadToken( Buffer, Temp, ARRAY_COUNT(Temp) );
#endif

	if( !Buffer )
		return NULL;
	*(FName*)Data = FName(Temp);
	return Buffer;
}
UBOOL UNameProperty::HasValue( const BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UNameProperty::HasValue"), this);
	return *(FName*)Data != NAME_None;
}

void UNameProperty::ClearValue( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UNameProperty::ClearValue"), this);
	*(FName*)Data = NAME_None;
}

IMPLEMENT_CLASS(UNameProperty);

/*-----------------------------------------------------------------------------
	UStrProperty.
-----------------------------------------------------------------------------*/

void UStrProperty::Link( FArchive& Ar, UProperty* Prev )
{
	FGuardObj Guard(TEXT("UStrProperty::Link"), this);
	Super::Link( Ar, Prev );
	ElementSize    = sizeof(FString);
	Offset         = Align( GetOuterUField()->GetPropertiesSize(), PROPERTY_ALIGNMENT );
	if( !(PropertyFlags & CPF_Native) )
		PropertyFlags |= CPF_NeedCtorLink;
}
UBOOL UStrProperty::Identical( const void* A, const void* B ) const
{
	guardobjSlow(UStrProperty::Identical);
	return appStrcmp( **(const FString*)A, B ? **(const FString*)B : TEXT("") )==0;
	unguardSlow;
}
void UStrProperty::SerializeItem( FArchive& Ar, void* Value, INT MaxReadBytes ) const
{
	guardobjSlow(UStrProperty::SerializeItem);
	Ar << *(FString*)Value;
	unguardSlow;
}
void UStrProperty::Serialize( FArchive& Ar )
{
	FGuardObj Guard(TEXT("UStrProperty::Serialize"), this);
	Super::Serialize( Ar );
}
void UStrProperty::ExportCppItem( FOutputDevice& Out, UBOOL IsParam ) const
{
	FGuardObj Guard(TEXT("UStrProperty::ExportCppItem"), this);
	Out.Log( TEXT("FString") );
}
void UStrProperty::ExportTextItem( FString& ValueStr, BYTE* PropertyValue, BYTE* DefaultValue, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UStrProperty::ExportTextItem"), this);
	if( !(PortFlags & PPF_Delimited) )
		ValueStr += *(FString*)PropertyValue;
	else if ( HasValue(PropertyValue) )  // rjp
		ValueStr += FString(TEXT("\"")) + *(FString*)PropertyValue + TEXT("\"");
}
const TCHAR* UStrProperty::ImportText( const TCHAR* Buffer, BYTE* Data, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UStrProperty::ImportText"), this);
	if( !(PortFlags & PPF_Delimited) )
	{
		*(FString*)Data = Buffer;
	}
	else
	{
		TCHAR Temp[4096];//!!
		// MC: Use of ParseToken instead of ReadToken
		ParseToken( Buffer, Temp, ARRAY_COUNT(Temp), 1 );
		*(FString*)Data = Temp;
	}
	return Buffer;
}
void UStrProperty::CopySingleValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardobjSlow(UStrProperty::CopySingleValue);
	*(FString*)Dest = *(FString*)Src;
	unguardSlow;
}
void UStrProperty::DestroyValue( void* Dest ) const
{
	guardobjSlow(UStrProperty::DestroyValue);

    // gam --- from UnProg (Fix for UCC Make crashing)
    if (Offset == 0 && ElementSize == 0)
    {
        debugf(TEXT("Bad UStrProperty destruction: %s"), GetFullName());
        return;
    }
    // --- gam

	for( INT i=0; i<ArrayDim; i++ )
		(*(FString*)((BYTE*)Dest+i*ElementSize)).~FString();
	unguardSlow;
}
UBOOL UStrProperty::HasValue( const BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UStrProperty::HasValue"), this);
	return (*(FString*)Data).Len() > 0;
}

void UStrProperty::ClearValue( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UStrProperty::ClearValue"), this);
	(*(FString*)Data).Empty();
}

IMPLEMENT_CLASS(UStrProperty);

/*-----------------------------------------------------------------------------
	UFixedArrayProperty.
-----------------------------------------------------------------------------*/

void UFixedArrayProperty::CleanupDestroyed( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UFixedArrayProperty::CleanupDestroyed"), this);
	for(int i=0; i<Count; i++)
		Inner->CleanupDestroyed(Data+i*GetSize());
}
const TCHAR* UFixedArrayProperty::LinkError( FArchive& Ar )
{
	// The compiler never makes one, and Count comes from the file unchecked.
	return TEXT("is a fixed array");
}
void UFixedArrayProperty::Link( FArchive& Ar, UProperty* Prev )
{
	FGuardObj Guard(TEXT("UFixedArrayProperty::Link"), this);
	checkSlow(Count>0);
	Super::Link( Ar, Prev );
	Ar.Preload( Inner );
	Inner->Link( Ar, NULL );
	ElementSize    = Inner->ElementSize * Count;
	Offset         = Align( GetOuterUField()->GetPropertiesSize(), PROPERTY_ALIGNMENT );
	if( !(PropertyFlags & CPF_Native) )
		PropertyFlags |= (Inner->PropertyFlags & CPF_NeedCtorLink);
}
UBOOL UFixedArrayProperty::Identical( const void* A, const void* B ) const
{
	guardobjSlow(UFixedArrayProperty::Identical);
	checkSlow(Inner);
	for( INT i=0; i<Count; i++ )
		if( !Inner->Identical( (BYTE*)A+i*Inner->ElementSize, B ? ((BYTE*)B+i*Inner->ElementSize) : NULL ) )
			return 0;
	return 1;
	unguardSlow;
}
void UFixedArrayProperty::SerializeItem( FArchive& Ar, void* Value, INT MaxReadBytes ) const
{
	guardobjSlow(UFixedArrayProperty::SerializeItem);
	checkSlow(Inner);
	for( INT i=0; i<Count; i++ )
		Inner->SerializeItem( Ar, (BYTE*)Value + i*Inner->ElementSize, MaxReadBytes>0?MaxReadBytes/Count:0 );
	unguardSlow;
}
UBOOL UFixedArrayProperty::NetSerializeItem( FArchive& Ar, UPackageMap* Map, void* Data ) const
{
	guardobjSlow(UByteProperty::NetSerializeItem);
	return 1;
	unguardSlow;
}
void UFixedArrayProperty::Serialize( FArchive& Ar )
{
	FGuardObj Guard(TEXT("UFixedArrayProperty::Serialize"), this);
	Super::Serialize( Ar );
	Ar << Inner << Count;
	checkSlow(Inner);
}
void UFixedArrayProperty::ExportCppItem( FOutputDevice& Out, UBOOL IsParam ) const
{
	FGuardObj Guard(TEXT("UFixedArrayProperty::ExportCppItem"), this);
	checkSlow(Inner);
	Inner->ExportCppItem( Out );
	Out.Logf( TEXT("[%i]"), Count );
}
void UFixedArrayProperty::ExportTextItem( FString& ValueStr, BYTE* PropertyValue, BYTE* DefaultValue, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UFixedArrayProperty::ExportTextItem"), this);
	checkSlow(Inner);
	ValueStr += TEXT("(");
	for( INT i=0; i<Count; i++ )
	{
		if( i>0 )
			ValueStr += TEXT(",");
		Inner->ExportTextItem( ValueStr, PropertyValue + i*Inner->ElementSize, DefaultValue ? (DefaultValue + i*Inner->ElementSize) : NULL, PortFlags|PPF_Delimited );
	}
	ValueStr += TEXT(")");
}
const TCHAR* UFixedArrayProperty::ImportText( const TCHAR* Buffer, BYTE* Data, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UFixedArrayProperty::ImportText"), this);
	checkSlow(Inner);
	if( *Buffer++ != '(' )
		return NULL;
	appMemzero( Data, ElementSize );
	for( INT i=0; i<Count; i++ )
	{
		Buffer = Inner->ImportText( Buffer, Data + i*Inner->ElementSize, PortFlags|PPF_Delimited );
		if( !Buffer )
			return NULL;
		if( *Buffer!=',' && i!=Count-1 )
			return NULL;
		Buffer++;
	}
	if( *Buffer++ != ')' )
		return NULL;
	return Buffer;
}
void UFixedArrayProperty::AddCppProperty( UProperty* Property, INT InCount )
{
	FGuardObj Guard(TEXT("UFixedArrayProperty::AddCppProperty"), this);
	check(!Inner);
	check(Property);
	check(InCount>0);

	Inner = Property;
	Count = InCount;
}
void UFixedArrayProperty::CopySingleValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardobjSlow(UFixedArrayProperty::CopySingleValue);
	for( INT i=0; i<Count; i++ )
		Inner->CopyCompleteValue( (BYTE*)Dest + i*Inner->ElementSize, Src ? ((BYTE*)Src + i*Inner->ElementSize) : NULL );
	unguardSlow;
}
void UFixedArrayProperty::DestroyValue( void* Dest ) const
{
	guardobjSlow(UFixedArrayProperty::DestroyValue);

    // gam --- from UnProg (Fix for UCC Make crashing)
    if (Offset == 0 && ElementSize == 0)
    {
        debugf(TEXT("Bad UFixedArrayProperty destruction: %s"), GetFullName());
        return;
    }
    // --- gam

	for( INT i=0; i<Count; i++ )
		Inner->DestroyValue( (BYTE*)Dest + i*Inner->ElementSize );
	unguardSlow;
}
UBOOL UFixedArrayProperty::HasValue( const BYTE* Data ) const
{
	return 0;
}

void UFixedArrayProperty::ClearValue( BYTE* Data ) const
{
}

IMPLEMENT_CLASS(UFixedArrayProperty);

/*-----------------------------------------------------------------------------
	UArrayProperty.
-----------------------------------------------------------------------------*/

void UArrayProperty::CleanupDestroyed( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UArrayProperty::CleanupDestroyed"), this);
	for(int i=0; i<ArrayDim; i++)
	{
		FArray* A=(FArray*)( Data + i*ElementSize );
		for(int j=0; j<A->Num(); j++)
			Inner->CleanupDestroyed((BYTE*)A->GetData() + j*Inner->GetSize());
	}
}
const TCHAR* UArrayProperty::LinkError( FArchive& Ar )
{
	// Link sets the element's offset, which must not be a property that lies in a struct.
	if( !Inner || Inner->GetOuter()!=this || Inner->IsA(UArrayProperty::StaticClass()) )
		return TEXT("has no element type of its own");
	Ar.Preload( Inner );
	if( Inner->ArrayDim!=1 )
		return TEXT("has an array as element");
	return Inner->LinkError( Ar );
}
void UArrayProperty::Link( FArchive& Ar, UProperty* Prev )
{
	FGuardObj Guard(TEXT("UArrayProperty::Link"), this);
	Super::Link( Ar, Prev );
	Ar.Preload( Inner );
	Inner->Link( Ar, NULL );
	ElementSize    = sizeof(FArray);
	Offset         = Align( GetOuterUField()->GetPropertiesSize(), PROPERTY_ALIGNMENT );
	if( !(PropertyFlags & CPF_Native) )
		PropertyFlags |= CPF_NeedCtorLink;
}
UBOOL UArrayProperty::Identical( const void* A, const void* B ) const
{
	guardobjSlow(UArrayProperty::Identical);
	checkSlow(Inner);
	INT n = ((FArray*)A)->Num();
	if( n!=(B ? ((FArray*)B)->Num() : 0) )
		return 0;
	INT   c = Inner->ElementSize;
	BYTE* p = (BYTE*)((FArray*)A)->GetData();
	if( B )
	{
		BYTE* q = (BYTE*)((FArray*)B)->GetData();
		for( INT i=0; i<n; i++ )
			if( !Inner->Identical( p+i*c, q+i*c ) )
				return 0;
	}
	else
	{
		for( INT i=0; i<n; i++ )
			if( !Inner->Identical( p+i*c, 0 ) )
				return 0;
	}
	return 1;
	unguardSlow;
}
void UArrayProperty::SerializeItem( FArchive& Ar, void* Value, INT MaxReadBytes ) const
{
	guardobjSlow(UArrayProperty::SerializeItem);
	checkSlow(Inner);
	INT   c = Inner->ElementSize;
	INT   n = ((FArray*)Value)->Num();
	Ar << AR_INDEX(n);
	if( Ar.IsLoading() )
	{
		// Every element takes at least a byte in the data.
		if( n<0 || n>Ar.RemainingBytes() )
		{
			Ar.SetError();
			n = 0;
		}
		((FArray*)Value)->Empty( c );
		((FArray*)Value)->AddZeroed( c, n );
	}
	BYTE* p = (BYTE*)((FArray*)Value)->GetData();
	for( INT i=0; i<n; i++ )
		Inner->SerializeItem( Ar, p+i*c, MaxReadBytes>0?MaxReadBytes/n:0 );
	unguardSlow;
}
UBOOL UArrayProperty::NetSerializeItem( FArchive& Ar, UPackageMap* Map, void* Data ) const
{
	guardobjSlow(UByteProperty::NetSerializeItem);
	return 1;
	unguardSlow;
}
void UArrayProperty::Serialize( FArchive& Ar )
{
	FGuardObj Guard(TEXT("UArrayProperty::Serialize"), this);
	Super::Serialize( Ar );
	Ar << Inner;
	checkSlow(Inner);
}
void UArrayProperty::ExportCppItem( FOutputDevice& Out, UBOOL IsParam ) const
{
	FGuardObj Guard(TEXT("UArrayProperty::ExportCppItem"), this);
	checkSlow(Inner);
	if( IsParam )
		Out.Log( TEXT("TArray<") );
	else
		Out.Log( TEXT("TArrayNoInit<") );
	Inner->ExportCppItem( Out );
	Out.Log( TEXT(">") );
}
void UArrayProperty::ExportTextItem( FString& ValueStr, BYTE* PropertyValue, BYTE* DefaultValue, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UArrayProperty::ExportTextItem"), this);
	checkSlow(Inner);

	FArray* Array       = (FArray*)PropertyValue;
	FArray* Default     = (FArray*)DefaultValue;
	INT     ElementSize = Inner->ElementSize;

	INT Count(0);
	for( INT i=0; i<Array->Num(); i++ )
	{
		ValueStr += ++Count == 1 ? TEXT("(") : TEXT(",");

		BYTE* PropData = (BYTE*)Array->GetData() + i*ElementSize;
		BYTE* PropDefault = (Default && Default->Num()>i) ? (BYTE*)Default->GetData() + i*ElementSize : NULL;

		// Do not re-export duplicate data from superclass when exporting to .int file
		if ( (PortFlags & PPF_LocalizedOnly) && Inner->Identical(PropData, PropDefault) )
			continue;

		Inner->ExportTextItem( ValueStr, PropData, PropDefault, PortFlags|PPF_Delimited );
	}
	if( Count > 0 )
		ValueStr += TEXT(")");
}
const TCHAR* UArrayProperty::ImportText( const TCHAR* Buffer, BYTE* Data, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UArrayProperty::ImportText"), this);
	checkSlow(Inner);
	if( *Buffer++ != '(' )
		return NULL;
	FArray* Array       = (FArray*)Data;
	INT     ElementSize = Inner->ElementSize;

	if ( !(PortFlags & PPF_LocalizedOnly) )
		Array->Empty( ElementSize );

	INT Index(0);
	while( *Buffer != ')' )
	{
	    // advance past empty elements -- rjp
	    while ( *Buffer == ',' )
		{
			Buffer++;
		    if ( Index >= Array->Num() )
		    {
			    Array->Add( 1, ElementSize );
			    appMemzero( (BYTE*)Array->GetData() + Index*ElementSize, ElementSize );
		    }
			Index++;

			if ( *Buffer == ')' )
			{
				// Remove any additional elements from this array
				if ( (PortFlags && PPF_LocalizedOnly) && Index < Array->Num() )
					Array->Remove( Index, Array->Num() - Index, ElementSize );

				Buffer++;
				return Buffer;
			}
		}

		if ( Index >= Array->Num() )
		{
			Array->Add( 1, ElementSize );
			appMemzero( (BYTE*)Array->GetData() + Index*ElementSize, ElementSize );
		}

		Buffer = Inner->ImportText( Buffer, (BYTE*)Array->GetData() + Index*ElementSize, PortFlags|PPF_Delimited );
		Index++;
		if( !Buffer )
			return NULL;
		if( *Buffer!=',' )
			break;
		Buffer++;
	}
	if( *Buffer++ != ')' )
		return NULL;

	// Remove any additional elements from this array
	if ( (PortFlags && PPF_LocalizedOnly) && Index < Array->Num() )
		Array->Remove( Index, Array->Num() - Index, ElementSize );

	return Buffer;
}
void UArrayProperty::AddCppProperty( UProperty* Property )
{
	FGuardObj Guard(TEXT("UArrayProperty::AddCppProperty"), this);
	check(!Inner);
	check(Property);

	Inner = Property;
}
void UArrayProperty::CopyCompleteValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
    guardobjSlow(UArrayProperty::CopyCompleteValue);
    FArray* SrcArray = (FArray*)Src;
    FArray* DestArray = (FArray*)Dest;
    INT Size = Inner->ElementSize;
    if( Inner->PropertyFlags & CPF_NeedCtorLink ) // amb, sjs
    {
        DestroyValue(Dest);
    }
    else
    {
        DestArray->Empty( Size, SrcArray->Num() );//!!must destruct it if really copying
    }
    // gam ---
    if( SrcArray->Num() == 0 )
        return;
    // --- gam

    if( Inner->PropertyFlags & CPF_NeedCtorLink )
    {
        // Copy all the elements.
        DestArray->AddZeroed( Size, SrcArray->Num() );
        BYTE* SrcData = (BYTE*)SrcArray->GetData();
        BYTE* DestData = (BYTE*)DestArray->GetData();
        for( INT i=0; i<DestArray->Num(); i++ )
			Inner->CopyCompleteValue( DestData+i*Size, SrcData+i*Size, SuperObject, InstanceSubobjects );
    }
    else
    {
        // Copy all the elements.
        DestArray->Add( SrcArray->Num(), Size );
		appMemcpy( DestArray->GetData(), SrcArray->GetData(), SrcArray->Num()*Size );
    }
    unguardSlow;
}
void UArrayProperty::ClearValue( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UArrayProperty::ClearValue"), this);
	(*(FArray*)Data).Empty(ElementSize);
}
void UArrayProperty::DestroyValue( void* Dest ) const
{
	guardobjSlow(UArrayProperty::DestroyValue);

    // gam --- from UnProg (Fix for UCC Make crashing)
    if( (Offset == 0) && GetOuter()->IsA(UClass::StaticClass()) )
    {
        debugf(TEXT("Bad UArrayProperty destruction: %s"), GetFullName());
        return;
    }
    // --- gam

	FArray* DestArray = (FArray*)Dest;
	if( Inner->PropertyFlags & CPF_NeedCtorLink )
	{
		BYTE* DestData = (BYTE*)DestArray->GetData();
		INT   Size     = Inner->ElementSize;
		for( INT i=0; i<DestArray->Num(); i++ )
			Inner->DestroyValue( DestData+i*Size );
	}
	DestArray->~FArray();
	unguardSlow;
}
UBOOL UArrayProperty::HasValue( const BYTE* Data ) const
{
	guard(UArrayProperty::HasValue);
	return (*(FArray*)Data).Num() != 0;
	unguard;
}
UBOOL UArrayProperty::IsLocalized() const
{
	FGuardObj Guard(TEXT("UArrayProperty::IsLocalized"), this);
	if ( Inner->IsLocalized() )
		return 1;
	return Super::IsLocalized();
}

IMPLEMENT_CLASS(UArrayProperty);

/*-----------------------------------------------------------------------------
	UMapProperty.
-----------------------------------------------------------------------------*/

const TCHAR* UMapProperty::LinkError( FArchive& Ar )
{
	// The compiler never makes one, and the class is only stubs.
	return TEXT("is a map");
}
void UMapProperty::Link( FArchive& Ar, UProperty* Prev )
{
	FGuardObj Guard(TEXT("UMapProperty::Link"), this);
	Super::Link( Ar, Prev );
	Ar.Preload( Key );
	Key->Link( Ar, NULL );
	Ar.Preload( Value );
	Value->Link( Ar, NULL );
	ElementSize    = sizeof(TMap<BYTE,BYTE>);
	Offset         = Align( GetOuterUField()->GetPropertiesSize(), PROPERTY_ALIGNMENT );
	if( !(PropertyFlags&CPF_Native) )
		PropertyFlags |= CPF_NeedCtorLink;
}
UBOOL UMapProperty::Identical( const void* A, const void* B ) const
{
	guardobjSlow(UMapProperty::Identical);
	checkSlow(Key);
	checkSlow(Value);
	return 1;
	unguardSlow;
}
void UMapProperty::SerializeItem( FArchive& Ar, void* Value, INT MaxReadBytes ) const
{
	guardobjSlow(UMapProperty::SerializeItem);
	checkSlow(Key);
	checkSlow(Value);
	unguardSlow;
}
UBOOL UMapProperty::NetSerializeItem( FArchive& Ar, UPackageMap* Map, void* Data ) const
{
	guardobjSlow(UByteProperty::NetSerializeItem);
	return 1;
	unguardSlow;
}
void UMapProperty::Serialize( FArchive& Ar )
{
	FGuardObj Guard(TEXT("UMapProperty::Serialize"), this);
	Super::Serialize( Ar );
	Ar << Key << Value;
	checkSlow(Key);
	checkSlow(Value);
}
void UMapProperty::ExportCppItem( FOutputDevice& Out, UBOOL IsParam ) const
{
	FGuardObj Guard(TEXT("UMapProperty::ExportCppItem"), this);
	checkSlow(Key);
	checkSlow(Value);
	Out.Log( TEXT("TMap<") );
	Key->ExportCppItem( Out );
	Out.Log( TEXT(",") );
	Value->ExportCppItem( Out );
	Out.Log( TEXT(">") );
}
void UMapProperty::ExportTextItem( FString& ValueStr, BYTE* PropertyValue, BYTE* DefaultValue, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UMapProperty::ExportTextItem"), this);
	checkSlow(Key);
	checkSlow(Value);
}
const TCHAR* UMapProperty::ImportText( const TCHAR* Buffer, BYTE* Data, INT PortFlags ) const
{
	FGuardObj Guard(TEXT("UMapProperty::ImportText"), this);
	checkSlow(Key);
	checkSlow(Value);
	return Buffer;
}
void UMapProperty::CopySingleValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardobjSlow(UMapProperty::CopySingleValue);
	unguardSlow;
}
void UMapProperty::DestroyValue( void* Dest ) const
{
	guardobjSlow(UMapProperty::DestroyValue);

    // gam --- from UnProg (Fix for UCC Make crashing)
    if (Offset == 0 && ElementSize == 0)
    {
        debugf(TEXT("Bad UMapProperty destruction: %s"), GetFullName());
        return;
    }
    // --- gam
	unguardSlow;
}
UBOOL UMapProperty::HasValue( const BYTE* Data ) const
{
	return 0;
}
IMPLEMENT_CLASS(UMapProperty);

/*-----------------------------------------------------------------------------
	UStructProperty.
-----------------------------------------------------------------------------*/

void UStructProperty::CleanupDestroyed( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UStructProperty::CleanupDestroyed"), this);
	for(int i=0; i<ArrayDim; i++)
		Struct->CleanupDestroyed(Data+i*ElementSize);
}
const TCHAR* UStructProperty::LinkError( FArchive& Ar )
{
	if( !Struct || Struct->GetClass()!=UStruct::StaticClass() )
		return TEXT("has no struct");
	Ar.Preload( Struct );
	// A struct still being read has no size yet. The struct this property lies in sees to itself.
	UObject* Owner = GetOuter()->IsA(UArrayProperty::StaticClass()) ? GetOuter()->GetOuter() : GetOuter();
	if( Struct!=Owner && (Struct->GetFlags() & (RF_Preloading|RF_NeedLoad)) )
		return TEXT("holds a struct that holds it");
	return NULL;
}
// Copying field by field walks the struct with a call per field, three for each vector read in script.
// Fields that are plain values copy the same as their bytes. A nested struct was linked first.
static UBOOL IsPlainStruct( UStruct* Struct )
{
	if( !Struct || Struct->ConstructorLink )
		return 0;
	for( TFieldFlagIterator<UProperty,CLASS_IsAUProperty> It(Struct); It; ++It )
	{
		UClass* Class = It->GetClass();
		if( Class==UStructProperty::StaticClass() )
		{
			if( !((UStructProperty*)*It)->bPlain )
				return 0;
		}
		else if
		(	!It->IsA(UObjectProperty::StaticClass())
		&&	Class!=UByteProperty::StaticClass()
		&&	Class!=UIntProperty::StaticClass()
		&&	Class!=UBoolProperty::StaticClass()
		&&	Class!=UFloatProperty::StaticClass()
		&&	Class!=UNameProperty::StaticClass() )
			return 0;
	}
	return 1;
}
void UStructProperty::Link( FArchive& Ar, UProperty* Prev )
{
	FGuardObj Guard(TEXT("UStructProperty::Link"), this);
	Super::Link( Ar, Prev );
	Ar.Preload( Struct );
	ElementSize    = Struct->PropertiesSize;
	Offset         = Align( GetOuterUField()->GetPropertiesSize(), ElementSize==2 ? 2 : ElementSize>=4 ? 4 : 1 );
	if( Struct->ConstructorLink && !(PropertyFlags & CPF_Native) )
		PropertyFlags |= CPF_NeedCtorLink;
	// The script compiler links properties of structs it is still building.
	bPlain = !GIsEditor && IsPlainStruct( Struct );
}
void UStructProperty::CopyCompleteValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardobjSlow(UStructProperty::CopyCompleteValue);
	if( bPlain )
		appMemcpy( Dest, Src, ElementSize*ArrayDim );
	else
		Super::CopyCompleteValue( Dest, Src, SuperObject, InstanceSubobjects );
	unguardSlow;
}
UBOOL UStructProperty::Identical( const void* A, const void* B ) const
{
	guardobjSlow(UStructProperty::Identical);
	for( TFieldFlagIterator<UProperty,CLASS_IsAUProperty> It(Struct); It; ++It )
		for( INT i=0; i<It->ArrayDim; i++ )
			if( !It->Matches(A,B,i) )
				return 0;
	return 1;
	unguardSlow;
}
void UStructProperty::SerializeItem( FArchive& Ar, void* Value, INT MaxReadBytes ) const
{
	guardobjSlow(UStructProperty::SerializeItem);
	if( !(Ar.IsLoading() || Ar.IsSaving()) || 
		Ar.LicenseeVer() < 0x1C || 
		Struct->GetFName()==NAME_Vector ||
		Struct->GetFName()==NAME_Rotator ||
		Struct->GetFName()==NAME_Color )
	{
	    Ar.Preload( Struct );
	    Struct->SerializeBin( Ar, (BYTE*)Value, MaxReadBytes );
	}
	else
	{
		Struct->SerializeTaggedProperties( Ar, (BYTE*)Value, NULL );
	}
	unguardSlow;
}
UBOOL UStructProperty::NetSerializeItem( FArchive& Ar, UPackageMap* Map, void* Data ) const
{
	guardobjSlow(UStructProperty::NetSerializeItem);
	// A struct of a package can carry one of these names, the packed forms are for the engine's own.
	if( Ar.NetPackData() && Struct->GetFName()==NAME_Vector && ElementSize==sizeof(FVector) )
	{
		FVector& V = *(FVector*)Data;
		INT X(appRound(V.X)), Y(appRound(V.Y)), Z(appRound(V.Z));
		DWORD Bits = Clamp<DWORD>( appCeilLogTwo(1+Max(Max(Abs(X),Abs(Y)),Abs(Z))), 1, 20 )-1;
		Ar.SerializeInt( Bits, 20 );
		INT   Bias = 1<<(Bits+1);
		DWORD Max  = 1<<(Bits+2);
		DWORD DX(X+Bias), DY(Y+Bias), DZ(Z+Bias);
		Ar.SerializeInt( DX, Max );
		Ar.SerializeInt( DY, Max );
		Ar.SerializeInt( DZ, Max );
		if( Ar.IsLoading() )
			V = FVector((INT)DX-Bias,(INT)DY-Bias,(INT)DZ-Bias);
	}
	else if( Ar.NetPackData() && Struct->GetFName()==NAME_Rotator && ElementSize==sizeof(FRotator) )
	{
		FRotator& R = *(FRotator*)Data;
		BYTE Pitch(R.Pitch>>8), Yaw(R.Yaw>>8), Roll(R.Roll>>8), B;
		B = (Pitch!=0);
		Ar.SerializeBits( &B, 1 );
		if( B )
			Ar << Pitch;
		else
			Pitch = 0;
		B = (Yaw!=0);
		Ar.SerializeBits( &B, 1 );
		if( B )
			Ar << Yaw;
		else
			Yaw = 0;
		B = (Roll!=0);
		Ar.SerializeBits( &B, 1 );
		if( B )
			Ar << Roll;
		else
			Roll = 0;
		if( Ar.IsLoading() )
			R = FRotator(Pitch<<8,Yaw<<8,Roll<<8);
	}
	else if ( Ar.NetPackData() && Struct->GetFName()==NAME_CompressedPosition && ElementSize==sizeof(FCompressedPosition) )
	{
		FCompressedPosition& C = *(FCompressedPosition*)Data;

		INT VX = appRound(C.Velocity.X);
		INT VY = appRound(C.Velocity.Y);
		INT VZ = appRound(C.Velocity.Z);
		DWORD VelBits = Clamp<DWORD>( appCeilLogTwo(1+Max(Max(Abs(VX),Abs(VY)),Abs(VZ))), 1, 20 )-1;

		// Location
		INT X(appRound(C.Location.X)), Y(appRound(C.Location.Y)), Z(appRound(C.Location.Z));
		DWORD Bits = Clamp<DWORD>( appCeilLogTwo(1+Max(Max(Abs(X),Abs(Y)),Abs(Z))), 1, 20 )-1;
		Ar.SerializeInt( Bits, 20 );
		INT   Bias = 1<<(Bits+1);
		DWORD Max  = 1<<(Bits+2);
		DWORD DX(X+Bias), DY(Y+Bias), DZ(Z+Bias);
		Ar.SerializeInt( DX, Max );
		Ar.SerializeInt( DY, Max );
		Ar.SerializeInt( DZ, Max );
		if( Ar.IsLoading() )
			C.Location = FVector((INT)DX-Bias,(INT)DY-Bias,(INT)DZ-Bias);

		// Rotation
		BYTE Pitch(C.Rotation.Pitch>>8), Yaw(C.Rotation.Yaw>>8);
		Ar << Pitch;
		Ar << Yaw;
		if( Ar.IsLoading() )
			C.Rotation = FRotator(Pitch<<8,Yaw<<8,0);
		
		// Velocity
		Ar.SerializeInt( VelBits, 20 );
		Bias = 1<<(VelBits+1);
		Max  = 1<<(VelBits+2);
		DX = VX+Bias;
		DY = VY+Bias;
		DZ = VZ+Bias;
		Ar.SerializeInt( DX, Max );
		Ar.SerializeInt( DY, Max );
		Ar.SerializeInt( DZ, Max );
		if( Ar.IsLoading() )
			C.Velocity = FVector((INT)DX-Bias,(INT)DY-Bias,(INT)DZ-Bias);
	}
	else if ( Ar.NetPackData() && Struct->GetFName()==NAME_Quat )
	{
		FQuat& Q = *(FQuat*)Data;

		// force W component to be non-negative
		if ( Q.W < 0.f )
		{
			Q.X *= -1.f;
			Q.Y *= -1.f;
			Q.Z *= -1.f;
			Q.W *= -1.f;
		}

		// All transmitted quaternions *MUST BE* unit quaternions, in which case we can deduce the value of W.
		Ar << Q.X << Q.Y << Q.Z;
		if ( Ar.IsLoading() )
		{
			if( !isfinite(Q.X) || !isfinite(Q.Y) || !isfinite(Q.Z) )
				Q.X = Q.Y = Q.Z = 0.f;
			Q.W = appSqrt( Max(1.f - Q.X*Q.X - Q.Y*Q.Y - Q.Z*Q.Z, 0.f) );
		}
	}		
	else if( Ar.NetPackData() && Struct->GetFName()==NAME_Plane && ElementSize==sizeof(FPlane) )
	{
		FPlane& P = *(FPlane*)Data;
		SWORD X(appRound(P.X)), Y(appRound(P.Y)), Z(appRound(P.Z)), W(appRound(P.W));
		Ar << X << Y << Z << W;
		if( Ar.IsLoading() )
			P = FPlane(X,Y,Z,W);
	}
	else
	{
		for( TFieldFlagIterator<UProperty,CLASS_IsAUProperty> It(Struct); It; ++It )
			if( Map->ObjectToIndex(*It)!=INDEX_NONE )
				for( INT i=0; i<It->ArrayDim; i++ )
					It->NetSerializeItem( Ar, Map, (BYTE*)Data+It->Offset+i*It->ElementSize );
	}
	return 1;
	unguardSlow;
}
void UStructProperty::Serialize( FArchive& Ar )
{
	FGuardObj Guard(TEXT("UStructProperty::Serialize"), this);
	Super::Serialize( Ar );
	Ar << Struct;
}
void UStructProperty::ExportCppItem( FOutputDevice& Out, UBOOL IsParam ) const
{
	FGuardObj Guard(TEXT("UStructProperty::ExportCppItem"), this);
	Out.Logf( TEXT("%s"), Struct->GetNameCPP() );
}
// gam ---
void UStructProperty::ExportTextItem( FString& ValueStr, BYTE* PropertyValue, BYTE* DefaultValue, INT PortFlags ) const
{
	TGuard Guard(TEXT("UStructProperty::ExportTextItem"), [&]{ return FString::Printf( TEXT("(%s/%s)"), GetFullName(), Struct->GetFullName() ); });
    
	FString Value;
	INT Count=0;
	for( TFieldFlagIterator<UProperty,CLASS_IsAUProperty> It(Struct); It; ++It )
	{
		if( It->Port() )
		{
			for( INT Index=0; Index<It->ArrayDim; Index++ )
			{
				if( It->ExportText(Index,Value,PropertyValue,DefaultValue,PPF_Delimited|PortFlags) )
				{
					ValueStr += ++Count == 1 ? TEXT("(") : TEXT(",");
					ValueStr += It->GetName();
					if( It->ArrayDim != 1 )
						ValueStr += FString::Printf( TEXT("[%i]"), Index );
					ValueStr += TEXT("=");
					ValueStr += Value;
				}
			}
		}
	}
	if( Count > 0 )
		ValueStr += TEXT(")");
}
// --- gam
const TCHAR* UStructProperty::ImportText( const TCHAR* InBuffer, BYTE* Data, INT PortFlags ) const // gam
{
    const TCHAR* Buffer = InBuffer; // gam

	{ FGuardObj Guard(TEXT("UStructProperty::ImportText"), this);
	if( *Buffer++ == '(' )
	{
		// Parse all properties.
		while( *Buffer != ')' )
		{
			// Get key name.
			TCHAR Name[NAME_SIZE];
			int Count=0;
			while( Count<NAME_SIZE-1 && *Buffer && *Buffer!='=' && *Buffer!='[' )
				Name[Count++] = *Buffer++;
			Name[Count++] = 0;

			// Get optional array element.
			INT Element=0;
			if( *Buffer=='[' )
			{
				const TCHAR* Start=++Buffer;
				while( *Buffer>='0' && *Buffer<='9' )
					Buffer++;
				if( *Buffer++ != ']' )
				{
					GWarn->Logf( NAME_Error, TEXT("%s::ImportText: Illegal array element in: %s"), GetName(), InBuffer ); // gam
					return NULL;
				}
				Element = appAtoi( Start );
			}

			// Verify format.
			if( *Buffer++ != '=' )
			{
				GWarn->Logf( NAME_Error, TEXT("%s::ImportText: Illegal or missing key name in: %s"), GetName(), InBuffer ); // gam
				return NULL;
			}

            // gam ---
            if( Element < 0 )
            {
				GWarn->Logf( NAME_Error, TEXT("%s::ImportText: Negative array index in: %s"), GetName(), InBuffer );
				return NULL;
            }
            // --- gam


			// See if the property exists in the struct.
			FName GotName( Name, FNAME_Find );
			UBOOL Parsed = 0;
			if( GotName!=NAME_None )
			{
				for( TFieldFlagIterator<UProperty,CLASS_IsAUProperty> It(Struct); It; ++It )
				{
					UProperty* Property = *It;

                    // gam ---
					if(	Property->GetFName()!=GotName )
                        continue;

                    if( Property->GetSize() == 0 )
                        continue;

					if( !Property->Port() )
                        continue;

					if( Element >= Property->ArrayDim )
					{
						GWarn->Logf( NAME_Error, TEXT("%s::ImportText: Array index out of bounds in: %s"), GetName(), InBuffer );
				        return NULL;
                    }

					/*  rjp --
					Do not attempt to import this property if there is no value for it - i.e. (Prop1=,Prop2=)
					This normally only happens for empty strings or empty dynamic arrays, and the alternative
					is for strings and dynamic arrays to always export blank delimiters, such as Array=() or String="", 
					but this tends to cause problems with inherited property values being overwritten, especially in the localization 
					import/export code, or when a property has both CPF_Localized & CPF_Config flags

					The safest way is to interpret blank delimiters as an indication that the current value should be overwritten with an empty
					value, while the lack of any value or delimiter as an indication to not import this property, thereby preventing any current
					values from being overwritten if this is not the intent.

					Thus, arrays and strings will only export empty delimiters when overriding an inherited property's value with an 
					empty value.

				    -- rjp */

					if ( *Buffer != ',' && *Buffer != ')' )
						Buffer = Property->ImportText( Buffer, Data + Property->Offset + Element*Property->ElementSize, PortFlags|PPF_Delimited );

					if( Buffer == NULL )
                    {
						GWarn->Logf( NAME_Error, TEXT("%s::ImportText failed in: %s"), GetName(), InBuffer );
						return NULL;
                    }

					Parsed = 1;
                    break;
                    // --- gam
				}
			}

			// If not parsed, skip this property in the stream.
			if( !Parsed )
			{
			    GWarn->Logf( NAME_Error, TEXT("Unknown member %s in %s"), Name, GetName() ); // gam

				INT SubCount=0;
				while
				(	*Buffer
				&&	*Buffer!=10
				&&	*Buffer!=13 
				&&	(SubCount>0 || *Buffer!=')')
				&&	(SubCount>0 || *Buffer!=',') )
				{
					if( *Buffer == 0x22 )
					{
						while( *Buffer && *Buffer!=0x22 && *Buffer!=10 && *Buffer!=13 )
							Buffer++;
						if( *Buffer != 0x22 )
						{
							GWarn->Logf( NAME_Error, TEXT("%s::ImportText: Bad quoted string in: %s"), GetName(), InBuffer ); // gam
							return NULL;
						}
					}
					else if( *Buffer == '(' )
					{
						SubCount++;
					}
					else if( *Buffer == ')' )
					{
						SubCount--;
						if( SubCount < 0 )
						{
							GWarn->Logf( NAME_Error, TEXT("%s::ImportText: Bad parenthesised struct in: "), GetName(), InBuffer ); // gam
							return NULL;
						}
					}
					Buffer++;
				}
				if( SubCount > 0 )
				{
					GWarn->Logf( NAME_Error, TEXT("%s::ImportText: Incomplete parenthesised struct in: "), GetName(), InBuffer ); // gam
					return NULL;
				}
			}

			// Skip comma.
			if( *Buffer==',' )
			{
				// Skip comma.
				Buffer++;
			}
			else if( *Buffer!=')' )
			{
				GWarn->Logf( NAME_Error, TEXT("%s::ImportText: Bad termination in: %s"), GetName(), InBuffer ); // gam
				return NULL;
			}
		}

		// Skip trailing ')'.
		Buffer++;
	}
	else
	{
		debugf( NAME_Warning, TEXT("%s::ImportText: Struct missing '(' in: %s"), GetName(), InBuffer );
		return NULL;
	}
	return Buffer;
	}
}
void UStructProperty::CopySingleValue( void* Dest, void* Src, UObject* SuperObject, UBOOL InstanceSubobjects ) const
{
	guardobjSlow(UStructProperty::CopySingleValue);
	if( bPlain )
	{
		appMemcpy( Dest, Src, ElementSize );
		return;
	}
	for( TFieldFlagIterator<UProperty,CLASS_IsAUProperty> It(Struct); It; ++It )
		It->CopyCompleteValue( (BYTE*)Dest + It->Offset, (BYTE*)Src + It->Offset, SuperObject, InstanceSubobjects );
	//could just do memcpy + ReinstanceCompleteValue
	unguardSlow;
}
void UStructProperty::ClearValue( BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UStructProperty::ClearValue"), this);

	for ( TFieldFlagIterator<UProperty,CLASS_IsAUProperty> It(Struct); It; ++It )
		It->ClearValue(Data + It->Offset);
}
void UStructProperty::DestroyValue( void* Dest ) const
{
	guardobjSlow(UStructProperty::DestroyValue);

    // gam --- from UnProg (Fix for UCC Make crashing)
    if (Offset == 0 && ElementSize == 0)
    {
        debugf(TEXT("Bad UStructProperty destruction: %s"), GetFullName());
        return;
    }
    // --- gam

	for( UProperty* P=Struct->ConstructorLink; P; P=P->ConstructorLinkNext )
	{
		if( ArrayDim <= 0 )
		{
			P->DestroyValue( (BYTE*) Dest + P->Offset );
		}
		else
		{
		for( INT i=0; i<ArrayDim; i++ )
			P->DestroyValue( (BYTE*)Dest + i*ElementSize + P->Offset );
		}
	}
	unguardSlow;
}
UBOOL UStructProperty::HasValue( const BYTE* Data ) const
{
	FGuardObj Guard(TEXT("UStructProperty::HasValue"), this);
	for( TFieldFlagIterator<UProperty,CLASS_IsAUProperty> It(Struct); It; ++It )
		if ( It->HasValue(Data + It->Offset) )
			return 1;

	return 0;
}
UBOOL UStructProperty::IsLocalized() const
{
	FGuardObj Guard(TEXT("UStructProperty::IsLocalized"), this);
	for ( TFieldFlagIterator<UProperty,CLASS_IsAUProperty> It(Struct); It; ++It )
		if ( It->IsLocalized() )
			return 1;
	return Super::IsLocalized();
}

IMPLEMENT_CLASS(UStructProperty);

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/

