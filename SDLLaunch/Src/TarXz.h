// The .tar.xz unpacker of the hosted content, shared by the Android, iOS, Switch and UWP launchers.

#pragma once

#include "SDLLaunchContent.h"

#pragma pack(push,8)
#include <lzma.h>
#pragma pack(pop)

// Reads a stream with or without xz compression, the first bytes stay buffered to tell the format.
struct FStreamReader
{
    // Like read(), 0 at the end and negative on an error.
    Sint64 (*Source)(void* Ctx, void* Buf, size_t Size);
    void* Ctx;
    FInstall& I;
    bool Xz = false, Eof = false;
    lzma_stream Strm = LZMA_STREAM_INIT;
    lzma_ret Ret = LZMA_OK;
    uint8_t In[1 << 16];
    uint8_t* Next = In;
    size_t Avail = 0;

    FStreamReader(Sint64 (*InSource)(void*, void*, size_t), void* InCtx, FInstall& InI) : Source(InSource), Ctx(InCtx), I(InI) {}
    ~FStreamReader() { lzma_end(&Strm); }

    bool Fill();
    void Peek(size_t N);
    // Exactly N bytes, false at the end of the stream or on a decoder error.
    bool Read(void* Out, size_t N);
    bool Fail();
};

// Whether the stream starts as a .tar.xz or a .tar.
bool LooksLikeTar(FStreamReader& R);
// A .tar.xz or a .tar, false with the reason in I.Err.
bool UnpackTar(FStreamReader& R, FInstall& I);
