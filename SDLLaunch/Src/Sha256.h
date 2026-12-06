#pragma once
#include <stddef.h>

// The download check, on whichever TLS library the build has. Sha256OpenSsl.cpp or Sha256MbedTls.cpp.
struct FSha256
{
    FSha256();
    ~FSha256();
    FSha256(const FSha256&) = delete;
    FSha256& operator=(const FSha256&) = delete;
    bool Update(const void* Data, size_t Size);
    bool Final(unsigned char Digest[32]);

    void* Ctx;
};
