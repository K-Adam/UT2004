/*=============================================================================
	UnCorSc.cpp: UnrealScript execution and support code.
	Copyright 1997-1999 Epic Games, Inc. All Rights Reserved.

Description:
	UnrealScript execution and support code.

Revision history:
	* Created by Tim Sweeney 

=============================================================================*/

#include "CorePrivate.h"
#include "OpCode.h"

/*-----------------------------------------------------------------------------
	Globals.
-----------------------------------------------------------------------------*/

CORE_API void (UObject::*GNatives[EX_Max])( FFrame &Stack, RESULT_DECL );
CORE_API INT GNativeDuplicate=0;

static UClass* (*GNativeClasses[EX_Max])();
static Native GRawNatives[EX_Max];
enum { NATIVE_Unknown, NATIVE_AnyObject, NATIVE_OwnClass };
static BYTE GNativeCheck[EX_Max];
// Filled during static initialization, before the allocator exists.
struct FNamedNative { Native Func; UClass* (*Class)(); };
static FNamedNative GNamedNatives[8192];
static INT GNumNamedNatives;

// Natives cast the object to their C++ class, so a context switch must not hand them another kind of object.
static UBOOL NativeAllowed( UObject* Object, INT iNative )
{
	UClass* Class = GNativeClass( iNative );
	if( !GNativeCheck[iNative] )
		GNativeCheck[iNative] = Class==UObject::StaticClass() ? NATIVE_AnyObject : NATIVE_OwnClass;
	return GNativeCheck[iNative]==NATIVE_AnyObject || (Class && Object->IsA(Class));
}

// The cast token is a byte, so every value needs an entry.
CORE_API void (UObject::*GCasts[256])( FFrame &Stack, RESULT_DECL );
CORE_API INT GCastDuplicate=0;

// Jumps script may take between two resets. The retail 10 million end the game on servers whose anti-cheat
// walks every loaded class member in one call, which retail clients crash on as well.
#define RUNAWAY_LIMIT 100000000
#define RECURSE_LIMIT 250

#if DO_GUARD
	static INT Runaway=0;
	static INT Recurse=0;
	#define CHECK_RUNAWAY {if( ++Runaway > RUNAWAY_LIMIT ) {if(!ParseParam(appCmdLine(),TEXT("norunaway"))&&(!GDebugger||GDebugger->NotifyInfiniteLoop())) Stack.Logf( NAME_Critical, TEXT("Runaway loop detected (over %i iterations)"), RUNAWAY_LIMIT ); Runaway=0;}}
	CORE_API void GInitRunaway() {Recurse=Runaway=0;}
#else
	#define CHECK_RUNAWAY
	CORE_API void GInitRunaway() {}
#endif

#define IMPLEMENT_CAST_FUNCTION(cls,num,func) \
		IMPLEMENT_FUNCTION(cls,-1,func); \
		static BYTE cls##func##CastTemp = GRegisterCast( num, int##cls##func );
 
static double StopWatchTimer;

/*-----------------------------------------------------------------------------
	Call graph profiling.
-----------------------------------------------------------------------------*/

/**
 * Constructor
 *
 * @param InSoftMemoryLimit		Max number of bytes used by call graph data (soft limit).
 */
FScriptCallGraph::FScriptCallGraph( DWORD InSoftMemoryLimit )
{
	check( InSoftMemoryLimit );
	Reset( InSoftMemoryLimit );
}

/**
 * Resets data collection and memory use.
 *
 * @param InSoftMemoryLimit		Max number of bytes used by call graph data (soft limit).
 */
void FScriptCallGraph::Reset( DWORD InSoftMemoryLimit )
{
	if( InSoftMemoryLimit )
	{
		SoftMemoryLimit = InSoftMemoryLimit;
	}

	Data.Empty( SoftMemoryLimit * 11 / 10 / sizeof(PTRINT) );
}

/**
 * Serializes the profiling data to the passed in archive.	
 *
 * @param Ar	Archive to serialize data to.
 */
void FScriptCallGraph::Serialize( FArchive& Ar )
{
	if( Data.Num() )
	{
		INT StartIndex	= 0;
		INT EndIndex	= 0;

		// Skip the first frame as we most likely are in the middle of the call stack.
		while( StartIndex<Data.Num() && !IsFrameEndMarker(Data(StartIndex)) )
		{
			StartIndex++;
		}
		check(StartIndex<Data.Num());

		// Find the end of the call graph data.
		EndIndex = StartIndex;
		while( EndIndex<Data.Num() && !IsEndMarker(Data(EndIndex)) )
		{
			EndIndex++;
		}

		// Create a list of all functions currently loaded.
		TArray<UFunction*> Functions;
		for( TObjectIterator<UFunction> It; It; ++It )
		{
			Functions.AddItem( *It );
		}

		// First value to serialize is the number of usecs per cycle. (DOUBLE)
		DOUBLE usecsPerCycle = GSecondsPerCycle * 1000.0 * 1000.0;
		Ar << usecsPerCycle;

		// Second value is the number of functions that are being serialized (DWORD).
		DWORD FunctionCount = Functions.Num();
		Ar << FunctionCount;

		for( INT FunctionIndex=0; FunctionIndex<Functions.Num(); FunctionIndex++ )
		{
			TCHAR*			Name		= (TCHAR*) Functions(FunctionIndex)->GetPathName();
			PTRINT			Length		= appStrlen(Name);
			PTRINT			Pointer		= (PTRINT) Functions(FunctionIndex);
			const ANSICHAR*	AnsiName	= appToAnsi( Name, NULL, 1024 );

			// Serialize function pointer, length of name in characters and then serialize name without the
			// trailing '\0' as a chain of ANSI characters.
			Ar << Pointer;	// (PTRINT)
			Ar << Length;	// (PTRINT)
			for( DWORD i=0; i<Length; i++ )
			{
				ANSICHAR ACh = AnsiName[i];
				Ar << ACh;	// (ANSICHAR)
			}
		}

		// Serialize raw collected data.
		Ar.Serialize( &Data(StartIndex), (EndIndex - StartIndex) * sizeof(PTRINT) );
	}
}

/**
 * Emits the end of frame marker. Needs to be called when there are no script functions
 * on the stack. Also responsible for reseting call graph data if memory limit is reached.
 */
void FScriptCallGraph::Tick()
{
	EmitFrameEnd();
	if( (Data.Num()*sizeof(DWORD)) > SoftMemoryLimit )
	{
		Reset( SoftMemoryLimit );
	}
}

/** Global script call graph profiler */
FScriptCallGraph* GScriptCallGraph = NULL;

/*-----------------------------------------------------------------------------
	FFrame implementation.
-----------------------------------------------------------------------------*/

//
// Error or warning handler.
//
void FFrame::Serialize( const TCHAR* V, EName Event )
{
	guard(FFrame::Serialize);
	if( Event==NAME_Critical || GIsStrict ) appErrorf
	(
		TEXT("%s (%s:%04X) %s"),
		Object->GetFullName(),
		Node->GetFullName(),
		Code - Node->Script.GetTypedData(),
		V
	);
	else debugf
	(
        Event, // gam
		TEXT("%s (%s:%04X) %s"),
		Object->GetFullName(),
		Node->GetFullName(),
		Code - Node->Script.GetTypedData(),
		V
	);
	unguard;
}

/*-----------------------------------------------------------------------------
	Global script execution functions.
-----------------------------------------------------------------------------*/

//
// Have an object go to a named state, and idle at no label.
// If state is NAME_None or was not found, goes to no state.
// Returns 1 if we went to a state, 0 if went to no state.
//
EGotoState UObject::GotoState( FName NewState )
{
	guard(UObject::GotoState);
	if( !StateFrame )
		return GOTOSTATE_NotFound;

	StateFrame->LatentAction = 0;
	UState* StateNode = NULL;
	FName OldStateName = StateFrame->StateNode!=Class ? StateFrame->StateNode->GetFName() : FName(NAME_None);
	if( NewState != NAME_Auto )
	{
		// Find regular state.
		StateNode = FindState( NewState );
	}
	else
	{
		// Find auto state.
        for( TFieldFlagIterator<UState,CLASS_IsAUState> It(GetClass()); It && !StateNode; ++It )
			if( It->StateFlags & STATE_Auto )
				StateNode = *It;
	}

	if( !StateNode )
	{
		// Going nowhere.
		NewState  = NAME_None;
		StateNode = GetClass();
	}
	else if( NewState == NAME_Auto )
	{
		// Going to auto state.
		NewState = StateNode->GetFName();
	}

	// Send EndState notification.
	if
	(	OldStateName!=NAME_None
	&&	NewState!=OldStateName
	&&	!(GetFlags() & RF_InEndState) )
	{
		if ( IsProbing(NAME_EndState) )
		{
			ClearFlags( RF_StateChanged );
			SetFlags( RF_InEndState );
			eventEndState();
			ClearFlags( RF_InEndState );
			if( GetFlags() & RF_StateChanged )
				return GOTOSTATE_Preempted;
		}

		// UDebugger - rjp
		// When changing states from within state code, before the StateFrame's code pointer is changed,
		// the matching PREVSTACK for NEWSTACK that entered this state must be processed by the UDebugger
		// in order to clear this state's stacknode from the UDebugger's callstack
		if ( StateFrame->Node == StateFrame->StateNode &&
			 StateFrame->Code && *StateFrame->Code == EX_DebugInfo )
			StateFrame->Step(this,NULL);
	}

	// Go there.
	StateFrame->Node	   = StateNode;
	StateFrame->StateNode  = StateNode;
	StateFrame->Code	   = NULL;
	StateFrame->ProbeMask  = (StateNode->ProbeMask | GetClass()->ProbeMask) & StateNode->IgnoreMask;

	// Send BeginState notification.
	if( NewState!=NAME_None && NewState!=OldStateName && IsProbing(NAME_BeginState) )
	{
		ClearFlags( RF_StateChanged );
		eventBeginState();
		if( GetFlags() & RF_StateChanged )
			return GOTOSTATE_Preempted;
	}

	// Return result.
	if( NewState != NAME_None )
	{
		SetFlags( RF_StateChanged );
		return GOTOSTATE_Success;
	}
	else return GOTOSTATE_NotFound;

	unguard;
}

//
// Goto a label in the current state.
// Returns 1 if went, 0 if not found.
//
UBOOL UObject::GotoLabel( FName FindLabel )
{
	guard(UObject::GotoLabel);
	if( StateFrame )
	{
		StateFrame->LatentAction = 0;
		if( FindLabel != NAME_None )
		{
			for( UState* SourceState=StateFrame->StateNode; SourceState; SourceState=SourceState->GetSuperState() )
			{
				if( SourceState->LabelTableOffset != MAXWORD )
				{
					for( FLabelEntry* Label = (FLabelEntry *)&SourceState->Script(SourceState->LabelTableOffset); Label->Name!=NAME_None; Label++ )
					{
						if( Label->Name==FindLabel )
						{
							StateFrame->Node = SourceState;
							StateFrame->Code = &SourceState->Script(Label->iCode);
							return 1;
						}
					}
				}
			}
		}
		StateFrame->Code = NULL;
	}
	return 0;
	unguard;
}


/*-----------------------------------------------------------------------------
	Natives.
-----------------------------------------------------------------------------*/

//////////////////////////////
// Undefined native handler //
//////////////////////////////

void UObject::ExecutingBadStateCode(FFrame& Stack) 
{
	guard(UObject::ExecutingBadStateCode);

	Stack.Logf( NAME_Critical, TEXT("Unknown code token %02X"), Stack.Code[-1] );
	unguard;
}

void UObject::execUndefined( FFrame& Stack, RESULT_DECL  )
{
	guardexecSlow(UObject::execUndefined);

	ExecutingBadStateCode(Stack);
	unguardSlow;
}

CORE_API INT GMaxPropertySize = 0;

// Whether GPropAddr is one element of GProperty rather than the whole variable.
static UBOOL GPropElement = 0;
CORE_API BYTE GLatentNatives[EX_Max];

UFunction* GNativeFunction( INT iNative )
{
	if( UClass* Class = GNativeClass( iNative ) )
		for( TFieldIterator<UFunction> It(Class); It; ++It )
			if( It->iNative==iNative )
				return *It;
	return NULL;
}

//
// Skip a context expression whose object is None and zero its result.
//
static void SkipNullContext( FFrame& Stack, RESULT_DECL )
{
	INT wSkip = Stack.ReadWord();
	INT Size = *Stack.Code++;
	// The stored size follows the 32-bit layout. Where the skipped expression names its
	// variable or function, its real size is known.
	BYTE Token = *Stack.Code;
	UObject* Field = NULL;
	UBOOL Named = 1;
	if( Token==EX_InstanceVariable || Token==EX_DefaultVariable || Token==EX_StructMember || Token==EX_FinalFunction || Token==EX_DelegateFunction )
	{
		BYTE* Expr = Stack.Code++;
		Field = Stack.ReadObject();
		Stack.Code = Expr;
	}
	else if( Token>=EX_FirstNative )
		Field = GNativeFunction( Token );
	else if( Token>=EX_ExtendedNative )
		Field = GNativeFunction( (Token-EX_ExtendedNative)*0x100 + Stack.Code[1] );
	// The load check found the function of a call by name, or none to call, and the element an index reads.
	else
	{
		INT Offset = Stack.Code - Stack.Node->Script.GetTypedData();
		UBOOL Element = Token==EX_ArrayElement || Token==EX_DynArrayElement;
		UField** Found = Element ? Stack.Node->ScriptFields.Find( GContextElementKey(Offset) ) : NULL;
		if( !Found )
			Found = Stack.Node->ScriptFields.Find( Offset );
		if( Found )
			Field = *Found;
		else if( !Element )
			Named = 0;
	}
	// Without the field the size is not known, and the result holds a value of its type already.
	if( Named && !Field )
		Size = 0;
	if( Field )
	{
		UDelegateProperty* Delegate = Token==EX_DelegateFunction ? Cast<UDelegateProperty>( Field ) : NULL;
		UFunction* Function = Delegate ? Delegate->Function : Cast<UFunction>( Field );
		UProperty* Property = Function ? Function->GetReturnProperty() : Delegate ? NULL : Cast<UProperty>( Field );
		// A stored 0 means the original engine left the result alone, as it does for strings.
		if( Function && !Property )
			Size = 0;
		else if( Property && Size )
			Size = Property->ElementSize;
	}
	Stack.Code += wSkip;
	GPropAddr = NULL;
	GProperty = NULL;
	GPropObject = NULL;
	if( Result )
		appMemzero( Result, Size );
}

// The expression a context is about to run, and whether it was a call by name that the object lacks.
static BYTE* GContextCall;
static UBOOL GCallMissed;
// The function a call by name was checked against, when the one called takes only its first parameters.
static UFunction* GTrailingParms;

static void StepContext( FFrame& Stack, UObject* Context, RESULT_DECL )
{
	BYTE* Skip = Stack.Code;
	Stack.Code += 3;
	GContextCall = Stack.Code;
	Stack.Step( Context, Result );
	GContextCall = NULL;
	if( GCallMissed )
	{
		GCallMissed = 0;
		Stack.Code = Skip;
		SkipNullContext( Stack, Result );
	}
}

static inline UBOOL IsDynArray()
{
	return GProperty && GProperty->IsA(UArrayProperty::StaticClass());
}

// The array opcodes use the variable's memory as an array, so any other variable fails like an access through None.
static inline void DropNonArray( FFrame& Stack )
{
	if( GPropAddr && !IsDynArray() )
	{
		Stack.Logf( NAME_Warning, TEXT("'%s' is not a dynamic array"), GProperty ? GProperty->GetName() : TEXT("None") );
		GPropAddr = NULL;
		GPropObject = NULL;
	}
}

// Package code names its fields freely, one of another class would read and write outside the object. Retail
// packages do this on purpose, so it fails like an access through None.
static inline UBOOL HasField( UObject* Object, FFrame& Stack, UProperty* Property, RESULT_DECL )
{
	if( Object->IsA((UClass*)Property->GetOuter()) )
		return 1;
	Stack.Logf( NAME_Warning, TEXT("%s is not a member of %s"), Property->GetFullName(), Object->GetClass()->GetName() );
	GPropAddr = NULL;
	GPropObject = NULL;
	if( Result )
		appMemzero( Result, Property->GetSize() );
	return 0;
}

// Script checks an object's class only when it compiles, and the engine reads object variables as their C++ type.
// So an object stored where its class does not belong becomes None.
void DropForeignObjects( UProperty* Property, BYTE* Addr, INT Count )
{
	if( Property->GetClass()==UArrayProperty::StaticClass() )
	{
		for( FArray* Array=(FArray*)Addr; Count-->0; Array++ )
			DropForeignObjects( ((UArrayProperty*)Property)->Inner, (BYTE*)Array->GetData(), Array->Num() );
		return;
	}
	if( !(Property->GetClass()->ClassFlags & CLASS_IsAUObjectProperty) )
		return;
	UObjectProperty* Reference = (UObjectProperty*)Property;
	UClass* MetaClass = Property->IsA(UClassProperty::StaticClass()) ? ((UClassProperty*)Property)->MetaClass : NULL;
	for( UObject** Slot=(UObject**)Addr; Count-->0; Slot++ )
		if( *Slot && (!(*Slot)->IsA(Reference->PropertyClass) || (MetaClass && !((UClass*)*Slot)->IsChildOf(MetaClass))) )
			*Slot = NULL;
}

// A call hands over exactly the function's parameters, so anything past them cannot be evaluated.
static inline UBOOL IsParm( FFrame& Stack, UFunction* Function, UProperty* Property )
{
	if( Property && (Property->PropertyFlags & (CPF_Parm|CPF_ReturnParm))==CPF_Parm )
		return 1;
	Stack.Logf( NAME_Critical, TEXT("Too many arguments for %s"), Function->GetFullName() );
	return 0;
}

// A base that is no variable leaves the address of whatever its call evaluated last. The load check found the
// type such a base is indexed as. Plain variables, the usual base, skip the lookup.
static UProperty* ValueBase( FFrame& Stack, BYTE* Element )
{
	BYTE Token = *Stack.Code;
	if( !Stack.Node->ScriptFields.Num() || Token==EX_LocalVariable || Token==EX_InstanceVariable || Token==EX_DefaultVariable )
		return NULL;
	UField** Found = Stack.Node->ScriptFields.Find( Element - Stack.Node->Script.GetTypedData() );
	return Found ? (UProperty*)*Found : NULL;
}

