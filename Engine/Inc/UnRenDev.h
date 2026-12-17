/*=============================================================================
	UnRenDev.h: 3D rendering device class.

	Copyright 1997-1999 Epic Games, Inc. All Rights Reserved.
	Compiled with Visual C++ 4.0. Best viewed with Tabs=4.

	Revision history:
		* Created by Tim Sweeney
=============================================================================*/

#ifndef _UNRENDEV_H_
#define _UNRENDEV_H_

#pragma pack(push,4)

FORCEINLINE INT GetResourceHashIndex(QWORD CacheId)
{
	return ((DWORD) CacheId & 0xfff) ^ (((DWORD) CacheId & 0xff00) >> 4) + (((DWORD) CacheId & 0xf0000) >> 16);
}

/*
	FRenderInterface
*/

// sjs ---
// dynamic vertex components
enum EVertexComponents
{
    VF_Position = 1 << 0,
    VF_Normal   = 1 << 1,
    VF_Diffuse  = 1 << 2,
    VF_Specular = 1 << 3,
    VF_Tex1     = 1 << 4,
    VF_Tex2     = 1 << 5,
    VF_Tex3     = 1 << 6,
    VF_Tex4     = 1 << 7,
};
// --- sjs

// Cull modes.

enum ECullMode
{
	CM_CW,
	CM_CCW,
	CM_None
};

// Transform types.

enum ETransformType
{
	TT_LocalToWorld,
	TT_WorldToCamera,
	TT_CameraToScreen
};

// Texture coordinate sources.
enum ETexCoordSource
{
	TC_UVStream,
	TC_CameraPosition,
	TC_CameraNormal,
	TC_CameraReflectionVector,
    TC_SphereMapCoords // sjs
};

// Primitive types for DrawPrimitive.

enum EPrimitiveType
{
	PT_TriangleList,
	PT_TriangleStrip,
	PT_TriangleFan,
	PT_PointList,
	PT_LineList,
};

// Vertex shaders for SetVertexStreams.

enum EVertexShader
{
	VS_FixedFunction
};

// Stencil buffer operations.

enum EStencilOp
{
	SO_Keep			= 1,
	SO_Zero			= 2,
	SO_Replace		= 3,
	SO_IncrementSat	= 4,
	SO_DecrementSat	= 5,
	SO_Invert		= 6,
	SO_Increment	= 7,
	SO_Decrement	= 8
};

// Comparison functions.

enum ECompareFunction
{
	CF_Never		= 1,
	CF_Less			= 2,
	CF_Equal		= 3,
	CF_LessEqual	= 4,
	CF_Greater		= 5,
	CF_NotEqual		= 6,
	CF_GreaterEqual	= 7,
	CF_Always		= 8
};

enum EFogState
{
	FS_Store		= 0,
	FS_Restore		= 1,
	FS_Ignore		= 2
};

enum EHardwareEmulationMode
{
	HEM_None		= 0,
	HEM_GeForce1	= 1,
};

// Precaching options.
enum EPrecacheMode
{
	PRECACHE_VertexBuffers,
	PRECACHE_All
};

class ENGINE_API FRenderInterface
{
public:

	virtual void PushState() = 0;
	virtual void PopState() = 0;

	virtual UBOOL SetRenderTarget(FRenderTarget* RenderTarget) = 0;
	virtual void SetViewport(INT X,INT Y,INT Width,INT Height) = 0;
	virtual void Clear(UBOOL UseColor = 1,FColor Color = FColor(0,0,0),UBOOL UseDepth = 1,FLOAT Depth = 1.0f,UBOOL UseStencil = 1,DWORD Stencil = 0) = 0;

	// The player's view of the level starts at BeginWorld. After BeginViewModel only the first person
	// weapon belongs to it, the device ends it at the first 2D draw. A device may post process and
	// scale it apart from the HUD.
	virtual void BeginWorld() {}
	virtual void BeginViewModel(const FMatrix& WorldToCamera,const FMatrix& CameraToScreen) {}

	virtual void PushHit(const BYTE* Data,INT Count) = 0;
	virtual void PopHit(INT Count,UBOOL Force) = 0;

