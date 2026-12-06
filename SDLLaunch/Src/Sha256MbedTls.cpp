#include "Sha256.h"

#include <mbedtls/sha256.h>

FSha256::FSha256()
{
    mbedtls_sha256_context* Sha = new mbedtls_sha256_context;
    mbedtls_sha256_init(Sha);
    if (mbedtls_sha256_starts(Sha, 0) != 0)
    {
        mbedtls_sha256_free(Sha);
        delete Sha;
        Sha = nullptr;
    }
    Ctx = Sha;
}

FSha256::~FSha256()
{
    mbedtls_sha256_free((mbedtls_sha256_context*)Ctx);
    delete (mbedtls_sha256_context*)Ctx;
}

bool FSha256::Update(const void* Data, size_t Size)
{
    return Ctx && mbedtls_sha256_update((mbedtls_sha256_context*)Ctx, (const unsigned char*)Data, Size) == 0;
}

bool FSha256::Final(unsigned char Digest[32])
{
    return Ctx && mbedtls_sha256_finish((mbedtls_sha256_context*)Ctx, Digest) == 0;
}