static void ClearProperty()
{
	GPropAddr = NULL;
	GProperty = NULL;
	GPropObject = NULL;
}

// Evaluates the arguments from parameter First on and drops them.
static void SkipArgs( FFrame& Stack, UFunction* Function, INT First )
{
	BYTE* Frame = (BYTE*)appAlloca(Function->PropertiesSize+1);
	appMemzero( Frame, Function->PropertiesSize );
	UProperty* Property = (UProperty*)Function->Children;
	for( INT i=0; i<First && Property; i++ )
		Property = (UProperty*)Property->Next;
	for( ; *Stack.Code!=EX_EndFunctionParms && IsParm(Stack,Function,Property); Property=(UProperty*)Property->Next )
		Stack.Step( Stack.Object, Frame + Property->Offset );
	for( UProperty* Destruct=Function->ConstructorLink; Destruct; Destruct=Destruct->ConstructorLinkNext )
		Destruct->DestroyValue( Frame + Destruct->Offset );
}

// Evaluates the arguments of a call that is not made.
static void SkipCall( FFrame& Stack, UFunction* Function )
{
	SkipArgs( Stack, Function, 0 );
	Stack.Code++;
	if( *Stack.Code==EX_DebugInfo )
		Stack.Step( Stack.Object, NULL );
}

///////////////
// Variables //
///////////////

// The object variable an assignment target starts from, so a write by a server's script marks the stock data it changed.
static UObject* GRootObject = NULL;
static UProperty* GRootProperty = NULL;

void GTaintRefSlow()
{
	GTaintWrite( GRootObject, GRootProperty );
}

void UObject::execLocalVariable( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLocalVariable);

	checkSlow(Stack.Object==this);
	checkSlow(Stack.Locals!=NULL);
	GProperty = (UProperty*)Stack.ReadObject();
	GPropAddr = Stack.Locals + GProperty->Offset;
	GPropObject = NULL;
	GPropElement = 0;
	GRootProperty = NULL;

    if( Result )
        GProperty->CopyCompleteValue( Result, GPropAddr );

    unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_LocalVariable, execLocalVariable );

void UObject::execInstanceVariable( FFrame& Stack, RESULT_DECL)
{
	guardexecSlow(UObject::execInstanceVariable);

	GProperty = (UProperty*)Stack.ReadObject();
	if( !HasField(this,Stack,GProperty,Result) )
		return;
	GPropAddr = (BYTE*)this + GProperty->Offset;
	GPropObject = this;
	GPropElement = 0;
	GRootObject = this;
	GRootProperty = GProperty;

    if( Result )
		GProperty->CopyCompleteValue( Result, GPropAddr );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_InstanceVariable, execInstanceVariable );

void UObject::execDefaultVariable( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDefaultVariable);

	GProperty = (UProperty*)Stack.ReadObject();
	if( !HasField(this,Stack,GProperty,Result) )
		return;
	GPropAddr = &GetClass()->Defaults(GProperty->Offset);
	GPropObject = NULL;
	GPropElement = 0;
	GRootObject = GetClass()->GetDefaultObject();
	GRootProperty = GProperty;
	if( Result )
		GProperty->CopyCompleteValue( Result, GPropAddr );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_DefaultVariable, execDefaultVariable );

void UObject::execClassContext( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UObject::execClassContext"), Stack);

	// Get class expression.
	UClass* ClassContext=NULL;
	Stack.Step( Stack.Object, &ClassContext );

	// Execute expression in class context.
	if( ClassContext )
	{
		if( !((UObject*)ClassContext)->IsA(UClass::StaticClass()) )
			Stack.Logf( NAME_Critical, TEXT("Class context %s is not a class"), ClassContext->GetFullName() );
		StepContext( Stack, ClassContext->GetDefaultObject(), Result );
	}
	else
	{
		if ( GProperty )
			Stack.Logf( NAME_Error, TEXT("Accessed null class context '%s'"), GProperty->GetName() );	// rjp
		else Stack.Logf( NAME_Error, TEXT("Accessed null class context") ); // gam

		if ( GDebugger )
			GDebugger->NotifyAccessedNone();

		SkipNullContext( Stack, Result );
	}
}
IMPLEMENT_FUNCTION( UObject, EX_ClassContext, execClassContext );

void UObject::execArrayElement( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execArrayElement);
	BYTE* Element = Stack.Code - 1;

	// Get array index expression.
	INT Index=0;
	Stack.Step( Stack.Object, &Index );

	if( UProperty* Value = ValueBase( Stack, Element ) )
	{
		BYTE* Array = (BYTE*)appAlloca( Value->GetSize() );
		appMemzero( Array, Value->GetSize() );
		Stack.Step( this, Array );
		if( Result )
			Value->CopySingleValue( Result, Array + Clamp(Index,0,Value->ArrayDim-1)*Value->ElementSize );
		Value->DestroyValue( Array );
		ClearProperty();
		return;
	}

	// Get base element (must be a variable!!).
	GProperty = NULL;
	Stack.Step( this, NULL );

	// Add scaled offset to base pointer.
	if( GProperty && GPropAddr )
	{
		// Bounds check.
		if( Index>=GProperty->ArrayDim || Index<0 )
		{
			// Display out-of-bounds warning and continue on with index clamped to valid range.
			Stack.Logf( NAME_Error, TEXT("Accessed array '%s' out of bounds (%i/%i)"), GProperty->GetName(), Index, GProperty->ArrayDim ); // gam, rjp
			Index = Clamp( Index, 0, GProperty->ArrayDim - 1 );
		}

		// Update address.
		GPropAddr += Index * GProperty->ElementSize;
		GPropElement = 1;
		guardSlow(ArrayElementCopySingleValue);
		if( Result )//!!
			GProperty->CopySingleValue( Result, GPropAddr );
		unguardSlow;
	}

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_ArrayElement, execArrayElement );

void UObject::execDebugInfo( FFrame& Stack, RESULT_DECL ) //DEBUGGER
{
	guardexecSlow(UObject::execDebugInfo);
	INT GVER		= Stack.ReadInt();
	
	// Correct version?
	if ( GVER != 100 )
	{
		Stack.Code -= sizeof(INT);
		Stack.Code--;
		return;
	}
	
	INT LineNumber	= Stack.ReadInt();
	INT InputPos	= Stack.ReadInt();
	BYTE OpCode		= *Stack.Code++;

	// Only valid when the debugger is running.
	if ( GDebugger != NULL )
		GDebugger->DebugInfo( this, &Stack, OpCode, LineNumber, InputPos );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_DebugInfo, execDebugInfo );

void UObject::execDynArrayElement( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDynArrayElement);
	BYTE* Element = Stack.Code - 1;

	// Get array index expression.
	INT Index=0;
	Stack.Step( Stack.Object, &Index );

	if( UProperty* Inner = ValueBase( Stack, Element ) )
	{
		FArray Array;
		Stack.Step( this, &Array );
		BYTE* Data = (BYTE*)Array.GetData();
		if( Result && Index>=0 && Index<Array.Num() )
			Inner->CopySingleValue( Result, Data + Index*Inner->ElementSize );
		else if( Result )
			appMemzero( Result, Inner->ElementSize );
		for( INT i=0; i<Array.Num(); i++ )
			Inner->DestroyValue( Data + i*Inner->ElementSize );
		ClearProperty();
		return;
	}

	GProperty = NULL;
	Stack.Step( this, NULL );
	GPropObject = this;

	DropNonArray( Stack );

	// Add scaled offset to base pointer.
	if( GPropAddr )
	{
		FArray* Array=(FArray*)GPropAddr;
		UArrayProperty* ArrayProp = (UArrayProperty*)GProperty;
		if( Index>=Array->Num() || Index<0 )
		{
			//if we are returning a value, check for out-of-bounds
			if ( Result || Index<0 )
			{
				Stack.Logf( NAME_Error, TEXT("Accessed array '%s' out of bounds (%i/%i)"), ArrayProp->GetName(), Index, Array->Num() );
				GPropAddr = 0;
				GPropObject = NULL;
				if (Result) appMemzero( Result, ArrayProp->Inner->ElementSize );
				return;
			}
			//if we are setting a value, allow the array to be resized
			else
			{
				Array->AddZeroed(ArrayProp->Inner->ElementSize,Index-Array->Num()+1);
			}
		}

		GPropAddr = (BYTE*)Array->GetData() + Index * ArrayProp->Inner->ElementSize;
		// The address is an element now, so an array opcode around this one must not take it for an array.
		GProperty = ArrayProp->Inner;

		// Add scaled offset to base pointer.
		if( Result )
		{
			ArrayProp->Inner->CopySingleValue( Result, GPropAddr );
		}
	}

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_DynArrayElement, execDynArrayElement );

void UObject::execDynArrayLength( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDynArrayLength);

	GProperty = NULL;
	Stack.Step( this, NULL );
	GPropObject = this;

	DropNonArray( Stack );
	if (GPropAddr)
	{
		FArray* Array=(FArray*)GPropAddr;
		if ( !Result )
			GRuntimeUCFlags |= RUC_ArrayLengthSet; //so that EX_Let knows that this is a length 'set'-ting
		else
			*(INT*)Result = Array->Num();
	}
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_DynArrayLength, execDynArrayLength );

void UObject::execDynArrayInsert( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDynArrayInsert);

	GPropObject = this;
	GProperty = NULL;
	Stack.Step( this, NULL );
	DropNonArray( Stack );
	UArrayProperty* ArrayProperty = Cast<UArrayProperty>(GProperty);
	FArray* Array=(FArray*)GPropAddr;

	P_GET_INT(Index);
	P_GET_INT(Count);
	if (Array && Count)
	{
		if ( Count < 0 )
		{
			Stack.Logf( TEXT("Attempt to insert a negative number of elements '%s'"), ArrayProperty->GetName() );
			return;
		}
		if ( Index < 0 || Index > Array->Num() )
		{
			Stack.Logf( TEXT("Attempt to insert %i elements at %i an %i-element array '%s'"), Count, Index, Array->Num(), ArrayProperty->GetName() );
			Index = Clamp(Index, 0,Array->Num());
		}
		Array->InsertZeroed( Index, Count, ArrayProperty->Inner->ElementSize);
	}
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_DynArrayInsert, execDynArrayInsert );

void UObject::execDynArrayRemove( FFrame& Stack, RESULT_DECL )
{	
	guardexecSlow(UObject::execDynArrayRemove);

	GProperty = NULL;
	GPropObject = this;
	Stack.Step( this, NULL );
	DropNonArray( Stack );
	UArrayProperty* ArrayProperty = Cast<UArrayProperty>(GProperty);
	FArray* Array=(FArray*)GPropAddr;

	P_GET_INT(Index);
	P_GET_INT(Count);
	if (Array && Count)
	{
		if ( Count < 0 )
		{
			Stack.Logf( TEXT("Attempt to remove a negative number of elements '%s'"), ArrayProperty->GetName() );
			return;
		}
		if ( Index < 0 || Index >= Array->Num() || Count > Array->Num() - Index )
		{
			if (Count == 1)
				Stack.Logf( TEXT("Attempt to remove element %i in an %i-element array '%s'"), Index, Array->Num(), ArrayProperty->GetName() );
			else
				Stack.Logf( TEXT("Attempt to remove elements %i through %i in an %i-element array '%s'"), Index, Index+Count-1, Array->Num(), ArrayProperty->GetName() );
			Index = Clamp(Index, 0,Array->Num());
			if ( Count > Array->Num() - Index )
				Count = Array->Num() - Index;
		}

		for (INT i=Index+Count-1; i>=Index; i--)
			ArrayProperty->Inner->DestroyValue((BYTE*)Array->GetData() + ArrayProperty->Inner->ElementSize*i);
		Array->Remove( Index, Count, ArrayProperty->Inner->ElementSize);
	}
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_DynArrayRemove, execDynArrayRemove );

void UObject::execBoolVariable( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execBoolVariable);

	// Get bool variable.
	BYTE B = *Stack.Code++;

	UBoolProperty* Property;
#if SERIAL_POINTER_INDEX
	INT idx = *(INT*)Stack.Code;
	checkSlow(idx >= 0 && idx < GTotalSerializedPointers);
	Property = (UBoolProperty*) GSerializedPointers[idx];
#else
	Property = *(UBoolProperty**)Stack.Code;
#endif

	(this->*GNatives[B])( Stack, NULL );
	GProperty = Property;
	GPropObject = this;

	// Note that we're not returning an in-place pointer to to the bool, so EX_Let 
	// must take special precautions with bools.
	if( Result )
		*(BITFIELD*)Result = (GPropAddr && (*(BITFIELD*)GPropAddr & ((UBoolProperty*)GProperty)->BitMask)) ? 1 : 0;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_BoolVariable, execBoolVariable );

#define BREAK_MENUS 1// sjs
#if BREAK_MENUS
void UObject::execStructMember( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execStructMember);

	// Get structure element.
	UProperty* Property = (UProperty*)Stack.ReadObject();

	// Get struct expression.
	// The value may be of a struct that extends the member's, and it is copied whole. Only the member's part
	// is destroyed below, the value's own struct is not known here.
	UStruct* Struct = CastChecked<UStruct>(Property->GetOuter());
	INT Size = Max( Struct->PropertiesSize, Struct->DerivedSize );
	BYTE* Buffer = (BYTE*)appAlloca(Size);
	appMemzero( Buffer, Size );
	GPropAddr = NULL;
	Stack.Step( this, Buffer );

	// Set result.
	GProperty = Property;
	GPropObject = this;
	GPropElement = 0;
	if( GPropAddr )
		GPropAddr += Property->Offset;
	guardSlow(StructMemberCopyComplete);
	if( Result )
		Property->CopyCompleteValue( Result, Buffer+Property->Offset );
	unguardSlow;
	guardSlow(StructMemberDestroyValue);
	for( UProperty* P=Struct->ConstructorLink; P; P=P->ConstructorLinkNext )
		P->DestroyValue( Buffer + P->Offset );
	unguardSlow;

	unguardSlow;
}
#else
// gam ---
void UObject::execStructMember( FFrame& Stack, RESULT_DECL )
{
    guardexecSlow(UObject::execStructMember);

    // Get structure element
	UProperty* Property = (UProperty*)Stack.ReadObject();

    // Set GProperty & GPropAddr to address containing struct
	GPropAddr = NULL;
    Stack.Step( this, NULL );

    GProperty = Property;
    GPropObject = this;
    GPropElement = 0;
    // Set result if required
    if( Result && GPropAddr )
    {
        checkSlow( GProperty );
        checkSlow( GPropAddr );
        Property->CopyCompleteValue( Result, GPropAddr + Property->Offset );
    }

    // advance property pointer
	if( GPropAddr )
		GPropAddr += Property->Offset;

    unguardSlow;
}
// --- gam
#endif
IMPLEMENT_FUNCTION( UObject, EX_StructMember, execStructMember );

/////////////
// Nothing //
/////////////

void UObject::execNothing( FFrame& Stack, RESULT_DECL )
{
	// Do nothing.
}
IMPLEMENT_FUNCTION( UObject, EX_Nothing, execNothing );

void UObject::execEndOfScript( FFrame& Stack, RESULT_DECL )
{
	appErrorf(TEXT("Execution beyond end of script!"));
}
IMPLEMENT_FUNCTION( UObject, EX_EndOfScript, execEndOfScript );

void UObject::execNativeParm( FFrame& Stack, RESULT_DECL )
{
	guardSlow(UObject::execNativeParm);

	UProperty* Property = (UProperty*)Stack.ReadObject();
	if( Result )
	{
		GPropAddr = Stack.Locals + Property->Offset;
		GProperty = Property;
		GPropElement = 0;
		GPropObject = NULL;  
		Property->CopyCompleteValue( Result, Stack.Locals + Property->Offset );
	}

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_NativeParm, execNativeParm );

void UObject::execEndFunctionParms( FFrame& Stack, RESULT_DECL )
{
	// For skipping over optional function parms without values specified.
	GPropObject = NULL;  
	Stack.Code--;
}
IMPLEMENT_FUNCTION( UObject, EX_EndFunctionParms, execEndFunctionParms );

//////////////
// Commands //
//////////////

void UObject::execStop( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execStop);
	Stack.Code = NULL;
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_Stop, execStop );

//!!warning: Does not support UProperty's fully, will break
// when TArray's are supported in UnrealScript!
void UObject::execSwitch( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSwitch);

	// Get switch size. It follows the 32-bit layout, so on 64-bit an object needs the full pointer size.
	// Both buffers are zeroed, so the wider compare is also right for 4-byte values.
	BYTE bSize = *Stack.Code++;
	if( bSize==sizeof(INT) )
		bSize = sizeof(void*);

	// Get switch expression.
	BYTE SwitchBuffer[1024], Buffer[1024];
	appMemzero( Buffer,       sizeof(FString) );
	appMemzero( SwitchBuffer, sizeof(FString) );
	Stack.Step( Stack.Object, SwitchBuffer );

	// Check each case clause till we find a match.
	for( ; ; )
	{
		// Skip over case token.
		checkSlow(*Stack.Code==EX_Case);
		Stack.Code++;

		// Get address of next handler.
		INT wNext = Stack.ReadWord();
		if( wNext == MAXWORD ) // Default case or end of cases.
			break;

		// Get case expression.
		Stack.Step( Stack.Object, Buffer );

		// Compare.
		if( bSize ? (appMemcmp(SwitchBuffer,Buffer,bSize)==0) : (*(FString*)SwitchBuffer==*(FString*)Buffer) )
			break;

		// Jump to next handler.
		Stack.Code = &Stack.Node->Script(wNext);
	}
	if( !bSize )
	{
		(*(FString*)SwitchBuffer).~FString();
		(*(FString*)Buffer      ).~FString();
	}
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_Switch, execSwitch );

void UObject::execCase( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execCase);
	INT wNext = Stack.ReadWord();
	if( wNext != MAXWORD )
	{
		// Skip expression.
		BYTE Buffer[1024];
		appMemzero( Buffer, sizeof(FString) );
		Stack.Step( Stack.Object, Buffer );
	}
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_Case, execCase );

