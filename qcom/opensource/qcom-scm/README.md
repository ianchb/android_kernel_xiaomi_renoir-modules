# Renoir external SCM provider

The four `qcom_scm*.[ch]` files start from the unmodified ACK source snapshot
`dafddb0e137a34c9727071ffd3bb0af9b1ccb3c3`, matching certified build
`16965219`. The certified Image does not contain this platform driver; its
existing external build was already used for the first rawdump milestone.

The only functional addition so far is `qcom_scm_mem_protect_sd_ctrl`:
Qualcomm MP service `0x0c`, command `0x18`, with the same four arguments and
return convention as Renoir's 5.4 driver and the SM8550 vendor implementation.
Its declaration is in the modules repository's `linux/qcom_scm_renoir.h`.
There is no exported generic SCM dispatcher and no change to the certified
kernel or to any GKI-owned structure.

Build and audit the first-stage provider set with `tools/build-rawdump.sh`
from the workspace root. New exports here are vendor-module interfaces;
the audit rejects collisions with certified kernel or protected GKI providers.
