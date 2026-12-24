# Source layout

This directory contains the public Corelib interfaces, their implementations, the
wire-protocol codecs, and third-party code needed to build the library.

## `corelib/`

The main device and gateway APIs live here. The directory name also provides
the public include namespace, preventing collisions with headers from other
SDKs.

Applications using the C API include:

```c
#include <corelib/device.h>
#include <corelib/gateway.h>
#include <corelib/frame_stream.h>
```

C++ applications use the corresponding `.hpp` headers. The `.c` files are the
compiled implementations and are not installed as public headers.

`frame_stream.h` is a transport-neutral C helper for assembling exact PFP
frames from ordered bytes and draining accepted frames through partial writes.
It is allocation-free and keeps all storage under application ownership.

### Optional Common 2 bench receiver

Include `<corelib/receipt.h>` or `<corelib/receipt.hpp>` explicitly for
a supervised Test Device. The receiver adds no state to ordinary devices.
Initialise one receiver per endpoint with a product ID and a streaming
SHA-256 provider. Keep both the receiver and provider context alive and
serialise callbacks with transaction processing. Dispatch only Common 2
publications to `corelib_receipt_publish`. For an empty Common 2 request,
call `corelib_receipt_status` and respond with the returned byte count.
Share 2 continues to use the application's normal Share handler.

The receipt-v1 bench profile accepts 1 to 1,048,576 bytes, streamed in
128-byte writes except for the tail. A matching digest means the test
endpoint received the declared bytes. It confers no authenticity or install
authority. Only the last command is retained for retry while receiving.
Finish and Abort discard buffered firmware bytes. Abort an interrupted
transfer before starting a new one with a fresh ID. Reset loses all progress.

## `internal/`

Private types, constants, and function contracts shared by Corelib implementation
units live here. Application code must not include these headers. Their content
and layout may change without preserving source compatibility.

Some white-box and fuzz tests include internal headers so they can directly
exercise codecs and private state validation.

## `protocol/`

The owned PFP and Transaction Protocol encoding, decoding, validation, and
reassembly support lives here. These files implement wire behaviour used by the
public device and gateway APIs; they are not a separate application-facing API.

### `protocol/v2/generated/`

Generated Protocol Buffers sources for version 2 protocol messages live here.
Update these files through the repository's schema-generation workflow instead
of editing them manually.

## `vendor/`

Third-party source code compiled as part of Corelib lives here. In particular,
`vendor/nanopb/` contains the nanopb runtime used by the generated Protocol
Buffers code. Avoid applying Corelib-wide style changes to vendored files.

## `Corelib.h`

This is the Arduino-friendly umbrella header. It selects the public C or C++
interface appropriate for the sketch while keeping Arduino library usage
simple.
