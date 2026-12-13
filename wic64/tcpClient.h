#ifndef WIC64_TCP_CLIENT_H
#define WIC64_TCP_CLIENT_H

#include "data.h"

#include "WiFiClient.h"

namespace WiC64 {
    class TcpClient {
        public: static const char* TAG;

        private:
            WiFiClient m_client;
            String m_host;
            static const uint16_t MAX_READ_CHUNK_SIZE = 8192;

            // What the last read took from the connection, until the C64
            // has received it: when a transfer to the C64 fails, the next
            // read returns the same data again instead of losing it.
            uint8_t* m_unconfirmed;
            int32_t m_unconfirmed_size = 0;
            int32_t m_unconfirmed_sent = 0; // part of it sent by the last read

        public:
            TcpClient();
            bool connected(void);
            const char* host(void) { return m_host.c_str(); }
            int open(const char* host, const uint16_t port);
            int32_t available(void);
            int64_t read(uint8_t* data, uint16_t max = MAX_READ_CHUNK_SIZE);
            void confirmRead(void);
            int32_t write(Data* data);
            int32_t write(uint8_t* data, uint32_t size);
            void close(void);
    };
}

#endif // WIC64_TCP_CLIENT_H