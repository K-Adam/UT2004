/*=============================================================================
	UnModel.cpp: Unreal model functions
	Copyright 1997-1999 Epic Games, Inc. All Rights Reserved.

	Revision history:
		* Created by Tim Sweeney
=============================================================================*/

#include "EnginePrivate.h"

/*-----------------------------------------------------------------------------
	Struct serializers.
-----------------------------------------------------------------------------*/

ENGINE_API FArchive& operator<<( FArchive& Ar, FBspSurf& Surf )
{
	guard(FBspSurf<<);
	Ar << Surf.Material;
	Ar << Surf.PolyFlags << AR_INDEX(Surf.pBase) << AR_INDEX(Surf.vNormal);
	Ar << AR_INDEX(Surf.vTextureU) << AR_INDEX(Surf.vTextureV);

	if(Ar.Ver() < 101)
	{
		INT	iLightMap = INDEX_NONE;

		Ar << AR_INDEX(iLightMap);
	}

	Ar << AR_INDEX(Surf.iBrushPoly);

	if(Ar.Ver() < 78)
	{
		SWORD	PanU = 0,
				PanV = 0;

		Ar << PanU << PanV;
	}

	Ar << Surf.Actor;

	if(Ar.Ver() > 86)
		Ar << Surf.Plane;

	if(Ar.Ver() >= 106)
		Ar << Surf.LightMapScale;
	else if(Ar.IsLoading())
		Surf.LightMapScale = 32.0f;

	return Ar;
	unguard;
}

ENGINE_API FArchive& operator<<( FArchive& Ar, FPoly& Poly )
{
	guard(FPoly<<);
	Ar << AR_INDEX(Poly.NumVertices);
	Ar << Poly.Base << Poly.Normal << Poly.TextureU << Poly.TextureV;
	// Extra vertices are still read, a short read would end the game.
	FVector Extra( 0, 0, 0 );
	for( INT i=0; i<Poly.NumVertices && !Ar.IsError(); i++ )
		Ar << (i<FPoly::MAX_VERTICES ? Poly.Vertex[i] : Extra);
	if( Ar.IsLoading() && (Poly.NumVertices<0 || Poly.NumVertices>FPoly::MAX_VERTICES) )
	{
		Poly.NumVertices = 0;
		if( Ar.LoadingPackage() )
			GRefuseScript( Ar.LoadingPackage(), TEXT("has a polygon with too many vertices") );
	}
	Ar << Poly.PolyFlags;
	Ar << Poly.Actor << Poly.Material << Poly.ItemName;
	Ar << AR_INDEX(Poly.iLink) << AR_INDEX(Poly.iBrushPoly);

	if(Ar.Ver() < 78)
	{
		SWORD	PanU = 0,
				PanV = 0;

		Ar << PanU << PanV;

		if(Ar.IsLoading())
		{
			Poly.Base -= (Poly.TextureU / Poly.TextureU.SizeSquared()) * PanU;
			Poly.Base -= (Poly.TextureV / Poly.TextureV.SizeSquared()) * PanV;
		}
	}

	if(Ar.Ver() >= 106)
		Ar << Poly.LightMapScale;
	else if(Ar.IsLoading())
		Poly.LightMapScale = 32.0f;

	return Ar;
	unguard;
}

ENGINE_API FArchive& operator<<( FArchive& Ar, FBspNode& N )
{
	guard(FBspNode<<);
	Ar << N.Plane << N.ZoneMask << N.NodeFlags << AR_INDEX(N.iVertPool) << AR_INDEX(N.iSurf);
	Ar << AR_INDEX(N.iChild[0]) << AR_INDEX(N.iChild[1]) << AR_INDEX(N.iChild[2]);
	Ar << AR_INDEX(N.iCollisionBound) << AR_INDEX(N.iRenderBound);

	if(Ar.Ver() >= 70)
	{
		Ar << N.ExclusiveSphereBound;
		if(Ar.Ver() < 123)
		{
			FSphere InclusiveSphereBound;
			Ar << InclusiveSphereBound;
		}
	}

	Ar << N.iZone[0] << N.iZone[1];
	Ar << N.NumVertices;
	Ar << N.iLeaf[0] << N.iLeaf[1];

	if(Ar.Ver() < 92)
	{
		N.iLightMap = INDEX_NONE;
		N.iSection = INDEX_NONE;
		N.iFirstVertex = INDEX_NONE;
	}
	else if(Ar.Ver() < 93)
	{
		INT	iRenderVertices = INDEX_NONE;

		Ar << iRenderVertices;

		N.iLightMap = INDEX_NONE;
		N.iSection = INDEX_NONE;
		N.iFirstVertex = INDEX_NONE;
	}
	else if(Ar.Ver() < 101)
	{
		INT	iVertexStream = INDEX_NONE,
			iRenderVertices = INDEX_NONE;

		Ar << iVertexStream << iRenderVertices;

		N.iLightMap = INDEX_NONE;
		N.iSection = INDEX_NONE;
		N.iFirstVertex = INDEX_NONE;
	}
	else
	{
		Ar << N.iSection << N.iFirstVertex << N.iLightMap;

		if(Ar.IsLoading() && Ar.Ver() < 108)
			N.iLightMap = INDEX_NONE;
	}

	if(!Ar.IsSaving() && !Ar.IsLoading())
		Ar << N.Projectors;

	if( Ar.IsLoading() )
		N.NodeFlags &= ~(NF_IsNew|NF_IsFront|NF_IsBack);

	return Ar;
	unguard;
}

/*---------------------------------------------------------------------------------------
	UModel object implementation.
---------------------------------------------------------------------------------------*/

