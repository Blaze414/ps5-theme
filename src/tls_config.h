/* Mbed TLS settings for ps5-theme, on top of the library's defaults (MBEDTLS_USER_CONFIG_FILE is read at the end of
   mbedtls_config.h). As PS5SX2's installer has them (ps5/installer/config/mbedtls_user_config.h, GPL-3.0, swordpdf):

   ps5-theme is a TLS client only, for its software updates (src/https.c): api.github.com, github.com and GitHub's
   download hosts. What touches the console goes through its own code:
     - sockets: src/https.c (no MBEDTLS_NET_C);
     - random numbers: mbedtls_hardware_poll() over plat_random (the kernel's: kern.arandom on the console), with no
       guess of a platform source and no fallback to the clock;
     - no files: the list of certificate authorities is built in (assets/cacert.pem). */
#ifndef PS5_THEME_TLS_CONFIG_H
#define PS5_THEME_TLS_CONFIG_H

/* Platform glue not used. */
#undef MBEDTLS_NET_C
#undef MBEDTLS_TIMING_C
#undef MBEDTLS_FS_IO
#undef MBEDTLS_PSA_ITS_FILE_C
#undef MBEDTLS_PSA_CRYPTO_STORAGE_C

/* Random numbers: only the kernel's. */
#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_ENTROPY_HARDWARE_ALT

/* A client only: no server side, no DTLS, no sessions kept. */
#undef MBEDTLS_SSL_SRV_C
#undef MBEDTLS_SSL_PROTO_DTLS
#undef MBEDTLS_SSL_DTLS_ANTI_REPLAY
#undef MBEDTLS_SSL_DTLS_HELLO_VERIFY
#undef MBEDTLS_SSL_DTLS_CLIENT_PORT_REUSE
#undef MBEDTLS_SSL_DTLS_CONNECTION_ID
#undef MBEDTLS_SSL_DTLS_SRTP
#undef MBEDTLS_SSL_COOKIE_C
#undef MBEDTLS_SSL_CACHE_C
#undef MBEDTLS_SSL_TICKET_C
#undef MBEDTLS_SSL_EARLY_DATA
#undef MBEDTLS_SSL_RENEGOTIATION

/* Size. */
#undef MBEDTLS_SELF_TEST
#undef MBEDTLS_DEBUG_C

#endif
