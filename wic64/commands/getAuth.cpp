#include "getAuth.h"
#include "tcpClient.h"
#include "auth.h"

namespace WiC64 {
    const char* GetAuth::TAG = "GETAUTH";

    extern TcpClient* tcpClient;

    const char* GetAuth::describe() {
        return "Get Auth (get assertion for the open connection)";
    }

    void GetAuth::execute(void) {
        // The assertion is always bound to the host of the open connection,
        // the C64 program can not choose the host
        char host[Auth::MAX_HOST_LENGTH + 1];
        char assertion[Auth::ASSERTION_LENGTH + 1];
        const char* message;

        if (!tcpClient->connected()) {
            error(NETWORK_ERROR, "No open connection", "!E");
        }
        else if (!Auth::normalizeHost(tcpClient->host(), strlen(tcpClient->host()), host)) {
            error(CLIENT_ERROR, "Invalid host", "!0");
        }
        else if (!Auth::assertion(host, assertion, &message)) {
            ESP_LOGE(TAG, "Can't create assertion: %s", message);
            error(CLIENT_ERROR, message, "!0");
        }
        else {
            response()->copyString(assertion);
        }
        responseReady();
    }
}