void UModel::Serialize( FArchive& Ar )
{
	guard(UModel::Serialize);
	Super::Serialize( Ar );

	Ar << Vectors << Points << Nodes << Surfs << Verts << NumSharedSides << NumZones;
	UBOOL TooManyZones = NumZones<0 || NumZones>FBspNode::MAX_ZONES;
	if( TooManyZones && !Ar.LoadingPackage() )
		appErrorf( TEXT("%s has %i zones"), GetFullName(), NumZones );
	FZoneProperties Extra;
	for( INT i=0; i<NumZones && !Ar.IsError(); i++ )
		Ar << (i<FBspNode::MAX_ZONES ? Zones[i] : Extra);
	Ar << Polys;
	if( Polys && !Ar.IsTrans() )
	{
		Ar.Preload( Polys );
	}

	if(Ar.Ver() < 92)
	{
		TArray<FLightMapIndex>	LightMap;
		TArray<BYTE>			LightBits;

		Ar << LightMap << LightBits;
	}
	else if(Ar.Ver() < 105)
	{
		TArray<FLightMapIndex>	LightMapIndex;
		TArray<FLightBitmap>	LightBitmaps;

		Ar << LightMapIndex << LightBitmaps;
	}

	Ar << Bounds << LeafHulls << Leaves << Lights;
	Ar << RootOutside << Linked;

	if(Ar.Ver() < 92)
	{
	}
	else if(Ar.Ver() < 93)
	{
		FBspVertexStream	VertexStream;

		Ar << VertexStream;
	}
	else if(Ar.Ver() < 105)
	{
		TArray<FBspVertexStream>	VertexStreams;

		Ar << VertexStreams;
	}
	else
		Ar << Sections;

	if(Ar.Ver() >= 105 && Ar.Ver() < 107)
	{
		TArray<UTexture*>	OldTextures;
		Ar << OldTextures;
	}

	if(Ar.Ver() >= 105)
	{
		Ar << LightMaps;

		if(Ar.Ver() < 107 && Ar.IsLoading())
			LightMaps.Empty();
	}

	if(Ar.Ver() >= 107 && Ar.Ver() < 110)
	{
		INT	NumLightMapTextures = 0;
		Ar << NumLightMapTextures;
	}

	if(Ar.Ver() >= 110)
		Ar << LightMapTextures;

	if( Ar.LoadingPackage() )
	{
		const TCHAR* Rule = TooManyZones ? TEXT("has too many zones") : CheckLoaded();
		if( Rule )
		{
			EmptyModel( 1, 0 );
			GRefuseScript( this, Rule );
		}
	}

	unguard;
}

