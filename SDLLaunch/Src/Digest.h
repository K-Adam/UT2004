#pragma once
#include <stddef.h>

// The download checks, on whichever TLS library the build has. DigestOpenSsl.cpp or DigestMbedTls.cpp.
struct FDigest
{
    enum EType { Md5, Sha256 };
    explicit FDigest(EType Type);
    ~FDigest();
    FDigest(const FDigest&) = delete;
    FDigest& operator=(const FDigest&) = delete;
    bool Update(const void* Data, size_t Size);
    // Lowercase hex.
    bool Final(char Hex[65]);

    void* Ctx;
    // The digest's bytes.
    size_t Size;
};

inline void DigestHex(const unsigned char* Digest, size_t Size, char* Hex)
{
    static const char Digits[] = "0123456789abcdef";
    for (size_t i = 0; i < Size; i++)
    {
        Hex[2 * i] = Digits[Digest[i] >> 4];
        Hex[2 * i + 1] = Digits[Digest[i] & 15];
    }
    Hex[2 * Size] = 0;
}
