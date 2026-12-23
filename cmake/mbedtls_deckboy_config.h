// Mbed TLS as Deckboy builds it (CMakeLists.txt, DECKBOY_HTTPS): appended to
// Mbed TLS's own default configuration.
//
// TLS 1.2 only. Mbed TLS 3.6's TLS 1.3 runs through its PSA crypto layer,
// which shares key slots across the process and is only safe on several
// threads with Mbed TLS's own threading layer; the Web Monitor serves each
// viewer on a thread of its own. TLS 1.2 keeps every connection's state in
// its own context, and the one shared piece, the random generator, is behind
// a lock in web_tls.cpp. Every browser Deckboy's pages work in speaks TLS 1.2.
#undef MBEDTLS_SSL_PROTO_TLS1_3
#undef MBEDTLS_SSL_TLS1_3_COMPATIBILITY_MODE
#undef MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_ENABLED
#undef MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_EPHEMERAL_ENABLED
#undef MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_EPHEMERAL_ENABLED
// Deckboy is only ever the server.
#undef MBEDTLS_SSL_CLI_C