// The rules follow what the traces, the renderer and the lighting read without checking.
const TCHAR* UModel::CheckLoaded()
{
	guard(UModel::CheckLoaded);
	#define NONE_OR_IN(i,A) ((i)==INDEX_NONE || (A).IsValidIndex(i))
	TArray<INT> Parents;
	Parents.AddZeroed( Nodes.Num() );
	for( INT i=0; i<Nodes.Num(); i++ )
	{
		const FBspNode& Node = Nodes(i);
		// Vertices and surfaces no node uses can hold garbage in retail maps, nothing reads them.
		if( !Surfs.IsValidIndex(Node.iSurf) )
			return TEXT("has a BSP node on a missing surface");
		const FBspSurf& Surf = Surfs(Node.iSurf);
		if( !Points.IsValidIndex(Surf.pBase) || !Vectors.IsValidIndex(Surf.vNormal) || !Vectors.IsValidIndex(Surf.vTextureU) || !Vectors.IsValidIndex(Surf.vTextureV) )
			return TEXT("has a BSP surface on a missing point");
		// The renderer draws NumVertices-2 triangles from at least 3 vertices, the build never writes fewer.
		if( Node.NumVertices && (Node.NumVertices<3 || Node.NumVertices>FBspNode::MAX_FINAL_VERTICES || Node.iVertPool<0 || Node.iVertPool>Verts.Num()-Node.NumVertices) )
			return TEXT("has a BSP node with missing vertices");
		for( INT v=0; v<Node.NumVertices; v++ )
			if( !Points.IsValidIndex(Verts(Node.iVertPool+v).pVertex) )
				return TEXT("has a BSP vertex on a missing point");
		const INT Children[3] = { Node.iBack, Node.iFront, Node.iPlane };
		for( INT c=0; c<3; c++ )
			if( Children[c]!=INDEX_NONE )
			{
				if( Children[c]==0 || !Nodes.IsValidIndex(Children[c]) )
					return TEXT("has a BSP that is not a tree");
				Parents(Children[c])++;
			}
		if( Node.iCollisionBound!=INDEX_NONE )
		{
			// SetupHulls reads up to 64 planes, then 6 floats of bounds after the next entry.
			INT Hull = Node.iCollisionBound, Count = 0;
			if( !LeafHulls.IsValidIndex(Hull) )
				return TEXT("has a BSP node with a missing collision hull");
			while( Count<64 && Hull+Count<LeafHulls.Num() && LeafHulls(Hull+Count)!=INDEX_NONE )
				if( !Nodes.IsValidIndex(LeafHulls(Hull+Count++) & ~0x40000000) )
					return TEXT("has a collision hull on a missing BSP node");
			if( Hull+Count+7>LeafHulls.Num() )
				return TEXT("has a collision hull that does not end");
		}
		if( !NONE_OR_IN(Node.iRenderBound,Bounds) )
			return TEXT("has a BSP node with missing bounds");
		if( !NONE_OR_IN(Node.iLeaf[0],Leaves) || !NONE_OR_IN(Node.iLeaf[1],Leaves) )
			return TEXT("has a BSP node in a missing leaf");
		if( Node.iZone[0]>=FBspNode::MAX_ZONES || Node.iZone[1]>=FBspNode::MAX_ZONES )
			return TEXT("has a BSP node in a missing zone");
		if( !NONE_OR_IN(Node.iLightMap,LightMaps) )
			return TEXT("has a BSP node with a missing light map");
	}
	// Loops over every node follow iPlane, so no node may lead back to itself. Nodes the build left unreached
	// can still point into the tree, retail maps have such dead coplanars.
	TArray<INT> Pending;
	for( INT i=0; i<Nodes.Num(); i++ )
		if( !Parents(i) )
			Pending.AddItem( i );
	INT Freed = 0;
	while( Pending.Num() )
	{
		const FBspNode& Node = Nodes( Pending.Pop() );
		const INT Children[3] = { Node.iBack, Node.iFront, Node.iPlane };
		Freed++;
		for( INT c=0; c<3; c++ )
			if( Children[c]!=INDEX_NONE && --Parents(Children[c])==0 )
				Pending.AddItem( Children[c] );
	}
	if( Freed<Nodes.Num() )
		return TEXT("has a BSP that is not a tree");
	// The walks from the root recurse once per level and must meet each node once.
	TArray<BYTE> Seen;
	TArray<INT> Depth;
	Seen.AddZeroed( Nodes.Num() );
	Depth.AddZeroed( Nodes.Num() );
	if( Nodes.Num() )
		Pending.AddItem( 0 );
	while( Pending.Num() )
	{
		const INT iNode = Pending.Pop();
		if( Seen(iNode) )
			return TEXT("has a BSP that is not a tree");
		Seen(iNode) = 1;
		const FBspNode& Node = Nodes(iNode);
		const INT Children[3] = { Node.iBack, Node.iFront, Node.iPlane };
		for( INT c=0; c<3; c++ )
			if( Children[c]!=INDEX_NONE )
			{
				Depth(Children[c]) = Depth(iNode) + 1;
				if( Depth(Children[c])>FBspNode::MAX_DEPTH )
					return TEXT("has a BSP that is too deep");
				Pending.AddItem( Children[c] );
			}
	}
	// Light lists are walked until a NULL entry.
	INT LastNull = Lights.Num()-1;
	while( LastNull>=0 && Lights(LastNull) )
		LastNull--;
	for( INT i=0; i<Leaves.Num(); i++ )
	{
		const FLeaf& Leaf = Leaves(i);
		if( (DWORD)Leaf.iZone>=FBspNode::MAX_ZONES )
			return TEXT("has a BSP leaf in a missing zone");
		if( Leaf.iPermeating!=INDEX_NONE && (Leaf.iPermeating<0 || Leaf.iPermeating>LastNull) )
			return TEXT("has a BSP leaf with a light list that does not end");
	}
	for( INT i=0; i<LightMaps.Num(); i++ )
	{
		const FLightMap& LightMap = LightMaps(i);
		if( !Surfs.IsValidIndex(LightMap.iSurf) || !LightMapTextures.IsValidIndex(LightMap.iTexture) || (DWORD)LightMap.iZone>=FBspNode::MAX_ZONES )
			return TEXT("has a light map that names a missing surface, texture or zone");
		if( LightMap.SizeX<1 || LightMap.SizeY<1 || LightMap.OffsetX<0 || LightMap.OffsetY<0
		||	LightMap.SizeX>LIGHTMAP_TEXTURE_WIDTH-LightMap.OffsetX || LightMap.SizeY>LIGHTMAP_TEXTURE_HEIGHT-LightMap.OffsetY )
			return TEXT("has a light map outside its texture");
		for( INT b=0; b<LightMap.Bitmaps.Num(); b++ )
		{
			const FLightBitmap& Bitmap = LightMap.Bitmaps(b);
			if( Bitmap.LightActor && !((UObject*)Bitmap.LightActor)->IsA(AActor::StaticClass()) )
				return TEXT("has a light bitmap of something that is not an actor");
			// The shadow is read Stride bytes a row for SizeY rows, and lit over the rectangle Min to Max.
			if( Bitmap.MinX<0 || Bitmap.MinY<0 || Bitmap.MaxX<Bitmap.MinX || Bitmap.MaxY<Bitmap.MinY || Bitmap.MaxX>=LightMap.SizeX || Bitmap.MaxY>=LightMap.SizeY
			||	Bitmap.SizeX!=Bitmap.MaxX-Bitmap.MinX+1 || Bitmap.SizeY!=Bitmap.MaxY-Bitmap.MinY+1
			||	Bitmap.Stride<1 || Bitmap.SizeX>Bitmap.Stride*8 || (QWORD)Bitmap.Stride*Bitmap.SizeY>(QWORD)Bitmap.Bits.Num() )
				return TEXT("has a light bitmap outside its light map");
		}
	}
	for( INT i=0; i<LightMapTextures.Num(); i++ )
	{
		FLightMapTexture& Texture = LightMapTextures(i);
		for( INT l=0; l<Texture.LightMaps.Num(); l++ )
			if( !LightMaps.IsValidIndex(Texture.LightMaps(l)) )
				return TEXT("has a light map texture with a missing light map");
		// The renderer draws the stored texture when its revision is current, the build writes it this way.
		FStaticLightMapTexture& Static = Texture.StaticTexture;
		if( Static.Revision==Texture.Revision )
		{
			if( (Static.Format!=TEXF_DXT1 && Static.Format!=TEXF_DXT3) || Static.Width!=LIGHTMAP_TEXTURE_WIDTH || Static.Height!=LIGHTMAP_TEXTURE_HEIGHT )
				return TEXT("has a stored light map texture of the wrong size");
			for( INT Mip=0; Mip<2; Mip++ )
			{
				INT Size = (Static.Width>>Mip) * (Static.Height>>Mip) / (Static.Format==TEXF_DXT1 ? 2 : 1);
				Static.Data[Mip].Load();
				UBOOL Fits = Static.Data[Mip].Num()==Size;
				Static.Data[Mip].Unload();
				if( !Fits )
					return TEXT("has a stored light map texture of the wrong size");
			}
		}
	}
	#undef NONE_OR_IN
	return NULL;
	unguard;
}
void UModel::PostLoad()
{
	guard(UModel::PostLoad);
	for( INT i=0; i<Nodes.Num(); i++ )
		Surfs(Nodes(i).iSurf).Nodes.AddItem(i);
	Super::PostLoad();
	unguard;
}
void UModel::ModifySurf( INT Index, INT UpdateMaster )
{
	guard(UModel::ModifySurf);

	Surfs.ModifyItem( Index );
	FBspSurf& Surf = Surfs(Index);
	if( UpdateMaster && Surf.Actor )
		Surf.Actor->Brush->Polys->Element.ModifyItem( Surf.iBrushPoly );

	unguard;
}
void UModel::ModifyAllSurfs( INT UpdateMaster )
{
	guard(UModel::ModifyAllSurfs);

	for( INT i=0; i<Surfs.Num(); i++ )
		ModifySurf( i, UpdateMaster );

	unguard;
}
void UModel::ModifySelectedSurfs( INT UpdateMaster )
{
	guard(UModel::ModifySelectedSurfs);

	for( INT i=0; i<Surfs.Num(); i++ )
		if( Surfs(i).PolyFlags & PF_Selected )
			ModifySurf( i, UpdateMaster );

	unguard;
}
void UModel::Destroy()
{
	guard(UModel::Destroy);
	// Ensure all projectors are destroyed
	for( INT i=0; i<Nodes.Num(); i++ )
	{
		FBspNode& Node = Nodes(i);
		INT j;
		while( (j=Node.Projectors.Num()) > 0)
		{
			Node.Projectors(j-1)->RenderInfo->RemoveReference();
			delete Node.Projectors(j - 1);
			Node.Projectors.Remove(j-1);
		}
	}
	Super::Destroy();
	unguard;
}

