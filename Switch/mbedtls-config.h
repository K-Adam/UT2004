// Horizon is neither Unix nor Windows to Mbed TLS. Its sockets and timers are not used, and SDLLaunchSwitch.cpp gives
// it the entropy and the clock.
#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_ENTROPY_HARDWARE_ALT
#define MBEDTLS_PLATFORM_MS_TIME_ALT
// libdatachannel builds its SRTP profile list even without media.
#define MBEDTLS_SSL_DTLS_SRTP
#undef MBEDTLS_NET_C
#undef MBEDTLS_TIMING_C