void UObject::execJump( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execJump);
	CHECK_RUNAWAY;

	// Jump immediate.
	INT Offset = Stack.ReadWord();
	Stack.Code = &Stack.Node->Script(Offset);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_Jump, execJump );

void UObject::execJumpIfNot( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execJumpIfNot);
	CHECK_RUNAWAY;

	// Get code offset.
	INT wOffset = Stack.ReadWord();

	// Get boolean test value.
	UBOOL Value=0;
	Stack.Step( Stack.Object, &Value );

	// Jump if false.
	if( !Value )
		Stack.Code = &Stack.Node->Script( wOffset );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_JumpIfNot, execJumpIfNot );

void UObject::execAssert( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAssert);

	// Get line number.
	INT wLine = Stack.ReadWord();

	// Get boolean assert value.
	DWORD Value=0;
	Stack.Step( Stack.Object, &Value );

	// Check it.
	if( !Value )
	{
		if ( !GDebugger || !GDebugger->NotifyAssertionFailed( wLine ) )
			Stack.Logf( NAME_Critical, TEXT("Assertion failed, line %i"), wLine );
	}

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_Assert, execAssert );

void UObject::execGotoLabel( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGotoLabel);

	P_GET_NAME(N);
	if( !GotoLabel( N ) )
        Stack.Logf( NAME_Error, TEXT("GotoLabel (%s): Label not found"), *N ); // gam

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_GotoLabel, execGotoLabel );

////////////////
// Assignment //
////////////////

void UObject::execLet( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLet);
	checkSlow(!IsA(UBoolProperty::StaticClass()));

	UStruct* Node = Stack.Node;
	INT At = Stack.Code - 1 - Node->Script.GetTypedData();
	// Get variable address. Only a length read in this target may mark the assignment as a length set.
	GPropAddr = NULL;
	GRootProperty = NULL;
	GRuntimeUCFlags &= ~RUC_ArrayLengthSet;
	Stack.Step( Stack.Object, NULL ); // Evaluate variable.
	UBOOL Whole = !GPropElement;
	UProperty* Target = GPropAddr ? GProperty : NULL;
	UObject* RootObject = GRootObject;
	UProperty* RootProperty = Target ? GRootProperty : NULL;
	BYTE* Scratch = NULL;
	if( !GPropAddr )
	{
		if (GProperty)
			Stack.Logf( NAME_Warning, TEXT("Attempt to assign variable through None '%s'"), GProperty->GetName() ); // rjp
		Stack.Logf( NAME_Warning, TEXT("Attempt to assign variable through None")); // gam
		// The value goes nowhere, but it is still evaluated and may be of any type. The value's own
		// evaluation can come back here, so the room is not shared.
		INT Size = Max<INT>( GMaxPropertySize, sizeof(FString) );
		Scratch = (BYTE*)appMalloc( Size, TEXT("Let") );
		appMemzero( Scratch, Size );
		GPropAddr = Scratch;
	}
	else if ( GPropObject && GProperty && (GProperty->PropertyFlags & CPF_Net) )
		GPropObject->NetDirty(GProperty); // Using the object property instead would be faster

	UBOOL SetLength = (GRuntimeUCFlags & RUC_ArrayLengthSet) && IsDynArray();
	GRuntimeUCFlags &= ~RUC_ArrayLengthSet;
	if( SetLength )
	{
		FArray* Array=(FArray*)GPropAddr;
		UArrayProperty* ArrayProp = (UArrayProperty*)GProperty;
		INT NewSize = 0;
		Stack.Step( Stack.Object, &NewSize); // Evaluate expression into variable.
		NewSize = Max( NewSize, 0 );
		if (NewSize > Array->Num())
		{
			Array->AddZeroed(ArrayProp->Inner->ElementSize, NewSize-Array->Num());
		}
		else if (NewSize < Array->Num())
		{
			for (INT i=Array->Num()-1; i>=NewSize; i--)
				ArrayProp->Inner->DestroyValue((BYTE*)Array->GetData() + ArrayProp->Inner->ElementSize*i);
			Array->Remove(NewSize, Array->Num()-NewSize, ArrayProp->Inner->ElementSize );
		}
	}
	else
	{
		BYTE* Addr = GPropAddr;
		Stack.Step( Stack.Object, Addr ); // Evaluate expression into variable.
		if( Target )
			DropForeignObjects( Target, Addr, Whole ? Target->ArrayDim : 1 );
	}
	if( Scratch )
	{
		// The load check found what the value holds that needs destroying, the room covers all of it.
		if( UField** Found = Node->ScriptFields.Find( At ) )
			((UProperty*)*Found)->DestroyValue( Scratch );
		appFree( Scratch );
	}
	GTaintWrite( RootObject, RootProperty );
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_Let, execLet );

void UObject::execLetBool( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLetBool);

	// Get variable address.
	GPropAddr = NULL;
	GProperty = NULL;
	GPropObject = NULL;
	GRootProperty = NULL;
	Stack.Step( Stack.Object, NULL ); // Variable.
	BITFIELD*      BoolAddr     = (BITFIELD*)GPropAddr;
	UObject*       RootObject   = GRootObject;
	UProperty*     RootProperty = GRootProperty;
	UBoolProperty* BoolProperty = (UBoolProperty*)GProperty;
	INT Value=0;  // must be INT...execTrue/execFalse return 32 bits.
	if ( GPropObject && GProperty && (GProperty->PropertyFlags & CPF_Net) )
		GPropObject->NetDirty(GProperty);
	Stack.Step( Stack.Object, &Value );
	if( BoolAddr )
	{
		checkSlow(BoolProperty->IsA(UBoolProperty::StaticClass()));
		if( Value ) *BoolAddr |=  BoolProperty->BitMask;
		else        *BoolAddr &= ~BoolProperty->BitMask;
		GTaintWrite( RootObject, RootProperty );
	}

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_LetBool, execLetBool );

/////////////////////////
// Context expressions //
/////////////////////////

void UObject::execSelf( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSelf);

	// Get Self actor for this context.
	*(UObject**)Result = this;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_Self, execSelf );

// A controller destroyed inside a walk of the controller list keeps its link to the next one. Read as None it would end
// the walk, and retail script destroys surplus bots in such walks, as ONS does in the round reset.
static UBOOL ReadsNextController( FFrame& Stack )
{
	static FName NAME_NextController( TEXT("nextController") ), NAME_Controller( TEXT("Controller") );
	BYTE* Saved = Stack.Code;
	Stack.ReadWord();
	Stack.Code++;
	UBOOL Result = 0;
	if( *Stack.Code++ == EX_InstanceVariable )
	{
		UProperty* Property = (UProperty*)Stack.ReadObject();
		Result = Property && Property->GetFName()==NAME_NextController && Property->GetOwnerClass()->GetFName()==NAME_Controller;
	}
	Stack.Code = Saved;
	return Result;
}

void UObject::execContext( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execContext);

	// Get actor variable.
	UObject* NewContext=NULL;
	Stack.Step( this, &NewContext );

	// Execute or skip the following expression in the actor's context.
	if( NewContext != NULL && (!NewContext->IsPendingKill() || ReadsNextController( Stack ))) // amb: return None for actors that are about to be deleted
	{
		StepContext( Stack, NewContext, Result );
	}
	else
	{
		if (GProperty)
			Stack.Logf( NAME_Warning, TEXT("Accessed None '%s'"), GProperty->GetName() ); // rjp
		else
			Stack.Logf( NAME_Warning, TEXT("Accessed None")); // gam

		// DEBUGGER

		if (GDebugger)
			GDebugger->NotifyAccessedNone();	// jmw

		SkipNullContext( Stack, Result );
	}
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_Context, execContext );

////////////////////
// Function calls //
////////////////////

// An iterator reads its loop's end after its arguments and a skipping native reads the size of an argument. The
// compiler calls such functions directly, a call it does not fix would read them from other bytecode.
UBOOL GNeedsFixedCall( UFunction* Function )
{
	if( Function->FunctionFlags & FUNC_Iterator )
		return 1;
	for( UProperty* P=Cast<UProperty>(Function->Children); P && (P->PropertyFlags & CPF_Parm) && (Function->FunctionFlags & FUNC_Native); P=Cast<UProperty>(P->Next) )
		if( P->PropertyFlags & CPF_SkipParm )
			return 1;
	return 0;
}

static UBOOL TakesParmsOf( UFunction* Function, UFunction* Checked )
{
	// An override almost always meets the same checked base.
	if( Function->AcceptedFor==Checked && Function->AcceptedEpoch==GFunctionsFreed )
		return 1;
	if( !GSameParms(Function,Checked,1) )
		return 0;
	Function->AcceptedFor = Checked;
	Function->AcceptedEpoch = GFunctionsFreed;
	return 1;
}

// A call by name runs only a function that takes the parameters the load check found for it, or the first of them
// as retail did, else it is skipped.
// The object behind a context may be of a class that lacks it, then the context skips the call as it does for None.
static void CallByName( UObject* Object, FFrame& Stack, RESULT_DECL, UBOOL Global )
{
	BYTE* Call = Stack.Code - 1;
	FName Name = Stack.ReadName();
	UFunction* Function = Object->FindFunction( Name, Global );
	UBOOL UnderContext = Call==GContextCall;
	GContextCall = NULL;
	UFunction* Checked = NULL;
	if( Stack.Node->ScriptFields.Num() )
	{
		UField** Found = Stack.Node->ScriptFields.Find( Call - Stack.Node->Script.GetTypedData() );
		Checked = Found ? (UFunction*)*Found : NULL;
		if( Function && !(Checked && TakesParmsOf(Function,Checked)) )
		{
			// A package built against another version of its base may make such a call every tick.
			static TMap<UFunction*,UBOOL> Warned;
			if( !Warned.Find(Function) )
			{
				Warned.Set( Function, 1 );
				Stack.Logf( NAME_Warning, TEXT("%s does not take the parameters of %s"), Function->GetFullName(), Checked ? Checked->GetFullName() : *Name );
			}
			if( Checked && !(Function->FunctionFlags & FUNC_Native) && GSameParms(Function,Checked,1,1) )
				GTrailingParms = Checked;
			else
				Function = NULL;
		}
	}
	if( !Function && UnderContext )
	{
		Stack.Logf( NAME_Warning, TEXT("%s has no function %s"), Object->GetFullName(), *Name );
		GCallMissed = 1;
	}
	else if( !Function && Checked )
		SkipCall( Stack, Checked );
	else if( !Function )
		Stack.Logf( NAME_Critical, TEXT("Failed to find function %s in %s"), *Name, Object->GetFullName() );
	else
	{
		checkSlow(Function->NeedsFixedCall==GNeedsFixedCall(Function));
		if( Function->NeedsFixedCall )
			Stack.Logf( NAME_Critical, TEXT("%s is called by name"), Function->GetFullName() );
		Object->CallFunction( Stack, Result, Function );
	}
}

void UObject::execVirtualFunction( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execVirtualFunction);
	CallByName( this, Stack, Result, 0 );
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_VirtualFunction, execVirtualFunction );

void UObject::execFinalFunction( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execFinalFunction);

	// Call the final function.
	// Script of another class runs with its own variables guarded. A native of another class uses the object as its
	// C++ class, so it only runs where it was registered for this object's class.
	UFunction* Function = (UFunction*)Stack.ReadObject();
	if( (Function->FunctionFlags & FUNC_Native) && !IsA(Function->GetOwnerClass()) && !GIsNativeOf(Function->Func,GetClass()) )
	{
		Stack.Logf( NAME_Warning, TEXT("%s is not a function of %s"), Function->GetFullName(), GetClass()->GetName() );
		SkipCall( Stack, Function );
	}
	else
		CallFunction( Stack, Result, Function );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_FinalFunction, execFinalFunction );

void UObject::execGlobalFunction( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGlobalFunction);

	CallByName( this, Stack, Result, 1 );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_GlobalFunction, execGlobalFunction );

///////////////////////
// Delegates         //
///////////////////////

static UBOOL SameType( UProperty* P, UProperty* Q, UBOOL Classes, UBOOL Dims=1 )
{
	if( P->GetClass()!=Q->GetClass() || P->ElementSize!=Q->ElementSize || (Dims && P->ArrayDim!=Q->ArrayDim) )
		return 0;
	if( UStructProperty* Struct = Cast<UStructProperty>(P) )
		return Struct->Struct==((UStructProperty*)Q)->Struct;
	if( UArrayProperty* Array = Cast<UArrayProperty>(P) )
		return SameType( Array->Inner, ((UArrayProperty*)Q)->Inner, Classes );
	if( Classes && (P->GetClass()->ClassFlags & CLASS_IsAUObjectProperty) )
	{
		UClassProperty* Meta = Cast<UClassProperty>( P );
		return ((UObjectProperty*)P)->PropertyClass==((UObjectProperty*)Q)->PropertyClass
			&& (!Meta || Meta->MetaClass==((UClassProperty*)Q)->MetaClass);
	}
	return 1;
}

UBOOL GSameParms( UFunction* A, UFunction* B, UBOOL Override, UBOOL Leading )
{
	if( A==B )
		return 1;
	UProperty* P = Cast<UProperty>( A->Children );
	UProperty* Q = Cast<UProperty>( B->Children );
	for( ; P && Q && ((P->PropertyFlags | (Leading ? 0 : Q->PropertyFlags)) & CPF_Parm); P=Cast<UProperty>(P->Next), Q=Cast<UProperty>(Q->Next) )
	{
		// An out that only A has is copied back to a caller who passed a value.
		DWORD Differ = (P->PropertyFlags ^ Q->PropertyFlags) & (Override ? P->PropertyFlags|~CPF_OutParm : ~0);
		if( P->Offset!=Q->Offset || (Differ & (CPF_Parm|CPF_ReturnParm|CPF_OutParm)) || !SameType(P,Q,Override) )
			return 0;
	}
	// A list that ended may be followed by locals on the other side, but not by more parameters. With Leading B may
	// go on with parameters but not with a return value A would leave unwritten.
	if( P && (P->PropertyFlags & CPF_Parm) )
		return 0;
	for( ; Q && (Q->PropertyFlags & CPF_Parm); Q=Cast<UProperty>(Q->Next) )
		if( !Leading || (Q->PropertyFlags & CPF_ReturnParm) )
			return 0;
	return 1;
}

void UObject::execDelegateFunction( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UObject::execDelegateFunction"), Stack);

	// Look up delegate property
	UProperty* DelegateProperty = (UProperty*)Stack.ReadObject();
	FName DelegateName = Stack.ReadName();
	// The load check passed this call's arguments against what the delegate declares.
	UDelegateProperty* Declared = Cast<UDelegateProperty>( DelegateProperty );
	if( !Declared || !Declared->Function )
		Stack.Logf( NAME_Critical, TEXT("%s is not a delegate"), DelegateProperty->GetFullName() );
	UFunction* Signature = Declared->Function;
	if( !HasField(this,Stack,DelegateProperty,NULL) )
	{
		SkipCall( Stack, Signature );
		return;
	}
	FScriptDelegate* Delegate = (FScriptDelegate*)((BYTE*)this + DelegateProperty->Offset);
	if( Delegate->Object && Delegate->Object->IsPendingKill() )
	{
		Delegate->Object = NULL;
		Delegate->FunctionName = NAME_None;
	}
	// Any name can be put into a delegate, so the target has to exist and take what the delegate declares.
	UObject* Target = Delegate->Object ? Delegate->Object : this;
	UFunction* Function = Target->FindFunction( Delegate->Object ? Delegate->FunctionName : DelegateName );
	checkSlow(!Function || Function->NeedsFixedCall==GNeedsFixedCall(Function));
	if( Function && Function->NeedsFixedCall )
		Stack.Logf( NAME_Critical, TEXT("%s is called through a delegate"), Function->GetFullName() );
	FSandboxScope Scope( GTainted(this,DelegateProperty) );
	if( Function && GSameParms(Function,Signature) )
		Target->CallFunction( Stack, Result, Function );
	else
	{
		Stack.Logf( NAME_Warning, TEXT("%s.%s does not fit delegate %s"), Target->GetFullName(), *Delegate->FunctionName, *DelegateName );
		SkipCall( Stack, Signature );
	}
}
IMPLEMENT_FUNCTION( UObject, EX_DelegateFunction, execDelegateFunction );

void UObject::execDelegateProperty( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UObject::execDelegateProperty"), Stack);
	FName FunctionName = Stack.ReadName();
	((FScriptDelegate*)Result)->FunctionName = FunctionName;
	if( FunctionName == NAME_None )
		((FScriptDelegate*)Result)->Object = NULL;
	else
		((FScriptDelegate*)Result)->Object = this;
}
IMPLEMENT_FUNCTION( UObject, EX_DelegateProperty, execDelegateProperty );

void UObject::execLetDelegate( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UObject::execLetDelegate"), Stack);

	// Get variable address.
	GPropAddr = NULL;
	GProperty = NULL;
	GPropObject = NULL;
	GRootProperty = NULL;
	Stack.Step( Stack.Object, NULL ); // Variable.
	FScriptDelegate* DelegateAddr = (FScriptDelegate*)GPropAddr;
	UObject* RootObject = GRootObject;
	UProperty* RootProperty = GRootProperty;
	// A value skipped through None leaves it as it is.
	FScriptDelegate Delegate;
	Delegate.Object = NULL;
	Delegate.FunctionName = NAME_None;
	Stack.Step( Stack.Object, &Delegate );
	if( DelegateAddr )
	{
		DelegateAddr->FunctionName = Delegate.FunctionName;
		DelegateAddr->Object	   = Delegate.Object;
		GTaintWrite( RootObject, RootProperty );
	}
}
IMPLEMENT_FUNCTION( UObject, EX_LetDelegate, execLetDelegate );


///////////////////////
// Struct comparison //
///////////////////////

void UObject::execStructCmpEq( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execStructCmpEq);

	UStruct* Struct  = (UStruct*)Stack.ReadObject();
	BYTE*    Buffer1 = (BYTE*)appAlloca(Struct->PropertiesSize);
	BYTE*    Buffer2 = (BYTE*)appAlloca(Struct->PropertiesSize);
	appMemzero( Buffer1, Struct->PropertiesSize );
	appMemzero( Buffer2, Struct->PropertiesSize );
	Stack.Step( this, Buffer1 );
	Stack.Step( this, Buffer2 );
	*(DWORD*)Result  = Struct->StructCompare( Buffer1, Buffer2 );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_StructCmpEq, execStructCmpEq );