void UModel::Rename( const TCHAR* InName, UObject* NewOuter )
{
	guard(UModel::Rename);

	// Also rename the UPolys.
    if( NewOuter && Polys && Polys->GetOuter() == GetOuter() )
		Polys->Rename(Polys->GetName(), NewOuter);

    Super::Rename( InName, NewOuter );

	unguard;
}

IMPLEMENT_CLASS(UModel);

/*---------------------------------------------------------------------------------------
	UModel implementation.
---------------------------------------------------------------------------------------*/

//
// Lock a model.
//
void UModel::Modify( UBOOL DoTransArrays )
{
	guard(UModel::Modify);

	// Modify all child objects.
	//warning: Don't modify self because model contains a dynamic array.
	if( Polys   ) Polys->Modify();

	unguard;
}

//
// Empty the contents of a model.
//
void UModel::EmptyModel( INT EmptySurfInfo, INT EmptyPolys )
{
	guard(UModel::EmptyModel);

	// Ensure all projectors are destroyed
	for( INT i=0; i<Nodes.Num(); i++ )
	{
		FBspNode& Node = Nodes(i);
		INT j;
		while( (j=Node.Projectors.Num()) > 0)
		{
			Node.Projectors(j-1)->RenderInfo->RemoveReference();
			delete Node.Projectors(j-1);
			Node.Projectors.Remove(j-1);		
		}
	}

	Nodes			.Empty();
	Bounds			.Empty();
	LeafHulls		.Empty();
	Leaves			.Empty();
	Verts			.Empty();
	Lights			.Empty();
	LightMaps		.Empty();
	DynamicLightMaps.Empty();
	LightMapTextures.Empty();
	Sections		.Empty();

	if( EmptySurfInfo )
	{
		Vectors.Empty();
		Points.Empty();
		Surfs.Empty();
	}
	if( EmptyPolys )
	{
		Polys = new( GetOuter(), NAME_None, RF_Transactional )UPolys;
	}

	// Init variables.
	NumZones		= 0;
	NumSharedSides	= 4;
	NumZones = 0;
	for( INT i=0; i<FBspNode::MAX_ZONES; i++ )
	{
		Zones[i].ZoneActor    = NULL;
		Zones[i].Connectivity = ((QWORD)1)<<i;
		Zones[i].Visibility   = ~(QWORD)0;
	}	

	unguard;
}


//
// Create a new model and allocate all objects needed for it.
//
UModel::UModel( ABrush* Owner, UBOOL InRootOutside )
:	RootOutside	( InRootOutside )
,	Surfs		( this )
,	Vectors		( this )
,	Points		( this )
,	Verts		( this )
,	Nodes		( this )
{
	guard(UModel::UModel);
	SetFlags( RF_Transactional );
	EmptyModel( 1, 1 );
	if( Owner )
	{
		Owner->Brush = this;
		Owner->InitPosRotScale();
	}
	unguard;
}

//
// Build the model's bounds (min and max).
//
void UModel::BuildBound()
{
	guard(UModel::BuildBound);
	if( Polys && Polys->Element.Num() )
	{
		TArray<FVector> Points;
		for( INT i=0; i<Polys->Element.Num(); i++ )
			for( INT j=0; j<Polys->Element(i).NumVertices; j++ )
				Points.AddItem(Polys->Element(i).Vertex[j]);
		BoundingBox    = FBox( Points.GetTypedData(), Points.Num() );
		BoundingSphere = FSphere( Points.GetTypedData(), Points.Num() );
	}
	else BoundingBox = FBox(0);
	unguard;
}

//
// Transform this model by its coordinate system.
//
void UModel::Transform( ABrush* Owner )
{
	guard(UModel::Transform);
	check(Owner);

	Polys->Element.ModifyAllItems();

	FModelCoords Coords;
	FLOAT Orientation = Owner->BuildCoords( &Coords, NULL );
	for( INT i=0; i<Polys->Element.Num(); i++ )
		Polys->Element( i ).Transform( Coords, Owner->PrePivot, Owner->Location, Orientation );

	unguard;
}

//
// Returns whether a BSP leaf is potentially visible from another leaf.
//
UBOOL UModel::PotentiallyVisible( INT iLeaf1, INT iLeaf2 )
{
	// This is the amazing superfast patent-pending 1 cpu cycle potential visibility 
	// algorithm programmed by the great Tim Sweeney!
	return 1;
}

/*---------------------------------------------------------------------------------------
	UModel basic implementation.
---------------------------------------------------------------------------------------*/

