## Version 2.2.1

- Userport: Fixed lost handshakes causing occasional transfer timeouts
  - The handshake pulse on FLAG2 is now sent inside a critical section, so it
    always lasts exactly 5us. Before, the task sending it could be preempted
    while FLAG2 was low, stretching the pulse to more than a millisecond.
  - If the C64 already answered with PC2 during the stretched pulse, the
    handshake for the first byte of the response was sent while FLAG2 was
    still low. The C64 never saw a falling edge, both sides waited for each
    other and the transfer timed out ("Sent 0 of 3 bytes"), seen as stalls of
    several seconds in programs sending frequent requests.
  - Protocol, commands and timing are unchanged

## Version 2.2.0

**A note for developers of alternative firmwares and emulators:** 2.2.0
introduces a new way of authenticating users. Servers will rely on it for every
device that reports firmware 2.2.0 or later. You're very welcome to implement
it in your own project, and we're happy to help. Please only report 2.2.0 or
later once authentication works, otherwise your users will run into login
problems that are hard to track down.

- Commands: Added user authentication for third party servers to improve security.
  - wic64.net stores an auth key on the WiC64 via the response headers
    WiC64-Auth-Key and WiC64-Auth-User. The key never leaves the WiC64.
  - The first host sending the headers is pinned. Only the pinned host may
    replace the key afterwards, via HTTPS, or via HTTP if it is a private
    IPv4 address. A factory reset clears key, user and pin.
  - `%auth` in URLs of HTTP requests is replaced by a short-lived assertion
    bound to the host of the URL
  - New command WIC64_GET_AUTH ($33) returns an assertion bound to the host of
    the open TCP connection
  - Servers verify assertions at https://wic64.net/api/auth/v1/verify/ for
    their own hostname, an assertion is useless at any other server

- Commands: WIC64_TCP_READ accepts an optional maximum number of bytes
  - Two byte payload (little-endian), so that data can be read into a small
    buffer without losing anything. Without payload, up to 8192 bytes are
    read as before.

- Webserver: Added streaming of the firmware log
  - `http://<ip>/logviewer` shows the log in the browser, `curl -N
    http://<ip>/log?level=INFO` streams it to a terminal
  - `level` sets the log level when a client connects

## Version 2.1.2

- TCP: Increased TCP receive window from 5744 to 23040 bytes (16 segments)
  - TCP_READ now delivers nearly full 8 KB chunks per request, raising
    sustained throughput from ~21 KB/s to ~33 KB/s and making it stable
  - Internal lwIP setting only, commands and data sent to the C64 are unchanged

- HttpClient: Added firmware origin to the User-Agent
  - Requests now identify as "WiC64/wic64.net/<version>"

## Version 2.1.0

- Protocols: Fixed bug in parsing extended protocol request header
  - For some reason the payload size was read into a local static variable,
    causing it to be set only on the first extended protocol request

- Queueing: Use separate send and receive buffers for queued transfers
  - We previously used a single buffer for both sending and receiving items
    to/from queue, which caused the sending task to overwritte data that was
    simultaneously being received. This becomes apparent when more data is
    initially send to the queue than is being received on the other side.

- Userport: Increased low period of handshake signal to 5us
  - Increasing the low period prevents sporadic misses of handshakes on the C64
    side that seem to appear on certain mainboard/cia combinations

- Commands: Added new command WIC64_SET_REMOTE_TIMEOUT
  - This allows the user to control the time the WiC64 waits for a remote server
    to serve a request

- HttpClient: Improved retry behaviour
  - Only retry a remote request if the remote request timeout has not been
    exceeded

- HttpClient: Fixed log output regarding number of HTTP request retries

- Commands: Properly terminate string responses for SSID, MAC and IP
  - Reported by Ralf Horstmann (ra1fh)

## Version 2.0.1

This release fixes problems in WMC (Wic64 Media Center) when uploading certain
disk images and also fixes sporadic failures of large uploads (e.g. REU images).

It also fixes the MOSCloud compiler program which was broken due to restrictions
to the maximum URL length introduced by the new firmware.

- Use explicit CLRF sequence as separators in HTTP POST body
  - Fixes an issue where the last byte of an HTTP POST payload was not received
    on the server when it happened to have the value 0x0d

- Fixed subtle timing issue in Userport::onTransferCompleted
  - Fixes sporadic failures when sending response payloads that consist of a
    single byte. The byte may have been read by the C64 as 0xff regardless of
    the actual value since the EPS port was reset to input mode too soon.

- Increased maximum URL length to 8192 characters
  - Maintains backwards compatibility for programs that still use HTTP GET
    requests to transfer binary data encoded in the URL query string.

## Version 2.0.0

- Initial Release