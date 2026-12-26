
#include "version.h"
#include "commands.h"

namespace WiC64 {
    const char* Version::TAG = "VERSION";

    const char* Version::describe() {
        return "Version (get firmware version)";
    }

    void Version::execute(void) {
        // One byte larger than the four bytes sent, because Data::set() writes a
        // terminating nullbyte after the data. Without it, the nullbyte ends up in
        // whatever is placed behind this buffer (Http::TAG, garbling its log tag).
        static uint8_t version[5] = {
            WIC64_VERSION_MAJOR,
            WIC64_VERSION_MINOR,
            WIC64_VERSION_PATCH,
            WIC64_VERSION_DEVEL,
        };

        if (id() == WIC64_CMD_GET_VERSION_STRING) {
            response()->copyString(WIC64_VERSION_STRING);
        }

        if (id() == WIC64_CMD_GET_VERSION_NUMBERS) {
            response()->set((uint8_t*) version, 4);
        }

        responseReady();
    }
}