//
// Shrink all stuff to its minimum size.
//
void UModel::ShrinkModel()
{
	guard(UModel::ShrinkModel);

	Vectors		.Shrink();
	Points		.Shrink();
	Verts		.Shrink();
	Nodes		.Shrink();
	Surfs		.Shrink();
	if( Polys     ) Polys    ->Element.Shrink();
	Bounds		.Shrink();
	LeafHulls	.Shrink();

	unguard;
}

//
//	BoxLeavesRecurse
//

#define NODE_BUFFER 1
#if NODE_BUFFER // sjs - shows around ~5% increase in benchmark!
static TArray<INT> NodeCache;
#endif
void BoxLeavesRecurse(UModel* Model,INT iNode,FVector Origin,FVector Extent,TArray<INT>&OutLeaves)
{
#if NODE_BUFFER
    if( NodeCache.Num() < Model->Nodes.Num() )
    {
        NodeCache.Add( Model->Nodes.Num() - NodeCache.Num() );
    }
	INT*	iNodes = NodeCache.GetTypedData();
#else
    INT*	iNodes = new INT[Model->Nodes.Num()];
#endif
	INT		Index = 0;

	iNodes[0] = iNode;

    float min = Min( Min( Extent.X, Extent.Y ), Extent.Z );
    float max = Max( Max( Extent.X, Extent.Y ), Extent.Z );

    if( (min * 2.0f) > max ) // sjs - treat box as sphere!
    {
        FLOAT PushOut = Extent.Size();
        while( Index >= 0 )
	    {
		    iNode = iNodes[Index--];
		    FBspNode& Node = Model->Nodes(iNode);
		    FLOAT Distance = Node.Plane.PlaneDot(Origin);
		    if(Distance < PushOut)
		    {
			    if(Node.iBack != INDEX_NONE)
				    iNodes[++Index] = Node.iBack;
			    else if(Node.iLeaf[0] != INDEX_NONE)
				    OutLeaves.AddItem(Node.iLeaf[0]);
		    }

		    if(-Distance < PushOut)
		    {
			    if(Node.iFront != INDEX_NONE)
				    iNodes[++Index] = Node.iFront;
			    else if(Node.iLeaf[1] != INDEX_NONE)
				    OutLeaves.AddItem(Node.iLeaf[1]);
		    }
	    }
    }
    else
    {
	    while( Index >= 0 )
	    {
		    iNode = iNodes[Index--];

		    FBspNode& Node			= Model->Nodes(iNode);
		    FLOAT PushOut	= FBoxPushOut(Node.Plane,Extent);
		    FLOAT Distance	= Node.Plane.PlaneDot(Origin);

		    if(Distance < PushOut)
		    {
			    if(Node.iBack != INDEX_NONE)
				    iNodes[++Index] = Node.iBack;
			    else if(Node.iLeaf[0] != INDEX_NONE)
				    OutLeaves.AddItem(Node.iLeaf[0]);
		    }

		    if(-Distance < PushOut)
		    {
			    if(Node.iFront != INDEX_NONE)
				    iNodes[++Index] = Node.iFront;
			    else if(Node.iLeaf[1] != INDEX_NONE)
				    OutLeaves.AddItem(Node.iLeaf[1]);
		    }
	    }
    }


#if NODE_BUFFER
#else
	delete [] iNodes;
#endif
}
//
//	UModel::BoxLeaves
//	Determine the leaves touched by a bounding box.
//

TArray<INT> UModel::BoxLeaves(FBox Box)
{
	TGuard Guard(TEXT("UModel::BoxLeaves"), [&]{ return FString::Printf( TEXT("%s (%f %f %f) (%f %f %f)"),GetPathName(),Box.Min.X,Box.Min.Y,Box.Min.Z,Box.Max.X,Box.Max.Y,Box.Max.Z ); });

	TArray<INT>	Result;
	FVector		Origin, Extent;
	Box.GetCenterAndExtents( Origin, Extent );

	if(Nodes.Num())
		BoxLeavesRecurse(this,0,Origin,Extent,Result);

	return Result;
}

//
//	UModel::Render
//