	virtual void SetCullMode(ECullMode CullMode) = 0;

	virtual void SetAmbientLight(FColor Color) = 0;
	virtual void EnableLighting(UBOOL UseDynamic, UBOOL UseStatic=1, UBOOL Modulate2X=0, FBaseTexture* UseLightmap=NULL, UBOOL LightingOnly=0, FSphere LitSphere=FSphere(FVector(0,0,0),0)) = 0;
	virtual void SetLight(INT LightIndex,class FDynamicLight* Light, FLOAT Scale=1.0f) = 0; // sjs

	virtual void SetNPatchTesselation( FLOAT Tesselation ) = 0;
	virtual void SetDistanceFog(UBOOL Enable,FLOAT FogStart,FLOAT FogEnd,FColor Color) = 0;
	virtual void SetGlobalColor(FColor Color) = 0;
	virtual void SetTransform(ETransformType Type,const FMatrix& Matrix) = 0;
	virtual void SetMaterial(UMaterial* Material,FString* ErrorString=NULL, UMaterial** ErrorMaterial=NULL, INT* NumPasses=NULL) = 0;

	virtual void SetStencilOp(ECompareFunction Test,DWORD Ref,DWORD Mask,EStencilOp FailOp,EStencilOp ZFailOp,EStencilOp PassOp,DWORD WriteMask) = 0;

	virtual void SetPrecacheMode( EPrecacheMode PrecacheMode ) = 0;
	// Soon to disappear
    virtual void SetZBias(INT ZBias) = 0;

	virtual INT  SetVertexStreams(EVertexShader Shader,FVertexStream** Streams,INT NumStreams) = 0;
	virtual INT SetDynamicStream(EVertexShader Shader,FVertexStream* Stream) = 0;

	virtual INT SetIndexBuffer(FIndexBuffer* IndexBuffer,INT BaseIndex) = 0;
	virtual INT SetDynamicIndexBuffer(FIndexBuffer* IndexBuffer,INT BaseIndex) = 0;

	virtual void DrawPrimitive(EPrimitiveType PrimitiveType,INT FirstIndex,INT NumPrimitives,INT MinIndex = INDEX_NONE,INT MaxIndex = INDEX_NONE) = 0;

	// Draws the vertex streams once per record of an instance stream, whose components are FVF_Instance0
	// to 3: position in local space with the distance where the instance is gone in W, a rotation
	// quaternion, the scale with the distance where it starts to dissolve in W, and a colour that
	// multiplies the vertex diffuse. The material is set after the instance stream, a device may build a variant.
	// WorldToLightmap turns a world position into the coordinates EnableLighting's lightmap is read at,
	// so light baked onto the ground carries over to what stands on it wherever that moves.
	// Range limits the draw to instances from X to Y away from the viewer. They dissolve over Z before the
	// far end and W before the near end, one against the other where two ranges meet, which is how detail
	// levels hand over.
	// Wind bends the instances along its XY in the stream's local space, by up to its length in radians at the
	// height of 1 / W over the instance's origin, further above. Z is the level time in seconds. A negative W
	// is the same height without the flutter of leaves, for meshes whose vertex colour is not how open to the
	// sky each vertex is.
	virtual UBOOL SetInstanceStream(FVertexStream* Instances,const FMatrix* WorldToLightmap = NULL,const FPlane* Range = NULL,const FPlane* Wind = NULL) { return 0; }
	virtual void DrawInstanced(EPrimitiveType PrimitiveType,INT FirstIndex,INT NumPrimitives,INT NumInstances) {}

	// Blends each vertex of the following draws from up to eight of Bones, by the stream's FVF_BlendIndices
	// (CT_Color, the bytes are indices) and FVF_BlendWeights. The bones take the vertex from local space to local
	// space, before LocalToWorld. NULL ends it. Set before the material, a device may build a variant.
	// Returns 0 when the device cannot, the caller then blends on the CPU.
	virtual UBOOL SetSkinning(const FMatrix* Bones,INT NumBones) { return 0; }

	// The following draws belong to an object that moves, the device skips work that only pays off for one at rest.
	virtual void SetMoving(UBOOL Moving) {}