void UObject::execStructCmpNe( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execStructCmpNe);

	UStruct* Struct = (UStruct*)Stack.ReadObject();
	BYTE*    Buffer1 = (BYTE*)appAlloca(Struct->PropertiesSize);
	BYTE*    Buffer2 = (BYTE*)appAlloca(Struct->PropertiesSize);
	appMemzero( Buffer1, Struct->PropertiesSize );
	appMemzero( Buffer2, Struct->PropertiesSize );
	Stack.Step( this, Buffer1 );
	Stack.Step( this, Buffer2 );
	*(DWORD*)Result = !Struct->StructCompare(Buffer1,Buffer2);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_StructCmpNe, execStructCmpNe );

///////////////
// Constants //
///////////////

void UObject::execIntConst( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execIntConst);
	*(INT*)Result = Stack.ReadInt();
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_IntConst, execIntConst );

void UObject::execFloatConst( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execFloatConst);
	*(FLOAT*)Result = Stack.ReadFloat();
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_FloatConst, execFloatConst );

void UObject::execStringConst( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execStringConst);
	*(FString*)Result = appFromAnsi((ANSICHAR*)Stack.Code);
	while( *Stack.Code )
		Stack.Code++;
	Stack.Code++;
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_StringConst, execStringConst );

void UObject::execUnicodeStringConst( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execStringConst);
	*(FString*)Result = appFromUnicode((UNICHAR*)Stack.Code);
	while( *(_WORD*)Stack.Code )
		Stack.Code+=sizeof(_WORD);
	Stack.Code+=sizeof(_WORD);
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_UnicodeStringConst, execUnicodeStringConst );

void UObject::execObjectConst( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execObjectConst);
	*(UObject**)Result = (UObject*)Stack.ReadObject();
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_ObjectConst, execObjectConst );

void UObject::execNameConst( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNameConst);
	*(FName*)Result = Stack.ReadName();
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_NameConst, execNameConst );

void UObject::execByteConst( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execByteConst);
	*(BYTE*)Result = *Stack.Code++;
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_ByteConst, execByteConst );

void UObject::execIntZero( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execIntZero);
	*(INT*)Result = 0;
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_IntZero, execIntZero );

void UObject::execIntOne( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execIntOne);
	*(INT*)Result = 1;
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_IntOne, execIntOne );

void UObject::execTrue( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execTrue);
	*(INT*)Result = 1;
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_True, execTrue );

void UObject::execFalse( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execFalse);
	*(DWORD*)Result = 0;
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_False, execFalse );

void UObject::execNoObject( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNoObject);
	*(UObject**)Result = NULL;
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_NoObject, execNoObject );

void UObject::execIntConstByte( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execIntConstByte);
	*(INT*)Result = *Stack.Code++;
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_IntConstByte, execIntConstByte );

/////////////////
// Conversions //
/////////////////

void UObject::execDynamicCast( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDynamicCast);

	// Get destination class of dynamic actor class.
	UClass* Class = (UClass *)Stack.ReadObject();

	// Compile object expression.
	UObject* Castee = NULL;
	Stack.Step( Stack.Object, &Castee );
	*(UObject**)Result = (Castee && Castee->IsA(Class)) ? Castee : NULL;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_DynamicCast, execDynamicCast );

void UObject::execMetaCast( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMetaCast);

	// Get destination class of dynamic actor class.
	UClass* MetaClass = (UClass*)Stack.ReadObject();

	// Compile actor expression.
	UObject* Castee=NULL;
	Stack.Step( Stack.Object, &Castee );
	*(UObject**)Result = (Castee && Castee->IsA(UClass::StaticClass()) && ((UClass*)Castee)->IsChildOf(MetaClass)) ? Castee : NULL;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_MetaCast, execMetaCast );

void UObject::execPrimitiveCast( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execPrimitiveCast);

	INT B = *(Stack.Code)++;
	(Stack.Object->*GCasts[B])( Stack, Result );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_PrimitiveCast, execPrimitiveCast );

void UObject::execByteToInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execByteToInt);
	BYTE B=0;
	Stack.Step( Stack.Object, &B );
	*(INT*)Result = B;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_ByteToInt, execByteToInt );

void UObject::execByteToBool( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execByteToBool);
	BYTE B=0;
	Stack.Step( Stack.Object, &B );
	*(DWORD*)Result = B ? 1 : 0;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_ByteToBool, execByteToBool );

void UObject::execByteToFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execByteToFloat);
	BYTE B=0;
	Stack.Step( Stack.Object, &B );
	*(FLOAT*)Result = B;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_ByteToFloat, execByteToFloat );

void UObject::execByteToString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execByteToString);
	P_GET_BYTE(B);
	*(FString*)Result = FString::Printf(TEXT("%i"),B);
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_ByteToString, execByteToString );

void UObject::execIntToByte( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execIntToByte);
	INT I=0;
	Stack.Step( Stack.Object, &I );
	*(BYTE*)Result = I;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_IntToByte, execIntToByte );

void UObject::execIntToBool( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execIntToBool);
	INT I=0;
	Stack.Step( Stack.Object, &I );
	*(INT*)Result = I ? 1 : 0;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_IntToBool, execIntToBool );

void UObject::execIntToFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execIntToFloat);
	INT I=0;
	Stack.Step( Stack.Object, &I );
	*(FLOAT*)Result = I;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_IntToFloat, execIntToFloat );

void UObject::execIntToString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execIntToString);
	P_GET_INT(I);
	*(FString*)Result = FString::Printf(TEXT("%i"),I);
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_IntToString, execIntToString );

void UObject::execBoolToByte( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execBoolToByte);
	UBOOL B=0;
	Stack.Step( Stack.Object, &B );
	*(BYTE*)Result = B & 1;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_BoolToByte, execBoolToByte );

void UObject::execBoolToInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execBoolToInt);
	UBOOL B=0;
	Stack.Step( Stack.Object, &B );
	*(INT*)Result = B & 1;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_BoolToInt, execBoolToInt );

void UObject::execBoolToFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execBoolToFloat);
	UBOOL B=0;
	Stack.Step( Stack.Object, &B );
	*(FLOAT*)Result = B & 1;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_BoolToFloat, execBoolToFloat );

void UObject::execBoolToString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execBoolToString);
	P_GET_UBOOL(B);
	*(FString*)Result = B ? GTrue : GFalse;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_BoolToString, execBoolToString );

void UObject::execFloatToByte( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execFloatToByte);
	FLOAT F=0.f;
	Stack.Step( Stack.Object, &F );
	*(BYTE*)Result = (BYTE)F;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_FloatToByte, execFloatToByte );

void UObject::execFloatToInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execFloatToInt);
	FLOAT F=0.f;
	Stack.Step( Stack.Object, &F );
	*(INT*)Result = (INT)F;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_FloatToInt, execFloatToInt );

void UObject::execFloatToBool( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execFloatToBool);
	FLOAT F=0.f;
	Stack.Step( Stack.Object, &F );
	*(DWORD*)Result = F!=0.f ? 1 : 0;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_FloatToBool, execFloatToBool );

void UObject::execFloatToString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execFloatToString);
	P_GET_FLOAT(F);
	*(FString*)Result = FString::Printf(TEXT("%.2f"),F);
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_FloatToString, execFloatToString );

void UObject::execObjectToBool( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execObjectToBool);
	UObject* Obj=NULL;
	Stack.Step( Stack.Object, &Obj );
	*(DWORD*)Result = Obj!=NULL;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_ObjectToBool, execObjectToBool );

void UObject::execObjectToString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execObjectToString);
	P_GET_OBJECT(UObject,Obj);
	*(FString*)Result = Obj ? Obj->GetPathName() : TEXT("None");
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_ObjectToString, execObjectToString );

void UObject::execNameToBool( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNameToBool);
	FName N=NAME_None;
	Stack.Step( Stack.Object, &N );
	*(DWORD*)Result = N!=NAME_None ? 1 : 0;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_NameToBool, execNameToBool );

void UObject::execNameToString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNameToString);
	P_GET_NAME(N);
	*(FString*)Result = *N;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_NameToString, execNameToString );

void UObject::execStringToByte( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execStringToByte);
	P_GET_STR(Str);
	*(BYTE*)Result = appAtoi( *Str );
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_StringToByte, execStringToByte );

void UObject::execStringToInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execStringToInt);
	P_GET_STR(Str);
	*(INT*)Result = appAtoi( *Str );
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_StringToInt, execStringToInt );

void UObject::execStringToBool( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execStringToBool);
	P_GET_STR(Str);
	if( appStricmp(*Str,TEXT("True") )==0 || appStricmp(*Str,GTrue)==0 )
	{
		*(INT*)Result = 1;
	}
	else if( appStricmp(*Str,TEXT("False"))==0 || appStricmp(*Str,GFalse)==0 )
	{
		*(INT*)Result = 0;
	}
	else
	{
		*(INT*)Result = appAtoi(*Str) ? 1 : 0;
	}
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_StringToBool, execStringToBool );

void UObject::execStringToFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execStringToFloat);
	P_GET_STR(Str);
	*(FLOAT*)Result = appAtof( *Str );
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_StringToFloat, execStringToFloat );

/////////////////////////////////////////
// Native bool operators and functions //
/////////////////////////////////////////

void UObject::execNot_PreBool( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNot_PreBool);

	P_GET_UBOOL(A);
	P_FINISH;

	*(DWORD*)Result = !A;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 129, execNot_PreBool );

void UObject::execEqualEqual_BoolBool( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execEqualEqual_BoolBool);

	P_GET_UBOOL(A);
	P_GET_UBOOL(B);
	P_FINISH;

	*(DWORD*)Result = ((!A) == (!B));
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 242, execEqualEqual_BoolBool );

void UObject::execNotEqual_BoolBool( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNotEqual_BoolBool);

	P_GET_UBOOL(A);
	P_GET_UBOOL(B);
	P_FINISH;

	*(DWORD*)Result = ((!A) != (!B));

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 243, execNotEqual_BoolBool );

void UObject::execAndAnd_BoolBool( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAndAnd_BoolBool);

	P_GET_UBOOL(A);
	P_GET_SKIP_OFFSET(W);

	if( A )
	{
		P_GET_UBOOL(B);
		*(DWORD*)Result = A && B;
		Stack.Code++; //DEBUGGER
	}
	else
	{
		*(DWORD*)Result = 0;
		Stack.Code += W;
	}
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 130, execAndAnd_BoolBool );

void UObject::execXorXor_BoolBool( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execXorXor_BoolBool);

	P_GET_UBOOL(A);
	P_GET_UBOOL(B);
	P_FINISH;

	*(DWORD*)Result = !A ^ !B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 131, execXorXor_BoolBool );

void UObject::execOrOr_BoolBool( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execOrOr_BoolBool);
	P_GET_UBOOL(A);
	P_GET_SKIP_OFFSET(W);
	if( !A )
	{
		P_GET_UBOOL(B);
		*(DWORD*)Result = A || B;
		Stack.Code++; //DEBUGGER
	}
	else
	{
		*(DWORD*)Result = 1;
		Stack.Code += W;
	}
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 132, execOrOr_BoolBool );

/////////////////////////////////////////
// Native byte operators and functions //
/////////////////////////////////////////

void UObject::execMultiplyEqual_ByteByte( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMultiplyEqual_ByteByte);

	P_GET_BYTE_REF(A);
	P_GET_BYTE(B);
	P_FINISH;

	*(BYTE*)Result = (*A *= B);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 133, execMultiplyEqual_ByteByte );

void UObject::execDivideEqual_ByteByte( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDivideEqual_ByteByte);

	P_GET_BYTE_REF(A);
	P_GET_BYTE(B);
	P_FINISH;

	*(BYTE*)Result = B ? (*A /= B) : 0;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 134, execDivideEqual_ByteByte );

void UObject::execAddEqual_ByteByte( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAddEqual_ByteByte);

	P_GET_BYTE_REF(A);
	P_GET_BYTE(B);
	P_FINISH;

	*(BYTE*)Result = (*A += B);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 135, execAddEqual_ByteByte );

void UObject::execSubtractEqual_ByteByte( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSubtractEqual_ByteByte);

	P_GET_BYTE_REF(A);
	P_GET_BYTE(B);
	P_FINISH;

	*(BYTE*)Result = (*A -= B);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 136, execSubtractEqual_ByteByte );

void UObject::execAddAdd_PreByte( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAddAdd_PreByte);

	P_GET_BYTE_REF(A);
	P_FINISH;

	*(BYTE*)Result = ++(*A);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 137, execAddAdd_PreByte );

void UObject::execSubtractSubtract_PreByte( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSubtractSubtract_PreByte);

	P_GET_BYTE_REF(A);
	P_FINISH;

	*(BYTE*)Result = --(*A);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 138, execSubtractSubtract_PreByte );

void UObject::execAddAdd_Byte( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAddAdd_Byte);

	P_GET_BYTE_REF(A);
	P_FINISH;

	*(BYTE*)Result = (*A)++;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 139, execAddAdd_Byte );

void UObject::execSubtractSubtract_Byte( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSubtractSubtract_Byte);

	P_GET_BYTE_REF(A);
	P_FINISH;

	*(BYTE*)Result = (*A)--;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 140, execSubtractSubtract_Byte );

/////////////////////////////////
// Int operators and functions //
/////////////////////////////////

void UObject::execComplement_PreInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execComplement_PreInt);

	P_GET_INT(A);
	P_FINISH;

	*(INT*)Result = ~A;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 141, execComplement_PreInt );

void UObject::execGreaterGreaterGreater_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGreaterGreaterGreater_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(INT*)Result = ((DWORD)A) >> B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 196, execGreaterGreaterGreater_IntInt );

void UObject::execSubtract_PreInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSubtract_PreInt);

	P_GET_INT(A);
	P_FINISH;

	*(INT*)Result = -A;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 143, execSubtract_PreInt );

void UObject::execMultiply_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMultiply_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(INT*)Result = A * B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 144, execMultiply_IntInt );

void UObject::execDivide_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDivide_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(INT*)Result = B ? A / B : 0;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 145, execDivide_IntInt );

void UObject::execAdd_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAdd_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(INT*)Result = A + B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 146, execAdd_IntInt );

void UObject::execSubtract_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSubtract_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(INT*)Result = A - B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 147, execSubtract_IntInt );

void UObject::execLessLess_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLessLess_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(INT*)Result = A << B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 148, execLessLess_IntInt );

void UObject::execGreaterGreater_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGreaterGreater_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(INT*)Result = A >> B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 149, execGreaterGreater_IntInt );

void UObject::execLess_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLess_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(DWORD*)Result = A < B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 150, execLess_IntInt );

void UObject::execGreater_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGreater_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(DWORD*)Result = A > B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 151, execGreater_IntInt );

void UObject::execLessEqual_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLessEqual_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(DWORD*)Result = A <= B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 152, execLessEqual_IntInt );

void UObject::execGreaterEqual_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGreaterEqual_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(DWORD*)Result = A >= B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 153, execGreaterEqual_IntInt );

void UObject::execEqualEqual_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execEqualEqual_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(DWORD*)Result = A == B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 154, execEqualEqual_IntInt );

void UObject::execNotEqual_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNotEqual_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(DWORD*)Result = A != B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 155, execNotEqual_IntInt );

void UObject::execAnd_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAnd_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(INT*)Result = A & B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 156, execAnd_IntInt );

void UObject::execXor_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execXor_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(INT*)Result = A ^ B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 157, execXor_IntInt );

void UObject::execOr_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execOr_IntInt);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(INT*)Result = A | B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 158, execOr_IntInt );

void UObject::execMultiplyEqual_IntFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMultiplyEqual_IntInt);

	P_GET_INT_REF(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(INT*)Result = *A = (INT)(*A * B);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 159, execMultiplyEqual_IntFloat );

void UObject::execDivideEqual_IntFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDivideEqual_IntInt);

	P_GET_INT_REF(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(INT*)Result = *A = (INT)(B ? *A/B : 0.f);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 160, execDivideEqual_IntFloat );

void UObject::execAddEqual_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAddEqual_IntInt);

	P_GET_INT_REF(A);
	P_GET_INT(B);
	P_FINISH;

	*(INT*)Result = (*A += B);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 161, execAddEqual_IntInt );

void UObject::execSubtractEqual_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSubtractEqual_IntInt);

	P_GET_INT_REF(A);
	P_GET_INT(B);
	P_FINISH;

	*(INT*)Result = (*A -= B);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 162, execSubtractEqual_IntInt );

void UObject::execAddAdd_PreInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAddAdd_PreInt);

	P_GET_INT_REF(A);
	P_FINISH;

	*(INT*)Result = ++(*A);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 163, execAddAdd_PreInt );

void UObject::execSubtractSubtract_PreInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSubtractSubtract_PreInt);

	P_GET_INT_REF(A);
	P_FINISH;

	*(INT*)Result = --(*A);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 164, execSubtractSubtract_PreInt );

void UObject::execAddAdd_Int( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAddAdd_Int);

	P_GET_INT_REF(A);
	P_FINISH;

	*(INT*)Result = (*A)++;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 165, execAddAdd_Int );

void UObject::execSubtractSubtract_Int( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSubtractSubtract_Int);

	P_GET_INT_REF(A);
	P_FINISH;

	*(INT*)Result = (*A)--;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 166, execSubtractSubtract_Int );

void UObject::execRand( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execRand);

	P_GET_INT(A);
	P_FINISH;

	*(INT*)Result = A>0 ? (appRand() % A) : 0;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 167, execRand );

void UObject::execMin( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMin);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(INT*)Result = Min(A,B);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 249, execMin );

void UObject::execMax( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMax);

	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(INT*)Result = Max(A,B);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 250, execMax );

void UObject::execClamp( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execClamp);

	P_GET_INT(V);
	P_GET_INT(A);
	P_GET_INT(B);
	P_FINISH;

	*(INT*)Result = Clamp(V,A,B);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 251, execClamp );

///////////////////////////////////
// Float operators and functions //
///////////////////////////////////