void UModel::Render(FDynamicActor* Owner,FLevelSceneNode* SceneNode,FRenderInterface* RI)
{
	guard(UModel::Render);

	ABrush*	Actor = Cast<ABrush>(Owner->Actor);
	ULevel*	Level = SceneNode->Viewport->Actor->GetLevel();
	UModel*	Model = Actor->Brush;

	// Only draw brushes in wireframe viewports.

	if(GIsEditor && Actor == Level->Brush())
	{
		if(!(SceneNode->Viewport->Actor->ShowFlags & SHOW_Brush) != 0)
			return;
	}
	else if(Actor->IsStaticBrush())
	{
		if(!SceneNode->Viewport->IsWire() && !Actor->bSelected)
			return;
	}

	// Figure out drawing colors.

	UEngine*	Engine = SceneNode->Viewport->GetOuterUClient()->Engine;
	FColor		WireColor,
				VertexColor,
				PivotColor;

	if(GIsEditor && Actor == Level->Brush())
		WireColor =										Engine->C_BrushWire;
	else if(Actor->IsStaticBrush())
		WireColor = Actor->bColored ?					Actor->BrushColor :
					Actor->CsgOper == CSG_Subtract ?	Engine->C_SubtractWire :
					Actor->CsgOper != CSG_Add ?			Engine->C_GreyWire :
					(Actor->PolyFlags & PF_Portal) ?	Engine->C_SemiSolidWire :
					(Actor->PolyFlags & PF_NotSolid) ?	Engine->C_NonSolidWire :
					(Actor->PolyFlags & PF_Semisolid) ?	Engine->C_ScaleBoxHi :
														Engine->C_AddWire;
	else if(Actor->IsVolumeBrush())
		WireColor =										Engine->C_Volume;

	if(!Actor->bSelected || !(SceneNode->Viewport->Actor->ShowFlags & SHOW_SelectionHighlight))
		WireColor = FColor(WireColor.Plane() * 0.5f);

	VertexColor = FColor(WireColor.Plane() * 1.2f);
	PivotColor = WireColor;

	// Calculate the local to world transform.

	FMatrix	LocalToWorld = Actor->LocalToWorld();

	// Set the local to world transform.

	RI->SetTransform(TT_LocalToWorld,LocalToWorld);

	// Set rendering modes.

	RI->EnableLighting(0, 1);

	DECLARE_STATIC_UOBJECT(
		UShader,
		BrushWireframeShader,
		{
		}
		);

	RI->SetMaterial(BrushWireframeShader);

	// Draw all edges.

	FLineBatcher	LineBatcher(RI,0);

	PUSH_HIT(SceneNode->Viewport,HActor(Actor));

	for(INT PolygonIndex = 0;PolygonIndex < Model->Polys->Element.Num();PolygonIndex++)
	{
		FPoly&	Poly = Model->Polys->Element(PolygonIndex);

		for(INT VertexIndex = 0;VertexIndex < Poly.NumVertices;VertexIndex++)
			LineBatcher.DrawLine(Poly.Vertex[VertexIndex],Poly.Vertex[(VertexIndex + 1) % Poly.NumVertices],WireColor);
	}

	LineBatcher.Flush();

	POP_HIT(SceneNode->Viewport);

	// Draw all vertices.

	if((GIsEditor && Actor == Level->Brush()) || Actor->bSelected)
	{
		DECLARE_STATIC_UOBJECT( UFinalBlend, VertexBlend, {} );
		VertexBlend->Material = Cast<UTexture>(UObject::StaticFindObject( UTexture::StaticClass(), ANY_PACKAGE, TEXT("Engine.LargeVertex") ));
		check(VertexBlend->Material);
		VertexBlend->TwoSided = 0;
		VertexBlend->ZTest = 0;

		// Draw the brush vertices.

		FCanvasUtil	CanvasUtil(&SceneNode->Viewport->RenderTarget,RI);

		for(INT PolygonIndex = 0;PolygonIndex < Model->Polys->Element.Num();PolygonIndex++)
		{
			FPoly&	Poly = Model->Polys->Element(PolygonIndex);

			for(INT VertexIndex = 0;VertexIndex < Poly.NumVertices;VertexIndex++)
			{
				FVector	V = CanvasUtil.ScreenToCanvas.TransformFVector(SceneNode->Project(LocalToWorld.TransformFVector(Poly.Vertex[VertexIndex])));
				PUSH_HIT(SceneNode->Viewport,HBrushVertex(Actor,LocalToWorld.TransformFVector(Poly.Vertex[VertexIndex])));
				if( SceneNode->Viewport->bShowLargeVertices && Actor->bSelected )
					CanvasUtil.DrawTile(
						V.X - (VertexBlend->MaterialUSize()/2),
						V.Y - (VertexBlend->MaterialVSize()/2),
						V.X + (VertexBlend->MaterialUSize()/2),
						V.Y + (VertexBlend->MaterialVSize()/2),
						0,0,
						VertexBlend->MaterialUSize(),VertexBlend->MaterialVSize(),
						V.Z,
						VertexBlend,
						VertexColor
						);
				else
					CanvasUtil.DrawPoint(V.X - 1,V.Y - 1,V.X + 1,V.Y + 1,V.Z,VertexColor);

				if(SceneNode->Viewport->HitTesting)
					CanvasUtil.Flush();

				POP_HIT(SceneNode->Viewport);
			}
		}

		CanvasUtil.Flush();

		// Draw the brush pivot point.

		FVector	PivotPoint = LocalToWorld.TransformFVector(Actor->PrePivot);

		FVector	V = CanvasUtil.ScreenToCanvas.TransformFVector(SceneNode->Project(PivotPoint));
		PUSH_HIT(SceneNode->Viewport,HBrushVertex(Actor,PivotPoint));
		if( SceneNode->Viewport->bShowLargeVertices )
			CanvasUtil.DrawTile(
				V.X - (VertexBlend->MaterialUSize()/2),
				V.Y - (VertexBlend->MaterialVSize()/2),
				V.X + (VertexBlend->MaterialUSize()/2),
				V.Y + (VertexBlend->MaterialVSize()/2),
				0,0,
				VertexBlend->MaterialUSize(),VertexBlend->MaterialVSize(),
				V.Z,
				VertexBlend,
				VertexColor
				);
		else
			CanvasUtil.DrawPoint(V.X - 1,V.Y - 1,V.X + 1,V.Y + 1,V.Z,PivotColor);

		CanvasUtil.Flush();

		POP_HIT(SceneNode->Viewport);
	}

	// If this is a blocking volume set up to kBlockKarma - draw the collision.
	if(Actor->bBlockKarma && Actor->getKModel())
	{
		McdModelID model = Actor->getKModel();
		KModelDraw(model, KGData->DebugDrawOpt, KLineDraw);
	}

	unguard;
}

