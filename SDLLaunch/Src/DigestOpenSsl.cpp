#include "Digest.h"

#pragma pack(push,8)
#include <openssl/evp.h>
#pragma pack(pop)

FDigest::FDigest(EType Type)
{
    EVP_MD_CTX* Md = EVP_MD_CTX_new();
    if (Md && !EVP_DigestInit_ex(Md, Type == Md5 ? EVP_md5() : EVP_sha256(), NULL))
    {
        EVP_MD_CTX_free(Md);
        Md = NULL;
    }
    Ctx = Md;
    Size = Type == Md5 ? 16 : 32;
}

FDigest::~FDigest()
{
    EVP_MD_CTX_free((EVP_MD_CTX*)Ctx);
}

bool FDigest::Update(const void* Data, size_t Size)
{
    return Ctx && EVP_DigestUpdate((EVP_MD_CTX*)Ctx, Data, Size) == 1;
}

bool FDigest::Final(char Hex[65])
{
    unsigned char Digest[EVP_MAX_MD_SIZE];
    unsigned int Len = 0;
    if (!Ctx || EVP_DigestFinal_ex((EVP_MD_CTX*)Ctx, Digest, &Len) != 1 || Len > 32)
        return false;
    DigestHex(Digest, Len, Hex);
    return true;
}
