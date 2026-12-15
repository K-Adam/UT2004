#include "Digest.h"

#include <mbedtls/md.h>

FDigest::FDigest(EType Type)
{
    mbedtls_md_context_t* Md = new mbedtls_md_context_t;
    mbedtls_md_init(Md);
    const mbedtls_md_info_t* Info = mbedtls_md_info_from_type(Type == Md5 ? MBEDTLS_MD_MD5 : MBEDTLS_MD_SHA256);
    if (!Info || mbedtls_md_setup(Md, Info, 0) != 0 || mbedtls_md_starts(Md) != 0)
    {
        mbedtls_md_free(Md);
        delete Md;
        Md = nullptr;
    }
    Ctx = Md;
    Size = Info ? mbedtls_md_get_size(Info) : 0;
}

FDigest::~FDigest()
{
    mbedtls_md_free((mbedtls_md_context_t*)Ctx);
    delete (mbedtls_md_context_t*)Ctx;
}

bool FDigest::Update(const void* Data, size_t Size)
{
    return Ctx && mbedtls_md_update((mbedtls_md_context_t*)Ctx, (const unsigned char*)Data, Size) == 0;
}

bool FDigest::Final(char Hex[65])
{
    unsigned char Digest[MBEDTLS_MD_MAX_SIZE];
    mbedtls_md_context_t* Md = (mbedtls_md_context_t*)Ctx;
    if (!Md || mbedtls_md_finish(Md, Digest) != 0)
        return false;
    if (Size > 32)
        return false;
    DigestHex(Digest, Size, Hex);
    return true;
}
