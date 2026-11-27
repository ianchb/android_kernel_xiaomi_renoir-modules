# Renoir Type-C integration

The firmware protocol and audio-switch reference is the SM8350 first-parent
endpoint `2c0d4b8372fd7d9648f2ff140130387efe200b0f`.

The original Qualcomm UCSI introduction, pinned FSA context and complete
`b76a91345cdf0a03460d1d2a7a55d23feab9bd77` Xiaomi detection change retain
source authorship, dates, messages and trailers in the preceding imports.

The 5.15 companion uses the certified native UCSI core through its actual
exported operations and opaque handle. It retains owner32779, the48-byte
buffer, original0x11/0x12/0x13 wire layouts and5000ms transport timeout.
GLINK receive callbacks complete transport requests directly. Ordered work
serializes native lifecycle/CCI delivery; provider callbacks never wait for
native UCSI workers. Transport DOWN aborts pending requests. Native teardown
finishes before the client is freed. Accessory notifications replay only
real received connector status to late subscribers.

FSA4480 retains switch addresses, default programming, microphone/ground and
DP control values, and its50..55us switching delay. Initialization precedes
subscription, register errors propagate, and failed notifier registration
unwinds. A separate switch mutex permits audio callbacks to change routing
without recursing into the notification mutex. Public lookups balance device
references; SRCU protects active exported calls during removal. The actual
Renoir DT selects UCSI, not the optional IIO/power-supply path.

PMIC GLINK unregister synchronizes active receive callbacks. The battery
consumer is rebuilt against that real provider; native diagnostics/prototypes,
transport-error propagation and the full32-byte VDM parser boundary are
checked without altering firmware IDs or board feature selection.

The MM registry is a real external provider, with source272's correctly typed
CFI callbacks retained. The audio registry context originates in source75;
that mixed audio commit remains pending until its complete applicable scope
is resolved. Do not count this prerequisite as completion of the audio tree.

See workspace docs/haptics-typec-audit.md and the actual combined ELF audit.
No hardware runtime result is implied by those checks.