void UObject::execSubtract_PreFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSubtract_PreFloat);

	P_GET_FLOAT(A);
	P_FINISH;

	*(FLOAT*)Result = -A;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 169, execSubtract_PreFloat );

void UObject::execMultiplyMultiply_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMultiplyMultiply_FloatFloat);

	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FLOAT*)Result = appPow(A,B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 170, execMultiplyMultiply_FloatFloat );

void UObject::execMultiply_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMultiply_FloatFloat);

	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FLOAT*)Result = A * B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 171, execMultiply_FloatFloat );

void UObject::execDivide_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDivide_FloatFloat);

	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FLOAT*)Result = A / B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 172, execDivide_FloatFloat );

void UObject::execPercent_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execPercent_FloatFloat);

	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FLOAT*)Result = appFmod(A,B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 173, execPercent_FloatFloat );

void UObject::execAdd_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAdd_FloatFloat);

	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FLOAT*)Result = A + B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 174, execAdd_FloatFloat );

void UObject::execSubtract_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSubtract_FloatFloat);

	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FLOAT*)Result = A - B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 175, execSubtract_FloatFloat );

void UObject::execLess_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLess_FloatFloat);

	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(DWORD*)Result = A < B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 176, execLess_FloatFloat );

void UObject::execGreater_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGreater_FloatFloat);

	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(DWORD*)Result = A > B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 177, execGreater_FloatFloat );

void UObject::execLessEqual_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLessEqual_FloatFloat);

	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(DWORD*)Result = A <= B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 178, execLessEqual_FloatFloat );

void UObject::execGreaterEqual_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGreaterEqual_FloatFloat);

	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(DWORD*)Result = A >= B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 179, execGreaterEqual_FloatFloat );

void UObject::execEqualEqual_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execEqualEqual_FloatFloat);

	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(DWORD*)Result = A == B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 180, execEqualEqual_FloatFloat );

void UObject::execNotEqual_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNotEqual_FloatFloat);

	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(DWORD*)Result = A != B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 181, execNotEqual_FloatFloat );

void UObject::execComplementEqual_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execComplementEqual_FloatFloat);

	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(DWORD*)Result = Abs(A - B) < (1.e-4);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 210, execComplementEqual_FloatFloat );

void UObject::execMultiplyEqual_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMultiplyEqual_FloatFloat);

	P_GET_FLOAT_REF(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FLOAT*)Result = (*A *= B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 182, execMultiplyEqual_FloatFloat );

void UObject::execDivideEqual_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDivideEqual_FloatFloat);

	P_GET_FLOAT_REF(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FLOAT*)Result = (*A /= B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 183, execDivideEqual_FloatFloat );

void UObject::execAddEqual_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAddEqual_FloatFloat);

	P_GET_FLOAT_REF(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FLOAT*)Result = (*A += B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 184, execAddEqual_FloatFloat );

void UObject::execSubtractEqual_FloatFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSubtractEqual_FloatFloat);

	P_GET_FLOAT_REF(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FLOAT*)Result = (*A -= B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 185, execSubtractEqual_FloatFloat );

void UObject::execAbs( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAbs);

	P_GET_FLOAT(A);
	P_FINISH;

	*(FLOAT*)Result = Abs(A);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 186, execAbs );

void UObject::execSin( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSin);

	P_GET_FLOAT(A);
	P_FINISH;

	*(FLOAT*)Result = appSin(A);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 187, execSin );

void UObject::execAsin( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAsin);

	P_GET_FLOAT(A);
	P_FINISH;

	*(FLOAT*)Result = appAsin(A);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, -1, execAsin );

void UObject::execCos( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execCos);

	P_GET_FLOAT(A);
	P_FINISH;

	*(FLOAT*)Result = appCos(A);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 188, execCos );

void UObject::execAcos( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAcos);

	P_GET_FLOAT(A);
	P_FINISH;

	*(FLOAT*)Result = appAcos(A);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, -1, execAcos );

void UObject::execTan( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execTan);

	P_GET_FLOAT(A);
	P_FINISH;

	*(FLOAT*)Result = appTan(A);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 189, execTan );

void UObject::execAtan( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAtan);

	P_GET_FLOAT(A);
    P_GET_FLOAT(B); //amb
	P_FINISH;

    *(FLOAT*)Result = appAtan2(A,B); //amb: changed to atan2

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 190, execAtan );

void UObject::execExp( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execExp);

	P_GET_FLOAT(A);
	P_FINISH;

	*(FLOAT*)Result = appExp(A);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 191, execExp );

void UObject::execLoge( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLoge);

	P_GET_FLOAT(A);
	P_FINISH;

	*(FLOAT*)Result = appLoge(A);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 192, execLoge );

void UObject::execSqrt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSqrt);

	P_GET_FLOAT(A);
	P_FINISH;

	*(FLOAT*)Result = appSqrt(A);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 193, execSqrt );

void UObject::execSquare( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSquare);

	P_GET_FLOAT(A);
	P_FINISH;

	*(FLOAT*)Result = Square(A);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 194, execSquare );

void UObject::execFRand( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execFRand);

	P_FINISH;

	*(FLOAT*)Result = appFrand();

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 195, execFRand );

void UObject::execFMin( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execFMin);

	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FLOAT*)Result = Min(A,B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 244, execFMin );

void UObject::execFMax( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execFMax);

	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FLOAT*)Result = Max(A,B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 245, execFMax );

void UObject::execFClamp( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execFClamp);

	P_GET_FLOAT(V);
	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FLOAT*)Result = Clamp(V,A,B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 246, execFClamp );

void UObject::execLerp( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLerp);

	P_GET_FLOAT(V);
	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
    P_GET_UBOOL_OPTX(bClamp,0); //amb
	P_FINISH;

    FLOAT f = A + V*(B-A);

    // amb --- 
    if (bClamp)
        f = Clamp(f,A,B);
    // --- amb

    *(FLOAT*)Result = f;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 247, execLerp );

void UObject::execSmerp( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSmerp);

	P_GET_FLOAT(V);
	P_GET_FLOAT(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FLOAT*)Result = A + (3.f*V*V - 2.f*V*V*V)*(B-A);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 248, execSmerp );

// gam ---
void UObject::execCeil( FFrame& Stack, RESULT_DECL )
{
    guardexecSlow(UObject::execCeil);

    P_GET_FLOAT(A);
    P_FINISH;

    *(FLOAT*)Result = appCeil (A);

    unguardSlow;
}   
IMPLEMENT_FUNCTION( UObject, 253, execCeil );
void UObject::execRound( FFrame& Stack, RESULT_DECL )
{
    guardexecSlow(UObject::execRound);

    P_GET_FLOAT(A);
    P_FINISH;

    *(FLOAT*)Result = appRound (A);

    unguardSlow;
}   
IMPLEMENT_FUNCTION( UObject, 257, execRound );
// --- gam

void UObject::execRotationConst( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execRotationConst);
	((FRotator*)Result)->Pitch = Stack.ReadInt();
	((FRotator*)Result)->Yaw   = Stack.ReadInt();
	((FRotator*)Result)->Roll  = Stack.ReadInt();
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_RotationConst, execRotationConst );

void UObject::execVectorConst( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execVectorConst);
	*(FVector*)Result = *(FVector*)Stack.Code;
	Stack.Code += sizeof(FVector);
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_VectorConst, execVectorConst );

/////////////////
// Conversions //
/////////////////

void UObject::execStringToVector( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execStringToVector);
	P_GET_STR(Str);

	const TCHAR* Stream = *Str;
	FVector Value(0,0,0);
	Value.X = appAtof(Stream);
	Stream = appStrstr(Stream,TEXT(","));
	if( Stream )
	{
		Value.Y = appAtof(++Stream);
		Stream = appStrstr(Stream,TEXT(","));
		if( Stream )
			Value.Z = appAtof(++Stream);
	}
	*(FVector*)Result = Value;

	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_StringToVector, execStringToVector );

void UObject::execStringToRotator( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execStringToRotator);
	P_GET_STR(Str);

	const TCHAR* Stream = *Str;
	FRotator Rotation(0,0,0);
	Rotation.Pitch = appAtoi(Stream);
	Stream = appStrstr(Stream,TEXT(","));
	if( Stream )
	{
		Rotation.Yaw = appAtoi(++Stream);
		Stream = appStrstr(Stream,TEXT(","));
		if( Stream )
			Rotation.Roll = appAtoi(++Stream);
	}
	*(FRotator*)Result = Rotation;

	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_StringToRotator, execStringToRotator );

void UObject::execVectorToBool( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execVectorToBool);
	FVector V(0,0,0);
	Stack.Step( Stack.Object, &V );
	*(DWORD*)Result = V.IsZero() ? 0 : 1;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_VectorToBool, execVectorToBool );

void UObject::execVectorToString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execVectorToString);
	P_GET_VECTOR(V);
	*(FString*)Result = FString::Printf( TEXT("%.2f,%.2f,%.2f"), V.X, V.Y, V.Z );
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_VectorToString, execVectorToString );

void UObject::execVectorToRotator( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execVectorToRotator);
	FVector V(0,0,0);
	Stack.Step( Stack.Object, &V );
	*(FRotator*)Result = V.Rotation();
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_VectorToRotator, execVectorToRotator );

void UObject::execRotatorToBool( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execRotatorToBool);
	FRotator R(0,0,0);
	Stack.Step( Stack.Object, &R );
	*(DWORD*)Result = R.IsZero() ? 0 : 1;
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_RotatorToBool, execRotatorToBool );

void UObject::execRotatorToVector( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execRotatorToVector);
	FRotator R(0,0,0);
	Stack.Step( Stack.Object, &R );
	*(FVector*)Result = R.Vector();
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_RotatorToVector, execRotatorToVector );

void UObject::execRotatorToString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execRotatorToString);
	P_GET_ROTATOR(R);
	*(FString*)Result = FString::Printf( TEXT("%i,%i,%i"), R.Pitch&65535, R.Yaw&65535, R.Roll&65535 );
	unguardSlow;
}
IMPLEMENT_CAST_FUNCTION( UObject, CST_RotatorToString, execRotatorToString );

// UCC compiles a cast of a dynamic array variable as a cast of its element type, and retail then converted the
// array's own bytes, overrunning the cast's value. The load check marks such casts, they convert a zero value instead.
// Retail's bool of the data pointer told whether the array has elements.
void UObject::execArrayOperandCast( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execArrayOperandCast);
	BYTE Cast = Stack.Code[-1] & ~CST_ArrayOperand;
	GPropAddr = NULL;
	Stack.Step( Stack.Object, NULL );
	if( Cast==CST_ByteToBool || Cast==CST_IntToBool || Cast==CST_FloatToBool || Cast==CST_ObjectToBool
		|| Cast==CST_NameToBool || Cast==CST_VectorToBool || Cast==CST_RotatorToBool )
	{
		*(DWORD*)Result = GPropAddr && ((FArray*)GPropAddr)->Num();
		return;
	}
	// The other casts zero their value before reading it, except these two.
	static BYTE Empty[] = { EX_Nothing };
	static BYTE ZeroVector[1+sizeof(FVector)] = { EX_VectorConst };
	FFrame Zero( Stack );
	Zero.Code = Cast==CST_VectorToString || Cast==CST_RotatorToString ? ZeroVector : Empty;
	(Stack.Object->*GCasts[Cast])( Zero, Result );
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, -1, execArrayOperandCast );
static BYTE GArrayOperandCasts = []()
{
	for( INT Cast=CST_RotatorToVector; Cast<=CST_RotatorToString; Cast++ )
		GRegisterCast( Cast | CST_ArrayOperand, intUObjectexecArrayOperandCast );
	return 0;
}();

////////////////////////////////////
// Vector operators and functions //
////////////////////////////////////

void UObject::execSubtract_PreVector( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSubtract_PreVector);

	P_GET_VECTOR(A);
	P_FINISH;

	*(FVector*)Result = -A;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 83, execSubtract_PreVector );

void UObject::execMultiply_VectorFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMultiply_VectorFloat);

	P_GET_VECTOR(A);
	P_GET_FLOAT (B);
	P_FINISH;

	*(FVector*)Result = A*B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 84, execMultiply_VectorFloat );

void UObject::execMultiply_FloatVector( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMultiply_FloatVector);

	P_GET_FLOAT (A);
	P_GET_VECTOR(B);
	P_FINISH;

	*(FVector*)Result = A*B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 85, execMultiply_FloatVector );

void UObject::execMultiply_VectorVector( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMultiply_VectorVector);

	P_GET_VECTOR(A);
	P_GET_VECTOR(B);
	P_FINISH;

	*(FVector*)Result = A*B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 296, execMultiply_VectorVector );

void UObject::execDivide_VectorFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDivide_VectorFloat);

	P_GET_VECTOR(A);
	P_GET_FLOAT (B);
	P_FINISH;

	*(FVector*)Result = A/B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 86, execDivide_VectorFloat );

void UObject::execAdd_VectorVector( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAdd_VectorVector);

	P_GET_VECTOR(A);
	P_GET_VECTOR(B);
	P_FINISH;

	*(FVector*)Result = A+B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 87, execAdd_VectorVector );

void UObject::execSubtract_VectorVector( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSubtract_VectorVector);

	P_GET_VECTOR(A);
	P_GET_VECTOR(B);
	P_FINISH;

	*(FVector*)Result = A-B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 88, execSubtract_VectorVector );

void UObject::execLessLess_VectorRotator( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLessLess_VectorRotator);

	P_GET_VECTOR(A);
	P_GET_ROTATOR(B);
	P_FINISH;

	*(FVector*)Result = A.TransformVectorBy(GMath.UnitCoords / B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 275, execLessLess_VectorRotator );

void UObject::execGreaterGreater_VectorRotator( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGreaterGreater_VectorRotator);

	P_GET_VECTOR(A);
	P_GET_ROTATOR(B);
	P_FINISH;

	*(FVector*)Result = A.TransformVectorBy(GMath.UnitCoords * B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 276, execGreaterGreater_VectorRotator );

void UObject::execEqualEqual_VectorVector( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execEqualEqual_VectorVector);

	P_GET_VECTOR(A);
	P_GET_VECTOR(B);
	P_FINISH;

	*(DWORD*)Result = A.X==B.X && A.Y==B.Y && A.Z==B.Z;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 89, execEqualEqual_VectorVector );

void UObject::execNotEqual_VectorVector( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNotEqual_VectorVector);

	P_GET_VECTOR(A);
	P_GET_VECTOR(B);
	P_FINISH;

	*(DWORD*)Result = A.X!=B.X || A.Y!=B.Y || A.Z!=B.Z;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 90, execNotEqual_VectorVector );

void UObject::execDot_VectorVector( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDot_VectorVector);

	P_GET_VECTOR(A);
	P_GET_VECTOR(B);
	P_FINISH;

	*(FLOAT*)Result = A|B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 91, execDot_VectorVector );

void UObject::execCross_VectorVector( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execCross_VectorVector);

	P_GET_VECTOR(A);
	P_GET_VECTOR(B);
	P_FINISH;

	*(FVector*)Result = A^B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 92, execCross_VectorVector );

void UObject::execMultiplyEqual_VectorFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMultiplyEqual_VectorFloat);

	P_GET_VECTOR_REF(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FVector*)Result = (*A *= B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 93, execMultiplyEqual_VectorFloat );

void UObject::execMultiplyEqual_VectorVector( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMultiplyEqual_VectorVector);

	P_GET_VECTOR_REF(A);
	P_GET_VECTOR(B);
	P_FINISH;

	*(FVector*)Result = (*A *= B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 297, execMultiplyEqual_VectorVector );

void UObject::execDivideEqual_VectorFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDivideEqual_VectorFloat);

	P_GET_VECTOR_REF(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FVector*)Result = (*A /= B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 94, execDivideEqual_VectorFloat );

void UObject::execAddEqual_VectorVector( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAddEqual_VectorVector);

	P_GET_VECTOR_REF(A);
	P_GET_VECTOR(B);
	P_FINISH;

	*(FVector*)Result = (*A += B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 95, execAddEqual_VectorVector );

void UObject::execSubtractEqual_VectorVector( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSubtractEqual_VectorVector);

	P_GET_VECTOR_REF(A);
	P_GET_VECTOR(B);
	P_FINISH;

	*(FVector*)Result = (*A -= B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 96, execSubtractEqual_VectorVector );

void UObject::execVSize( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execVSize);

	P_GET_VECTOR(A);
	P_FINISH;

	*(FLOAT*)Result = A.Size();

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 97, execVSize );

void UObject::execNormal( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNormal);

	P_GET_VECTOR(A);
	P_FINISH;

	*(FVector*)Result = A.SafeNormal();

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 0x80 + 98, execNormal );

void UObject::execInvert( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execInvert);

	P_GET_VECTOR_REF(X);
	P_GET_VECTOR_REF(Y);
	P_GET_VECTOR_REF(Z);
	P_FINISH;

	FCoords Temp = FCoords( FVector(0,0,0), *X, *Y, *Z ).Inverse();
	*X           = Temp.XAxis;
	*Y           = Temp.YAxis;
	*Z           = Temp.ZAxis;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 0x80 + 99, execInvert );

void UObject::execVRand( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execVRand);
	P_FINISH;
	*((FVector*)Result) = VRand();
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 0x80 + 124, execVRand );

void UObject::execRotRand( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execRotRand);
	P_GET_UBOOL_OPTX(bRoll, 0);
	P_FINISH;

	FRotator RRot;
	RRot.Yaw = ((2 * appRand()) % 65535);
	RRot.Pitch = ((2 * appRand()) % 65535);
	if ( bRoll )
		RRot.Roll = ((2 * appRand()) % 65535);
	else
		RRot.Roll = 0;
	*((FRotator*)Result) = RRot;
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 320, execRotRand );

void UObject::execMirrorVectorByNormal( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMirrorVectorByNormal);

	P_GET_VECTOR(A);
	P_GET_VECTOR(B);
	P_FINISH;

	B = B.SafeNormal();
	*(FVector*)Result = A - 2.f * B * (B | A);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 300, execMirrorVectorByNormal );

//////////////////////////////////////
// Rotation operators and functions //
//////////////////////////////////////

void UObject::execEqualEqual_RotatorRotator( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execEqualEqual_RotatorRotator);

	P_GET_ROTATOR(A);
	P_GET_ROTATOR(B);
	P_FINISH;

	*(DWORD*)Result = A.Pitch==B.Pitch && A.Yaw==B.Yaw && A.Roll==B.Roll;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 14, execEqualEqual_RotatorRotator );

