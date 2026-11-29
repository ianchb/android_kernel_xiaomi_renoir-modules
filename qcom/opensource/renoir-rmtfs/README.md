# Shima RMTFS UIO

The original vendor rmt_storage discovers `rmtfs`, version `1.0`, through
`/sys/class/uio`, reads map0 address/size and maps `/dev/uioN`. Shima retains
the `qcom,sharedmem-uio` DT node with a dynamic 0x280000-byte allocation,
client ID 1 and `qcom,vm-nav-path`. The upstream rmtfs character interface
does not implement this userspace ABI.

Reference: sm8350 at 2c0d4b8372fd7d9648f2ff140130387efe200b0f,
drivers/uio/msm_sharedmem/msm_sharedmem.c. Its NAV sharing comes from
2504614ed45b027ee189ba8bad47be6d3db41e39 (Sridhar Arra, Sahitya Tummala).
This is a lifecycle/SCM rewrite preserving the original UIO/mmap semantics,
not a cherry-pick of that change.

Reuse the external SCM provider's explicit VMID-array API: HLOS3, MSS15,
NAV43, all read/write. NAV cannot fit in a 32-bit ownership bitmask.
Fail probe on ownership failure. Reverse the assignment on probe rollback;
if reclaim fails, retain rather than recycle remotely writable pages.
Use certified UIO registration/unregistration KMI with a local devres action;
the devm UIO wrapper itself is not in this release's KMI.

Firmware may retain the buffer for the rest of the boot. Suppress manual
unbind and provide no module_exit, so this allocation cannot be unloaded
while remote firmware is using it. UIO bounds reject nonzero map indices,
zero/inverted ranges and mappings exceeding the shared region. Guard pages,
if requested in DT, remain outside the shared and mapped range.

Stage only in Android first-stage, before the original vendor storage
service starts. No new DT node, core source/config change, KMI export,
firmware replacement or modified vendor executable is required.