//
// UModel::AttachProjector
//
void UModel::AttachProjector( INT iNode, FProjectorRenderInfo* RenderInfo, FPlane* FrustumPlanes )
{
	guard(UModel::AttachProjector);

	FBspNode&	Node = Nodes(iNode);
	FBspSurf&	Surf = Surfs(Node.iSurf);
	FVector		WorldDirection = RenderInfo->Projector->Rotation.Vector();
	FLOAT		InvMaxTraceDistance = 1.0f / RenderInfo->Projector->MaxTraceDistance;

	// Remove old projectors.

	for(INT ProjectorIndex = 0;ProjectorIndex < Node.Projectors.Num();ProjectorIndex++)
		if(!Node.Projectors(ProjectorIndex)->RenderInfo->Render(RenderInfo->Projector->Level->TimeSeconds))
		{
			delete Node.Projectors(ProjectorIndex);
			Node.Projectors.Remove(ProjectorIndex--);
		}

	// Create a static projector with the node's unclipped vertices.

	FStaticProjectorInfo*	ProjectorInfo = new(TEXT("BSP FStaticProjectorInfo")) FStaticProjectorInfo;

	for(INT VertexIndex = 0;VertexIndex < Node.NumVertices;VertexIndex++)
	{
		FStaticProjectorVertex*	DestVertex = new(ProjectorInfo->Vertices) FStaticProjectorVertex;

		DestVertex->WorldPosition = Points(Verts(Node.iVertPool + Node.NumVertices - VertexIndex - 1).pVertex);

		// Calculate the vertex's attenuation.

		FLOAT	DirectionalAttenuation = 1.0f;

		if(!(RenderInfo->ProjectorFlags & PRF_ProjectOnBackfaces))
			DirectionalAttenuation = Max(Node.Plane | -WorldDirection,0.0f);

		FLOAT	DistanceAttenuation = 1.0f;

		if(RenderInfo->ProjectorFlags & PRF_Gradient)
			DistanceAttenuation = Clamp(1.0f - ((DestVertex->WorldPosition - RenderInfo->Projector->Location) | WorldDirection) * InvMaxTraceDistance,0.0f,1.0f);

		DestVertex->Attenuation = DirectionalAttenuation * DistanceAttenuation;
	}

	ProjectorInfo->BaseMaterial = NULL;
	ProjectorInfo->TwoSided = 0;

	if(RenderInfo->MaterialBlendingOp != PB_None)
		ProjectorInfo->BaseMaterial = Surf.Material;
	else
	{
		UMaterial*		BaseMaterial = Surf.Material;
		UShader*		BaseShader = Cast<UShader>(BaseMaterial);
		UTexture*		BaseTexture = Cast<UTexture>(BaseMaterial);	
		UFinalBlend*	BaseFinalBlend = Cast<UFinalBlend>(BaseMaterial);

		if(BaseTexture && (BaseTexture->bMasked || BaseTexture->bAlphaTexture))
			ProjectorInfo->BaseMaterial = BaseMaterial;
		else if(BaseShader)
		{
			if(BaseShader->Opacity)
				ProjectorInfo->BaseMaterial = BaseMaterial;

			ProjectorInfo->TwoSided = BaseShader->TwoSided;
		}
		else if(BaseFinalBlend && BaseFinalBlend->FrameBufferBlending == FB_AlphaBlend)
		{
			ProjectorInfo->BaseMaterial = BaseMaterial;
			ProjectorInfo->TwoSided = BaseFinalBlend->TwoSided;
		}
	}

	if(ProjectorInfo->BaseMaterial)
	{
		FVector	TextureBase = Points(Surf.pBase),
				TextureX = Vectors(Surf.vTextureU) / ProjectorInfo->BaseMaterial->MaterialUSize(),
				TextureY = Vectors(Surf.vTextureV) / ProjectorInfo->BaseMaterial->MaterialVSize();

		ProjectorInfo->BaseUVs.Add(ProjectorInfo->Vertices.Num());

		for(INT VertexIndex = 0;VertexIndex < ProjectorInfo->Vertices.Num();VertexIndex++)
		{
			ProjectorInfo->BaseUVs(VertexIndex).U = (ProjectorInfo->Vertices(VertexIndex).WorldPosition - TextureBase) | TextureX;
			ProjectorInfo->BaseUVs(VertexIndex).V = (ProjectorInfo->Vertices(VertexIndex).WorldPosition - TextureBase) | TextureY;
		}
	}

	if(FrustumPlanes)
	{
		// Clip the node to the projection frustum

		for(INT PlaneIndex = 0;PlaneIndex < 6;PlaneIndex++)
		{
			TArray<FLOAT>	Dots(ProjectorInfo->Vertices.Num());

			for(INT VertexIndex = 0;VertexIndex < ProjectorInfo->Vertices.Num();VertexIndex++)
				Dots(VertexIndex) = FrustumPlanes[PlaneIndex].PlaneDot(ProjectorInfo->Vertices(VertexIndex).WorldPosition);

			INT	PrevVertexIndex = ProjectorInfo->Vertices.Num() - 1;
			for(INT VertexIndex = 0;VertexIndex < ProjectorInfo->Vertices.Num();VertexIndex++)
			{
				FLOAT					Dot = Dots(VertexIndex),
										PrevDot = Dots(PrevVertexIndex);

				if(Dot * PrevDot < 0.0f)
				{
					FLOAT    Time = -PrevDot / (Dot - PrevDot);

					// References invalid after Insert!
					const FStaticProjectorVertex& PrevVertex = ProjectorInfo->Vertices(PrevVertexIndex);
					const FStaticProjectorVertex& Vertex = ProjectorInfo->Vertices(VertexIndex);
					FVector WorldPosition = PrevVertex.WorldPosition + (Vertex.WorldPosition - PrevVertex.WorldPosition) * Time;
					FLOAT Attenuation = PrevVertex.Attenuation + (Vertex.Attenuation - PrevVertex.Attenuation) * Time;

					ProjectorInfo->Vertices.Insert(VertexIndex);
					ProjectorInfo->Vertices(VertexIndex).WorldPosition = WorldPosition;
					ProjectorInfo->Vertices(VertexIndex).Attenuation = Attenuation;

					if(ProjectorInfo->BaseMaterial)
					{
						FLOAT U = ProjectorInfo->BaseUVs(VertexIndex).U + (ProjectorInfo->BaseUVs(VertexIndex).U - ProjectorInfo->BaseUVs(PrevVertexIndex).U) * Time;
						FLOAT V = ProjectorInfo->BaseUVs(VertexIndex).V + (ProjectorInfo->BaseUVs(VertexIndex).V - ProjectorInfo->BaseUVs(PrevVertexIndex).V) * Time;
						ProjectorInfo->BaseUVs.Insert(VertexIndex);
						ProjectorInfo->BaseUVs(VertexIndex).U = U;
						ProjectorInfo->BaseUVs(VertexIndex).V = V;
					}

					Dots.Insert(VertexIndex);
					Dots(VertexIndex) = 0.0f;
					VertexIndex++;
				}

				PrevVertexIndex = VertexIndex;
			}

			// Remove clipped away vertices.
			INT	DotVertexIndex = 0;
			for(INT DotIndex = 0;DotIndex < Dots.Num();DotIndex++)
			{
				if(Dots(DotIndex) < 0.0f)
					ProjectorInfo->Vertices.Remove(DotVertexIndex);
				else
					DotVertexIndex++;
			}		
		}
	}

	if(ProjectorInfo->Vertices.Num() > 0)
	{
		ProjectorInfo->RenderInfo = RenderInfo->AddReference();
		Node.Projectors.AddUniqueItem(ProjectorInfo);
	}
	else
		delete ProjectorInfo;

	unguard;
}