void UObject::execNotEqual_RotatorRotator( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNotEqual_RotatorRotator);

	P_GET_ROTATOR(A);
	P_GET_ROTATOR(B);
	P_FINISH;

	*(DWORD*)Result = A.Pitch!=B.Pitch || A.Yaw!=B.Yaw || A.Roll!=B.Roll;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 0x80 + 75, execNotEqual_RotatorRotator );

void UObject::execMultiply_RotatorFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMultiply_RotatorFloat);

	P_GET_ROTATOR(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FRotator*)Result = A * B;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 287, execMultiply_RotatorFloat );

void UObject::execMultiply_FloatRotator( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMultiply_FloatRotator);

	P_GET_FLOAT(A);
	P_GET_ROTATOR(B);
	P_FINISH;

	*(FRotator*)Result = B * A;

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 288, execMultiply_FloatRotator );

void UObject::execDivide_RotatorFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDivide_RotatorFloat);

	P_GET_ROTATOR(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FRotator*)Result = A * (1.f/B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 289, execDivide_RotatorFloat );

void UObject::execMultiplyEqual_RotatorFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMultiplyEqual_RotatorFloat);

	P_GET_ROTATOR_REF(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FRotator*)Result = (*A *= B);

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 290, execMultiplyEqual_RotatorFloat );

void UObject::execDivideEqual_RotatorFloat( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDivideEqual_RotatorFloat);

	P_GET_ROTATOR_REF(A);
	P_GET_FLOAT(B);
	P_FINISH;

	*(FRotator*)Result = (*A *= (1.f/B));

	unguardSlow;
}	
IMPLEMENT_FUNCTION( UObject, 291, execDivideEqual_RotatorFloat );

void UObject::execAdd_RotatorRotator( FFrame& Stack, RESULT_DECL )
{
	guardSlow(UObject::execAdd_RotatorRotator);

	P_GET_ROTATOR(A);
	P_GET_ROTATOR(B);
	P_FINISH;

	*(FRotator*)Result = A + B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 316, execAdd_RotatorRotator );

void UObject::execSubtract_RotatorRotator( FFrame& Stack, RESULT_DECL )
{
	guardSlow(UObject::execSubtract_RotatorRotator);

	P_GET_ROTATOR(A);
	P_GET_ROTATOR(B);
	P_FINISH;

	*(FRotator*)Result = A - B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 317, execSubtract_RotatorRotator );

void UObject::execAddEqual_RotatorRotator( FFrame& Stack, RESULT_DECL )
{
	guardSlow(UObject::execAddEqual_RotatorRotator);

	P_GET_ROTATOR_REF(A);
	P_GET_ROTATOR(B);
	P_FINISH;

	*(FRotator*)Result = (*A += B);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 318, execAddEqual_RotatorRotator );

void UObject::execSubtractEqual_RotatorRotator( FFrame& Stack, RESULT_DECL )
{
	guardSlow(UObject::execSubtractEqual_RotatorRotator);

	P_GET_ROTATOR_REF(A);
	P_GET_ROTATOR(B);
	P_FINISH;

	*(FRotator*)Result = (*A -= B);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 319, execSubtractEqual_RotatorRotator );

void UObject::execGetAxes( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGetAxes);

	P_GET_ROTATOR(A);
	P_GET_VECTOR_REF(X);
	P_GET_VECTOR_REF(Y);
	P_GET_VECTOR_REF(Z);
	P_FINISH;

	FCoords Coords = GMath.UnitCoords / A;
	*X = Coords.XAxis;
	*Y = Coords.YAxis;
	*Z = Coords.ZAxis;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 0x80 + 101, execGetAxes );

void UObject::execGetUnAxes( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGetUnAxes);

	P_GET_ROTATOR(A);
	P_GET_VECTOR_REF(X);
	P_GET_VECTOR_REF(Y);
	P_GET_VECTOR_REF(Z);
	P_FINISH;

	FCoords Coords = GMath.UnitCoords * A;
	*X = Coords.XAxis;
	*Y = Coords.YAxis;
	*Z = Coords.ZAxis;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 0x80 + 102, execGetUnAxes );

void UObject::execOrthoRotation( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execOrthoRotation);

	P_GET_VECTOR(X);
	P_GET_VECTOR(Y);
	P_GET_VECTOR(Z);
	P_FINISH;

	FCoords Coords( FVector(0,0,0), X, Y, Z );
	*(FRotator*)Result = Coords.OrthoRotation();

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execOrthoRotation );

void UObject::execNormalize( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNormalize);

	P_GET_ROTATOR(Rot);
	P_FINISH;

	Rot.Pitch = Rot.Pitch & 0xFFFF; if( Rot.Pitch > 32767 ) Rot.Pitch -= 0x10000;
	Rot.Roll  = Rot.Roll  & 0xFFFF; if( Rot.Roll  > 32767 )	Rot.Roll  -= 0x10000;
	Rot.Yaw   = Rot.Yaw   & 0xFFFF; if( Rot.Yaw   > 32767 )	Rot.Yaw   -= 0x10000;
	*(FRotator*)Result = Rot;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execNormalize );

void UObject::execClockwiseFrom_IntInt( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execClockwiseFrom_IntInt);

	P_GET_INT(IntA);
	P_GET_INT(IntB);
	P_FINISH;

	IntA = IntA & 0xFFFF;
	IntB = IntB & 0xFFFF;

	*(DWORD*)Result = ( Abs(IntA - IntB) > 32768 ) ? ( IntA < IntB ) : ( IntA > IntB );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execClockwiseFrom_IntInt );

////////////////////////////////////
// InterpCurve functions          //
////////////////////////////////////

void UObject::execInterpCurveEval( FFrame& Stack, RESULT_DECL )
{
	guard(UObject::execInterpCurveEval);

	P_GET_STRUCT(FInterpCurveInit, curve); // We use a FInterpCurveInit, because we want to initialise it before copying into it.
	P_GET_FLOAT(input);
	P_FINISH;

	*(FLOAT*)Result = curve.Eval(input);

	unguard;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execInterpCurveEval);

void UObject::execInterpCurveGetInputDomain( FFrame& Stack, RESULT_DECL )
{
	guard(UObject::execInterpCurveGetInputDomain);

	P_GET_STRUCT(FInterpCurveInit, curve);
	P_GET_FLOAT_REF(min);
	P_GET_FLOAT_REF(max);
	P_FINISH;

	if(curve.Points.Num() < 2)
	{
		*min = 0.f;
		*max = 0.f;
		return;
	}

	*min = curve.Points(0).InVal;
	*max = curve.Points(0).InVal;

	for(INT i=1; i<curve.Points.Num(); i++)
	{
		*min = Min(*min, curve.Points(i).InVal);
		*max = Max(*max, curve.Points(i).InVal);
	}

	unguard;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execInterpCurveGetInputDomain);

void UObject::execInterpCurveGetOutputRange( FFrame& Stack, RESULT_DECL )
{
	guard(UObject::execInterpCurveGetOutputRange);

	P_GET_STRUCT(FInterpCurveInit, curve);
	P_GET_FLOAT_REF(min);
	P_GET_FLOAT_REF(max);
	P_FINISH;

	if(curve.Points.Num() < 2)
	{
		*min = 0.f;
		*max = 0.f;
		return;
	}

	*min = curve.Points(0).OutVal;
	*max = curve.Points(0).OutVal;

	for(INT i=1; i<curve.Points.Num(); i++)
	{
		*min = Min(*min, curve.Points(i).OutVal);
		*max = Max(*max, curve.Points(i).OutVal);
	}

	unguard;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execInterpCurveGetOutputRange);

////////////////////////////////////
// Quaternion functions           //
////////////////////////////////////

void UObject::execQuatProduct( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execQuatProduct);

	P_GET_STRUCT(FQuat, A);
	P_GET_STRUCT(FQuat, B);
	P_FINISH;

	*(FQuat*)Result = A * B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execQuatProduct);

void UObject::execQuatInvert( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execQuatInvert);

	P_GET_STRUCT(FQuat, A);
	P_FINISH;

	FQuat invA(-A.X, -A.Y, -A.Z, A.W);
	*(FQuat*)Result = invA;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execQuatInvert);

void UObject::execQuatRotateVector( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execQuatRotateVector);

	P_GET_STRUCT(FQuat, A);
	P_GET_VECTOR(B);
	P_FINISH;

	*(FVector*)Result = A.RotateVector(B);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execQuatRotateVector);

// Generate the 'smallest' (geodesic) rotation between these two vectors.
void UObject::execQuatFindBetween( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execQuatFindBetween);

	P_GET_VECTOR(A);
	P_GET_VECTOR(B);
	P_FINISH;

	FVector cross = A ^ B;
	FLOAT crossMag = cross.Size();

	// If these vectors are basically parallel - just return identity quaternion (ie no rotation).
	if(crossMag < KINDA_SMALL_NUMBER)
	{
		*(FQuat*)Result = FQuat(0, 0, 0, 1);
		return;
	}

	FLOAT angle = appAsin(crossMag);

	FLOAT dot = A | B;
	if(dot < 0.f)
		angle = PI - angle;

	FLOAT sinHalfAng = appSin(0.5f * angle);
	FLOAT cosHalfAng = appCos(0.5f * angle);
	FVector axis = cross / crossMag;

	*(FQuat*)Result = FQuat(
		sinHalfAng * axis.X,
		sinHalfAng * axis.Y,
		sinHalfAng * axis.Z,
		cosHalfAng );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execQuatFindBetween);

void UObject::execQuatFromAxisAndAngle( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execQuatFromAxisAndAngle);

	P_GET_VECTOR(Axis);
	P_GET_FLOAT(Angle);
	P_FINISH;

	FLOAT sinHalfAng = appSin(0.5f * Angle);
	FLOAT cosHalfAng = appCos(0.5f * Angle);
	FVector normAxis = Axis.SafeNormal();

	*(FQuat*)Result = FQuat(
		sinHalfAng * normAxis.X,
		sinHalfAng * normAxis.Y,
		sinHalfAng * normAxis.Z,
		cosHalfAng );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execQuatFromAxisAndAngle);

void UObject::execQuatFromRotator( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execQuatFromRotator);

	P_GET_ROTATOR(A);
	P_FINISH;

	FCoords C = GMath.UnitCoords / A;

	*(FQuat*)Result = FCoordsQuaternion(C);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execQuatFromRotator);

void UObject::execQuatToRotator( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execQuatToRotator);

	P_GET_STRUCT(FQuat, A);
	P_FINISH;

	FCoords C = FQuaternionCoords(A);

	*(FRotator*)Result = C.OrthoRotation();

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execQuatToRotator);

void UObject::execQuatSlerp( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execQuatSlerp);

	P_GET_STRUCT(FQuat, A);
	P_GET_STRUCT(FQuat, B);
	P_GET_FLOAT(Slerp);
	P_FINISH;

	*(FQuat*)Result = SlerpQuat(A, B, Slerp);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execQuatSlerp);

////////////////////////////////////
// Str operators and functions //
////////////////////////////////////

void UObject::execEatString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execEatString);

	// Call function returning a string or a dynamic array, then discard the result.
	UStruct* Node = Stack.Node;
	INT At = Stack.Code - 1 - Node->Script.GetTypedData();
	FString String;
	Stack.Step( this, &String );
	if( ((FArray*)&String)->GetData() )
		if( UField** Found = Node->ScriptFields.Find( GStatementKey(At) ) )
			((UArrayProperty*)*Found)->DestroyValue( &String );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_EatString, execEatString );

void UObject::execConcat_StringString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execConcat_StringString);

	P_GET_STR(A);
	P_GET_STR(B);
	P_FINISH;

	*(FString*)Result = (A+B);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 112, execConcat_StringString );

void UObject::execConcatEqual_StringString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execConcatEqual_StringString);

	P_GET_STR_REF(A);
	P_GET_STR(B);
	P_FINISH;

	*(FString*)Result = ( *(A) += B );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 322, execConcatEqual_StringString );

void UObject::execAt_StringString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAt_StringString);

	P_GET_STR(A);
	P_GET_STR(B);
	P_FINISH;

	*(FString*)Result = (A+TEXT(" ")+B);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 168, execAt_StringString );

void UObject::execAtEqual_StringString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAtEqual_StringString);

	P_GET_STR_REF(A);
	P_GET_STR(B);
	P_FINISH;

	*(FString*)Result = (*(A) += FString::Printf(TEXT(" %s"), *B));

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 323, execAtEqual_StringString );

void UObject::execLess_StringString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLess_StringString);

	P_GET_STR(A);
	P_GET_STR(B);
	P_FINISH;

	*(DWORD*)Result = appStrcmp(*A,*B)<0;;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 115, execLess_StringString );

void UObject::execGreater_StringString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGreater_StringString);

	P_GET_STR(A);
	P_GET_STR(B);
	P_FINISH;

	*(DWORD*)Result = appStrcmp(*A,*B)>0;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 116, execGreater_StringString );

void UObject::execLessEqual_StringString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLessEqual_StringString);

	P_GET_STR(A);
	P_GET_STR(B);
	P_FINISH;

	*(DWORD*)Result = appStrcmp(*A,*B)<=0;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 120, execLessEqual_StringString );

void UObject::execGreaterEqual_StringString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGreaterEqual_StringString);

	P_GET_STR(A);
	P_GET_STR(B);
	P_FINISH;

	*(DWORD*)Result = appStrcmp(*A,*B)>=0;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 121, execGreaterEqual_StringString );

void UObject::execEqualEqual_StringString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execEqualEqual_StringString);

	P_GET_STR(A);
	P_GET_STR(B);
	P_FINISH;

	*(DWORD*)Result = appStrcmp(*A,*B)==0;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 122, execEqualEqual_StringString );

void UObject::execNotEqual_StringString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNotEqual_StringString);

	P_GET_STR(A);
	P_GET_STR(B);
	P_FINISH;

	*(DWORD*)Result = appStrcmp(*A,*B)!=0;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 123, execNotEqual_StringString );

void UObject::execComplementEqual_StringString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execComplementEqual_StringString);

	P_GET_STR(A);
	P_GET_STR(B);
	P_FINISH;

	*(DWORD*)Result = appStricmp(*A,*B)==0;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 124, execComplementEqual_StringString );

void UObject::execSubtractEqual_StringString( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSubtractEqual_StringString);

	P_GET_STR_REF(A);
	P_GET_STR(B);
	P_FINISH;

	AT.Empty();
	INT pos = A->InStr(B);
	while (pos != -1)
	{
		AT += A->Left(pos);
		*A = A->Mid(pos + B.Len());
		pos = A->InStr(B);
	}

	if (AT != TEXT("")) *A = (AT + *A);
	*(FString*)Result = *A;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 324, execSubtractEqual_StringString );

void UObject::execLen( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLen);

	P_GET_STR(S);
	P_FINISH;

	*(INT*)Result = S.Len();

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 125, execLen );

void UObject::execInStr( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execInStr);

	P_GET_STR(S);
	P_GET_STR(A);
	P_FINISH;
	*(INT*)Result = S.InStr(A);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 126, execInStr );

void UObject::execMid( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execMid);

	P_GET_STR(A);
	P_GET_INT(I);
	P_GET_INT_OPTX(C,65535);
	P_FINISH;

	*(FString*)Result = A.Mid(I,C);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 127, execMid );

void UObject::execLeft( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLeft);

	P_GET_STR(A);
	P_GET_INT(N);
	P_FINISH;

	*(FString*)Result = A.Left(N);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 128, execLeft );

void UObject::execRight( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execRight);

	P_GET_STR(A);
	P_GET_INT(N);
	P_FINISH;

	*(FString*)Result = A.Right(N);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 234, execRight );

void UObject::execCaps( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execCaps);

	P_GET_STR(A);
	P_FINISH;

	*(FString*)Result = A.Caps();

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 235, execCaps );

// rjp --
void UObject::execLocs( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLocs);

	P_GET_STR(Str);
	P_FINISH;

	*(FString*)Result = Str.Locs();

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 238, execLocs );

void UObject::execStrCmp( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execStrCmp);

	P_GET_STR(S);
	P_GET_STR(T);
	P_GET_INT_OPTX(Count,INDEX_NONE);
	P_GET_UBOOL_OPTX(bCaseSensitive,0);
	P_FINISH;

	if ( bCaseSensitive )
		*(INT*)Result = Count == INDEX_NONE ? appStrcmp(*S,*T) : appStrncmp( *S, *T, Count);
	else 
		*(INT*)Result = Count == INDEX_NONE ? appStricmp(*S,*T) : appStrnicmp( *S, *T, Count );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 200, execStrCmp );

void UObject::execRepl( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execRepl);

	P_GET_STR(Src);
	P_GET_STR(Match);
	P_GET_STR(With);
	P_GET_UBOOL_OPTX( bCaseSensitive, 0 );
	P_FINISH;

	INT i = bCaseSensitive ? Src.InStr( Match ) : Src.Caps().InStr( Match.Caps() );

	FString NewSrc = TEXT("");
	while (i != -1)
	{
		NewSrc += (Src.Left(i) + With);
		Src = Src.Mid( i + Match.Len() );
		i = bCaseSensitive ? Src.InStr(Match) : Src.Caps().InStr( Match.Caps() );
	}

	*(FString*)Result = (NewSrc + Src);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 201, execRepl );

void UObject::execEval( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execEval);

	P_GET_UBOOL(Condition);
	P_GET_STR(ResultIfTrue);
	P_GET_STR(ResultIfFalse);
	P_FINISH;

	if ( Condition )
		*(FString*)Result = ResultIfTrue;
	else *(FString*)Result = ResultIfFalse;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 202, execEval );
// -- rjp

void UObject::execChr( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execChr);

	P_GET_INT(i);
	P_FINISH;

	TCHAR Temp[2];
	Temp[0] = i;
	Temp[1] = 0;
	*(FString*)Result = Temp;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 236, execChr );

void UObject::execAsc( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAsc);

	P_GET_STR(S);
	P_FINISH;

	*(INT*)Result = **S;	

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 237, execAsc );

