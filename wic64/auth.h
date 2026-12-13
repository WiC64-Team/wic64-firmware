#ifndef WIC64_AUTH_H
#define WIC64_AUTH_H

#include "wic64.h"
#include "esp_http_client.h"

namespace WiC64 {
    // Host bound user assertions for third party servers ("%auth"), see
    // docs/auth-proposal.md. The auth key itself never leaves the device.
    class Auth {
        public: static const char* TAG;

        private:
            static const uint8_t VERSION = 0x01;
            static const uint8_t DATA_SIZE = 17;
            static const uint8_t HMAC_SIZE = 16;

            // NTP has not synchronized the clock before 2024-01-01
            static const time_t TIME_SYNCHRONIZED_AFTER = 1704067200;

            static bool isLocalAddress(const char* host);

        public:
            static const uint8_t MAX_HOST_LENGTH = 253;
            static const uint8_t ASSERTION_LENGTH = 44;

            static bool normalizeHost(const char* host, size_t length, char* normalized);
            static bool hostFromUrl(const char* url, char* host);
            static bool assertion(const char* host, char* assertion, const char** error);

            static void onHttpRequestSent(void);
            static void onHttpHeader(esp_http_client_handle_t client, const char* key, const char* value);
    };
}

#endif // WIC64_AUTH_H
