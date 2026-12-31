# UDP loopback adapter

`UdpLoopbackSocket` is a non-copyable, movable RAII wrapper around a synchronous IPv4 UDP endpoint bound exclusively to `127.0.0.1`. Move operations transfer the native socket handle and invalidate the source object. Calling send or receive on a moved-from object throws `std::logic_error`. The operating system assigns an ephemeral local port. No remote interface or wildcard address is opened.

## API

- `local_port()`: returns the assigned UDP port.
- `send_to(destination_port, payload)`: sends exactly one datagram to another local loopback socket.
- `receive_for(timeout, max_payload_bytes)`: waits for one datagram and returns its bytes plus source port, or `std::nullopt` when the timeout expires.

Empty datagrams are supported. The IPv4 UDP payload limit is 65,507 bytes. A caller-specified receive limit is checked after consuming the datagram; excess data is rejected with `std::invalid_argument` instead of being silently truncated. Receive timeouts must be between zero and 24 hours.

The implementation uses Winsock on Windows and Berkeley sockets on POSIX platforms. Windows consumers link `ws2_32`; CMake exposes this as a transitive dependency. Winsock initialization is performed once for the process.

## Intended usage

This adapter is useful when a game's serializer/deserializer expects actual datagrams and a test needs to exercise:

- packet header and payload encoding/decoding,
- datagram boundary handling,
- empty and maximum-size payload behavior,
- source-port handling,
- timeout behavior.

It deliberately does not inject packet loss, reordering, latency, or corruption. Use `VirtualNetwork` or `EndpointNetwork` for deterministic fault injection. The loopback adapter is a synchronous test helper, not a production transport, proxy, or thread-safe abstraction.

## Build and tests

The adapter is part of the `netchaos` library. The default test suite includes local round-trip, bidirectional, empty-datagram, timeout, invalid-argument, and receive-size-limit tests.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build --output-on-failure
```