void UObject::execDivide( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDivideString);

	P_GET_STR(Src);
	P_GET_STR(Divider);
	P_GET_STR_REF(LeftPart);
	P_GET_STR_REF(RightPart);
	P_FINISH;

	*(DWORD*) Result = Src.Split(Divider, LeftPart, RightPart);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 239, execDivide);

void UObject::execSplit( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSplit);
	P_GET_STR(Src);
	P_GET_STR(Divider);
	P_GET_TARRAY_REF(Parts, FString);
	P_FINISH;

	Parts->Empty();
	*(INT*) Result = Src.ParseIntoArray(*Divider, Parts);

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 240, execSplit);


/////////////////////////////////////////
// Native name operators and functions //
/////////////////////////////////////////

void UObject::execEqualEqual_NameName( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execEqualEqual_NameName);

	P_GET_NAME(A);
	P_GET_NAME(B);
	P_FINISH;

	*(DWORD*)Result = A == B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 254, execEqualEqual_NameName );

void UObject::execNotEqual_NameName( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNotEqual_NameName);

	P_GET_NAME(A);
	P_GET_NAME(B);
	P_FINISH;

	*(DWORD*)Result = A != B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 255, execNotEqual_NameName );

////////////////////////////////////
// Object operators and functions //
////////////////////////////////////

void UObject::execEqualEqual_ObjectObject( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execEqualEqual_ObjectObject);

	P_GET_OBJECT(UObject,A);
	P_GET_OBJECT(UObject,B);
	P_FINISH;

    // amb --- Object is invalid if bdeleteme is set
    if (A && A->IsPendingKill())
        A = NULL;
    
    if (B && B->IsPendingKill())
        B = NULL;
    // --- amb
	*(DWORD*)Result = A == B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 114, execEqualEqual_ObjectObject );

void UObject::execNotEqual_ObjectObject( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNotEqual_ObjectObject);

	P_GET_OBJECT(UObject,A);
	P_GET_OBJECT(UObject,B);
	P_FINISH;

    // amb --- Object is invalid if bdeleteme is set
    if (A && A->IsPendingKill())
        A = NULL;
    
    if (B && B->IsPendingKill())
        B = NULL;
    // --- amb

	*(DWORD*)Result = A != B;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 119, execNotEqual_ObjectObject );

/////////////////////////////
// Log and error functions //
/////////////////////////////

// Characters a server's script may add to the log, the rest is dropped.
static UBOOL SandboxMayLog( const FString& S )
{
	static FBudget Budget( 4000.f, 1000.f );
	return !GSandboxDepth || Budget.Take( S.Len() );
}

void UObject::execLog( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLog);

	P_GET_STR(S);
	P_GET_NAME_OPTX(N,NAME_ScriptLog);
	P_FINISH;
	if( !SandboxMayLog(S) )
		return;

	INT len = 960 - appStrlen(*N);  // Account for colon, space, and \n
	for (; S.Len() >= len; S = S.Mid(len) )
		debugf( (EName)N.GetIndex(), TEXT("%s"), *S.Left(len) );
	debugf( (EName)N.GetIndex(), TEXT("%s%s"), StopWatchTimer != 0.f ? *FString::Printf(TEXT("%lf: "), (DOUBLE)(StopWatchTimer+appCycles()) * GSecondsPerCycle * 1000.f) : TEXT(""), *S );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 231, execLog );

void UObject::execWarn( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execWarn);

	P_GET_STR(S);
	P_FINISH;
	if( !SandboxMayLog(S) )
		return;

    Stack.Logf( NAME_Warning, TEXT("%s"), *S ); // gam

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 232, execWarn );

void UObject::execLocalize( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execLocalize);

	P_GET_STR(SectionName);
	P_GET_STR(KeyName);
	P_GET_STR(PackageName);
	P_FINISH;

	*(FString*)Result = Localize( *SectionName, *KeyName, *PackageName );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execLocalize );

//////////////////
// High natives //
//////////////////

#define HIGH_NATIVE(n) \
void UObject::execHighNative##n( FFrame& Stack, RESULT_DECL ) \
{ \
	guardexecSlow(UObject::execHighNative##n); \
	INT iNative = n*0x100 + *Stack.Code++; \
	if( iNative<0x100 ) \
		(this->*GNatives[iNative])( Stack, Result ); \
	else if( NativeAllowed(this,iNative) ) \
		(this->*GRawNatives[iNative])( Stack, Result ); \
	else \
		Stack.Logf( NAME_Critical, TEXT("Native %i called on %s"), iNative, GetFullName() ); \
	unguardSlow; \
} \
IMPLEMENT_FUNCTION( UObject, 0x60 + n, execHighNative##n );

HIGH_NATIVE(0);
HIGH_NATIVE(1);
HIGH_NATIVE(2);
HIGH_NATIVE(3);
HIGH_NATIVE(4);
HIGH_NATIVE(5);
HIGH_NATIVE(6);
HIGH_NATIVE(7);
HIGH_NATIVE(8);
HIGH_NATIVE(9);
HIGH_NATIVE(10);
HIGH_NATIVE(11);
HIGH_NATIVE(12);
HIGH_NATIVE(13);
HIGH_NATIVE(14);
HIGH_NATIVE(15);
#undef HIGH_NATIVE

/////////////////////////
// Object construction //
/////////////////////////

void UObject::execNew( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execNew);

	// Get parameters.
	P_GET_OBJECT_OPTX(UObject,Outer,NULL);
	P_GET_STR_OPTX(Name,TEXT(""));
	P_GET_INT_OPTX(Flags,0);
	P_GET_OBJECT_OPTX(UClass,Cls,NULL);

	// Validate parameters.
	if( Flags & ~RF_ScriptMask )
        Stack.Logf( NAME_Error, TEXT("new: Flags %08X not allowed"), Flags & ~RF_ScriptMask ); // gam

	// Construct new object.
	if( !Outer )
		Outer = GetTransientPackage();
	UObject* obj = StaticConstructObject( Cls, Outer, Name.Len()?FName(*Name):NAME_None, Flags&RF_ScriptMask, NULL, &Stack );
    *(UObject**)Result = obj;

    // amb ---
    if (obj)
        obj->eventCreated(); 
    // --- amb

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_New, execNew );

/////////////////////////////
// Class related functions //
/////////////////////////////

void UObject::execClassIsChildOf( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execClassIsChildOf);

	P_GET_OBJECT(UClass,K);
	P_GET_OBJECT(UClass,C);
	P_FINISH;

	*(DWORD*)Result = (C && K) ? K->IsChildOf(C) : 0;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 258, execClassIsChildOf );

///////////////////////////////
// State and label functions //
///////////////////////////////

void UObject::execGotoState( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGotoState);

	// Get parameters.
	FName CurrentStateName = (StateFrame && StateFrame->StateNode!=Class) ? StateFrame->StateNode->GetFName() : FName(NAME_None);
	P_GET_NAME_OPTX( S, CurrentStateName );
	P_GET_NAME_OPTX( L, NAME_None );
	P_FINISH;

    // gam ---
    if( S == GetClass()->GetFName() )
        S = NAME_None;
    // --- gam

	// Go to the state.
	EGotoState Result = GOTOSTATE_Success;
	if( S!=CurrentStateName )
		Result = GotoState( S );

	// Handle success.
	if( Result==GOTOSTATE_Success )
	{
		// Now go to the label.
		if( !GotoLabel( L==NAME_None ? FName(NAME_Begin) : L ) && L!=NAME_None )
			Stack.Logf( NAME_Error, TEXT("GotoState (%s %s): Label not found"), *S, *L );
	}
	else if( Result==GOTOSTATE_NotFound )
	{
		// Warning.
		if( S!=NAME_None && S!=NAME_Auto )
            Stack.Logf( NAME_Error, TEXT("GotoState (%s %s): State not found"), *S, *L ); // gam
		else if ( S==NAME_None && GDebugger )
			GDebugger->DebugInfo(this, &Stack,DI_PrevStackState,0,0);
	}
	else
	{
		// Safely preempted by another GotoState.
	}
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 113, execGotoState );

void UObject::execEnable( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execEnable);

	P_GET_NAME(N);
	if( N.GetIndex()>=NAME_PROBEMIN && N.GetIndex()<NAME_PROBEMAX && StateFrame )
	{
		QWORD BaseProbeMask = (GetStateFrame()->StateNode->ProbeMask | GetClass()->ProbeMask) & GetStateFrame()->StateNode->IgnoreMask;
		GetStateFrame()->ProbeMask |= (BaseProbeMask & ((QWORD)1<<(N.GetIndex()-NAME_PROBEMIN)));
	}
    else Stack.Logf( NAME_Error, TEXT("Enable: '%s' is not a probe function"), *N ); // gam
	P_FINISH;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 117, execEnable );

void UObject::execDisable( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDiable);

	P_GET_NAME(N);
	P_FINISH;

	if( N.GetIndex()>=NAME_PROBEMIN && N.GetIndex()<NAME_PROBEMAX && StateFrame )
		GetStateFrame()->ProbeMask &= ~((QWORD)1<<(N.GetIndex()-NAME_PROBEMIN));
	else
        Stack.Logf( NAME_Error, TEXT("Enable: '%s' is not a probe function"), *N ); // gam

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 118, execDisable );

///////////////////
// Property text //
///////////////////

void UObject::execGetPropertyText( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGetPropertyText);

	P_GET_STR(PropName);
	P_FINISH;

	UProperty* Property=FindField<UProperty>( Class, *PropName );
	if( Property && (Property->GetFlags() & RF_Public) )
	{
		FString Temp;
        for( INT i=0; i<Property->ArrayDim; i++ )
        {
		    Property->ExportText( i, Temp, (BYTE*)this, (BYTE*)this, PPF_Localized );
            if( i > 0 )
                *(FString*)Result += TEXT(",");
            *(FString*)Result += Temp;
        }
	}
	else *(FString*)Result = TEXT("");

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execGetPropertyText );

void UObject::execSetPropertyText( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execSetPropertyText);

	P_GET_STR(PropName);
	P_GET_STR(PropValue);
	P_FINISH;

	UProperty* Property=FindField<UProperty>( Class, *PropName );
	if
	(	(Property)
	&&	(Property->GetFlags() & RF_Public)
	&&	!(Property->PropertyFlags & CPF_Const)
	&&	Property->IsTextWritable() )
    {
		Property->ImportText( *PropValue, (BYTE*)this + Property->Offset, PPF_Localized );
		GTaintWrite( this, Property );
        *(DWORD*)Result = 1; //amb: return success
    }
    else
        *(DWORD*)Result = 0; //amb: return failure

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execSetPropertyText );

void UObject::execSaveConfig( FFrame& Stack, RESULT_DECL )
{
	guard(UObject::execSaveConfig);
	P_FINISH;
	SaveConfig();
	unguard;
}
IMPLEMENT_FUNCTION( UObject, 536, execSaveConfig);

void UObject::execStaticSaveConfig( FFrame& Stack, RESULT_DECL )
{
	guard(UObject::execStaticSaveConfig);
	P_FINISH;
	Class->GetDefaultObject()->SaveConfig();
	unguard;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execStaticSaveConfig);

void UObject::execResetConfig( FFrame& Stack, RESULT_DECL )
{
	guard(UObject::execResetConfig);
	P_GET_STR_OPTX( PropName, TEXT("") );	// rjp
	P_FINISH;
	ResetConfig(GetClass(), *PropName);
	unguard;
}
IMPLEMENT_FUNCTION( UObject, 543, execResetConfig);

// rjp --
void UObject::execClearConfig( FFrame& Stack, RESULT_DECL)
{
	guard(UObject::execClearConfig);
	P_GET_STR_OPTX(PropName, TEXT(""));
	P_FINISH;
	ClearConfig(GetClass(), *PropName);
	unguard;
}
IMPLEMENT_FUNCTION( UObject, 537, execClearConfig);

void UObject::execStaticClearConfig( FFrame& Stack, RESULT_DECL )
{
	guard(UObject::execClearConfig);
	P_GET_STR_OPTX(PropName, TEXT(""));
	P_FINISH;

	Class->GetDefaultObject()->ClearConfig( Class, *PropName );
	unguard;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execStaticClearConfig );
// -- rjp

void UObject::execGetPerObjectNames( FFrame& Stack, RESULT_DECL )
{
	guard(UObject::execGetPerObjectNames)

	P_GET_STR(Filename);
	P_GET_STR_OPTX(BaseClass,Class->GetName());
	P_GET_INT_OPTX(MaxResults,1024);
	P_FINISH;

	TArray<FString>* Sections = (TArray<FString>*)Result;
	// A path would load any file as an ini, as config names that script picks are only bare names.
	if( !appIsBareFileName(*Filename) )
		return;
	GConfig->GetSectionNames(*Sections, Filename != TEXT("") ? *Filename : NULL);
	// A server's script sees its own saved objects too, and not those it cleared.
	if( GSandboxDepth )
	{
		FString Own = GSandboxIni( *Filename );
		TArray<FString> OwnSections;
		GConfig->GetSectionNames( OwnSections, *Own );
		for( INT i=0; i<OwnSections.Num(); i++ )
		{
			TMultiMap<FString,FString>* Sec = GConfig->GetSectionPrivate( *OwnSections(i), 0, 1, *Own );
			INT Index = Sections->FindItemIndex( OwnSections(i) );
			if( Sec && !TMultiMap<FString,FString>::TIterator(*Sec) )
			{
				if( Index!=INDEX_NONE )
					Sections->Remove( Index );
			}
			else if( Index==INDEX_NONE )
				new(*Sections)FString( OwnSections(i) );
		}
	}

	//find and remove any sections that reference a package (and thus aren't data for a perobjectconfig object)
	INT pos = INDEX_NONE;
	FString Section, ObjClass;

	for ( INT i = Sections->Num() - 1; i >= 0; i-- )
	{
		Section = (*Sections)(i);
		pos = Section.InStr(TEXT("."));
		if ( pos != INDEX_NONE && GFileManager->FileSize( *(Section.Left(pos) + TEXT(".u")) ) > 0 )
		{
			Sections->Remove(i);
			continue;
		}

		if ( BaseClass != TEXT("") )
		{
			if ( !Section.Split(TEXT(" "), &(*Sections)(i), &ObjClass) )
			{
				Sections->Remove(i);
				continue;
			}

			if ( ObjClass != BaseClass )
				Sections->Remove(i);
		}
	}

	if ( Sections->Num() > MaxResults )
		Sections->Remove(MaxResults, Sections->Num() - MaxResults);

	unguard;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execGetPerObjectNames );

void UObject::execGetEnum( FFrame& Stack, RESULT_DECL )
{
	guard(UObject::execGetEnum);

	P_GET_OBJECT(UObject,E);
	P_GET_INT(i);
	P_FINISH;

	*(FName*)Result = NAME_None;
	if( Cast<UEnum>(E) && i>=0 && i<Cast<UEnum>(E)->Names.Num() )
		*(FName*)Result = Cast<UEnum>(E)->Names(i);

	unguard;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execGetEnum);

void UObject::execDynamicLoadObject( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execDynamicLoadObject);

	P_GET_STR(Name);
	P_GET_OBJECT(UClass,Class);
	P_GET_UBOOL_OPTX(bMayFail,0);
	P_FINISH;
	if ( !Class )
	{
		debugf(TEXT("WARNING - DynamicLoadObject() called with no object class!"));
		*(UObject**)Result = NULL;
	}
	else
		*(UObject**)Result = StaticLoadObject( Class, NULL, *Name, NULL, LOAD_NoWarn | (bMayFail?LOAD_Quiet:0), NULL );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execDynamicLoadObject );

void UObject::execFindObject( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execFindObject);

	P_GET_STR(Name);
	P_GET_OBJECT(UClass,Class);
	P_FINISH;

	*(UObject**)Result = StaticFindObject( Class, NULL, *Name );

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execFindObject );

void UObject::execIsInState( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execIsInState);

	P_GET_NAME(StateName);
	P_FINISH;

	if( StateFrame )
		for( UState* Test=StateFrame->StateNode; Test; Test=Test->GetSuperState() )
			if( Test->GetFName()==StateName )
				{*(DWORD*)Result=1; return;}
	*(DWORD*)Result = 0;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 281, execIsInState );

void UObject::execGetStateName( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execGetStateName);
	P_FINISH;
	*(FName*)Result = (StateFrame && StateFrame->StateNode) ? StateFrame->StateNode->GetFName() : FName(NAME_None);
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 284, execGetStateName );

void UObject::execIsA( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execIsA);

	P_GET_NAME(ClassName);
	P_FINISH;

	UClass* TempClass;
	for( TempClass=GetClass(); TempClass; TempClass=TempClass->GetSuperClass() )
		if( TempClass->GetFName() == ClassName )
			break;
	*(DWORD*)Result = (TempClass!=NULL);

	unguardSlow;
}
IMPLEMENT_FUNCTION(UObject,303,execIsA);

/*-----------------------------------------------------------------------------
	Native iterator functions.
-----------------------------------------------------------------------------*/

CORE_API FFrame* GIteratorFrame = NULL;

// When the iterator's context is None the native never reads the end offset, so skip it and the loop here instead
// of running the offset bytes as code. The frame tells this foreach from one the context expression ran. Some
// compilers make the context skip pass the whole loop, which leaves the code right after the loop's end token.
void UObject::execIterator( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execIterator);
	GIteratorFrame = NULL;
	Stack.Step( Stack.Object, NULL );
	if( GIteratorFrame!=&Stack )
	{
		TArray<BYTE>& Script = Stack.Node->Script;
		INT Pos = Stack.Code - Script.GetTypedData();
		if( Script(Pos-1)!=EX_IteratorPop )
		{
			INT End = Pos+2<=Script.Num() ? Stack.ReadWord() : MAXINT;
			if( End>=Script.Num()-1 )
				Stack.Logf( NAME_Critical, TEXT("Iterator end %i is outside the script"), End );
			else
				Stack.Code = &Script( End + 1 );
		}
	}
	GIteratorFrame = NULL;
	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, EX_Iterator, execIterator );

// amb ---
// Retail scripts must not see the fix package, they would treat its objects as foreign.
static UBOOL IsInFixPackage( UObject* Obj )
{
	static FName FixPackage( TEXT("GUI2K4Fix") );
	while( Obj->GetOuter() )
		Obj = Obj->GetOuter();
	return Obj->GetFName() == FixPackage;
}

