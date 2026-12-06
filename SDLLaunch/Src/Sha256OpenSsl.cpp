#include "Sha256.h"

#pragma pack(push,8)
#include <openssl/evp.h>
#pragma pack(pop)

FSha256::FSha256()
{
    EVP_MD_CTX* Md = EVP_MD_CTX_new();
    if (Md && !EVP_DigestInit_ex(Md, EVP_sha256(), NULL))
    {
        EVP_MD_CTX_free(Md);
        Md = NULL;
    }
    Ctx = Md;
}

FSha256::~FSha256()
{
    EVP_MD_CTX_free((EVP_MD_CTX*)Ctx);
}

bool FSha256::Update(const void* Data, size_t Size)
{
    return Ctx && EVP_DigestUpdate((EVP_MD_CTX*)Ctx, Data, Size) == 1;
}

bool FSha256::Final(unsigned char Digest[32])
{
    unsigned int Len = 0;
    return Ctx && EVP_DigestFinal_ex((EVP_MD_CTX*)Ctx, Digest, &Len) == 1 && Len == 32;
}
