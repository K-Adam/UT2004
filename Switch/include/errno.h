#pragma once
#include_next <errno.h>
// A kernel code BSD lets usrsctp test for, no call returns it here.
#ifndef ERESTART
#define ERESTART (-1)
#endif