	// sjs ---
	virtual int  LockDynBuffer(BYTE** pOutBuffer, int numVerts, int stride, DWORD componentFlags) {*pOutBuffer=NULL; return 0;}
    virtual int  UnlockDynBuffer(void) {return 0;}
	virtual void DrawDynQuads(INT NumPrimitives) {}
    virtual void DrawQuads(INT FirstVertex, INT NumPrimitives) {}
	// --- sjs
};

// Restores on scope exit, with the crash rule of FMemScope.
class FRenderStateScope
{
public:
	explicit FRenderStateScope( FRenderInterface* InRI ) : RI( InRI ) { RI->PushState(); }
	~FRenderStateScope() noexcept(false) { if( !GIsCriticalError ) RI->PopState(); }
	FRenderStateScope( const FRenderStateScope& ) = delete;
private:
	FRenderInterface* RI;
};

/*
	URenderDevice
*/

enum EDescriptionFlags
{
	RDDESCF_Certified       = 1,
	RDDESCF_Incompatible    = 2,
	RDDESCF_LowDetailWorld  = 4,
	RDDESCF_LowDetailSkins  = 8,
	RDDESCF_LowDetailActors = 16,
};

// Usage types (determine hardware/software shader and buffer choices)
enum EUsageType
{
	UT_Terrain,
	UT_Static,
	UT_Skin,	
	UT_Morphed,
	UT_World
};

//
// FRenderCaps - render device capabilities exposed to the engine
//
struct FRenderCaps
{
	INT MaxSimultaneousTerrainLayers;
	INT		PixelShaderVersion;	//!!powervr_aaron: Terrain optimisation code needs to know whether pixel shaders are being used
	INT		TerrainSubdivision;	// Rendered terrain vertices per heightmap sample along an axis.
	UBOOL	ImprovedFoliage;	// Draws the replacement plants of the Foliage folder, needs SetInstanceStream.
	FLOAT	WorldResolution;	// The world's render size over the viewport's.

	// set default render caps in constructor
	FRenderCaps()
	:	MaxSimultaneousTerrainLayers(1),
		PixelShaderVersion(0),
		TerrainSubdivision(1),
		ImprovedFoliage(0),
		WorldResolution(1.f)
	{}
};

//
// A low-level 3D rendering device.
//
class ENGINE_API URenderDevice : public USubsystem
{
	DECLARE_ABSTRACT_CLASS(URenderDevice,USubsystem,CLASS_Config,Engine)

	// Variables.
	BITFIELD		PrecacheOnFlip;
	BITFIELD		SupportsCubemaps;
	BITFIELD		SupportsZBIAS;
	BITFIELD		SupportsRenderToTextureRGBA8888;
	BITFIELD		SupportsRenderToTextureRGB565;
	BITFIELD		SupportsRenderToTextureNPOT;

	// Constructors.
	void StaticConstructor();

	// URenderDevice low-level functions that drivers must implement.
	virtual UBOOL Init()=0;
	virtual UBOOL SetRes( UViewport* Viewport, INT NewX, INT NewY, UBOOL Fullscreen, INT ColorBytes=0,UBOOL bSaveSize=true)=0;
	virtual void Exit( UViewport* Viewport )=0;

	virtual void Flush( UViewport* Viewport )=0;
	virtual void FlushResource( QWORD CacheId )=0;
	virtual UBOOL ResourceCached( QWORD CacheId ) { return 0; }


	virtual UBOOL Exec( const TCHAR* Cmd, FOutputDevice& Ar ) = 0;

	virtual FRenderInterface* Lock( UViewport* Viewport, BYTE* HitData, INT* HitSize )=0;
	virtual void Unlock( FRenderInterface* RI ) = 0;
	virtual void Present( UViewport* Viewport ) = 0;

	virtual void ReadPixels( UViewport* Viewport, FColor* Pixels, UBOOL Flipped = 0 )=0;
	virtual void SetEmulationMode(EHardwareEmulationMode Mode) = 0;
	virtual FRenderCaps* GetRenderCaps() = 0;
};

#pragma pack(pop)

#endif
/*------------------------------------------------------------------------------------
	The End.
------------------------------------------------------------------------------------*/

