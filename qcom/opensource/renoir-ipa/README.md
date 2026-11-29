# Shima IPA and RMNET external build

Build the existing dataipa and datarmnet sources against certified Android 13
5.15 KMI, without enabling IPA or RMNET inside the ACK kernel. The local Kbuild
options select external source branches only; they do not edit the core config.

`ipa_fmwk.c` and the explicitly listed IPA API headers are unchanged imports
from kernel/xiaomi/sm8550 at 86c2c5c4787bf13b560e587175d10f3968922db3.
`source-import.json` records original paths and SHA-256 values. Original source
copyright and licensing are retained. No existing ACK header is overridden.

The framework, GSI, IPA, RNDIS, clients, WAN and RMNET control/core modules
register in first stage. Client registration precedes WAN initialization; modem
startup remains owned by the original vendor userspace. Firmware loading uses
the real external MDT loader and PAS15, triggered by the original ipa_fws.rc.
The existing remoteproc SSR provider supplies actual notifications, not disabled
header stubs. No live module replacement is supported by this delivery workflow.

Board DT keeps the original IPA4.9 register windows, firmware reservation and
four SMMU context banks. The existing external SCM provider marshals the legacy
region-unlock vector in coherent DMA memory and performs the real secure dump
state query. Vendor-to-vendor exports are checked separately from certified core
KMI imports. No new core symbol exports are introduced.

Build with tools/build-renoir-ipa.sh followed by tools/build-renoir-rmnet.sh.
The packager checks the full provider graph, CRCs, actual linked diagnostic
core, first-stage payload and both final DT overlay results. Successful local
checks are not acceptance of modem registration or mobile data.
