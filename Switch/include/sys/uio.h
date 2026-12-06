#pragma once
// usrsctp only needs struct iovec from this header, which libnx keeps elsewhere.
#include <sys/_iovec.h>
#define UIO_MAXIOV 1024