//
//	UModel::ClearRenderData
//

void UModel::ClearRenderData(URenderDevice* RenDev)
{
	guard(UModel::ClearRenderData);

	if(RenDev)
	{
		for(INT SectionIndex = 0;SectionIndex < Sections.Num();SectionIndex++)
			RenDev->FlushResource(Sections(SectionIndex).Vertices.CacheId);
	}

	// A loaded map can name sections it does not have, so this runs without sections too.

	for(INT NodeIndex = 0;NodeIndex < Nodes.Num();NodeIndex++)
	{
		Nodes(NodeIndex).iSection = INDEX_NONE;
		Nodes(NodeIndex).iFirstVertex = INDEX_NONE;
	}

	Sections.Empty();

	unguard;
}

//
//  UModel::BuildRenderData
//

void UModel::BuildRenderData()
{
	guard(UModel::BuildRenderData);

	ClearRenderData(NULL);

	// Construct the sections.

	for(INT NodeIndex = 0;NodeIndex < Nodes.Num();NodeIndex++)
	{
		FBspNode&	Node = Nodes(NodeIndex);
		FBspSurf&	Surf = Surfs(Node.iSurf);
		FLightMap*	LightMap = Node.iLightMap != INDEX_NONE ? &LightMaps(Node.iLightMap) : NULL;
		UMaterial*	Material = Surf.Material ? Surf.Material : CastChecked<UMaterial>(UMaterial::StaticClass()->GetDefaultObject())->DefaultMaterial;
		DWORD		PolyFlags = Surf.PolyFlags & (PF_Unlit | PF_Selected | PF_TwoSided);
		INT			iLightMapTexture = LightMap ? LightMap->iTexture : INDEX_NONE;

		if(Node.NumVertices > 0)
		{
			// Find or create a section for this node.

			FBspSection*	Section = NULL;

			for(INT SectionIndex = 0;SectionIndex < Sections.Num();SectionIndex++)
				if(Sections(SectionIndex).Material == Material && Sections(SectionIndex).PolyFlags == PolyFlags && Sections(SectionIndex).iLightMapTexture == iLightMapTexture && Sections(SectionIndex).Vertices.Vertices.Num() + Node.NumVertices < MAXWORD)
				{
					Section = &Sections(SectionIndex);
					break;
				}

			if(!Section)
			{
				Section = new(Sections) FBspSection();
				Section->Material = Material;
				Section->PolyFlags = PolyFlags;
				Section->iLightMapTexture = iLightMapTexture;
			}

			Node.iSection = Section - Sections.GetTypedData();
			Node.iFirstVertex = Section->Vertices.Vertices.Add(Node.NumVertices);

			FCoords		TexCoords = FCoords(
										Points(Surf.pBase),
										Vectors(Surf.vTextureU),
										Vectors(Surf.vTextureV),
										Vectors(Surf.vNormal)
										);
			FMatrix		WorldToTexture = TexCoords.Matrix();
			FLOAT		MaterialUSize = Material->MaterialUSize(),
						MaterialVSize = Material->MaterialVSize();

			// These sometimes are zero, which causes vertices with NaNs in them.
			if (MaterialUSize == 0.0f)
				MaterialUSize = 1.0f;
			if (MaterialVSize == 0.0f)
				MaterialVSize = 1.0f;

			FBspVertex*	Vertices = &Section->Vertices.Vertices(Node.iFirstVertex);

			FLOAT	AverageU = 0.0f,
					AverageV = 0.0f;

			for(INT VertexIndex = 0;VertexIndex < Node.NumVertices;VertexIndex++)
			{
				FVector	WorldPosition = Points(Verts(Node.iVertPool + VertexIndex).pVertex),
						TexturePosition = WorldToTexture.TransformFVector(WorldPosition);

				Vertices[VertexIndex].Position = WorldPosition;
				Vertices[VertexIndex].U = TexturePosition.X / MaterialUSize;
				Vertices[VertexIndex].V = TexturePosition.Y / MaterialVSize;

				AverageU += Vertices[VertexIndex].U;
				AverageV += Vertices[VertexIndex].V;

				if(LightMap)
				{
					FVector	LightMapPosition = LightMap->WorldToLightMap.TransformFVector(Vertices[VertexIndex].Position);

					Vertices[VertexIndex].U2 = ((FLOAT) LightMap->OffsetX + LightMapPosition.X) / LIGHTMAP_TEXTURE_WIDTH;
					Vertices[VertexIndex].V2 = ((FLOAT) LightMap->OffsetY + LightMapPosition.Y) / LIGHTMAP_TEXTURE_HEIGHT;
				}
				
				Vertices[VertexIndex].Normal = Node.Plane;
			}

			FLOAT	IntMidU = appRound(AverageU / Node.NumVertices),
					IntMidV = appRound(AverageV / Node.NumVertices);

			for(INT VertexIndex = 0;VertexIndex < Node.NumVertices;VertexIndex++)
			{
				Vertices[VertexIndex].U -= IntMidU;
				Vertices[VertexIndex].V -= IntMidV;
			}

			Section->NumNodes++;
			Section->Vertices.Revision++;
		}
	}

	unguard;
}

/*---------------------------------------------------------------------------------------
	The End.
---------------------------------------------------------------------------------------*/

