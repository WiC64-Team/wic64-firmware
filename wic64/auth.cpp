#include "auth.h"
#include "settings.h"

#include "esp_wifi.h"
#include "http_parser.h"
#include "mbedtls/md.h"
#include "mbedtls/base64.h"

#include <sys/time.h>

namespace WiC64 {
    const char* Auth::TAG = "AUTH";

    extern Settings* settings;

    // The auth key and user id arrive as two separate response headers,
    // they are only stored once both have been received
    static String pendingKey;
    static int32_t pendingUser;
    static bool hasPendingKey = false;
    static bool hasPendingUser = false;

    bool Auth::normalizeHost(const char* host, size_t length, char* normalized) {
        // lowercase, without trailing dot
        if (length > 0 && host[length-1] == '.') {
            length--;
        }

        if (length == 0 || length > MAX_HOST_LENGTH) {
            return false;
        }

        for (size_t i=0; i<length; i++) {
            normalized[i] = tolower((unsigned char) host[i]);
        }
        normalized[length] = '\0';
        return true;
    }

    bool Auth::hostFromUrl(const char* url, char* host) {
        // Use the same parser as esp_http_client, so that the host is the
        // one the request will actually be sent to
        struct http_parser_url parsed;
        http_parser_url_init(&parsed);

        if (http_parser_parse_url(url, strlen(url), 0, &parsed) != 0 ||
            !(parsed.field_set & (1 << UF_HOST))) {
            return false;
        }

        return normalizeHost(
            url + parsed.field_data[UF_HOST].off,
            parsed.field_data[UF_HOST].len,
            host);
    }

    bool Auth::isLocalAddress(const char* host) {
        // Strict dotted quad, sscanf() would pull in several KB of code
        uint32_t octets[4] = { 0 };
        uint8_t digits = 0;
        uint8_t index = 0;

        for (const char* c = host; *c; c++) {
            if (*c >= '0' && *c <= '9' && digits < 3) {
                octets[index] = octets[index] * 10 + (*c - '0');
                digits++;
            }
            else if (*c == '.' && digits > 0 && index < 3) {
                index++;
                digits = 0;
            }
            else return false;
        }

        if (index != 3 || digits == 0 ||
            octets[0] > 255 || octets[1] > 255 || octets[2] > 255 || octets[3] > 255) {
            return false;
        }

        uint32_t a = octets[0], b = octets[1];

        return a == 10
            || a == 127
            || (a == 172 && (b & 0xf0) == 16)
            || (a == 192 && b == 168)
            || (a == 169 && b == 254);
    }

    bool Auth::assertion(const char* host, char* assertion, const char** error) {
        // assertion = base64url(version | userid | mac | ts_ms | hmac)
        // hmac = HMAC-SHA256(key, version | userid | mac | ts_ms | host)[0..15]
        uint8_t data[DATA_SIZE + HMAC_SIZE];
        uint8_t hmac[32];
        struct timeval now;
        size_t length;

        String key = settings->authKey();
        uint32_t user = (uint32_t) settings->authUser();

        if (key.isEmpty()) {
            *error = "No auth key, please log in at wic64.net";
            return false;
        }

        gettimeofday(&now, NULL);
        if (now.tv_sec < TIME_SYNCHRONIZED_AFTER) {
            *error = "Time not synchronized yet";
            return false;
        }

        uint64_t ts = (uint64_t) now.tv_sec * 1000 + now.tv_usec / 1000;

        data[0] = VERSION;
        for (uint8_t i=0; i<4; i++) {
            data[1+i] = user >> (24 - 8*i);
        }
        esp_wifi_get_mac(WIFI_IF_STA, data + 5);
        for (uint8_t i=0; i<6; i++) {
            data[11+i] = ts >> (40 - 8*i);
        }

        mbedtls_md_context_t context;
        mbedtls_md_init(&context);

        bool hashed =
            mbedtls_md_setup(&context, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 1) == 0 &&
            mbedtls_md_hmac_starts(&context, (const uint8_t*) key.c_str(), key.length()) == 0 &&
            mbedtls_md_hmac_update(&context, data, DATA_SIZE) == 0 &&
            mbedtls_md_hmac_update(&context, (const uint8_t*) host, strlen(host)) == 0 &&
            mbedtls_md_hmac_finish(&context, hmac) == 0;

        mbedtls_md_free(&context);

        if (!hashed) {
            *error = "Failed to compute HMAC";
            return false;
        }
        memcpy(data + DATA_SIZE, hmac, HMAC_SIZE);

        mbedtls_base64_encode((uint8_t*) assertion, ASSERTION_LENGTH + 1, &length, data, sizeof(data));

        for (size_t i=0; i<length; i++) {
            if (assertion[i] == '+') assertion[i] = '-';
            if (assertion[i] == '/') assertion[i] = '_';
        }

        ESP_LOGI(TAG, "Created assertion for user %d and host %s", (int32_t) user, host);
        return true;
    }

    void Auth::onHttpRequestSent(void) {
        hasPendingKey = false;
        hasPendingUser = false;
    }

    void Auth::onHttpHeader(esp_http_client_handle_t client, const char* key, const char* value) {
        // WiC64-Auth-Key: <key>
        if (strcasecmp(key, "WiC64-Auth-Key") == 0) {
            pendingKey = value;
            hasPendingKey = !pendingKey.isEmpty();
        }

        // WiC64-Auth-User: <userid>
        else if (strcasecmp(key, "WiC64-Auth-User") == 0) {
            char *end;
            errno = 0;
            long user = strtol(value, &end, 10);
            hasPendingUser = *value != '\0' && *end == '\0' && errno == 0 &&
                user >= INT32_MIN && user <= INT32_MAX;
            pendingUser = user;
        }

        else return;

        if (!hasPendingKey || !hasPendingUser) {
            return;
        }
        hasPendingKey = false;
        hasPendingUser = false;

        // The host of the response carrying the headers, which may differ
        // from the requested URL after a redirect. The path is not needed,
        // so truncating the URL to the buffer size is fine.
        char url[MAX_HOST_LENGTH + 16];
        char host[MAX_HOST_LENGTH + 1];
        const char* start;

        if (esp_http_client_get_url(client, url, sizeof(url)) != ESP_OK ||
            (start = strstr(url, "://")) == NULL ||
            !normalizeHost(start + 3, strcspn(start + 3, "/"), host)) {
            ESP_LOGW(TAG, "Ignoring auth key: could not determine host");
            return;
        }

        bool https = esp_http_client_get_transport_type(client) == HTTP_TRANSPORT_OVER_SSL;
        String pinned = settings->authHost();

        if (!pinned.isEmpty()) {
            if (pinned != host) {
                ESP_LOGW(TAG, "Ignoring auth key from %s, pinned to %s", host, pinned.c_str());
                return;
            }

            if (!https && !isLocalAddress(host)) {
                ESP_LOGW(TAG, "Ignoring auth key from %s via plain HTTP", host);
                return;
            }
        }

        settings->auth(pendingKey, pendingUser, host);
        pendingKey = String();
        ESP_LOGI(TAG, "Stored auth key for user %d, pinned to %s", pendingUser, host);
    }
}