void UObject::execAllObjects( FFrame& Stack, RESULT_DECL )
{
	guardexecSlow(UObject::execAllObjects);

	// Get the parms.
	P_GET_OBJECT(UClass,objClass);
	P_GET_OBJECT_OUT(UObject,obj,OutClass);
	P_FINISH;

	objClass = GOutClass( objClass, OutClass );
    TObjectIterator<UObject> It;

	PRE_ITERATOR;
		// Fetch next object in the iteration.
		*obj = NULL;
        while (It && *obj==NULL)
        {
            if (It->IsA(objClass) && !It->IsPendingKill() && !IsInFixPackage(*It) && !IsInFixPackage(It->GetClass()))
            {
                *obj = *It;
            }
            ++It;
        }
		if( *obj == NULL )
		{
			Stack.Code = &Stack.Node->Script(wEndOffset + 1);
			break;
		}
	POST_ITERATOR;

	unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 197, execAllObjects );
// --- amb

/*-----------------------------------------------------------------------------
    Platform detection functions for script code.
-----------------------------------------------------------------------------*/

// amb --- hacky hack

void UObject::execStopWatch( FFrame& Stack, RESULT_DECL )
{
    guardexecSlow(UObject::execStopWatch);
    P_GET_UBOOL_OPTX(bStop,0);
    P_FINISH;

    if (bStop)
    {
		unclock(StopWatchTimer);
        debugf(TEXT("Time=%lf ms"), (DOUBLE)(StopWatchTimer * GSecondsPerCycle * 1000.f));
        StopWatchTimer = 0.0;
    }
    else clock(StopWatchTimer);

    unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, 535, execStopWatch );
// --- amb

// Script still declares this native, consoles are no longer supported.
void UObject::execIsOnConsole( FFrame& Stack, RESULT_DECL )
{
    guardexecSlow(UObject::execIsOnConsole);
    P_FINISH;
    *(UBOOL*)Result = 0;
    unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execIsOnConsole );

void UObject::execPlatformIsMacOS( FFrame& Stack, RESULT_DECL )
{
    guardexecSlow(UObject::execPlatformIsMacOS);
    P_FINISH;
    
    *(UBOOL*)Result = 0;

    unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execPlatformIsMacOS );

void UObject::execPlatformIsUnix( FFrame& Stack, RESULT_DECL )
{
    guardexecSlow(UObject::execPlatformIsUnix);
    P_FINISH;
    
    #if __UNIX__
    *(UBOOL*)Result = 1;
    #else
    *(UBOOL*)Result = 0;
    #endif

    unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execPlatformIsUnix );

void UObject::execPlatformIsWindows( FFrame& Stack, RESULT_DECL )
{
    guardexecSlow(UObject::execPlatformIsWindows);
    P_FINISH;
    
    #if _WIN32
    *(UBOOL*)Result = 1;
    #else
    *(UBOOL*)Result = 0;
    #endif

    unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execPlatformIsWindows );

void UObject::execPlatformIs64Bit( FFrame& Stack, RESULT_DECL )
{
    guardexecSlow(UObject::execPlatformIs64Bit);
    P_FINISH;
    
    #if PLATFORM_64BITS
    *(UBOOL*)Result = 1;
    #else
    *(UBOOL*)Result = 0;
    #endif

    unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execPlatformIs64Bit );


// gam ---
void UObject::execIsSoaking( FFrame& Stack, RESULT_DECL )
{
    guardexecSlow(UObject::execIsSoaking);
    P_FINISH;

	*(UBOOL*)Result = GIsSoaking;
        
    unguardSlow;
}
IMPLEMENT_FUNCTION( UObject, INDEX_NONE, execIsSoaking );
// --- gam

/*-----------------------------------------------------------------------------
	Native registry.
-----------------------------------------------------------------------------*/

//
// Register a native function.
// Warning: Called at startup time, before engine initialization.
//
BYTE CORE_API GRegisterNative( INT iNative, const Native& Func, UClass* (*Class)() )
{
	static int Initialized = 0;
	if( !Initialized )
	{
		Initialized = 1;
		for( int i=0; i<ARRAY_COUNT(GNatives); i++ )
			GNatives[i] = &UObject::execUndefined;
	}
	if( iNative != INDEX_NONE )
	{
		if( iNative<0 || iNative>=ARRAY_COUNT(GNatives) )
			GNativeDuplicate = iNative;
		else
		{
			if( GNatives[iNative]!=&UObject::execUndefined )
				GNativeDuplicate = iNative;
			GNativeClasses[iNative] = Class;
			GRawNatives[iNative] = Func;
			GNatives[iNative] = iNative>=EX_FirstNative && iNative<0x100 ? &UObject::execCheckedNative : Func;
		}
	}
	// Script may bind a numbered native by name too.
	if( GNumNamedNatives<ARRAY_COUNT(GNamedNatives) )
	{
		GNamedNatives[GNumNamedNatives].Func = Func;
		GNamedNatives[GNumNamedNatives++].Class = Class;
	}
	return 0;
}

UClass* GNativeClass( INT iNative )
{
	return iNative>=0 && iNative<EX_Max && GNativeClasses[iNative] ? GNativeClasses[iNative]() : NULL;
}

// The linker may fold natives with identical code into one, so any class registered for it counts.
UBOOL GIsNativeOf( const Native& Func, UClass* Class )
{
	for( INT i=0; i<GNumNamedNatives; i++ )
		if( GNamedNatives[i].Func==Func && Class->IsChildOf(GNamedNatives[i].Class()) )
			return 1;
	return 0;
}

Native GUncheckedNative( INT iNative )
{
	return GRawNatives[iNative];
}

void UObject::execCheckedNative( FFrame& Stack, RESULT_DECL )
{
	INT iNative = Stack.Code[-1];
	if( !NativeAllowed(this,iNative) )
		Stack.Logf( NAME_Critical, TEXT("Native %i called on %s"), iNative, GetFullName() );
	// Object natives take any object, so they no longer need this detour.
	if( GNativeCheck[iNative]==NATIVE_AnyObject )
		GNatives[iNative] = GRawNatives[iNative];
	(this->*GRawNatives[iNative])( Stack, Result );
}

BYTE CORE_API GRegisterCast( INT CastCode, const Native& Func )
{
	static int Initialized = 0;
	if( !Initialized )
	{
		Initialized = 1;
		for( int i=0; i<ARRAY_COUNT(GCasts); i++ )
			GCasts[i] = &UObject::execUndefined;
	}
	if( CastCode != INDEX_NONE )
	{
		if( CastCode<0 || CastCode>=ARRAY_COUNT(GCasts) )
			GCastDuplicate = CastCode;
		else
		{
			if( GCasts[CastCode]!=&UObject::execUndefined )
				GCastDuplicate = CastCode;
			GCasts[CastCode] = Func;
		}
	}
	return 0;
}

/*-----------------------------------------------------------------------------
	Script processing function.
-----------------------------------------------------------------------------*/

//
// Information remembered about an Out parameter.
//
struct FOutParmRec
{
	UProperty* Property;
	BYTE*      PropAddr;
	// The caller's variable, whose class an object coming back has to fit.
	UProperty* Variable;
	UObject*   RootObject;
	UProperty* RootProperty;
};

/**
 * Helper class for call graph profiling. Scoped to correctly deal with multiple return
 * paths.
 */
struct FScopedScriptStats
{
	/** 
	 * Constructor, emiting function pointer to stream.
	 *
	 * @param InFunction	Function about to be called.
	 */
	FScopedScriptStats( UFunction* InFunction )
	{
		if( GScriptCallGraph )
		{
			StartCycles = appCycles();
			Function	= InFunction;
			GScriptCallGraph->EmitFunction( Function );
		}
	}

	/**
	 * Destructor, emiting cycles spent in function call.	
	 */
	~FScopedScriptStats()
	{
		if( GScriptCallGraph )
		{
			DWORD Cycles = appCycles() - StartCycles;
			GScriptCallGraph->EmitCycles( Cycles );
		}
	}

private:
	/** Function associated with callss */
	UFunction*	Function;
	/** Cycle count before function was being called. */
	DWORD		StartCycles;
};

//
// Call a function.
//
void UObject::CallFunction( FFrame& Stack, RESULT_DECL, UFunction* Function )
{
	guardSlow(UObject::CallFunction);
	FScopedScriptStats ScriptStats( Function );
	UFunction* Trailing = GTrailingParms;
	GTrailingParms = NULL;
	// Found it.
	UBOOL SkipIt = 0;
	if( Function->iNative )
	{
		// Call native final function.
		FSandboxScope Sandbox( Function->Downloaded );
		(this->*Function->Func)( Stack, Result );
	}
	else if( Function->FunctionFlags & FUNC_Native )
	{
		// Call native networkable function.
		BYTE Buffer[1024];
		if( !ProcessRemoteFunction( Function, Buffer, &Stack ) )
		{
			// Call regular native function.
			FSandboxScope Sandbox( Function->Downloaded );
			(this->*Function->Func)( Stack, Result );
		}
		else
		{
			// Eat up the remaining parameters in the stream.
			SkipIt = 1;
			goto Temporary;
		}
	}
	else
	{
		// Make new stack frame in the current context.
		Temporary:

        // gam ---
        if( Function->PropertiesSize == 0 ) // No parameters or locals 
        {
            FFrame NewStack( this, Function, 0, NULL );

			if( Trailing )
				SkipArgs( Stack, Trailing, 0 );
            checkSlow (*Stack.Code==EX_EndFunctionParms);
            Stack.Code++;

			// DEBUGGER: Grab the optional EFP debug info
			if ( *Stack.Code == EX_DebugInfo )
				Stack.Step( Stack.Object, NULL );

		// Execute the code.
            if( !SkipIt )
			{
				FSandboxScope Sandbox( Function->Downloaded );
                (this->*Function->Func)( NewStack, Result );
			}
        }
        else // Parameters and/or locals
        {
		BYTE* Frame = (BYTE*)appAlloca(Function->PropertiesSize);
		appMemzero( Frame, Function->PropertiesSize );
		FFrame NewStack( this, Function, 0, Frame );
		FOutParmRec Outs[MAX_FUNC_PARMS], *Out = Outs;
		INT Taken = 0;
		for( UProperty* Property=(UProperty*)Function->Children; *Stack.Code!=EX_EndFunctionParms && (!Trailing || (Property && (Property->PropertyFlags & CPF_Parm))) && IsParm(Stack,Function,Property); Property=(UProperty*)Property->Next, Taken++ )
		{
			GPropAddr = NULL;
			GPropObject = NULL;
			GRootProperty = NULL;

			BYTE* Param = NewStack.Locals + Property->Offset;
			Stack.Step( Stack.Object, Param );
			// The value is copied back to the address the argument left, which a function decided at run time may
			// not have checked to be a variable that holds it. A single parameter may go to an element of an array.
			if( (Property->PropertyFlags & CPF_OutParm) && GPropAddr && GProperty && SameType(GProperty,Property,0,Property->ArrayDim>1) && Out<Outs+MAX_FUNC_PARMS )
			{
				Out->PropAddr = GPropAddr;
				Out->Property = Property;
				Out->Variable = GProperty;
				Out->RootObject = GRootObject;
				Out->RootProperty = GRootProperty;
				Out++;
				if ( GPropObject && GProperty && (GProperty->PropertyFlags & CPF_Net) )
					GPropObject->NetDirty(GProperty);
			}
		}
		if( Trailing )
			SkipArgs( Stack, Trailing, Taken );
		Stack.Code++;

		//DEBUGGER
		// This is necessary until I find a better solution, otherwise, 
		// when the DebugInfo gets read out of the bytecode, it'll be called 
		// AFTER the function returns, which is not useful. This is one of the
		// few places I check for debug information.
		if ( *Stack.Code == EX_DebugInfo )
			Stack.Step( Stack.Object, NULL );

		// Execute the code.
		if( !SkipIt )
		{
			FSandboxScope Sandbox( Function->Downloaded );
			(this->*Function->Func)( NewStack, Result );
		}

		// Copy back outparms. What a server's function hands back is its write.
		FSandboxScope Sandbox( Function->Downloaded );
		while( --Out >= Outs )
		{
			Out->Property->CopyCompleteValue( Out->PropAddr, NewStack.Locals + Out->Property->Offset );
			DropForeignObjects( Out->Variable, Out->PropAddr, Out->Property->ArrayDim );
			GTaintWrite( Out->RootObject, Out->RootProperty );
		}

		// Destruct properties on the stack.
		for( UProperty* Destruct=Function->ConstructorLink; Destruct; Destruct=Destruct->ConstructorLinkNext )
			Destruct->DestroyValue( NewStack.Locals + Destruct->Offset );
	}
        // --- gam
    }

	unguardSlow;
}

void GFreeStatementArray( UStruct* Node, INT At, BYTE* Buffer )
{
	if( UField** Found = Node->ScriptFields.Find( GStatementKey(At) ) )
		((UArrayProperty*)*Found)->DestroyValue( Buffer );
}

//
// Internal function call processing.
//!!might not write anything to Result if singular or proper type isn't returned.
//
void UObject::ProcessInternal( FFrame& Stack, RESULT_DECL )
{
	guardSlow(UObject::ProcessInternal);

	DWORD SingularFlag = ((UFunction*)Stack.Node)->FunctionFlags & FUNC_Singular;
	if
	(	!ProcessRemoteFunction( (UFunction*)Stack.Node, Stack.Locals, NULL )
	&&	IsProbing( Stack.Node->GetFName() )
	&&	!(ObjectFlags & SingularFlag) )
	{
		ObjectFlags |= SingularFlag;
#if DO_GUARD
		if( ++Recurse > RECURSE_LIMIT )
		{
			if ( GDebugger && GDebugger->NotifyInfiniteLoop() )
				Recurse = 0;
			else
			Stack.Logf( NAME_Critical, TEXT("Infinite script recursion (%i calls) detected"), RECURSE_LIMIT );
		}
#endif
		while( *Stack.Code != EX_Return )
			GStepStatement( Stack, Stack.Object );
		Stack.Code++;
		Stack.Step( Stack.Object, Result );
		UProperty* Return = ((UFunction*)Stack.Node)->ObjectReturn;
		if( Result && Return )
			DropForeignObjects( Return, (BYTE*)Result, 1 );

		//DEBUGGER: Necessary for the call stack. Grab an optional 'PREVSTACK' debug info.
		if ( *Stack.Code == EX_DebugInfo )
			Stack.Step( Stack.Object, Result );
		
		ObjectFlags &= ~SingularFlag;
#if DO_GUARD
		--Recurse;
#endif
	}
	unguardSlow;
}

//
// Script processing functions.
//
void UObject::ProcessEvent( UFunction* Function, void* Parms, void* UnusedResult )
{
	TGuard Guard(TEXT("UObject::ProcessEvent"), [&]{ return FString::Printf( TEXT("(%s, %s)"), GetFullName(), Function->GetFullName() ); });

	// Reject.
	if
	(	!GIsScriptable
	||	!IsProbing( Function->GetFName() )
	||	IsPendingKill()
	||	Function->iNative
	||	((Function->FunctionFlags & FUNC_Native) && ProcessRemoteFunction( Function, Parms, NULL )) )
		return;
	checkSlow(Function->ParmsSize==0 || Parms!=NULL);

	FScopedScriptStats ScriptStats( Function );

	// Start timer.
	if( ++GScriptEntryTag == 1 )
		clock(GScriptCycles);

	// Create a new local execution stack.
	FFrame NewStack( this, Function, 0, appAlloca(Function->PropertiesSize) );
	appMemcpy( NewStack.Locals, Parms, Function->ParmsSize );
	appMemzero( NewStack.Locals+Function->ParmsSize, Function->PropertiesSize-Function->ParmsSize );

	// Call native function or UObject::ProcessInternal.
	{
		FSandboxScope Sandbox( Function->Downloaded );
		(this->*Function->Func)( NewStack, NewStack.Locals+Function->ReturnValueOffset );
	}

	// Copy everything back.
	appMemcpy( Parms, NewStack.Locals, Function->ParmsSize );

	// Destroy local variables except function parameters.!! see also UObject::ScriptConsoleExec
	for( UProperty* P=Function->ConstructorLink; P; P=P->ConstructorLinkNext )
		if( P->Offset >= Function->ParmsSize )
			P->DestroyValue( NewStack.Locals + P->Offset );

	// Stop timer.
	if( --GScriptEntryTag == 0 )
	{
		unclock(GScriptCycles);
	}
}

void UObject::ProcessDelegate( FName DelegateName, FScriptDelegate* Delegate, void* Parms, void* UnusedResult )
{
	guard(UObject::ProcessDelegate);
	if( Delegate->Object && Delegate->Object->IsPendingKill() )
	{
		Delegate->Object = NULL;
		Delegate->FunctionName = NAME_None;
	}
	// C++ fills Parms as the delegate property declares, which a function found by name need not match.
	INT Offset = (BYTE*)Delegate - (BYTE*)this;
	UDelegateProperty* Declared = NULL;
	for( UProperty* Ref=GetClass()->RefLink; Ref && !Declared; Ref=Ref->NextRef )
		if( Ref->Offset==Offset && Ref->IsA(UDelegateProperty::StaticClass()) )
			Declared = (UDelegateProperty*)Ref;
	UFunction* Signature = Declared ? Declared->Function : NULL;
	UObject* Target = Delegate->Object ? Delegate->Object : this;
	UFunction* Function = Target->FindFunction( Delegate->Object ? Delegate->FunctionName : DelegateName );
	// A delegate a server's script pointed somewhere runs like that script.
	FSandboxScope Scope( GTainted(this,Declared) );
	if( Function && Signature && GSameParms(Function,Signature) )
		Target->ProcessEvent( Function, Parms, UnusedResult );
	else
		debugf( NAME_Warning, TEXT("%s.%s does not fit delegate %s"), Target->GetFullName(), *Delegate->FunctionName, *DelegateName );
	unguard;
}

//
// Execute the state code of the object.
//
void UObject::ProcessState( FLOAT DeltaSeconds )
{}

//
// Process a remote function; returns 1 if remote, 0 if local.
//
UBOOL UObject::ProcessRemoteFunction( UFunction* Function, void* Parms, FFrame* Stack )
{
	return 0;
}

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/

