# Renoir FastRPC external module

The existing Qualcomm FastRPC userspace ABI is required by the original Renoir
ADSP sensors/audio daemons. The donor is `kernel/xiaomi/sm8550` commit
`86c2c5c4787bf13b560e587175d10f3968922db3`; `source-import.json` records original
file paths and SHA256 values. Source copyright and licensing remain intact.

Build `frpc-adsprpc.ko` externally. Its RPMSG transport, ioctls, PDR discovery,
SSR callbacks, context-bank handling and legacy shared-pool behavior retain
the donor implementation. The original Shima DT already supplies16 context
banks, ADSP remoteheap VMIDs22/37 and its reusable12MiB pool.

The small memory adapter uses the real external SCM vector ownership API,
including VMID37, and propagates secure-call failures. Secure-buffer access is
determined through the actual Renoir DMA-BUF exporter. No mem-buf or legacy
msm_ion core implementation is added. CDSP availability follows enabled Shima
context-bank nodes rather than the newer SoC's part-info API. Standard KMI
IOMMU APIs remain the mapping/allocation path.

Load after the real SMMU, GLINK, PAS, PDR/SSR, SCM and secure heap providers,
before vendor DSP daemons. Source is not copied into the core kernel, and no
core exports/configuration are added. Original optional coredump/minidump
facilities follow their donor configuration guards; existing early rawdump
diagnostics remain separate. Runtime tests must verify real DSP responses,
not merely creation of /dev/adsprpc-smd and /dev/adsprpc-smd-secure.
